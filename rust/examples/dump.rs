use bml::read_node;
use std::fs::File;

fn dump(node: &bml::Node, depth: usize) {
    let id: Vec<String> = node.id.iter().map(|b| format!("{b:02x}")).collect();
    println!(
        "{}id=[{}] data={:02x?} exts={} children={}",
        "  ".repeat(depth),
        id.join(""),
        node.data,
        node.extensions.len(),
        node.children.len()
    );
    for child in &node.children {
        dump(child, depth + 1);
    }
}

fn main() {
    let mut file = File::open(std::env::args().nth(1).unwrap()).unwrap();
    while let Some(node) = read_node(&mut file).unwrap() {
        dump(&node, 0);
    }
}
