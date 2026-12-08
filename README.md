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

BML provides several libraries for reading/writing and manipulating BML data, all part of **libbml**:

1. **SAB (C)** (`sab_parser/bml.h`): SAX-style streaming API. Data is delivered through user callbacks, so large documents never need to fit in memory.
2. **BML_NODE (C++)** (`bml_node.hh`): DOM-style API. Loads the entire document into memory as a tree of `node` objects. Ideal for smaller documents.
3. **bml (Rust)**: DOM-style API in `rust/`, with zero dependencies, reading from and writing to any `Read`/`Write` stream.
4. **Python bindings** (`python/`): Boost.Python module `bml` plus the pure-Python helper package `bml_tools` (file/socket IO).
5. **Octave/Matlab bindings** (`octave/`): mex functions `bml_open`, `bml_write`, `bml_read`, `bml_close`.

All libraries are licensed under **LGPLv2.1 or later**.

## Installation

### From Source

```bash
git clone https://github.com/johaahn/bml
cd bml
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

	
To check which compiler is selected open Matlab and use the command:

``>> mex -setup``

To manually select the compilers type the following command line:

For Visual Studio 2017 compiler:

``>> mex -setup:'<path to the MATLAB dir>\R2020a\bin\win64\mexopts\msvc2017.xml' ``

For MinGW compiler:

``>> mex -setup:'<path to the MATLAB dir>\R2020a\bin\win64\mexopts\mingw64.xml'``

## Usage

### C (SAB - streaming parser/writer)

The C API in `sab_parser/bml.h` is callback-based. You register IO and memory callbacks, then run the parser; it invokes `cb_start_element` / `cb_end_element` for each node. Writing is done with `bml_writer_element_start()` / `bml_writer_element_end()`.

Return codes: `EC_BML_SUCCESS` (0), `EC_BML_FAILURE` (-1), `EC_BML_NODATA` (-2, returned by the read callback at end of stream when reading the first header).

```c
#include "bml.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* Read callback: fill in_pc_data with up to in_sz_data_max bytes.
   Return EC_BML_NODATA only when in_b_first_header is set and no more data. */
static int cb_read(struct bml_parser *p, void *arg, char *buf,
                   bml_size_t sz_max, char first_header) {
    FILE *f = (FILE *)arg;
    size_t n = fread(buf, 1, sz_max, f);
    if (n == 0 && first_header)
        return EC_BML_NODATA;
    return (n == sz_max) ? EC_BML_SUCCESS : EC_BML_FAILURE;
}

static void cb_start(struct bml_parser *p, void *arg,
                     void *id, bml_size_t sz_id, bml_off_t off_id,
                     void *data, bml_size_t sz_data, bml_off_t off_data,
                     struct bml_ext *ext, int32_t nb_ext, int32_t level) {
    uint32_t tag = 0;
    if (sz_id <= sizeof(tag))
        memcpy(&tag, id, sz_id);
    printf("start node id=%u level=%d data_size=%llu\n",
           tag, level, (unsigned long long)sz_data);
}

static void cb_end(struct bml_parser *p, void *arg) {
    printf("end node\n");
}

int main(void) {
    struct bml_parser parser;
    struct bml_parser_callbacks cb = {0};
    cb.cb_start_element = cb_start;
    cb.cb_end_element   = cb_end;
    cb.cb_io_read       = cb_read;      /* cb_io_seek may stay NULL */
    /* cb_new_id / cb_new_data / cb_new_ext: optional, for zero-copy reads */

    FILE *f = fopen("data.bml", "rb");
    bml_parser_init(&parser, &cb, f);
    bml_parser_run(&parser);            /* parses until EC_BML_NODATA */
    fclose(f);
    return 0;
}
```

Writing a node tree:

```c
static int cb_write(struct bml_writer *w, void *arg, char *data, bml_size_t sz) {
    return fwrite(data, 1, sz, (FILE *)arg) == sz ? EC_BML_SUCCESS : EC_BML_FAILURE;
}

struct bml_writer writer;
struct bml_writer_callbacks wcb = { cb_write };
bml_writer_init(&writer, &wcb, f);

uint32_t id = 10, value = 42;
bml_writer_element_start(&writer, &id, sizeof(id), &value, sizeof(value),
                         NULL, 0, 0, 0, 0);   /* no extensions, default field sizes */
/* children go here, nested between start/end */
bml_writer_element_end(&writer);

/* bml_writer_align(&writer, N);       align content on N bytes   */
/* bml_writer_prealign(&writer, N, 1); align end of node on N bytes */
```

### C++ (BML_NODE - DOM-style)

The `bml::node<T, G>` template is the main C++ API. `T` is the tag type (e.g. `uint32_t`, `std::string`) and `G` is the smart pointer policy (e.g. `std::shared_ptr`). See `bml_test.cc` for unit-test examples.

```cpp
#include <bml_node.hh>
#include <memory>

using namespace bml;

// Create a root node with tag 1234 and a typed payload
node<uint32_t, std::shared_ptr> my_node(1234);
my_node.set_data<uint32_t>(10);

// Add child nodes (operator() creates the child if missing)
my_node(1).set_data<uint32_t>(1);
my_node(2).set_data<std::string>("child data");

// Data can be any integral/float type, a container (std::vector, std::list,
// std::string, ...), or raw bytes
my_node(3).set_data(std::vector<float>{1.0f, 2.0f, 3.0f});

// Extensions: arbitrary auxiliary data attached to the node header
my_node.set_ext<uint64_t>(3, 30000);

// Access children
node<uint32_t, std::shared_ptr> &child = my_node.get(1);      // throws if missing
bool exists = my_node.has(2);
auto all = my_node.find(1);                                   // all children with tag 1

