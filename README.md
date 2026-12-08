# BML - Binary Markup Language

**BML (Binary Markup Language)** is a lightweight, binary alternative to XML, designed for efficient data encoding and decoding in files or digital communication (sockets, digital buses, etc.). BML is optimized for performance and flexibility, allowing users to define their own tags and handle hierarchical data structures, similar to XML, but in a binary format.

## Features

- **Binary Format**: Unlike XML, BML is binary, making it more compact and efficient for both storage and transmission.
- **No Illegal Characters**: BML does not have any illegal characters, unlike XML (`&`, `<`, `>`).
- **Extensions**: Supports custom extensions for headers and content.
- **No Attributes**: Simplifies parsing and encoding by omitting attributes.
- **Lightweight**: Designed for fast encoding and decoding.
- **Flexible Tagging**: Tags can be strings, integers, or custom binary data.
- **Child Elements**: Supports nested child elements, just like XML.

## Key Differences from XML

| Feature        | BML                          | XML                          |
|----------------|------------------------------|------------------------------|
| Format         | Binary                       | Text                         |
| Structure      | Headers with size info + Data| Markup + Content              |
| Attributes     | Not supported                | Supported                    |
| Extensions     | Supported                    | Not supported                |
| Illegal Chars  | None                         | `&`, `<`, `>`                |

## BML Node Structure

A BML document is composed of **nodes**, each containing:
- A **header** (tag, extensions, data size)
- Optional **data**
- Optional **child nodes**
- An **End Of Children (EOC)** marker

### Node Header Fields

| Field      | Size (bytes) | Description                                                                 |
|------------|--------------|-----------------------------------------------------------------------------|
| FH         | 1            | Format Header: describes availability/size of extensions, ID, and data size|
| ID Size    | ISS + 1      | Size of the tag ID (Little-Endian)                                          |
| ID Data    | IS           | Tag identifier                                                               |
| Extensions | >= 0         | Optional auxiliary data                                                      |
| Data Size  | DSS          | Size of data (Little-Endian)                                                 |
| Data       | DS           | User data (optional)                                                         |
| Child Nodes| >= 0         | Nested BML nodes (optional)                                                  |
| EOC        | 1            | End Of Children marker                                                       |

## Libraries

BML provides two libraries for reading/writing and manipulating BML data:

1. **BML_NODE (C++)**: DOM-style API, loads the entire document into memory. Ideal for smaller documents.
2. **SAB (C)**: SAX-style API, streams data for large documents.
3. **bml (Rust)**: DOM-style API in `rust/`, with zero dependencies, reading from and writing to any `Read`/`Write` stream.

Both libraries are part of **libbml**, licensed under **LGPLv3**.

## Installation

### From Source

```bash
git clone https://github.com/johaahn/bml
cd libbml
bash ./autogen.sh
./configure
sudo make install
```

### Python Bindings

From PyPI:

```bash
pip install bml
```

From source (requires a C++ compiler and the Boost.Python development package, e.g. `sudo apt-get install libboost-python-dev`):

```bash
pip install .
```

To build and upload a release to PyPI, publish a GitHub release; the `Publish to PyPI` workflow builds the sdist/wheel and uploads them using the `PYPI_API_TOKEN` secret.

### Rust Bindings

The Rust crate lives in `rust/` and has **zero dependencies**. Use it as a path dependency in your `Cargo.toml`:

```toml
[dependencies]
bml = { path = "path/to/bml/rust" }
```

Or build and test the crate directly:

```bash
cd rust
cargo test
```

### Octave/Matlab Bindings

1. Checkout bml library from this Github:
	
	* ``git clone https://github.com/johaahn/bml.git``
2. Run `compile.m` from the `octave` folder in Octave/Matlab.
	* Open Matlab at the bml root directory

	* Move to the directory <*bml root dir*>/*octave* 
		
		``>> cd octave``

	* Run the script *compile_matlab.m*
		
		``>> compile_matlab``

If the mex compiling process completed successfully the following mex functions are generated in the octave directory:

*	*bml_open.mexw64*
*	*bml_read.mexw64*
*	*bml_write.mexw64*
*	*bml_close.mexw64*

3. Run the sample test

* Go to the directory <*bml root dir*>/*octave*/*test*
	
	``>> cd test``

* Run the script test_bml.m 
	
	``>> test_bml``


4. Add the folder to your path using `addpath()`.


### Matlab Mex Compiler Configuration (Optional)

A Visual Studio or MinGW C/C++ compiler installation is required for generating the bml Matlab mex functions. 

The Matlab mex compiler can compile C/C++ code using the Visual Studio and MinGW C++ compilers. 

	
To check which compiler is selected open Matlab and use the command:

``>> mex -setup``
	
To manually select the compilers type the following command line:

