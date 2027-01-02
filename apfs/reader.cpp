// SPDX-License-Identifier: MIT
#include "format.hpp"

namespace diskbridge::apfs {
using namespace detail;

namespace {
constexpr U64 id_mask = (U64{1} << 60) - 1;
constexpr U64 length_mask = (U64{1} << 56) - 1;
struct Extent { U64 logical, bytes, disk, crypto; unsigned flags; };
struct Inode {
    U64 stream = 0, length = 0, sparse_bytes = 0;
    U32 child_count = 0;
    unsigned type = 0;
    bool sparse = false;
    std::string reason;
};
struct Link { U64 id; unsigned type; };

Inode inode(Bytes v) {
    require(v.size() >= 92, "Short APFS inode");
    Inode n;
    n.stream = u64(v, 8);
    const U64 flags = u64(v, 48);
    const U32 bsd = u32(v, 68);
    n.type = u16(v, 80) >> 12;
    n.child_count = u32(v, 56);
    n.sparse = flags & 0x200;
    if (n.type != 4 && n.type != 8) n.reason = "Link, device or other special file";
    else if ((bsd & 0x20) || (flags & 0x40000)) n.reason = "Compressed file";
    else if (bsd & 0x40000000) n.reason = "Cloud placeholder";
    else if (flags & 0x4000) n.reason = "File with resource fork";
    else if (flags & 0x880) n.reason = "Incomplete or trimmed file";
    if (v.size() == 92) return n;
    const U16 fields = u16(v, 92);
    const U16 used = u16(v, 94);
    std::size_t cursor = 96 + 4 * std::size_t(fields);
    require(cursor <= v.size() && used == v.size() - cursor, "Invalid inode extended field size");
    bool stream = false, sparse = false;
    for (std::size_t i = 0; i < fields; ++i) {
        const unsigned type = octet(v[96 + 4 * i]);
        const U16 size = u16(v, 98 + 4 * i);
        const auto field = slice(v, cursor, size);
        if (type == 8) {
            require(!stream && field.size() == 40, "Invalid inode data stream");
            n.length = u64(field, 0);
            if (u64(field, 16)) n.reason = "File uses per-stream encryption";
            stream = true;
        } else if (type == 13) {
            require(!sparse && size == 8, "Invalid sparse field");
            n.sparse_bytes = u64(field, 0);
            sparse = true;
        }
        cursor += (size + 7U) & ~std::size_t{7};
    }
    require(cursor == v.size(), "Inconsistent inode field padding");
    return n;
}

std::string terminated(Bytes raw) {
    require(!raw.empty() && raw.back() == std::byte{}, "Unterminated APFS string");
    auto name = text(raw.first(raw.size() - 1));
    require(!name.empty() && valid_utf8(name), "Invalid APFS UTF-8");
    return name;
}

Region locate(const Source& src, const Volume& chosen) {
    for (auto part : partitions(src))
        if (part.start == chosen.offset && part.length == chosen.length) return part;
    throw Error("APFS partition has changed");
}
} // namespace

struct Reader::Impl {
    Container container;
    Volume selection;
    std::map<U64, Inode> items;
    std::map<U64, std::map<std::string, Link, std::less<>>> dirs;
    std::map<U64, std::vector<Extent>> streams;
    std::set<U64> special;
    std::size_t memory = 0;

    Impl(const Source& source, const Volume& selected, const CancelCheck& cancel)
        : container(source, locate(source, selected), cancel), selection(selected) {
        const auto candidates = container.list();
        require(std::find(candidates.begin(), candidates.end(), selection) != candidates.end(),
                "APFS volume changed. Reopen it");
        if (!selection.available()) throw Error(selection.unavailable);
        auto b = container.superblock(selection.oid);
        const bool hashed = u64(b, 56) & 9;
        auto map = container.object_map(u64(b, 128), selection.transaction);
        container.walk(u64(b, 136), selection.transaction, &map,
                       [&](Bytes k, Bytes v) { record(k, v, hashed); });
        for (const auto& [parent, folder] : dirs) {
            if (parent == 1) continue; // The root and private directory have a synthetic parent.
            const auto& dir = get(parent);
            require(dir.type == 4 && dir.child_count == folder.size(), "APFS folder entry count mismatch");
            for (const auto& [name, ref] : folder) {
                const auto& target = get(ref.id);
                require(ref.type == target.type, "APFS directory entry and inode type disagree");
            }
        }
        for (auto& [id, file] : items) {
            if (file.type == 4 && file.child_count) require(dirs.contains(id), "Missing directory entries");
            if (special.contains(id) && file.reason.empty()) file.reason = "Compressed or forked file";
            if (file.type == 8 && file.reason.empty()) validate(file);
        }
        require(get(root_directory).type == 4, "Missing APFS root directory");
        container.check();
    }

    const Inode& get(U64 id) const {
        const auto found = items.find(id);
        require(found != items.end(), "File missing from the APFS catalog");
        return found->second;
    }

    void account(std::size_t size) {
        memory += size;
        require(memory <= 192 * 1024 * 1024, "Directory index exceeds this preview's memory limit");
    }

