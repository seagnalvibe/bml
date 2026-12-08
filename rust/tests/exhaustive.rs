//! Exhaustive tests for the BML Rust reader/writer, complementing
//! `roundtrip.rs` (which pins the exact wire format of basic nodes).
//!
//! Coverage: Node API helpers, size-field boundaries, extensions edge
//! cases, malformed-stream errors, alignment markers, node sequences,
//! and interoperability with the C++ implementation via fixtures.

use bml::{read_node, write_node, Node};
use std::io::{Cursor, ErrorKind};

fn serialize(node: &Node) -> Vec<u8> {
    let mut buf = Vec::new();
    write_node(node, &mut buf).unwrap();
    buf
}

fn parse(bytes: &[u8]) -> Node {
    let mut cursor = Cursor::new(bytes.to_vec());
    read_node(&mut cursor).unwrap().expect("a node should be parsed")
}

fn parse_opt(bytes: &[u8]) -> Option<Node> {
    let mut cursor = Cursor::new(bytes.to_vec());
    read_node(&mut cursor).unwrap()
}

fn roundtrip(node: &Node) -> Node {
    parse(&serialize(node))
}

/****************************** Node API ******************************/

#[test]
fn node_new_defaults() {
    let node = Node::new(vec![0x2A]);
    assert_eq!(node.id, vec![0x2A]);
    assert!(node.data.is_empty());
    assert!(node.extensions.is_empty());
    assert!(node.children.is_empty());
    assert_eq!(node, Node {
        id: vec![0x2A],
        ..Node::default()
    });
}

#[test]
fn u64_id_helpers() {
    for value in [0u64, 1, 1234, u32::MAX as u64, u64::MAX] {
        let node = Node::from_u64_id(value);
        assert_eq!(node.id, value.to_le_bytes().to_vec());
        assert_eq!(node.id_u64(), Some(value));
    }
    /* 8-byte id still fits */
    let node = Node::new(u64::MAX.to_le_bytes().to_vec());
    assert_eq!(node.id_u64(), Some(u64::MAX));
    /* more than 8 bytes cannot be interpreted */
    let node = Node::new(vec![0u8; 9]);
    assert_eq!(node.id_u64(), None);
    /* empty id reads as 0 */
    assert_eq!(Node::new(vec![]).id_u64(), Some(0));
}

#[test]
fn u64_data_helpers() {
    let mut node = Node::new(vec![1]);
    node.set_u64_data(0xDEADBEEFFEEDDADA);
    assert_eq!(node.data, 0xDEADBEEFFEEDDADAu64.to_le_bytes().to_vec());
    assert_eq!(node.u64_data(), Some(0xDEADBEEFFEEDDADA));
    /* any other size is rejected */
    for size in [0usize, 4, 7, 9] {
        let node = Node { data: vec![0u8; size], ..Node::new(vec![1]) };
        assert_eq!(node.u64_data(), None);
    }
}

#[test]
fn add_child_returns_mutable_reference() {
    let mut root = Node::new(vec![1]);
    let child = root.add_child(Node::new(vec![2]));
    child.data = vec![9, 9];
    child.extensions.insert(3, vec![7]);
    assert_eq!(root.children.len(), 1);
    assert_eq!(root.children[0].data, vec![9, 9]);
    assert_eq!(root.children[0].extensions.get(&3), Some(&vec![7]));
}

#[test]
fn children_with_id_filters() {
    let mut root = Node::new(vec![1]);
    root.add_child(Node::new(vec![2]));
    root.add_child(Node::new(vec![3]));
    root.add_child(Node::new(vec![2]));
    let id2: Vec<&Node> = root.children_with_id(&[2]).collect();
    assert_eq!(id2.len(), 2);
    assert!(id2.iter().all(|c| c.id == vec![2]));
    assert_eq!(root.children_with_id(&[99]).count(), 0);
}

#[test]
fn equality_and_clone() {
    let mut a = Node::new(vec![1]);
    a.data = vec![1, 2, 3];
    let b = a.clone();
    assert_eq!(a, b);
    let mut c = a.clone();
    c.data.push(4);
    assert_ne!(a, c);
    c.data.pop();
    c.add_child(Node::new(vec![9]));
    assert_ne!(a, c);
}

/****************************** writer edge cases ******************************/

#[test]
fn empty_id_is_rejected_on_write() {
    let node = Node::new(vec![]);
    let mut buf = Vec::new();
    let err = write_node(&node, &mut buf).unwrap_err();
    assert_eq!(err.kind(), ErrorKind::InvalidInput);
    assert!(buf.is_empty());
}

