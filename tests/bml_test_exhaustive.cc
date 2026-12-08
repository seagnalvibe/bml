/*
 * bml_test_exhaustive.cc
 *
 * Exhaustive, self-contained test suite for the BML library.
 * No external test framework required (the `check` library used by
 * bml_test.cc is not always available), so this file ships its own
 * minimal CHECK harness and can be built with a plain C++ compiler:
 *
 *   g++ -std=c++14 -I. tests/bml_test_exhaustive.cc bml_node.cc -o bml_test_exhaustive
 *   ./bml_test_exhaustive
 *
 * Coverage:
 *   - node_resource / node_alloc_resource / node_buffer_resource
 *   - node_resource_segment (subset, offset, memcpy, memset, typed access)
 *   - node: constructors, id, scalar/container data, resize, mmap/map
 *   - childs: add/get/has/find/equal_range, duplicates, nesting
 *   - copy (deep) vs copy_link (zero-copy)
 *   - extensions (set_ext/get_ext/has_ext)
 *   - serialization: buffer/file/segment writers+parsers, alignment,
 *     get_whole_size, overflow/nodata error codes, sequential nodes,
 *     socket loopback
 */

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>
#include <list>
#include <stdexcept>
#include <sys/socket.h>
#include <unistd.h>

#include <bml_node.hh>

using namespace bml;

static int g_checks = 0;
static int g_failures = 0;
static const char *g_current = "";

#define CHECK(cond) do { \
	g_checks++; \
	if (!(cond)) { \
		g_failures++; \
		std::printf("  FAIL [%s] %s:%d: CHECK(%s)\n", g_current, __FILE__, __LINE__, #cond); \
	} \
} while (0)

#define CHECK_THROWS(expr) do { \
	g_checks++; \
	bool b_caught = false; \
	try { expr; } catch (...) { b_caught = true; } \
	if (!b_caught) { \
		g_failures++; \
		std::printf("  FAIL [%s] %s:%d: CHECK_THROWS(%s)\n", g_current, __FILE__, __LINE__, #expr); \
	} \
} while (0)

typedef void (*test_fn)(void);
struct test_case { const char *name; test_fn fn; };

typedef node<uint32_t, std::shared_ptr> node_t;
typedef node_resource_segment<std::shared_ptr> segment_t;
typedef std::shared_ptr<node_resource<std::shared_ptr> > resource_ptr_t;

/****************************** resources ******************************/

void test_resource_alloc(void) {
	resource_ptr_t res(new node_alloc_resource<std::shared_ptr>(32));
	CHECK(res->size() == 32);

	char *p = res->mmap();
	CHECK(p != NULL);
	std::memset(p, 0xAB, 32);
	CHECK((unsigned char)res->mmap(5)[0] == 0xAB);

	char buf[32];
	std::memset(buf, 0, sizeof(buf));
	res->memcpy_to_buffer(buf, sizeof(buf));
	CHECK(((unsigned char)buf[0]) == 0xAB);
	CHECK(((unsigned char)buf[31]) == 0xAB);

	char src[16];
	std::memset(src, 0xCD, sizeof(src));
	res->memcpy_from_buffer(src, sizeof(src), 8);
	CHECK(((unsigned char)res->mmap(8)[0]) == 0xCD);
	CHECK(((unsigned char)res->mmap(8)[15]) == 0xCD);
	CHECK(((unsigned char)res->mmap(7)[0]) == 0xAB);

	res->memset_from_value(0x00, 4, 0);
	CHECK(((unsigned char)res->mmap(0)[0]) == 0x00);

	res->resize(64);
	CHECK(res->size() == 64);
	CHECK(((unsigned char)res->mmap(8)[0]) == 0xCD); /* content preserved on grow */
	res->resize(16);
	CHECK(res->size() == 16);
}

void test_resource_buffer(void) {
	char ext[16];
	std::memset(ext, 0, sizeof(ext));
	node_buffer_resource<std::shared_ptr> res(ext, sizeof(ext));
	CHECK(res.size() == sizeof(ext));
	CHECK(res.mmap() == ext); /* aliases the external buffer */

	res.memcpy_from_buffer("hello", 5);
	CHECK(std::memcmp(ext, "hello", 5) == 0);

	char out[16];
	res.memcpy_to_buffer(out, sizeof(out));
	CHECK(std::memcmp(out, ext, sizeof(out)) == 0);

	res.memset_from_value(0xFF, 4, 0);
	CHECK(((unsigned char)ext[0]) == 0xFF);
	CHECK(((unsigned char)ext[3]) == 0xFF);
	CHECK(ext[4] == 'o'); /* untouched by the memset */
}

/****************************** segments ******************************/