    void record(Bytes k, Bytes v, bool hashed) {
        const U64 key = u64(k, 0), id = key & id_mask;
        switch (key >> 60) {
        case 3: {
            account(160);
            require(k.size() == 8 && id && items.emplace(id, inode(v)).second, "Duplicate or malformed inode");
            break;
        }
        case 4: {
            require(k.size() == 10U + u16(k, 8), "Invalid extended attribute key");
            auto name = terminated(k.subspan(10));
            if (name == "com.apple.decmpfs" || name == "com.apple.ResourceFork") {
                account(64);
                special.insert(id);
            }
            break;
        }
        case 8: {
            require(k.size() == 16 && v.size() == 24, "Malformed APFS extent");
            account(160);
            const U64 length = u64(v, 0);
            streams[id].push_back({u64(k, 8), length & length_mask, u64(v, 8), u64(v, 16),
                                   static_cast<unsigned>(length >> 56)});
            break;
        }
        case 9: {
            const std::size_t start = hashed ? 12 : 10;
            const auto length = hashed ? u32(k, 8) & 0x3ff : u16(k, 8);
            require(length && length <= 1023 && k.size() == start + length, "Malformed APFS file name");
            auto name = terminated(k.subspan(start));
            require(name != "." && name != ".." && name.find('/') == std::string::npos,
                    "Unsafe APFS directory component");
            account(208 + name.size());
            const auto child = u64(v, 0);
            require(child && dirs[id].emplace(std::move(name), Link{child, u16(v, 16) & 15U}).second,
                    "Duplicate APFS directory entry");
            break;
        }
        default: break; // e.g. sibling mappings, reference counts and directory statistics
        }
    }

    void validate(Inode& file) const {
        const auto it = streams.find(file.stream);
        if (it == streams.end()) {
            require(!file.length, "Nonempty APFS file with no extent map");
            return;
        }
        U64 next = 0, holes = 0;
        const auto bs = container.block_size;
        for (const auto& e : it->second) {
            require(e.bytes && e.bytes % bs == 0 && e.logical == next &&
                    next <= std::numeric_limits<U64>::max() - e.bytes,
                    "Gap, overlap or invalid APFS file extent");
            if (e.flags || e.crypto) file.reason = "Encrypted or flagged extent";
            if (e.disk) {
                detail::range(e.disk, e.bytes / bs, container.count);
            } else {
                require(file.sparse, "Unmarked sparse extent");
                holes += e.bytes;
            }
            next += e.bytes;
        }
        require(next >= file.length && holes == file.sparse_bytes,
                "Extent coverage does not match file length or sparse allocation");
    }

    Entry describe(U64 id, const std::string& name) const {
        const auto& item = get(id);
        const auto kind = !item.reason.empty() ? Kind::unsupported : item.type == 4 ? Kind::folder : Kind::file;
        return {id, item.length, kind, name, item.reason};
    }
};

Reader::Reader(const Source& src, const Volume& selection, const CancelCheck& cancel)
    : impl_(std::make_unique<Impl>(src, selection, cancel)) {}
Reader::~Reader() = default;

Entry Reader::find(std::string_view path) const {
    require(path.starts_with('/') && path.size() <= 32768, "Use an absolute APFS path, starting at /");
    auto e = impl_->describe(root_directory, "/");
    path.remove_prefix(1);
    unsigned depth = 0;
    while (!path.empty()) {
        require(++depth <= 256 && e.kind == Kind::folder, "Invalid APFS folder path");
        const auto sep = path.find('/');
        const auto part = path.substr(0, sep);
        require(!part.empty() && part != "." && part != "..", "Invalid APFS component");
        const auto dir = impl_->dirs.find(e.id);
        require(dir != impl_->dirs.end(), "APFS path not found");
        const auto match = dir->second.find(part);
        require(match != dir->second.end(), "APFS path not found. Use the exact spelling returned by list");
        e = impl_->describe(match->second.id, match->first);
        if (sep == path.npos) break;
        path.remove_prefix(sep + 1);
        if (path.empty()) require(e.kind == Kind::folder, "File path ends in /");
    }
    return e;
}

std::vector<Entry> Reader::children(U64 directory) const {
    const auto& item = impl_->get(directory);
    require(item.type == 4 && item.reason.empty(), "Not a readable folder");
    auto it = impl_->dirs.find(directory);
    std::vector<Entry> entries;
    if (it != impl_->dirs.end()) {
        entries.reserve(it->second.size());
        for (const auto& [name, ref] : it->second)
            entries.push_back(impl_->describe(ref.id, name));
    }
    return entries;
}

void Reader::stream(U64 file, const Sink& sink) const {
    range(file, 0, impl_->get(file).length, sink);
}

void Reader::range(U64 file, U64 offset, U64 length, const Sink& sink) const {
    const auto& item = impl_->get(file);
    require(item.type == 8 && item.reason.empty(), "Not a readable regular file");
    const auto& c = impl_->container;
    poll(c.cancel);
    detail::range(offset, length, item.length);
    if (!length) return;
    Buffer buffer(static_cast<std::size_t>(std::min<U64>(length, 4U << 20)));
    U64 left = length;
    for (const auto& e : impl_->streams.at(item.stream)) {
        if (!left) break;
        if (offset >= e.logical + e.bytes) continue;
        const U64 first = offset > e.logical ? offset - e.logical : 0;
        const U64 origin = c.region.start + mul(e.disk, c.block_size);
        for (U64 pos = first; left && pos < e.bytes;) {
            poll(c.cancel);
            const auto size = static_cast<std::size_t>(std::min<U64>({left, e.bytes - pos, buffer.size()}));
            auto chunk = std::span<std::byte>(buffer).first(size);
            if (e.disk) c.source.read(origin + pos, chunk);
            else std::fill(chunk.begin(), chunk.end(), std::byte{});
            sink(chunk);
            pos += size;
            left -= size;
        }
    }
    require(!left, "Short APFS file data");
}

void Reader::check() const {
    const auto& c = impl_->container;
    locate(c.source, impl_->selection);
    c.check();
    const auto found = c.list();
    require(std::find(found.begin(), found.end(), impl_->selection) != found.end(),
            "Volume identity changed while reading");
}
} // namespace diskbridge::apfs
