// SPDX-License-Identifier: MIT
#pragma once
#include "reader.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <set>
#include <utility>

// Byte-level decoders for Apple's File System Reference (2020-06-22).
// No packed host structs, unaligned loads, or trusted disk lengths.
namespace diskbridge::apfs::detail {
using U32 = std::uint32_t;
using U16 = std::uint16_t;
using Buffer = std::vector<std::byte>;

inline void require(bool ok, const char* message) {
    if (!ok) throw Error(message);
}
inline void poll(const CancelCheck& cancel) { if (cancel) cancel(); }

inline void range(U64 at, U64 length, U64 total) {
    require(at <= total && length <= total - at, "Range outside the input or metadata record");
}
inline U64 mul(U64 a, U64 b) {
    require(!b || a <= std::numeric_limits<U64>::max() / b, "Disk offset overflow");
    return a * b;
}
inline Bytes slice(Bytes data, std::size_t pos, std::size_t length) {
    range(pos, length, data.size());
    return data.subspan(pos, length);
}
inline unsigned octet(std::byte b) { return std::to_integer<unsigned>(b); }
inline U16 u16(Bytes b, std::size_t p) {
    const auto s = slice(b, p, 2);
    return static_cast<U16>(octet(s[0]) | (octet(s[1]) << 8));
}
inline U32 u32(Bytes b, std::size_t p) {
    const auto s = slice(b, p, 4);
    return octet(s[0]) | (octet(s[1]) << 8) | (octet(s[2]) << 16) | (octet(s[3]) << 24);
}
inline U64 u64(Bytes b, std::size_t p) {
    return u32(b, p) | (U64(u32(b, p + 4)) << 32);
}
inline std::string text(Bytes b) {
    if (b.empty()) return {};
    return {reinterpret_cast<const char*>(b.data()), b.size()};
}
inline Buffer read(const Source& src, U64 at, std::size_t length) {
    range(at, length, src.size());
    Buffer data(length);
    src.read(at, data);
    return data;
}

struct Region { U64 start, length; };
std::vector<Region> partitions(const Source&);
bool verified(Bytes b);

struct Location { U64 block, xid; U32 flags, size; };
using Map = std::map<U64, Location>;
using Visitor = std::function<void(Bytes, Bytes)>;

struct Container {
    const Source& source;
    const Region region;
    const CancelCheck cancel;
    U32 block_size;
    U64 count, xid;
    Buffer checkpoint;
    Map volume_map;

    Container(const Source&, Region, const CancelCheck&);
    Buffer block(U64 address) const;
    void check() const;
    std::vector<Volume> list() const;
    Buffer superblock(U64 oid) const;
    Map object_map(U64 address, U64 limit) const;
    void walk(U64 root, U64 limit, const Map* mapping, const Visitor&) const;
private:
    Buffer current() const;
};
} // namespace diskbridge::apfs::detail