void test_segment_basics(void) {
	segment_t empty;
	CHECK(empty.isempty());
	CHECK(!empty.isglobal());
	CHECK(empty.size() == 0);
	CHECK(empty.offset() == 0);

	resource_ptr_t res(new node_alloc_resource<std::shared_ptr>(64));
	segment_t seg(res);
	CHECK(!seg.isempty());
	CHECK(seg.isglobal());
	CHECK(seg.size() == 64);
	CHECK(seg.offset() == 0);
	CHECK(seg.resource() == res.get());

	segment_t copy(seg);
	CHECK(copy.size() == 64);
	CHECK(copy.resource() == res.get());

	segment_t assigned;
	assigned = seg;
	CHECK(assigned.size() == 64);
	CHECK(assigned.offset() == 0);

	assigned = nullptr;
	CHECK(assigned.isempty());

	seg.clear();
	CHECK(seg.isempty());
}

void test_segment_subset(void) {
	resource_ptr_t res(new node_alloc_resource<std::shared_ptr>(64));
	segment_t seg(res);
	seg.memset_from_value(0x11);

	segment_t sub = seg.get_segment(8, 16);
	CHECK(!sub.isempty());
	CHECK(!sub.isglobal());
	CHECK(sub.size() == 16);
	CHECK(sub.offset() == 8);
	CHECK(sub.resource() == res.get());

	segment_t rest;
	rest.set_from_segment(seg, 48, 0); /* size 0 means "to the end" */
	CHECK(rest.size() == 16);
	CHECK(rest.offset() == 48);

	segment_t mid;
	mid.set_from_segment(sub, 4, 8);
	CHECK(mid.size() == 8);
	CHECK(mid.offset() == 12);
}

void test_segment_memcpy_memset(void) {
	resource_ptr_t res(new node_alloc_resource<std::shared_ptr>(32));
	segment_t seg(res);

	char in[32];
	for (int i = 0; i < 32; i++) in[i] = (char)i;
	seg.memcpy_from_buffer(in, sizeof(in));

	char out[32];
	std::memset(out, 0, sizeof(out));
	seg.memcpy_to_buffer(out, sizeof(out));
	CHECK(std::memcmp(in, out, sizeof(in)) == 0);

	/* segment to segment */
	resource_ptr_t res2(new node_alloc_resource<std::shared_ptr>(32));
	segment_t seg2(res2);
	seg2.memcpy_from_segment(seg);
	char out2[32];
	seg2.memcpy_to_buffer(out2, sizeof(out2));
	CHECK(std::memcmp(in, out2, sizeof(in)) == 0);

	seg2.memcpy_to_segment(seg); /* same size, copies back */

	/* partial via resource-level offset */
	char small[8];
	res->memcpy_to_buffer(small, 8, 4);
	CHECK((unsigned char)small[0] == 4);

	seg.memset_from_value((char)0xEE);
	CHECK((unsigned char)seg.mmap()[0] == 0xEE);
	CHECK((unsigned char)seg.mmap()[31] == 0xEE);
}

void test_segment_typed_access(void) {
	resource_ptr_t res(new node_alloc_resource<std::shared_ptr>(4));
	segment_t seg(res);
	seg.set_data<uint32_t>(0xDEADBEEF);
	CHECK(seg.get_data<uint32_t>() == 0xDEADBEEF);
	CHECK(seg.map<uint32_t>() == 0xDEADBEEF);
	seg.map<uint32_t>() = 42;
	CHECK(seg.get_data<uint32_t>() == 42);

	resource_ptr_t res2(new node_alloc_resource<std::shared_ptr>(8));
	segment_t seg2(res2);
	seg2.get_segment(0, 4).set_data<uint32_t>(42);
	seg2.get_segment(4, 4).set_data<uint32_t>(7);
	CHECK(seg2.get_data<uint64_t>() == (uint64_t(7) << 32 | 42u));
}

void test_segment_resize_root(void) {
	resource_ptr_t res(new node_alloc_resource<std::shared_ptr>(8));
	segment_t seg(res);
	CHECK(seg.isglobal());
	seg.resize(64);
	CHECK(seg.size() == 64);
	CHECK(res->size() == 64);
	CHECK(seg.isglobal());
}

/****************************** node basics ******************************/

void test_node_constructors(void) {
	node_t n0;
	CHECK(n0.get_size() == 0);

	node_t n1(1234);
	CHECK(n1.get_id() == 1234);
	CHECK(n1.get_size() == 0);

	node_t n2(20, (uint32_t)10);
	CHECK(n2.get_id() == 20);
	CHECK(n2.get_data<uint32_t>() == 10);

	n1.set_id(777);
	CHECK(n1.get_id() == 777);

	resource_ptr_t res(new node_alloc_resource<std::shared_ptr>(64));
	segment_t seg(res);
	node_t n3(1234, seg, 10, 20);
	CHECK(n3.get_id() == 1234);
	CHECK(n3.get_size() == 20);
	CHECK(n3.get_segment().offset() == 10);
	CHECK(n3.get_segment().resource() == res.get());
}