For Visual Studio 2017 compiler: 

``>> mex -setup:'<path to the MATLAB dir>\R2020a\bin\win64\mexopts\msvc2017.xml' ``

For MinGW compiler:

``>> mex -setup:'<path to the MATLAB dir>\R2020a\bin\win64\mexopts\mingw64.xml'``


## Usage Examples

### C++ (BML_NODE)

```cpp
#include <bml_node.hh>

// Create a node
node<uint32_t, std::shared_ptr> my_node(1234);
my_node.set_data<uint32_t>(10);

// Add child nodes
my_node(1).set_data<uint32_t>(1);
my_node(2).set_data<uint32_t>(2);

// Write to file
node_file_writer<std::shared_ptr> writer("/tmp/data.bml");
my_node.to_writer(writer);

// Read from file
node<uint32_t, std::shared_ptr> read_node;
node_file_parser<std::shared_ptr> parser("/tmp/data.bml");
read_node.from_parser(parser);
```

### Python

```python
from bml_tools import bml

# Create a node
a = bml.node(10)
a.data = b'data'

# Append child
b = bml.node(11)
b.data = b'child data'
a.append(b)

# Write to file
wr = bml.bml_file('/tmp/test.bml', 'w')
a.to_writer(wr, 0)
wr.close()

# Read from file
rd = bml.bml_file('/tmp/test.bml', 'r')
ar = bml.node()
ar.from_parser(rd)
```

### Octave/Matlab

```matlab
fid = bml_open('test.dat', 'w');
bml_write(fid, struct('id', 1, 'data', 'data1'));
bml_write(fid, struct('id', 2, 'data', uint64(20000)));
bml_close(fid);
```

### Rust

The `bml` crate (`rust/`) is a DOM-style API with zero dependencies. It reads from and writes to any `std::io::Read` / `std::io::Write` stream (files, sockets, in-memory buffers).

```rust
use bml::{read_node, write_node, Node};
use std::fs::File;

// Build a node tree. IDs and data are raw bytes; helpers are provided for u64.
let mut node = Node::from_u64_id(1234);   // id = 1234 as little-endian bytes
node.set_u64_data(10);                    // data = 10 as little-endian bytes

let mut child = Node::from_u64_id(1);
child.set_u64_data(1);
node.add_child(child);                    // returns &mut Node of the added child

// IDs/data can also be arbitrary bytes (strings, structs, ...)
let mut tagged = Node::new(b"my-tag".to_vec());
tagged.data = b"raw payload".to_vec();
node.add_child(tagged);

// Extensions: auxiliary data keyed by a u8 id
node.extensions.insert(3, 30000u64.to_le_bytes().to_vec());

// Write to any Write stream (file, socket, Vec<u8>, ...)
let mut file = File::create("/tmp/data.bml")?;
node.to_writer(&mut file)?;               // or write_node(&node, &mut file)?

// Read back: read_node returns Ok(Some(node)) per root node and Ok(None)
// at a clean end of stream, so consecutive root nodes can be read in a loop
let mut file = File::open("/tmp/data.bml")?;
while let Some(read_back) = read_node(&mut file)? {
    println!("id={:?} data={:02x?} children={}",
             read_back.id_u64(), read_back.data, read_back.children.len());
    for child in read_back.children_with_id(&1u64.to_le_bytes()) {
        println!("child data: {:?}", child.u64_data());
    }
}
```

A ready-made example dumps the tree of a BML file:

```bash
cd rust
cargo run --example dump -- /tmp/data.bml
```

Build and test the Rust crate with:

```bash
cd rust
cargo test
```

#### Rust API summary

| Item | Description |
|------|-------------|
| `Node { id, data, extensions, children }` | Node struct; `id`/`data` are `Vec<u8>`, `extensions` a `BTreeMap<u8, Vec<u8>>`, `children` a `Vec<Node>` |
| `Node::new(id: Vec<u8>)` | Create a node with a raw byte ID |
| `Node::from_u64_id(id: u64)` | Create a node whose ID is a little-endian `u64` |
| `node.id_u64()` | Interpret the ID as a little-endian `u64` (`None` if > 8 bytes) |
| `node.set_u64_data(v)` / `node.u64_data()` | Set/read the payload as a little-endian `u64` |
| `node.add_child(child)` | Append a child, returns `&mut Node` |
| `node.children_with_id(&id)` | Iterate children with a given ID |
| `node.to_writer(&mut w)` / `write_node(&node, &mut w)` | Serialize to any `Write` |
| `read_node(&mut r)` | Parse one root node from any `Read`; `Ok(None)` at clean end of stream |

## Documentation

For more details, see the [full documentation](http://www.gnu-log.net/home/bml).

## License

BML is licensed under **LGPLv2.1**.