// Raw data access
my_node(1).resize(16);
my_node(1).memcpy_from_buffer("raw-bytes", 9);
char buf[16];
my_node(1).memcpy_to_buffer(buf, 16);

// Write to a file
node_file_writer<std::shared_ptr> writer("/tmp/data.bml");
my_node.to_writer(writer);          // second arg: alignment (default 0)

// Read back from a file
node<uint32_t, std::shared_ptr> read_node;
node_file_parser<std::shared_ptr> parser("/tmp/data.bml");
read_node.from_parser(parser);

// Other IO backends: node_socket_writer(fd) / node_socket_parser(fd),
// node_buffer_writer(buf, size) / node_buffer_parser(buf, size),
// node_segment_writer / node_segment_parser for sub-segments of a node.
```

#### C++ node API summary

| Method | Description |
|--------|-------------|
| `node()`, `node(id)`, `node(id, data)` | Constructors |
| `set_data<T2>(v)` / `get_data<T2>()` | Typed payload set/get (scalars, containers, strings) |
| `get_size()`, `resize(n)` | Payload size in bytes |
| `get_id()` / `set_id(id)` | Tag access |
| `add(id)`, `add_from(id, node)` | Append a child |
| `get(id, indice=0, create=false)` | Child access (throws if missing unless `create`) |
| `operator()(id, indice=0)` | Child access, creating if missing |
| `has(id, indice=0)`, `find(id)`, `childs()` | Child lookup |
| `begin()/end()`, `erase(...)`, `empty()`, `clear()` | Iteration and removal |
| `set_ext<T2>(ext_id, v)` / `get_ext<T2>(ext_id)` / `has_ext(ext_id)` | Node extensions |
| `memcpy_from_buffer` / `memcpy_to_buffer`, `mmap<T2>()`, `map<T2>()` | Raw/zero-copy data access |
| `to_writer(writer, align=0)` / `from_parser(parser)` | Serialize / parse |
| `get_whole_size(align)`, `dump()` | Size computation / debug print |

### Python

Two layers are available: the compiled Boost.Python module `bml` (classes `node`, `writer`, `parser`, `exception`) and the pure-Python helper package `bml_tools` which provides ready-made file and socket IO (`bml_file`, `bml_socket`, `bml_tcp_socket`).

```python
from bml_tools import bml_file, bml_socket, bml_tcp_socket, bml, enum

# Create a node and set raw data (bytes or list of ints)
a = bml.node(10)
a.data = b'data'

# Append child nodes
b = bml.node(11)
b.data = b'child data 11'
a.append(b)
b = bml.node(12)
b.data = b'child data 12'
a.append(b)

# Extensions
a.set_ext(3, b'\x03\x00\x00\x00\x00\x00\x00\x00')

# Access children
print(a.get(11).data)
print(a.has(13))

# Write to a file (bml_file adds the "BML\0" magic header automatically)
wr = bml_file('/tmp/test.bml', 'w')
a.to_writer(wr, 0)
wr.close()

# Read from a file
rd = bml_file('/tmp/test.bml', 'r')
ar = bml.node()
ar.from_parser(rd)
print(ar.get(11).data)
rd.close()

# Stream over any socket (unix socketpair, TCP, UDP, ...)
import socket
s1, s2 = socket.socketpair()
client1 = bml_socket(s1)
client2 = bml_socket(s2)
a.to_writer(client1, 0)          # send node
ar = bml.node()
ar.from_parser(client2)          # receive node

# TCP client helper
tcp = bml_tcp_socket()
tcp.connect('127.0.0.1', 5000)
a.to_writer(tcp, 0)
```

#### Python API summary

| Object | Description |
|--------|-------------|
| `bml.node(id)` / `bml.node()` | Create a node |
| `node.id` | Tag (read/write) |
| `node.data` | Raw payload, bytes or list of ints (read/write) |
| `node.append(child)` | Add a child node |
| `node.get(i)` / `node.has(i)` | Child access / existence check |
| `node.set_ext(id, data)` / `node.get_ext(id)` | Extensions |
| `node.to_writer(writer, align)` / `node.from_parser(parser)` | Serialize / parse |
| `node.is_invalid()` | Whether the node is an end-of-children marker |
| `bml_file(path, 'r'/'w')` | File IO (handles the `BML\0` header) |
| `bml_socket(sock)` / `bml_tcp_socket()` | Socket IO |
| `bml.writer` / `bml.parser` | Base classes for custom IO (override `io_write` / `io_read`) |

### Octave/Matlab

The mex functions operate on files and use structs to describe nodes. Each node struct has an `id`, a `data` field, an optional `ext` cell array, and an optional `childs` array.

```matlab
% Write nodes to a file
fid = bml_open('test.dat', 'w');
bml_write(fid, struct('id', 1,  'data', 'data1'));
bml_write(fid, struct('id', 10, 'data', uint64(20000)));
bml_write(fid, struct('id', 12, 'data', uint32([5, 6])));

% Node with an extension
node = struct('id', 1, 'data', uint64(30000));
node.ext = {[], [], uint64([3])};
bml_write(fid, node);

% Node with two children
a = struct('id', 13, 'data', 'child 1');
b = struct('id', 14, 'data', 'child 2');
bml_write(fid, struct('id', 10, 'data', 'parent', 'childs', [a, b]));

bml_close(fid);

% Read nodes back: bml_read returns as many top-level nodes as available
fid = bml_open('test.dat', 'r');
cnt = 1;
while cnt
  [res, cnt] = bml_read(fid);   % res is a cell array of node structs
  for i = 1:cnt
    display_node(res{i});       % helper to pretty-print a node
  end
end
bml_close(fid);
```

Run `test_bml.m` in `octave/test/` for a complete working example.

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

BML is licensed under **LGPLv2.1 or later**.