void test_node_scalar_data(void) {
	node_t n;
	n.set_data<int8_t>(-10);
	CHECK(n.get_size() == 1);
	CHECK(n.get_data<int8_t>() == -10);
	n.set_data<uint8_t>(250);
	CHECK(n.get_data<uint8_t>() == 250);
	n.set_data<int16_t>(-1234);
	CHECK(n.get_data<int16_t>() == -1234);
	n.set_data<uint16_t>(0xDEAD);
	CHECK(n.get_data<uint16_t>() == 0xDEAD);
	n.set_data<int32_t>(-12345678);
	CHECK(n.get_data<int32_t>() == -12345678);
	n.set_data<uint32_t>(0xDEADBEEF);
	CHECK(n.get_data<uint32_t>() == 0xDEADBEEF);
	n.set_data<int64_t>(-12345678910111213LL);
	CHECK(n.get_data<int64_t>() == -12345678910111213LL);
	n.set_data<uint64_t>(0xDEADBEEFFEEDDADALL);
	CHECK(n.get_data<uint64_t>() == 0xDEADBEEFFEEDDADALL);
	n.set_data<float>(3.5f);
	CHECK(n.get_size() == sizeof(float));
	CHECK(n.get_data<float>() == 3.5f);
	n.set_data<double>(-2.25);
	CHECK(n.get_data<double>() == -2.25);
	n.set_data<char>('Z');
	CHECK(n.get_data<char>() == 'Z');
	n.set_data<bool>(true);
	CHECK(n.get_size() == 1);
	CHECK(n.get_data<bool>() == true);
}

void test_node_containers(void) {
	{
		node_t n(1);
		std::vector<uint8_t> v;
		for (int i = 0; i < 10; i++) v.push_back((uint8_t)i);
		n.set_data(v);
		CHECK(n.get_size() == 10);
		CHECK((n.get_data<std::vector<uint8_t> >() == v));
	}
	{
		node_t n(2);
		std::string s("qwertyuiop");
		n.set_data(s);
		CHECK(n.get_size() == s.size());
		CHECK((n.get_data<std::string>() == s));
	}
	{
		node_t n(3);
		std::list<uint32_t> l;
		l.push_back(7);
		l.push_back(8);
		l.push_back(9);
		n.set_data(l); /* non-contiguous container path */
		CHECK(n.get_size() == 3 * sizeof(uint32_t));
		CHECK((n.get_data<std::list<uint32_t> >() == l));
	}
	{
		node_t n(4);
		struct s_t { uint32_t a; uint64_t b; } item = { 10, 11 };
		n.set_data(item);
		CHECK(n.get_size() == sizeof(s_t));
		s_t back = n.get_data<s_t>();
		CHECK(back.a == 10);
		CHECK(back.b == 11);
	}
	{
		node_t n(5);
		struct s_t {
			uint32_t a; uint64_t b;
			bool operator==(const s_t &o) const { return a == o.a && b == o.b; }
		};
		std::vector<s_t> v(10);
		for (uint32_t i = 0; i < 10; i++) { v[i].a = i; v[i].b = i * 2; }
		n.set_data(v);
		CHECK(n.get_size() == 10 * sizeof(s_t));
		CHECK((n.get_data<std::vector<s_t> >() == v));
	}
	{
		node_t n(6);
		std::vector<uint32_t> v; /* empty container: no allocation */
		n.set_data(v);
		CHECK(n.get_size() == 0);
	}
	{
		node_t n(7);
		std::vector<float> v;
		v.push_back(1); v.push_back(2); v.push_back(3);
		n.set_data(v);
		CHECK(n.get_size() == 3 * sizeof(float));
		CHECK((n.get_data<std::vector<float> >() == v));
	}
}

void test_node_resize(void) {
	node_t n;
	n.resize(16);
	CHECK(n.get_size() == 16);
	uint8_t *p = (uint8_t *)n.get_segment().mmap();
	for (int i = 0; i < 16; i++) p[i] = (uint8_t)i;
	n.resize(64); /* grow preserves content */
	CHECK(n.get_size() == 64);
	p = (uint8_t *)n.get_segment().mmap();
	CHECK(p[0] == 0);
	CHECK(p[15] == 15);
	n.resize(8); /* shrink */
	CHECK(n.get_size() == 8);
	n.resize(8); /* no-op */
	CHECK(n.get_size() == 8);
}

void test_node_mmap_map(void) {
	node_t n(1);
	n.set_data<uint32_t>(10);
	CHECK(n.is_mmapable());
	uint32_t *pi = n.mmap<uint32_t>();
	CHECK(pi != NULL);
	CHECK(*pi == 10);
	*pi = 20;
	CHECK(n.get_data<uint32_t>() == 20);

	uint32_t &ref = n.map<uint32_t>();
	ref++;
	CHECK(n.get_data<uint32_t>() == 21);
}

void test_node_memcpy_buffer(void) {
	node_t n;
	char in[] = "I'm a data";
	n.memcpy_from_buffer(in, sizeof(in)); /* resizes the node */
	CHECK(n.get_size() == sizeof(in));
	char out[sizeof(in)];
	std::memset(out, 0, sizeof(out));
	n.memcpy_to_buffer(out, sizeof(out));
	CHECK(std::strcmp(in, out) == 0);
}

