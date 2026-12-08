use bml::{read_node, write_node, Node};
use std::io::Cursor;

fn serialize(node: &Node) -> Vec<u8> {
    let mut buf = Vec::new();
    write_node(node, &mut buf).unwrap();
    buf
}

fn parse(bytes: &[u8]) -> Node {
    let mut cursor = Cursor::new(bytes.to_vec());
    read_node(&mut cursor).unwrap().expect("a node should be parsed")
}

#[test]
fn simple_node_exact_bytes() {
    let mut node = Node::new(vec![0x0A]);
    node.data = vec![0, 1, 2];
    let bytes = serialize(&node);
    assert_eq!(bytes, vec![0x01, 0x01, 0x0A, 0x03, 0x00, 0x01, 0x02, 0xFF]);
    let parsed = parse(&bytes);
    assert_eq!(parsed, node);
}

#[test]
fn empty_node_exact_bytes() {
    let node = Node::new(vec![0x2A]);
    let bytes = serialize(&node);
    assert_eq!(bytes, vec![0x00, 0x01, 0x2A, 0xFF]);
    assert_eq!(parse(&bytes), node);
}

#[test]
fn single_extension_exact_bytes() {
    let mut node = Node::new(vec![0x01]);
    node.extensions.insert(2, vec![0xAA, 0xBB]);
    let bytes = serialize(&node);
    assert_eq!(
        bytes,
        vec![0x80, 0x01, 0x01, 0x02, 0x02, 0xAA, 0xBB, 0xFF]
    );
    let parsed = parse(&bytes);
    assert_eq!(parsed, node);
}

#[test]
fn multiple_extensions_exact_bytes() {
    let mut node = Node::new(vec![0x01]);
    node.extensions.insert(1, vec![0x11]);
    node.extensions.insert(2, vec![0x22, 0x33]);
    let bytes = serialize(&node);
    assert_eq!(
        bytes,
        vec![0x80, 0x01, 0x01, 0x81, 0x01, 0x11, 0x02, 0x02, 0x22, 0x33, 0xFF]
    );
    assert_eq!(parse(&bytes), node);
}

#[test]
fn u64_id_and_data_roundtrip() {
    let mut node = Node::from_u64_id(1234);
    node.set_u64_data(10);
    node.add_child({
        let mut child = Node::from_u64_id(1);
        child.set_u64_data(1);
        child
    });
    node.add_child({
        let mut child = Node::from_u64_id(2);
        child.set_u64_data(2);
        child
    });
    let bytes = serialize(&node);
    let parsed = parse(&bytes);
    assert_eq!(parsed, node);
    assert_eq!(parsed.id_u64(), Some(1234));
    assert_eq!(parsed.u64_data(), Some(10));
    let child_ids: Vec<u64> = parsed.children.iter().filter_map(|c| c.id_u64()).collect();
    assert_eq!(child_ids, vec![1, 2]);
}

#[test]
fn nested_children_roundtrip() {
    let mut root = Node::new(b"root".to_vec());
    root.data = b"root data".to_vec();
    let mut mid = Node::new(b"mid".to_vec());
    let mut leaf = Node::new(b"leaf".to_vec());
    leaf.data = b"leaf data".to_vec();
    mid.add_child(leaf);
    root.add_child(mid);
    let bytes = serialize(&root);
    assert_eq!(parse(&bytes), root);
}

#[test]
fn multiple_root_nodes_in_sequence() {
    let mut first = Node::new(vec![0x01]);
    first.data = b"first".to_vec();
    let mut second = Node::new(vec![0x02]);
    second.data = b"second".to_vec();

    let mut buf = serialize(&first);
    buf.extend(serialize(&second));

    let mut cursor = Cursor::new(buf);
    let a = read_node(&mut cursor).unwrap().unwrap();
    let b = read_node(&mut cursor).unwrap().unwrap();
    let c = read_node(&mut cursor).unwrap();
    assert_eq!(a, first);
    assert_eq!(b, second);
    assert!(c.is_none());
}

#[test]
fn empty_stream_returns_none() {
    let mut cursor = Cursor::new(Vec::new());
    assert!(read_node(&mut cursor).unwrap().is_none());
}

#[test]
fn alignment_bytes_are_skipped() {
    let mut node = Node::new(vec![0x07]);
    let mut bytes = serialize(&node);
    bytes.splice(0..0, [0x0F, 0x0F]);
    assert_eq!(parse(&bytes), node);
}

#[test]
fn truncated_stream_is_an_error() {
    let node = Node::new(vec![0x01]);
    let bytes = serialize(&node);
    let truncated = &bytes[..bytes.len() - 1];
    let mut cursor = Cursor::new(truncated.to_vec());
    assert!(read_node(&mut cursor).is_err());
}

#[test]
fn zero_id_size_is_rejected() {
    let bytes = vec![0x01, 0x00, 0xFF];
    let mut cursor = Cursor::new(bytes);
    assert!(read_node(&mut cursor).is_err());
}
