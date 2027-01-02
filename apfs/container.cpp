// SPDX-License-Identifier: MIT
#include "format.hpp"

namespace diskbridge::apfs::detail {
namespace {
bool nx(Bytes b) {
    return u32(b, 24) == 0x80000001 && u64(b, 8) == 1 && text(slice(b, 32, 4)) == "NXSB";
}

std::string uuid(Bytes bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) result += '-';
        result += digits[octet(bytes[i]) >> 4];
        result += digits[octet(bytes[i]) & 15];
    }
    return result;
}
} // namespace

Container::Container(const Source& input, Region part, const CancelCheck& cancel_check)
    : source(input), region(part), cancel(cancel_check), block_size(0), count(0), xid(0) {
    poll(cancel);
    range(region.start, region.length, source.size());
    require(region.length >= 4096, "APFS partition too small");
    auto prefix = read(input, region.start, 4096);
    require(nx(prefix), "Missing NXSB container header");
    block_size = u32(prefix, 36);
    require(block_size >= 4096 && block_size <= 65536 && (block_size & (block_size - 1)) == 0,
            "Unsupported APFS block size");
    count = u64(prefix, 40);
    require(count && count <= region.length / block_size, "Container exceeds its partition");
    checkpoint = current();
    xid = u64(checkpoint, 16);
    require(xid && u64(checkpoint, 64) == 2, "Unsupported APFS version or Fusion device");
    volume_map = object_map(u64(checkpoint, 160), xid);
}

Buffer Container::block(U64 address) const {
    poll(cancel);
    require(address < count, "APFS block outside the container");
    return read(source, region.start + mul(address, block_size), block_size);
}

Buffer Container::current() const {
    // Never silently fall back to an older generation of user files. An
    // incomplete or unverifiable latest checkpoint needs a native inspection.
    auto anchor = block(0);
    require(nx(anchor) && verified(anchor) && u32(anchor, 36) == block_size && u64(anchor, 40) == count,
            "Invalid APFS container checksum or geometry");
    U64 latest = u64(anchor, 16);
    const U64 base = u64(anchor, 112);
    const U32 length = u32(anchor, 104);
    require(base && length >= 2 && length <= 16384 && mul(length, block_size) <= (64ULL << 20),
            "Unsupported or excessive checkpoint descriptor area");
    range(base, length, count);
    Buffer chosen;
    U32 index = 0;
    for (U32 i = 0; i < length; ++i) {
        auto candidate = block(base + i);
        if (!nx(candidate) || u64(candidate, 16) < latest) continue;
        require(verified(candidate), "Damaged checkpoint header");
        require(u32(candidate, 36) == block_size && u64(candidate, 40) == count &&
                u32(candidate, 104) == length && u64(candidate, 112) == base &&
                std::equal(candidate.begin() + 72, candidate.begin() + 88, anchor.begin() + 72),
                "Inconsistent checkpoint identity");
        require(chosen.empty() || latest != u64(candidate, 16), "Ambiguous checkpoint");
        index = i;
        latest = u64(candidate, 16);
        chosen = std::move(candidate);
    }
    require(!chosen.empty(), "Latest checkpoint missing");
    const U32 first = u32(chosen, 136), used = u32(chosen, 140);
    require(first < length && used >= 2 && used <= length && (first + used - 1) % length == index
            && (index + 1) % length == u32(chosen, 128), "Broken checkpoint ring");
    for (U32 i = 0; i + 1 < used; ++i) {
        const auto address = base + (first + i) % length;
        auto map = block(address);
        require(verified(map) && u64(map, 8) == address && u64(map, 16) == latest
                && u32(map, 24) == 0x4000000c && u32(map, 32) == (i + 2 == used ? 1U : 0U)
                && u32(map, 36) <= (block_size - 40) / 40, "Incomplete APFS checkpoint");
    }
    return chosen;
}

void Container::check() const {
    source.check();
    require(current() == checkpoint, "Source changed during access. Reopen it before copying");
}