/****************************** childs ******************************/

void test_node_childs_basic(void) {
	node_t n(1234);
	n.set_data<uint32_t>(10);
	CHECK(!n.has(1));

	node_t &c1 = n(1); /* operator() auto-creates */
	c1.set_data<uint32_t>(100);
	CHECK(n.has(1));
	CHECK(n.has(1, 0));
	CHECK(!n.has(1, 1));
	CHECK(n.get(1, 0, false)->get_data<uint32_t>() == 100);

	CHECK_THROWS(n.get(9, 0, false));  /* missing id, no create */
	CHECK(!n.has(9));
	CHECK_THROWS(n.get(1, 5, true));    /* indice gap, create */
	CHECK(n.get(1, 0, true) != nullptr); /* existing, create flag */
}

void test_node_childs_multi(void) {
	node_t n(1234);
	n(2).set_data<uint32_t>(1);
	n(2, 1).set_data<uint32_t>(2);
	n(2, 2).set_data<uint32_t>(3);
	n(1).set_data<uint32_t>(0);
	n(3).set_data<uint32_t>(4);

	CHECK(n.has(2, 0));
	CHECK(n.has(2, 2));
	CHECK(!n.has(2, 3));

	node_t::find_result r = n.find(2);
	CHECK(r.size() == 3);
	uint32_t sum = 0;
	for (auto it = r.begin(); it != r.end(); ++it) {
		CHECK((*it)->second->get_id() == 2);
		sum += (*it)->second->get_data<uint32_t>();
	}
	CHECK(sum == 6);
	CHECK(n.find(99).empty());

	auto er = n.equal_range(2);
	int cnt = 0;
	for (auto it = er.first; it != er.second; ++it) cnt++;
	CHECK(cnt == 3);

	/* multimap keeps childs sorted by id (ids: 1, 2, 2, 2, 3) */
	uint32_t prev = 0;
	int total = 0;
	for (auto it : n) {
		CHECK(it.second->get_id() >= prev);
		prev = it.second->get_id();
		total++;
	}
	CHECK(total == 5);

	node_t::find_result all = n.childs();
	CHECK(all.size() == 5);
}

void test_node_nested_and_add(void) {
	node_t n(1);
	n(10).set_data<uint32_t>(1);
	n(10)(20).set_data<uint32_t>(2);
	n(10)(20)(30).set_data<uint32_t>(3);
	CHECK(n.get(10, 0, false)->get(20, 0, false)->get(30, 0, false)->get_data<uint32_t>() == 3);

	std::shared_ptr<node_t> child(new node_t(77));
	child->set_data<uint32_t>(9);
	n.add_from(77, child);
	CHECK(n.has(77));
	CHECK(n.get(77, 0, false)->get_data<uint32_t>() == 9);

	std::shared_ptr<node_t> child2(new node_t(55));
	n.add_from(88, child2); /* add_from forces the id */
	CHECK(child2->get_id() == 88);
	CHECK(n.has(88));
	CHECK(!n.has(55));

	n.add(99);
	CHECK(n.has(99));
	CHECK(n.get(99, 0, false)->get_size() == 0);
}

void test_node_clear_empty(void) {
	node_t n(1);
	n.set_data<uint32_t>(10);
	n.set_ext<uint64_t>(1, 5);
	n(1).set_data<uint32_t>(1);
	n(2).set_data<uint32_t>(2);

	n.empty(); /* childs only */
	CHECK(n.get_size() == sizeof(uint32_t));
	CHECK(n.get_data<uint32_t>() == 10);
	CHECK(!n.has(1));
	CHECK(!n.has(2));
	CHECK(n.has_ext(1));

	n.clear(); /* data + childs + extensions */
	CHECK(n.get_size() == 0);
	CHECK(n.get_segment().isempty());
	CHECK(!n.has_ext(1));
	CHECK(n.childs().empty());
}

/****************************** copy ******************************/

void test_node_copy_deep(void) {
	node_t orig(1);
	orig.set_data<uint32_t>(10);
	orig.set_ext<uint64_t>(1, 1234);
	orig(2).set_data<uint32_t>(20);
	orig(2, 1).set_data<uint32_t>(21);
	orig(2)(5).set_data<uint32_t>(25);

	node_t cpy;
	cpy.copy(orig);
	CHECK(cpy.get_id() == 1);
	CHECK(cpy.get_data<uint32_t>() == 10);
	CHECK(cpy.has(2, 0));
	CHECK(cpy.has(2, 1));
	CHECK(cpy.get(2, 0, false)->get(5, 0, false)->get_data<uint32_t>() == 25);
	CHECK(!cpy.has_ext(1)); /* extensions are not copied */

	/* deep: modifying the copy does not touch the original */
	cpy.set_data<uint32_t>(99);
	cpy.get(2, 0, false)->set_data<uint32_t>(88);
	CHECK(orig.get_data<uint32_t>() == 10);
	CHECK(orig.get(2, 0, false)->get_data<uint32_t>() == 20);

	/* deep: resource is a distinct allocation */
	CHECK(cpy.get_segment().resource() != orig.get_segment().resource());
}

