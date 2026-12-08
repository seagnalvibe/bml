use std::collections::BTreeMap;
use std::io::{self, Error, ErrorKind, Read, Write};

const EOC_MARKER: u8 = 0xFF;
const ALIGN_MARKER: u8 = 0x0F;

/// A BML node: tag ID, optional data, optional extensions and child nodes.
#[derive(Debug, Clone, PartialEq, Eq, Default)]
pub struct Node {
    pub id: Vec<u8>,
    pub data: Vec<u8>,
    pub extensions: BTreeMap<u8, Vec<u8>>,
    pub children: Vec<Node>,
}

impl Node {
    pub fn new(id: Vec<u8>) -> Self {
        Node {
            id,
            data: Vec::new(),
            extensions: BTreeMap::new(),
            children: Vec::new(),
        }
    }

    /// Create a node whose ID is the little-endian encoding of a u64.
    pub fn from_u64_id(id: u64) -> Self {
        Node::new(id.to_le_bytes().to_vec())
    }

    /// Interpret the ID as a little-endian unsigned integer (None if larger than 8 bytes).
    pub fn id_u64(&self) -> Option<u64> {
        if self.id.len() > 8 {
            return None;
        }
        let mut buf = [0u8; 8];
        buf[..self.id.len()].copy_from_slice(&self.id);
        Some(u64::from_le_bytes(buf))
    }

    pub fn set_u64_data(&mut self, value: u64) {
        self.data = value.to_le_bytes().to_vec();
    }

    /// Interpret the data as a little-endian u64 (None if not exactly 8 bytes).
    pub fn u64_data(&self) -> Option<u64> {
        if self.data.len() == 8 {
            let mut buf = [0u8; 8];
            buf.copy_from_slice(&self.data);
            Some(u64::from_le_bytes(buf))
        } else {
            None
        }
    }

    pub fn add_child(&mut self, child: Node) -> &mut Node {
        self.children.push(child);
        self.children.last_mut().unwrap()
    }

    pub fn children_with_id(&self, id: &[u8]) -> impl Iterator<Item = &Node> + '_ {
        let id = id.to_vec();
        self.children.iter().filter(move |c| c.id == id)
    }

    /// Serialize this node (and its children) in BML binary format.
    pub fn to_writer<W: Write>(&self, writer: &mut W) -> io::Result<()> {
        write_node(self, writer)
    }
}

/// Serialize a node in BML binary format to any writer.
pub fn write_node<W: Write>(node: &Node, writer: &mut W) -> io::Result<()> {
    let id_size = node.id.len() as u64;
    let len_id_size = byte_length(id_size);
    if len_id_size == 0 {
        return Err(Error::new(ErrorKind::InvalidInput, "ID size should be != 0"));
    }
    let data_size = node.data.len() as u64;
    let len_size_size = byte_length(data_size);
    let extensions: Vec<(&u8, &Vec<u8>)> = node
        .extensions
        .iter()
        .filter(|(_, data)| !data.is_empty())
        .collect();

    let mut flags = (len_id_size - 1) & 0x7;
    if !extensions.is_empty() {
        flags |= 0x8;
    }
    flags = (flags << 4) | (len_size_size & 0xF);
    writer.write_all(&[flags])?;

    write_le(writer, id_size, len_id_size)?;
    writer.write_all(&node.id)?;

    for (index, (ext_id, ext_data)) in extensions.iter().enumerate() {
        let ext_size = ext_data.len() as u64;
        let len_ext_size = byte_length(ext_size);
        let mut ext_flags = (len_ext_size - 1) & 0x7;
        if index + 1 < extensions.len() {
            ext_flags |= 0x8;
        }
        ext_flags = (ext_flags << 4) | (*ext_id & 0xF);
        writer.write_all(&[ext_flags])?;
        write_le(writer, ext_size, len_ext_size)?;
        writer.write_all(ext_data)?;
    }

    if len_size_size > 0 {
        write_le(writer, data_size, len_size_size)?;
        if data_size > 0 {
            writer.write_all(&node.data)?;
        }
    }

    for child in &node.children {
        write_node(child, writer)?;
    }
    writer.write_all(&[EOC_MARKER])?;
    Ok(())
}