Buffer Container::superblock(U64 oid) const {
    auto pos = volume_map.find(oid);
    require(pos != volume_map.end(), "Unmapped volume");
    const auto loc = pos->second;
    require((loc.flags & ~2U) == 0 && loc.size == block_size, "Encrypted or unsupported volume mapping");
    auto b = block(loc.block);
    require(verified(b) && u32(b, 24) == 0xd && u64(b, 8) == oid && u64(b, 16) == loc.xid &&
            text(slice(b, 32, 4)) == "APSB", "Invalid volume superblock");
    return b;
}

std::vector<Volume> Container::list() const {
    const U32 max = u32(checkpoint, 180);
    require(max > 0 && max <= 100, "Unsupported volume slot count");
    std::set<U64> ids;
    std::vector<Volume> out;
    for (U32 i = 0; i < max; ++i) {
        U64 oid = u64(checkpoint, 184 + 8 * i);
        if (!oid) continue;
        require(ids.insert(oid).second, "Repeated APFS volume identifier");
        Volume item;
        item.offset = region.start;
        item.length = region.length;
        item.checkpoint = xid;
        item.oid = oid;
        item.slot = i;
        const auto b = superblock(oid);
        require(u32(b, 36) == i, "APFS volume slot mismatch");
        item.transaction = u64(b, 16);
        item.uuid = uuid(slice(b, 240, 16));
        auto name = text(slice(b, 704, 256));
        const auto end = name.find('\0');
        require(end != std::string::npos, "Malformed APFS volume name");
        item.name = name.substr(0, end);
        require(valid_utf8(item.name), "Invalid APFS volume name");
        const U64 incompatible = u64(b, 56), flags = u64(b, 264);
        const U16 role = u16(b, 964);
        if (!(flags & 1) || (flags & 8) || (incompatible & 4))
            item.unavailable = "Encrypted or transitioning volume";
        else if (role != 0 && role != 2)
            item.unavailable = "System, backup or special-purpose volume";
        else if ((incompatible & ~U64{0x0b}) || u64(b, 48) != 0 || u32(b, 116) != 2 ||
                 u64(b, 160) || u64(b, 168) || u64(b, 968))
            item.unavailable = "Sealed, reverting or unsupported volume";
        out.push_back(std::move(item));
    }
    return out;
}

Map Container::object_map(U64 address, U64 limit) const {
    auto header = block(address);
    require(verified(header) && u32(header, 24) == 0x4000000b && u64(header, 8) == address
            && u64(header, 16) <= limit && (u32(header, 32) & ~1U) == 0 &&
            u32(header, 40) == 0x40000002, "Invalid or unsupported APFS object map");
    Map result;
    std::pair<U64, U64> previous{};
    // Object map rows are ordered by (object, transaction). Only retain the
    // latest live mapping not newer than this volume's own superblock.
    walk(u64(header, 48), limit, nullptr, [&](Bytes k, Bytes v) {
        const U64 oid = u64(k, 0), version = u64(k, 8);
        const auto key = std::make_pair(oid, version);
        require(oid && version && previous < key, "Unordered APFS object map");
        previous = key;
        if (version > limit) return;
        const U32 flags = u32(v, 0);
        if (flags & 1) {
            result.erase(oid);
        } else {
            result[oid] = {u64(v, 8), version, flags, u32(v, 4)};
            require(result.size() <= 524288, "Too many mapped objects for this reader");
        }
    });
    return result;
}
} // namespace diskbridge::apfs::detail

namespace diskbridge::apfs {
std::vector<Volume> volumes(const Source& source, const CancelCheck& cancel) {
    source.check();
    std::vector<Volume> result;
    for (auto region : detail::partitions(source)) {
        detail::Container container(source, region, cancel);
        auto entries = container.list();
        result.insert(result.end(), entries.begin(), entries.end());
        container.check();
    }
    detail::require(!result.empty(), "APFS container has no live volume");
    return result;
}
} // namespace diskbridge::apfs