void test_node_copy_link(void) {
	node_t orig(1);
	orig.set_data<uint32_t>(10);
	orig(2).set_data<uint32_t>(20);

	node_t link;
	link.copy_link(orig);
	CHECK(link.get_id() == 1);
	CHECK(link.get_data<uint32_t>() == 10);
	CHECK(link.has(2));
	CHECK(link.get_segment().resource() == orig.get_segment().resource()); /* shared */

	link.set_data<uint32_t>(33);
	CHECK(orig.get_data<uint32_t>() == 33); /* writes are visible through the link */
}

/****************************** extensions ******************************/

void test_node_extensions(void) {
	node_t n(1);
	CHECK(!n.has_ext(1));
	n.set_ext<uint64_t>(1, 123456789ULL);
	CHECK(n.has_ext(1));
	CHECK(n.get_ext<uint64_t>(1) == 123456789ULL);

	n.set_ext<uint64_t>(1, 42ULL); /* overwrite */
	CHECK(n.get_ext<uint64_t>(1) == 42ULL);

	n.set_ext<uint32_t>(2, 7);
	CHECK(n.has_ext(2));
	CHECK(n.get_ext<uint32_t>(2) == 7);
	CHECK(!n.has_ext(3));
}

void test_node_operator_less(void) {
	node_t a(1), b(2);
	CHECK(a < b);
	CHECK(!(b < a));
	CHECK(!(a < a));
}

/****************************** serialization ******************************/

static node_t build_sample_tree(void) {
	node_t a(1234);
	a.set_data<uint32_t>(10);
	a(1).set_data<uint32_t>(1);
	a(2).set_data<uint32_t>(2);
	a(2, 1).set_data<uint32_t>(3);
	a(3)(2).set_data<uint64_t>(42);
	a(4).set_data<std::string>(std::string("hello bml"));
	return a;
}

static void check_sample_tree(node_t &b) {
	CHECK(b.get_id() == 1234);
	CHECK(b.get_data<uint32_t>() == 10);
	CHECK(b.has(1));
	CHECK(b.get(1, 0, false)->get_data<uint32_t>() == 1);
	CHECK(b.find(2).size() == 2);
	CHECK(b.get(2, 0, false)->get_data<uint32_t>() == 2);
	CHECK(b.get(2, 1, false)->get_data<uint32_t>() == 3);
	CHECK(b.get(3, 0, false)->get(2, 0, false)->get_data<uint64_t>() == 42);
	CHECK((b.get(4, 0, false)->get_data<std::string>() == std::string("hello bml")));
}

void test_write_read_buffer(void) {
	node_t a = build_sample_tree();
	char buf[1024];
	node_buffer_writer<std::shared_ptr> w(buf, sizeof(buf));
	CHECK(a.to_writer(w) == EC_BML_SUCCESS);

	node_t b;
	node_buffer_parser<std::shared_ptr> p(buf, sizeof(buf));
	CHECK(b.from_parser(p) == EC_BML_SUCCESS);
	check_sample_tree(b);
}

void test_write_read_file(void) {
	const char *path = "/tmp/bml_exh_file.bml";
	node_t a = build_sample_tree();
	{
		node_file_writer<std::shared_ptr> w(path);
		CHECK(a.to_writer(w) == EC_BML_SUCCESS);
	}
	{
		/* file must start with the 4-byte BML magic */
		std::ifstream is(path, std::ios::binary);
		char magic[4] = {0, 0, 0, 0};
		is.read(magic, 4);
		CHECK(magic[0] == 'B' && magic[1] == 'M' && magic[2] == 'L' && magic[3] == 0);
		is.seekg(0, is.end);
		std::streamoff fsize = is.tellg();
		is.close();

		node_file_parser<std::shared_ptr> p(path);
		CHECK(p.get_size() == (uint64_t)fsize);
		node_t b;
		CHECK(b.from_parser(p) == EC_BML_SUCCESS);
		check_sample_tree(b);
	}
	std::remove(path);
}

void test_to_from_file_helpers(void) {
	const char *path = "/tmp/bml_exh_helpers.bml";
	node_t a = build_sample_tree();
	CHECK(a.to_file(path) == EC_BML_SUCCESS);
	node_t b;
	CHECK(b.from_file(path) == EC_BML_SUCCESS);
	check_sample_tree(b);
	std::remove(path);
}