#[test]
fn id_size_field_boundaries_roundtrip() {
    /* id lengths crossing 1/2/4-byte size-field boundaries */
    for len in [1usize, 2, 255, 256, 65535, 65536] {
        let id = vec![0x5Au8; len];
        let node = Node::new(id.clone());
        let bytes = serialize(&node);
        /* first byte: flags; low nibble = size-field length, top = id-field length */
        let len_id_size = ((bytes[0] >> 4) & 0x7) + 1;
        let expected_len_id_size = if len < 256 { 1 } else if len < 65536 { 2 } else { 3 };
        assert_eq!(len_id_size as usize, expected_len_id_size, "id len {len}");
        assert_eq!(roundtrip(&node), node);
    }
}

#[test]
fn data_size_field_boundaries_roundtrip() {
    /* (data length, expected size-field length in bytes) */
    let cases: [(usize, u8); 7] = [
        (1, 1),
        (255, 1),
        (256, 2),
        (65535, 2),
        (65536, 3),
        (1 << 20, 3),
        (1 << 24, 4),
    ];
    for (len, expected) in cases {
        let mut node = Node::new(vec![7]);
        node.data = vec![0xABu8; len];
        let bytes = serialize(&node);
        assert_eq!(bytes[0] & 0xF, expected, "data len {len}");
        assert_eq!(roundtrip(&node), node);
    }
}

#[test]
fn large_tree_roundtrip() {
    let mut root = Node::from_u64_id(1);
    root.data = b"root".to_vec();
    for i in 0..1000u64 {
        let mut child = Node::from_u64_id(i);
        child.data = format!("child-{i}").into_bytes();
        root.add_child(child);
    }
    let bytes = serialize(&root);
    assert_eq!(roundtrip(&root), root);
    assert!(bytes.len() > 5000);
}

/****************************** extensions ******************************/

#[test]
fn extension_id_is_masked_to_low_nibble() {
    let mut node = Node::new(vec![1]);
    node.extensions.insert(0x12, vec![0xAB]); /* only 0x02 goes on the wire */
    let bytes = serialize(&node);
    let parsed = parse(&bytes);
    assert_eq!(parsed.extensions.get(&0x02), Some(&vec![0xAB]));
    assert!(!parsed.extensions.contains_key(&0x12));
}

#[test]
fn empty_extension_is_not_serialized() {
    let mut node = Node::new(vec![1]);
    node.extensions.insert(5, vec![]);
    let bytes = serialize(&node);
    assert_eq!(bytes[0] & 0x80, 0, "no extension flag when all exts are empty");
    let parsed = parse(&bytes);
    assert!(parsed.extensions.is_empty());
}

#[test]
fn many_extensions_roundtrip() {
    let mut node = Node::new(vec![1]);
    for i in 0u8..15 {
        node.extensions.insert(i, vec![i; (i as usize) + 1]);
    }
    let parsed = roundtrip(&node);
    assert_eq!(parsed.extensions.len(), 15);
    for i in 0u8..15 {
        assert_eq!(parsed.extensions.get(&i), Some(&vec![i; (i as usize) + 1]));
    }
}

#[test]
fn large_extension_uses_multibyte_size() {
    let mut node = Node::new(vec![1]);
    node.extensions.insert(3, vec![0xCD; 300]); /* size needs 2 bytes */
    let bytes = serialize(&node);
    /* flags, id-size, id, then ext header: low nibble of ext flags' high part */
    let ext_flags = bytes[3];
    assert_eq!(((ext_flags >> 4) & 0x7) + 1, 2, "ext size field is 2 bytes");
    assert_eq!(roundtrip(&node), node);
}

/****************************** malformed streams ******************************/

#[test]
fn root_level_eoc_marker_is_an_error() {
    let mut cursor = Cursor::new(vec![0xFF]);
    let err = read_node(&mut cursor).unwrap_err();
    assert_eq!(err.kind(), ErrorKind::InvalidData);
}

#[test]
fn invalid_special_marker_is_an_error() {
    /* len_size_size == 0xF but neither EOC (0xFF) nor ALIGN (0x0F) */
    let mut cursor = Cursor::new(vec![0x1F]);
    assert!(read_node(&mut cursor).is_err());
}

#[test]
fn eof_inside_extension_header_is_an_error() {
    /* node flags announce an extension, then the stream ends */
    let bytes = vec![0x80, 0x01, 0x01];
    let mut cursor = Cursor::new(bytes);
    let err = read_node(&mut cursor).unwrap_err();
    assert_eq!(err.kind(), ErrorKind::UnexpectedEof);
}

