// SPDX-License-Identifier: MIT
// Tiny, deterministic positive and damaged fixtures. No OS formatter or physical drive.
#include "platform.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iostream>
#include <random>

using namespace diskbridge::app;
namespace {
using Buffer = std::vector<std::byte>;
constexpr std::size_t bs = 4096;
using Field = std::span<std::byte>;

void expect(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
template<typename F> void refuse(F&& f, const char* message) {
    try { f(); } catch (const Error&) { return; }
    throw std::runtime_error(message);
}

void set(Field bytes, std::size_t pos, U64 n, unsigned width = 8) {
    expect(pos + width <= bytes.size(), "Fixture write out of bounds");
    for (unsigned i = 0; i < width; ++i) bytes[pos + i] = std::byte(n >> (8 * i));
}
void str(Field bytes, std::size_t pos, std::string_view text) {
    expect(pos + text.size() <= bytes.size(), "Fixture string out of bounds");
    std::memcpy(bytes.data() + pos, text.data(), text.size());
}
void seal(Field block) {
    constexpr U64 m = 0xffffffffULL;
    U64 a = 0, b = 0;
    for (std::size_t i = 8; i < block.size(); i += 4) {
        for (unsigned off = 0; off < 4; ++off)
            a += U64(std::to_integer<unsigned char>(block[i + off])) << (8 * off);
        a %= m;
        b = (b + a) % m;
    }
    const U64 first = m - (a + b) % m;
    set(block, 0, first, 4);
    set(block, 4, m - ((first + a) % m), 4);
}
void object(Field b, U64 id, unsigned type, unsigned subtype = 0) {
    set(b, 8, id); set(b, 16, 9); set(b, 24, type, 4); set(b, 28, subtype, 4);
}

struct Memory : Input {
    Buffer data = Buffer(16 * bs);
    mutable unsigned reads = 0;
    bool changed = false;
    U64 size() const override { return data.size(); }
    void check() const override { if (changed) throw Error("simulated media change"); }
    void check_output(const fs::path&) const override {}
    void read(U64 pos, Field into) const override {
        expect(pos <= size() && into.size() <= size() - pos && ++reads < 10000, "Unbounded input read");
        std::memcpy(into.data(), data.data() + pos, into.size());
    }
    Field block(unsigned id) { return Field(data).subspan(id * bs, bs); }

    void mapping(unsigned id, U64 target, unsigned physical) {
        auto h = block(id);
        object(h, id, 0x4000000b);
        set(h, 40, 0x40000002, 4);
        set(h, 48, id + 1);
        seal(h);
        auto m = block(id + 1);
        object(m, id + 1, 0x40000002, 11);
        set(m, 32, 7, 2); set(m, 36, 1, 4); set(m, 42, 8, 2);
        set(m, 58, 16, 2); set(m, 64, target); set(m, 72, 9);
        set(m, bs - 52, bs, 4); set(m, bs - 48, physical);
        set(m, bs - 40, 0x12, 4); set(m, bs - 36, bs, 4);
        set(m, bs - 32, 16, 4); set(m, bs - 28, 16, 4);
        set(m, bs - 16, 1); set(m, bs - 8, 1);
        seal(m);
    }
    static constexpr std::size_t stream = bs - 40 - 92 - 18 - 140;
    static constexpr std::size_t extent = stream - 24;
    void catalog() {
        auto b = block(8);
        object(b, 200, 2, 14);
        set(b, 32, 3, 2); set(b, 36, 4, 4); set(b, 42, 32, 2);
        set(b, bs - 40, 0x42, 4); set(b, bs - 36, bs, 4); set(b, bs - 16, 4); set(b, bs - 8, 1);
        std::size_t slot = 56, key = 88, val = bs - 40;
        auto row = [&](U64 id, U64 type, unsigned k, unsigned v) {
            val -= v;
            set(b, slot, key - 88, 2); set(b, slot + 2, k, 2);
            set(b, slot + 4, bs - 40 - val, 2); set(b, slot + 6, v, 2);
            set(b, key, id | (type << 60));
            slot += 8; key += k;
        };
        row(2, 3, 8, 92);
        set(b, val + 8, 2); set(b, val + 80, 0x41ed, 2); set(b, val + 56, 1, 4);
        const auto location = key;
        row(2, 9, 16, 18);
        set(b, location + 8, 6, 2); str(b, location + 10, "a.txt");
        set(b, val, 17); set(b, val + 16, 8, 2);
        row(17, 3, 8, 140);
        set(b, val, 2); set(b, val + 8, 17); set(b, val + 80, 0x81a4, 2);
        set(b, val + 92, 1, 2); set(b, val + 94, 40, 2);
        set(b, val + 96, 8, 1); set(b, val + 98, 40, 2);
        set(b, val + 100, 5); set(b, val + 108, bs);
        row(17, 8, 16, 24);
        set(b, val, bs); set(b, val + 8, 9);
        seal(b);
    }
    Memory() {
        auto b = block(0);
        object(b, 1, 0x80000001);
        str(b, 32, "NXSB"); set(b, 36, bs, 4); set(b, 40, 16);
        set(b, 64, 2); set(b, 104, 2, 4); set(b, 112, 1);
        set(b, 140, 2, 4); set(b, 160, 3); set(b, 180, 1, 4); set(b, 184, 100);
        seal(b);
        std::copy(b.begin(), b.end(), block(2).begin());
        b = block(1);
        object(b, 1, 0x4000000c); set(b, 32, 1, 4); seal(b);
        mapping(3, 100, 5);
        b = block(5); object(b, 100, 0xd); str(b, 32, "APSB");
        set(b, 116, 2, 4); set(b, 128, 6); set(b, 136, 200);
        set(b, 264, 1); str(b, 704, "Disk Bridge"); seal(b);
        mapping(6, 200, 8);
        catalog();
        str(block(9), 0, "hello");
    }
};

void parse(Memory& input) {
    Reader reader(input, volumes(input).at(0));
    const auto entry = reader.find("/a.txt");
    std::string text;
    reader.stream(entry.id, [&](Bytes b) { text.append(reinterpret_cast<const char*>(b.data()), b.size()); });
    expect(text == "hello" && entry.size == 5, "Incorrect file contents");
    reader.check();
}

std::uint32_t crc(Bytes data) {
    auto state = UINT32_C(0xffffffff);
    for (const auto byte : data) {
        unsigned x = (state ^ std::to_integer<unsigned>(byte)) & 255;
        for (int i = 0; i < 8; ++i) x = (x & 1) ? (x >> 1) ^ 0xedb88320U : x >> 1;
        state = (state >> 8) ^ x;
    }
    return ~state;
}

void dual_partition(unsigned sector) {
    Memory sample;
    auto& bytes = sample.data;
    auto first = bytes;
    str(sample.block(5), 704, "Second disk");
    seal(sample.block(5));
    const auto second = bytes;
    constexpr std::size_t table_size = 128 * 128;
    const auto start = 2 * sector + table_size;
    const auto last = (start + 2 * first.size() + table_size) / sector;
    bytes.assign((last + 1) * sector, std::byte{});
    auto disk = Field(bytes);
    std::copy(first.begin(), first.end(), disk.data() + start);
    std::copy(second.begin(), second.end(), disk.data() + start + first.size());
    auto table = disk.subspan(2 * sector, table_size);
    for (unsigned j = 0; j < 2; ++j) {
        auto item = table.subspan(j * 128, 128);
        set(item, 0, 0x11aa00007c3457efULL); set(item, 8, 0xacec4365300011aaULL);
        set(item, 16, j + 1);
        set(item, 32, (start + first.size() * j) / sector);
        set(item, 40, (start + first.size() * (j + 1)) / sector - 1);
    }
    const auto sync = [&] {
        std::copy(table.begin(), table.end(), disk.data() + last * sector - table_size);
        for (const auto index : {std::size_t{1}, last}) {
            auto h = disk.subspan(index * sector, 92);
            str(h, 0, "EFI PART"); set(h, 8, 0x10000, 4); set(h, 12, 92, 4);
            set(h, 16, 0, 4); set(h, 24, index); set(h, 32, index == 1 ? last : 1);
            set(h, 40, start / sector); set(h, 48, last - table_size / sector - 1);
            set(h, 56, 1); set(h, 72, index == 1 ? 2 : last - table_size / sector);
            set(h, 80, 128, 4); set(h, 84, 128, 4); set(h, 88, crc(table), 4);
            set(h, 16, crc(h), 4);
        }
    };
    sync();
    const auto found = volumes(sample);
    expect(found.size() == 2 && found[0].name == "Disk Bridge" && found[1].name == "Second disk",
           "Did not enumerate the two partitions");
    Reader view(sample, found[1]);
    expect(view.find("/a.txt").size == 5, "Wrong selected partition");
    disk[last * sector + 16] ^= std::byte{1};
    refuse([&] { view.check(); }, "Changed backup GPT accepted");
    sync();
    disk[2 * sector] ^= std::byte{1};
    refuse([&] { volumes(sample); }, "Bad primary GPT accepted");
    disk[2 * sector] ^= std::byte{1};
    set(table, 128 + 32, start / sector);
    sync();
    refuse([&] { volumes(sample); }, "Partition overlap accepted");
}

void faults() {
    for (unsigned i = 0; i < 9; ++i) {
        Memory m;
        m.block(i)[2000] ^= std::byte{1};
        refuse([&] { parse(m); }, "Accepted bad metadata checksum");
    }
    auto damaged = [](unsigned id, std::size_t pos, U64 value, unsigned width) {
        Memory m;
        set(m.block(id), pos, value, width);
        seal(m.block(id));
        refuse([&] { parse(m); }, "Accepted inconsistent metadata");
    };
    damaged(0, 40, UINT64_MAX, 8);
    damaged(1, 32, 0, 4);
    damaged(2, 16, 8, 8);
    damaged(2, 64, 0x102, 8);
    damaged(3, 48, 16, 8);
    damaged(4, bs - 48, UINT64_MAX, 8);
    damaged(5, 56, 32, 8);
    damaged(5, 264, 0, 8);
    damaged(5, 964, 1, 2);
    damaged(7, bs - 56, 4, 4);
    damaged(8, 56, 0xffff, 2);
    damaged(8, 64, 0, 2);
    damaged(8, 68, 1, 2);
    damaged(8, bs - 16, 100, 8);
    damaged(8, Memory::stream + 68, 0x20, 4);
    damaged(8, Memory::stream + 68, 0x40000000, 4);
    damaged(8, Memory::stream + 92, 0xffff, 2);
    damaged(8, Memory::stream + 100, 1ULL << 36, 8);
    damaged(8, Memory::extent, 1, 8);
    damaged(8, Memory::extent + 8, 0, 8);
    damaged(8, Memory::extent + 8, 16, 8);
    damaged(8, Memory::extent + 16, 1, 8);
    Memory m;
    auto v = volumes(m).at(0);
    Reader r(m, v);
    refuse([&] { (void)r.find("/../a.txt"); }, "Parent traversal accepted");
    refuse([&] { (void)r.find("/a.txt/"); }, "File treated as directory");
    refuse([&] { (void)r.children(17); }, "Enumerated file");
    refuse([&] { (void)r.find("//a.txt"); }, "Empty component accepted");
    refuse([&] { r.stream(2, [](Bytes) {}); }, "Directory exported as a file");
    refuse([&] { r.stream(17, [](Bytes) { throw Error("output full"); }); }, "Output failure swallowed");
    refuse([&] { Reader canceled(m, v, [] { throw Error("canceled"); }); }, "Cancellation ignored");
    m.changed = true;
    refuse([&] { r.check(); }, "Changed source accepted");
}

// Model an extent ending past 64 GiB. Its tail is read without allocating
// or writing that much data. This is an offset test, never a speed claim.
void large_offsets() {
    constexpr U64 bytes = U64{64} << 30;
    struct Huge final : Memory {
        U64 size() const override { return bytes + 16 * bs; }
        void read(U64 pos, Field into) const override {
            if (pos < data.size()) {
                expect(into.size() <= data.size() - pos, "Read overlaps materialized fixture");
                Memory::read(pos, into);
            } else {
                expect(pos >= bytes + 8 * bs && pos < bytes + 9 * bs, "High file offset truncated");
                for (std::size_t i = 0; i < into.size(); ++i) into[i] = std::byte((pos + i) & 255);
            }
        }
    } input;
    for (unsigned id : {0U, 2U}) {
        set(input.block(id), 40, input.size() / bs);
        seal(input.block(id));
    }
    set(input.block(8), Memory::stream + 100, bytes);
    set(input.block(8), Memory::stream + 108, bytes);
    set(input.block(8), Memory::extent, bytes);
    seal(input.block(8));
    Reader reader(input, volumes(input).at(0));
    expect(reader.find("/a.txt").size == bytes, "File size truncated");
    unsigned count = 0;
    reader.range(17, bytes - 1025, 1025, [&](Bytes chunk) {
        for (auto c : chunk) expect(c == std::byte((255 + count++) & 255), "High file offset mismatch");
    });
    expect(count == 1025, "Incomplete read at 64 GiB");
    reader.range(17, bytes, 0, [](Bytes) { throw Error("Unexpected EOF callback"); });
    refuse([&] { reader.range(17, bytes, 1, [](Bytes) {}); }, "Out-of-range read accepted");
    refuse([&] { reader.range(17, UINT64_MAX, 7, [](Bytes) {}); }, "Wrapping read accepted");
}

void names() {
    for (const auto* n : {"", ".", "..", ". ", "A.", "aux", "con.txt", "Com1", "a:b", "Nul .txt",
                          "folder/file", "sub\\file", "LPT\xc2\xb2.txt", "PRN", "foo?", "bad\n", "*",
                          "\xf4\x90\x80\x80", "\xed\xa0\x80", "\xc0\x80", "\xe2\x82", "\xf0\x80\x80\xbf"})
        expect(!portable_name(n), "Unsafe name accepted");
    for (const auto* n : {"a.txt", ".git", "photo 1.jpg", "\xe6\x96\x87\xe4\xbb\xb6", "\xf0\x9f\x93\xb7"})
        expect(portable_name(n), "Valid name rejected");
    expect(!portable_name(std::string(256, 'a')), "Long name accepted");
    expect(!portable_name(std::string("a\0b", 3)), "Embedded NUL accepted");
}

void output() {
    Memory m;
    auto original = m.data;
    Reader r(m, volumes(m).at(0));
    const auto name = "db-apfs-test-" + std::to_string(std::random_device{}());
    const auto folder = fs::canonical(fs::temp_directory_path()) / name;
    expect(fs::create_directory(folder), "Test folder unavailable");
    const auto dest = folder / "Copy";
    auto p = copy_out(m, r, "/", dest);
    expect(p.files == 1 && p.bytes == 5, "Wrong copy counters");
    std::string s;
    std::ifstream(dest / "a.txt", std::ios::binary) >> s;
    expect(s == "hello", "Wrong export");
    refuse([&] { copy_out(m, r, "/", dest); }, "Overwrote existing folder");
    refuse([&] { copy_out(m, r, "/", folder / "CON"); }, "Reserved folder accepted");
    auto rejected = folder / "Interrupted";
    refuse([&] {
        copy_out(m, r, "/a.txt", rejected, {}, [&](const Progress& done, const Progress&) {
            if (done.bytes) throw Error("simulated write interruption");
        });
    }, "Interrupted export reported success");
    expect(!fs::exists(rejected), "Interrupted export published");
    expect(m.data == original, "Unexpected input change");
    // Only the unique test directory created above is disposable.
    fs::remove_all(folder);
}
void native_wide(const fs::path& path) {
    auto image = open_image(path);
    Reader reader(*image, volumes(*image).at(0));
    auto file = reader.find("/Wide.bin");
    const U64 end = U64{64} << 30;
    expect(file.size == end && file.kind == Kind::file, "Native sparse length mismatch");
    auto sample = [&](U64 at, U64 n) {
        std::string data;
        reader.range(file.id, at, n, [&](Bytes bytes) {
            data.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        });
        return data;
    };
    expect(sample(0, 4) == "head" && sample(end - 4, 4) == "tail", "Native sparse boundaries");
    expect(sample((U64{4} << 30) - 32, 64) == std::string(64, '\0'), "Native sparse middle");
    expect(sample(end - 8192, 8192) == std::string(8188, '\0') + "tail", "Native sparse transition");
    reader.check();
    std::cout << "PASS native APFS sparse head, 4 GiB boundary, hole and final bytes at 64 GiB\n";
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) try {
#else
int main(int argc, char** argv) try {
#endif
    if (argc == 3 && utf8(argv[1]) == "--wide") {
        native_wide(argv[2]);
        return 0;
    }
    expect(argc == 1, "Usage: apfs_test [--wide native.img]");
    Memory m;
    parse(m);
    dual_partition(512);
    dual_partition(4096);
    faults();
    large_offsets();
    names();
    output();
    std::cout << "PASS APFS parsing, corruption, names, verified export, cancellation and no overwrite\n";
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