void test_write_read_aligned(void) {
	/* data sizes are multiples of 8 so alignment assertions hold */
	for (int align = 4; align <= 8; align += 4) {
		node_t a(64);
		a.set_data<uint64_t>(0x1122334455667788ULL);
		a(1).set_data<uint64_t>(1);
		a(2).set_data<uint64_t>(2);

		size_t sz = a.get_whole_size(align);
		std::vector<char> buf(sz);
		node_buffer_writer<std::shared_ptr> w(buf.data(), buf.size());
		CHECK(a.to_writer(w, align) == EC_BML_SUCCESS);

		node_t b;
		node_buffer_parser<std::shared_ptr> p(buf.data(), buf.size());
		CHECK(b.from_parser(p) == EC_BML_SUCCESS);
		CHECK(b.get_id() == 64);
		CHECK(b.get_data<uint64_t>() == 0x1122334455667788ULL);
		CHECK(b.get(1, 0, false)->get_data<uint64_t>() == 1);
		CHECK(b.get(2, 0, false)->get_data<uint64_t>() == 2);
	}
}

void test_get_whole_size_exact(void) {
	/* With align=0, to_writer must succeed with a buffer of exactly
	 * get_whole_size() bytes and fail with one byte less.
	 * Note: for align>0 get_whole_size() is an upper bound, not exact
	 * (child sizes are aligned in the computation while to_writer writes
	 * childs unaligned), so exactness is only asserted for align=0. */
	node_t a(8);
	a.set_data<uint64_t>(5);
	a(1).set_data<uint64_t>(6);

	size_t sz = a.get_whole_size(0);
	CHECK(sz > 0);

	std::vector<char> buf(sz);
	node_buffer_writer<std::shared_ptr> wok(buf.data(), buf.size());
	CHECK(a.to_writer(wok) == EC_BML_SUCCESS);

	std::vector<char> buf_small(sz - 1);
	node_buffer_writer<std::shared_ptr> wsmall(buf_small.data(), buf_small.size());
	CHECK(a.to_writer(wsmall) == EC_BML_OVERFLOW);

	/* aligned variants: writing into a get_whole_size(align) buffer fits */
	for (int align = 4; align <= 8; align += 4) {
		CHECK(a.get_whole_size(align) >= a.get_whole_size(0));
		std::vector<char> abuf(a.get_whole_size(align));
		node_buffer_writer<std::shared_ptr> w(abuf.data(), abuf.size());
		CHECK(a.to_writer(w, align) == EC_BML_SUCCESS);
	}
}

void test_buffer_writer_overflow(void) {
	node_t a(1);
	char big[64];
	std::memset(big, 'x', sizeof(big));
	a.memcpy_from_buffer(big, sizeof(big));

	char tiny[8];
	node_buffer_writer<std::shared_ptr> w(tiny, sizeof(tiny));
	CHECK(a.to_writer(w) == EC_BML_OVERFLOW);
}

void test_buffer_parser_nodata(void) {
	node_t a = build_sample_tree();
	size_t sz = a.get_whole_size(0);
	std::vector<char> buf(sz);
	node_buffer_writer<std::shared_ptr> w(buf.data(), buf.size());
	CHECK(a.to_writer(w) == EC_BML_SUCCESS);

	/* truncated by one byte -> EC_BML_NODATA */
	{
		node_t b;
		node_buffer_parser<std::shared_ptr> p(buf.data(), sz - 1);
		CHECK(b.from_parser(p) == EC_BML_NODATA);
	}
	/* exact buffer parses fine, then the stream is exhausted */
	{
		node_t b;
		node_buffer_parser<std::shared_ptr> p(buf.data(), buf.size());
		CHECK(b.from_parser(p) == EC_BML_SUCCESS);
		node_t c;
		CHECK(c.from_parser(p) == EC_BML_NODATA);
	}
}

void test_file_parser_invalid_header(void) {
	const char *path = "/tmp/bml_exh_bad.bml";
	{
		std::ofstream os(path, std::ios::binary);
		os << "XXXX not a bml file at all";
	}
	CHECK_THROWS(node_file_parser<std::shared_ptr> p(path));
	std::remove(path);
}

void test_file_writer_invalid_path(void) {
	CHECK_THROWS(node_file_writer<std::shared_ptr> w("/no_such_dir_xyz/f.bml"));
}