#[test]
fn eof_before_eoc_marker_is_an_error() {
    /* complete node without its end-of-children marker */
    let mut node = Node::new(vec![1]);
    node.data = vec![0xAA];
    let bytes = serialize(&node);
    let truncated = &bytes[..bytes.len() - 1];
    let mut cursor = Cursor::new(truncated.to_vec());
    let err = read_node(&mut cursor).unwrap_err();
    assert_eq!(err.kind(), ErrorKind::UnexpectedEof);
}

#[test]
fn eof_mid_id_is_an_error() {
    /* flags + id-size say 4 id bytes, only 2 are present */
    let bytes = vec![0x00, 0x04, 0x01, 0x02];
    let mut cursor = Cursor::new(bytes);
    assert!(read_node(&mut cursor).is_err());
}

#[test]
fn eof_mid_data_is_an_error() {
    let bytes = vec![0x01, 0x01, 0x01, 0x04, 0xAA, 0xBB];
    let mut cursor = Cursor::new(bytes);
    assert!(read_node(&mut cursor).is_err());
}

/****************************** alignment & sequences ******************************/

#[test]
fn alignment_markers_are_skipped_between_children() {
    let mut root = Node::new(vec![1]);
    root.add_child(Node::new(vec![2]));
    root.add_child(Node::new(vec![3]));
    let bytes = serialize(&root);
    /* splice 0x0F padding at every node-start position after the first */
    let eoc_positions: Vec<usize> = bytes
        .iter()
        .enumerate()
        .filter(|(_, b)| **b == 0xFF)
        .map(|(i, _)| i)
        .collect();
    assert_eq!(eoc_positions.len(), 3); /* child, child, root */
    let mut padded = bytes[..eoc_positions[0]].to_vec();
    padded.extend([0x0F, 0x0F, 0x0F, 0x0F]);
    padded.extend(&bytes[eoc_positions[0]..]);
    let parsed = parse(&padded);
    assert_eq!(parsed, root);
}

#[test]
fn sequence_with_trailing_garbage_errors_on_second_read() {
    let node = Node::new(vec![1]);
    let mut buf = serialize(&node);
    buf.push(0x1F); /* invalid special marker */
    let mut cursor = Cursor::new(buf);
    assert!(read_node(&mut cursor).unwrap().is_some());
    assert!(read_node(&mut cursor).is_err());
}

#[test]
fn several_roots_then_clean_none() {
    let nodes: Vec<Node> = (1..=5u8)
        .map(|i| {
            let mut n = Node::new(vec![i]);
            n.data = vec![i];
            n
        })
        .collect();
    let mut buf = Vec::new();
    for n in &nodes {
        write_node(n, &mut buf).unwrap();
    }
    let mut cursor = Cursor::new(buf);
    for n in &nodes {
        assert_eq!(read_node(&mut cursor).unwrap().as_ref(), Some(n));
    }
    assert!(read_node(&mut cursor).unwrap().is_none());
}

/****************************** C++ interop ******************************/

#[test]
fn reads_node_written_by_cpp_implementation() {
    /* fixture produced by the C++ node<uint32_t> buffer writer */
    let bytes = include_bytes!("fixtures/cpp_tree.bml");
    let node = parse(bytes);
    assert_eq!(node.id_u64(), Some(1234));
    assert_eq!(node.data, 10u32.to_le_bytes().to_vec());
    assert_eq!(
        node.extensions.get(&1),
        Some(&0xDEADBEEFCAFEu64.to_le_bytes().to_vec())
    );
    assert_eq!(node.children.len(), 4); /* ids 1, 2, 2, 3 */
    assert_eq!(node.children[0].id_u64(), Some(1));
    assert_eq!(node.children[0].data, 1u32.to_le_bytes().to_vec());
    let twos: Vec<&Node> = node.children_with_id(&2u32.to_le_bytes()).collect();
    assert_eq!(twos.len(), 2);
    assert_eq!(twos[0].data, 2u32.to_le_bytes().to_vec());
    assert_eq!(twos[1].data, 3u32.to_le_bytes().to_vec());
    let third = &node.children[3];
    assert_eq!(third.id_u64(), Some(3));
    assert_eq!(third.children.len(), 1);
    assert_eq!(third.children[0].id_u64(), Some(2));
    assert_eq!(third.children[0].u64_data(), Some(42));
}

#[test]
fn cpp_fixture_parse_consumes_exactly_the_file() {
    let bytes = include_bytes!("fixtures/cpp_tree.bml");
    let mut cursor = Cursor::new(bytes.to_vec());
    assert!(read_node(&mut cursor).unwrap().is_some());
    assert_eq!(cursor.position(), bytes.len() as u64);
    assert!(parse_opt(bytes).is_some());
}
