// SPDX-License-Identifier: MIT
#include "format.hpp"

namespace diskbridge::apfs::detail {
namespace {
class Walk {
    const Container& fs;
    U64 limit;
    const Map* map;
    const Visitor& visit;
    std::set<U64> seen;
    U64 rows = 0, row_count = 0, node_count = 0;

    void node(U64 id, unsigned depth, unsigned expect) {
        require(id && depth <= 16 && seen.size() < 131072, "Excessive B-tree depth or node count");
        const bool fixed = !map;
        U64 address = id, version = 0;
        if (map) {
            const auto pos = map->find(id);
            require(pos != map->end(), "B-tree node has no live object mapping");
            const auto& loc = pos->second;
            require((loc.flags & ~2U) == 0 && loc.size == fs.block_size, "Unsupported file-system tree mapping");
            address = loc.block;
            version = loc.xid;
        }
        require(address && seen.emplace(address).second, "Repeated or cyclic B-tree node");
        const auto b = fs.block(address);
        const bool root = depth == 0;
        const U32 type = (fixed ? 0x40000000U : 0U) | (root ? 2U : 3U);
        require(verified(b) && u32(b, 24) == type && u32(b, 28) == (fixed ? 11U : 14U)
                && u64(b, 8) == id && u64(b, 16) && u64(b, 16) <= limit &&
                (!map || u64(b, 16) == version), "APFS B-tree checksum, identity or transaction mismatch");
        const unsigned flags = u16(b, 32), level = u16(b, 34);
        const bool leaf = level == 0;
        require(level <= 16 && (root || level == expect) &&
                flags == ((root ? 1U : 0U) | (leaf ? 2U : 0U) | (fixed ? 4U : 0U)),
                "Invalid or unsupported B-tree node flags");
        const std::size_t end = b.size() - (root ? 40 : 0);
        if (root) {
            require(u32(b, end + 4) == fs.block_size && u32(b, end + 8) == (fixed ? 16U : 0U)
                    && u32(b, end + 12) == (fixed ? 16U : 0U) && !(u32(b, end) & ~0x7fU),
                    "Unsupported APFS B-tree format");
            row_count = u64(b, end + 24);
            node_count = u64(b, end + 32);
            require(node_count && node_count <= 131072 && row_count <= 4000000, "B-tree exceeds reader limits");
        }
        const U32 n = u32(b, 36);
        const std::size_t table = 56 + u16(b, 40), length = u16(b, 42);
        const std::size_t stride = fixed ? 4 : 8;
        range(table, length, end);
        require(n <= length / stride && (n || (root && leaf)), "Invalid B-tree table length");
        const std::size_t keys = table + length;
        // Offsets of values count backwards from the node data's end, which
        // excludes the root trailer. Reject aliased key/value byte ranges.
        std::vector<std::pair<std::size_t, std::size_t>> fields;
        fields.reserve(2 * n);
        auto row = [&](U32 i) {
            const std::size_t slot = table + i * stride;
            const std::size_t kp = keys + u16(b, slot);
            const std::size_t kl = fixed ? 16U : u16(b, slot + 2);
            const std::size_t distance = u16(b, slot + (fixed ? 2 : 4));
            const std::size_t vl = fixed ? (leaf ? 16U : 8U) : u16(b, slot + 6);
            require(kl >= 8 && distance <= end - keys && vl <= distance && (leaf || vl == 8),
                    "Invalid B-tree record offset");
            return std::make_pair(slice(Bytes(b).first(end), kp, kl), slice(b, end - distance, vl));
        };
        for (U32 i = 0; i < n; ++i) {
            auto [k, v] = row(i);
            for (auto part : {k, v}) {
                if (part.empty()) continue;
                auto start = static_cast<std::size_t>(part.data() - b.data());
                fields.emplace_back(start, start + part.size());
            }
        }
        std::sort(fields.begin(), fields.end());
        for (std::size_t i = 1; i < fields.size(); ++i)
            require(fields[i - 1].second <= fields[i].first, "Overlapping B-tree fields");
        for (U32 i = 0; i < n; ++i) {
            auto [k, v] = row(i);
            if (leaf) {
                require(++rows <= row_count, "Too many B-tree records");
                visit(k, v);
            } else {
                node(u64(v, 0), depth + 1, level - 1);
            }
        }
    }

public:
    Walk(const Container& input, U64 max_xid, const Map* lookup, const Visitor& callback)
        : fs(input), limit(max_xid), map(lookup), visit(callback) {}
    void run(U64 root) {
        node(root, 0, 0);
        require(rows == row_count && seen.size() == node_count, "Incomplete B-tree traversal");
    }
};
} // namespace

void Container::walk(U64 root, U64 limit, const Map* mapping, const Visitor& callback) const {
    Walk(*this, limit, mapping, callback).run(root);
}
} // namespace diskbridge::apfs::detail