void test_multiple_nodes_sequence(void) {
	node_t a(1);
	a.set_data<uint32_t>(111);
	a(10).set_data<std::string>(std::string("ten"));
	node_t b(2);
	b.set_data<uint32_t>(222);
	b(20).set_data<uint64_t>(0xABCDULL);

	char buf[1024];
	node_buffer_writer<std::shared_ptr> w(buf, sizeof(buf));
	CHECK(a.to_writer(w) == EC_BML_SUCCESS);
	CHECK(b.to_writer(w) == EC_BML_SUCCESS);

	size_t used = a.get_whole_size(0) + b.get_whole_size(0);
	node_buffer_parser<std::shared_ptr> p(buf, used);
	node_t r1, r2, r3;
	CHECK(r1.from_parser(p) == EC_BML_SUCCESS);
	CHECK(r2.from_parser(p) == EC_BML_SUCCESS);
	CHECK(r3.from_parser(p) == EC_BML_NODATA); /* nothing left */

	CHECK(r1.get_id() == 1);
	CHECK(r1.get_data<uint32_t>() == 111);
	CHECK((r1.get(10, 0, false)->get_data<std::string>() == std::string("ten")));
	CHECK(r2.get_id() == 2);
	CHECK(r2.get_data<uint32_t>() == 222);
	CHECK(r2.get(20, 0, false)->get_data<uint64_t>() == 0xABCDULL);

	/* same over a file: header written once, two nodes after it */
	const char *path = "/tmp/bml_exh_seq.bml";
	{
		node_file_writer<std::shared_ptr> fw(path);
		CHECK(a.to_writer(fw) == EC_BML_SUCCESS);
		CHECK(b.to_writer(fw) == EC_BML_SUCCESS);
	}
	{
		node_file_parser<std::shared_ptr> fp(path);
		node_t f1, f2;
		CHECK(f1.from_parser(fp) == EC_BML_SUCCESS);
		CHECK(f2.from_parser(fp) == EC_BML_SUCCESS);
		CHECK(f1.get_id() == 1);
		CHECK(f2.get_id() == 2);
		CHECK(f2.get(20, 0, false)->get_data<uint64_t>() == 0xABCDULL);
	}
	std::remove(path);
}

void test_extensions_roundtrip(void) {
	node_t a(7);
	a.set_data<uint32_t>(1);
	a.set_ext<uint64_t>(1, 0xDEADBEEFCAFEULL);
	a.set_ext<uint32_t>(2, 77);
	a.set_ext<uint8_t>(15, 0xAB);

	char buf[256];
	node_buffer_writer<std::shared_ptr> w(buf, sizeof(buf));
	CHECK(a.to_writer(w) == EC_BML_SUCCESS);

	node_t b;
	node_buffer_parser<std::shared_ptr> p(buf, sizeof(buf));
	CHECK(b.from_parser(p) == EC_BML_SUCCESS);
	CHECK(b.get_data<uint32_t>() == 1);
	CHECK(b.has_ext(1));
	CHECK(b.get_ext<uint64_t>(1) == 0xDEADBEEFCAFEULL);
	CHECK(b.has_ext(2));
	CHECK(b.get_ext<uint32_t>(2) == 77);
	CHECK(b.has_ext(15));
	CHECK(b.get_ext<uint8_t>(15) == 0xAB);
	CHECK(!b.has_ext(3));
}

void test_empty_node_roundtrip(void) {
	node_t a(999); /* id only: no data, no childs */
	char buf[64];
	node_buffer_writer<std::shared_ptr> w(buf, sizeof(buf));
	CHECK(a.to_writer(w) == EC_BML_SUCCESS);

	node_t b;
	node_buffer_parser<std::shared_ptr> p(buf, sizeof(buf));
	CHECK(b.from_parser(p) == EC_BML_SUCCESS);
	CHECK(b.get_id() == 999);
	CHECK(b.get_size() == 0);
	CHECK(b.childs().empty());
}

void test_segment_writer_parser(void) {
	resource_ptr_t res(new node_alloc_resource<std::shared_ptr>(256));
	segment_t seg(res);

	node_t a(7);
	a.set_data<uint32_t>(0xCAFEBABE);
	a(1).set_data<uint32_t>(5);

	node_segment_writer<std::shared_ptr> w(seg);
	CHECK(a.to_writer(w) == EC_BML_SUCCESS);

	/* parse only the written prefix so the stream end is well defined */
	segment_t used(seg.get_segment(0, a.get_whole_size(0)));
	node_t b;
	node_segment_parser<std::shared_ptr> p(used);
	CHECK(b.from_parser(p) == EC_BML_SUCCESS);
	CHECK(b.get_id() == 7);
	CHECK(b.get_data<uint32_t>() == 0xCAFEBABE);
	CHECK(b.get(1, 0, false)->get_data<uint32_t>() == 5);

	/* segment parser links data into the parent resource (zero copy) */
	CHECK(b.get_segment().resource() == res.get());

	/* exhausted segment -> nodata */
	node_t c;
	CHECK(c.from_parser(p) == EC_BML_NODATA);
}

void test_socket_loopback(void) {
	int fds[2];
	CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);

	node_t a(42);
	a.set_data<std::string>(std::string("socket data"));
	a(1).set_data<uint32_t>(123);

	node_socket_writer<std::shared_ptr> w(fds[0]);
	CHECK(a.to_writer(w) == EC_BML_SUCCESS);

	node_socket_parser<std::shared_ptr> p(fds[1]);
	node_t b;
	CHECK(b.from_parser(p) == EC_BML_SUCCESS);
	CHECK(b.get_id() == 42);
	CHECK((b.get_data<std::string>() == std::string("socket data")));
	CHECK(b.get(1, 0, false)->get_data<uint32_t>() == 123);

	close(fds[0]);
	close(fds[1]);
}

/****************************** misc ******************************/