/// Read one root node (including its children and end-of-children marker).
///
/// Returns `Ok(None)` on a clean end of stream before the first header byte,
/// which allows reading several consecutive root nodes from the same reader.
pub fn read_node<R: Read>(reader: &mut R) -> io::Result<Option<Node>> {
    match parse_node(reader)? {
        None => Ok(None),
        Some(Outcome::Node(node)) => Ok(Some(node)),
        Some(Outcome::End) => Err(Error::new(
            ErrorKind::InvalidData,
            "unexpected end-of-children marker at root level",
        )),
    }
}

enum Outcome {
    Node(Node),
    End,
}

fn parse_node<R: Read>(reader: &mut R) -> io::Result<Option<Outcome>> {
    loop {
        let flags = match read_byte(reader)? {
            None => return Ok(None),
            Some(byte) => byte,
        };
        let len_size_size = flags & 0xF;
        let len_id_size = ((flags >> 4) & 0x7) + 1;
        let mut has_ext = flags & 0x80 != 0;

        if len_size_size == 0xF {
            match (flags >> 4) & 0x7 {
                0x7 => return Ok(Some(Outcome::End)),
                _ if flags == ALIGN_MARKER => continue,
                _ => {
                    return Err(Error::new(
                        ErrorKind::InvalidData,
                        "invalid special node marker",
                    ))
                }
            }
        }

        let id_size = read_le(reader, len_id_size)?;
        if id_size == 0 {
            return Err(Error::new(ErrorKind::InvalidData, "ID size should be != 0"));
        }
        let mut id = vec![0u8; id_size as usize];
        reader.read_exact(&mut id)?;

        let mut extensions = BTreeMap::new();
        while has_ext {
            let ext_flags = read_byte(reader)?.ok_or_else(|| {
                Error::new(ErrorKind::UnexpectedEof, "unexpected EOF in extension header")
            })?;
            let ext_id = ext_flags & 0xF;
            let len_ext_size = ((ext_flags >> 4) & 0x7) + 1;
            has_ext = ext_flags & 0x80 != 0;
            let ext_size = read_le(reader, len_ext_size)?;
            let mut ext_data = vec![0u8; ext_size as usize];
            reader.read_exact(&mut ext_data)?;
            extensions.insert(ext_id, ext_data);
        }

        let mut data = Vec::new();
        if len_size_size > 0 {
            let data_size = read_le(reader, len_size_size)?;
            if data_size > 0 {
                data = vec![0u8; data_size as usize];
                reader.read_exact(&mut data)?;
            }
        }

        let mut children = Vec::new();
        loop {
            match parse_node(reader)? {
                None => {
                    return Err(Error::new(
                        ErrorKind::UnexpectedEof,
                        "unexpected EOF before end-of-children marker",
                    ))
                }
                Some(Outcome::End) => break,
                Some(Outcome::Node(child)) => children.push(child),
            }
        }

        return Ok(Some(Outcome::Node(Node {
            id,
            data,
            extensions,
            children,
        })));
    }
}

fn byte_length(value: u64) -> u8 {
    if value == 0 {
        0
    } else {
        ((64 - value.leading_zeros()) as u8 + 7) / 8
    }
}

fn write_le<W: Write>(writer: &mut W, value: u64, len: u8) -> io::Result<()> {
    let bytes = value.to_le_bytes();
    writer.write_all(&bytes[..len as usize])
}

fn read_le<R: Read>(reader: &mut R, len: u8) -> io::Result<u64> {
    let mut buf = [0u8; 8];
    reader.read_exact(&mut buf[..len as usize])?;
    Ok(u64::from_le_bytes(buf))
}

fn read_byte<R: Read>(reader: &mut R) -> io::Result<Option<u8>> {
    let mut buf = [0u8; 1];
    match reader.read_exact(&mut buf) {
        Ok(()) => Ok(Some(buf[0])),
        Err(e) if e.kind() == ErrorKind::UnexpectedEof => Ok(None),
        Err(e) => Err(e),
    }
}