void test_string_ids(void) {
	node<std::string, std::shared_ptr> s;
	s.set_id("root");
	CHECK(s.get_id() == "root");
	s("child1").set_data<uint32_t>(5);
	s("child2").set_data<uint32_t>(6);
	CHECK(s.has("child1"));
	CHECK(s.get("child1", 0, false)->get_data<uint32_t>() == 5);
	CHECK(s.find("child2").size() == 1);
	CHECK(s.find("nope").empty());
	CHECK_THROWS(s.get("nope", 0, false));
}

void test_rust_interop(void) {
	/* fixture produced by the Rust writer (see rust/tests/exhaustive.rs) */
	std::ifstream is("rust/tests/fixtures/rust_tree.bml", std::ios::binary);
	CHECK(is.good());
	std::vector<char> buf((std::istreambuf_iterator<char>(is)),
		std::istreambuf_iterator<char>());
	CHECK(!buf.empty());

	node_t r;
	node_buffer_parser<std::shared_ptr> p(buf.data(), buf.size());
	CHECK(r.from_parser(p) == EC_BML_SUCCESS);
	CHECK(r.get_id() == 1234);
	CHECK(r.get_data<uint32_t>() == 10);
	CHECK(r.has_ext(1));
	CHECK(r.get_ext<uint64_t>(1) == 0xDEADBEEFCAFEULL);
	CHECK(r.get(1, 0, false)->get_data<uint32_t>() == 1);
	CHECK(r.find(2).size() == 2);
	CHECK(r.get(2, 0, false)->get_data<uint32_t>() == 2);
	CHECK(r.get(2, 1, false)->get_data<uint32_t>() == 3);
	CHECK(r.get(3, 0, false)->get(2, 0, false)->get_data<uint64_t>() == 42);
}

void test_dbg_list(void) {
	int x = 0, y = 0;
	f_node_dbg_push(&x);
	CHECK(f_node_dbg_in(&x));
	CHECK(!f_node_dbg_in(&y));
}

/****************************** runner ******************************/

static const test_case g_tests[] = {
	{ "resource_alloc", test_resource_alloc },
	{ "resource_buffer", test_resource_buffer },
	{ "segment_basics", test_segment_basics },
	{ "segment_subset", test_segment_subset },
	{ "segment_memcpy_memset", test_segment_memcpy_memset },
	{ "segment_typed_access", test_segment_typed_access },
	{ "segment_resize_root", test_segment_resize_root },
	{ "node_constructors", test_node_constructors },
	{ "node_scalar_data", test_node_scalar_data },
	{ "node_containers", test_node_containers },
	{ "node_resize", test_node_resize },
	{ "node_mmap_map", test_node_mmap_map },
	{ "node_memcpy_buffer", test_node_memcpy_buffer },
	{ "node_childs_basic", test_node_childs_basic },
	{ "node_childs_multi", test_node_childs_multi },
	{ "node_nested_and_add", test_node_nested_and_add },
	{ "node_clear_empty", test_node_clear_empty },
	{ "node_copy_deep", test_node_copy_deep },
	{ "node_copy_link", test_node_copy_link },
	{ "node_extensions", test_node_extensions },
	{ "node_operator_less", test_node_operator_less },
	{ "write_read_buffer", test_write_read_buffer },
	{ "write_read_file", test_write_read_file },
	{ "to_from_file_helpers", test_to_from_file_helpers },
	{ "write_read_aligned", test_write_read_aligned },
	{ "get_whole_size_exact", test_get_whole_size_exact },
	{ "buffer_writer_overflow", test_buffer_writer_overflow },
	{ "buffer_parser_nodata", test_buffer_parser_nodata },
	{ "file_parser_invalid_header", test_file_parser_invalid_header },
	{ "file_writer_invalid_path", test_file_writer_invalid_path },
	{ "multiple_nodes_sequence", test_multiple_nodes_sequence },
	{ "extensions_roundtrip", test_extensions_roundtrip },
	{ "empty_node_roundtrip", test_empty_node_roundtrip },
	{ "segment_writer_parser", test_segment_writer_parser },
	{ "socket_loopback", test_socket_loopback },
	{ "string_ids", test_string_ids },
	{ "rust_interop", test_rust_interop },
	{ "dbg_list", test_dbg_list },
};

int main(void) {
	std::setvbuf(stdout, NULL, _IONBF, 0);
	const int n_tests = sizeof(g_tests) / sizeof(g_tests[0]);
	int failed_tests = 0;
	for (int i = 0; i < n_tests; i++) {
		g_current = g_tests[i].name;
		int before = g_failures;
		g_tests[i].fn();
		if (g_failures == before) {
			std::printf("PASS %s\n", g_tests[i].name);
		} else {
			std::printf("FAIL %s\n", g_tests[i].name);
			failed_tests++;
		}
	}
	std::printf("----\n%d/%d tests passed, %d/%d checks passed\n",
		n_tests - failed_tests, n_tests,
		g_checks - g_failures, g_checks);
	return failed_tests ? EXIT_FAILURE : EXIT_SUCCESS;
}
