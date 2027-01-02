// SPDX-License-Identifier: MIT
#include "format.hpp"

namespace diskbridge::apfs {
bool valid_utf8(std::string_view text) noexcept {
    std::size_t i = 0;
    while (i < text.size()) {
        unsigned c = static_cast<unsigned char>(text[i++]);
        if (c == 0) return false;
        if (c < 128) continue;
        if (c < 0xc2 || c > 0xf4) return false;
        const unsigned count = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        unsigned value = c & (0x3fu >> count);
        if (count > text.size() - i) return false;
        for (unsigned j = 0; j < count; ++j) {
            c = static_cast<unsigned char>(text[i++]);
            if ((c & 0xc0) != 0x80) return false;
            value = (value << 6) | (c & 0x3f);
        }
        if ((count == 2 && value < 0x800) || (count == 3 && value < 0x10000)
            || (value >= 0xd800 && value <= 0xdfff) || value > 0x10ffff) return false;
    }
    return true;
}

namespace detail {
namespace {
U32 crc32(Bytes b) {
    U32 crc = ~U32{0};
    for (auto byte : b) {
        crc ^= octet(byte);
        for (unsigned i = 0; i < 8; ++i)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320U : 0U);
    }
    return ~crc;
}

struct Gpt {
    Buffer header, entries;
    U64 first, last, backup;
    U32 stride;
    Gpt(const Source& input, U32 sector, U64 lba)
        : header(read(input, mul(sector, lba), sector)) {
        require(text(slice(header, 0, 8)) == "EFI PART" && u32(header, 8) == 0x10000, "Invalid GPT header");
        const U32 size = u32(header, 12);
        const U32 checksum = u32(header, 16);
        require(size >= 92 && size <= sector && u32(header, 20) == 0, "Invalid GPT header length");
        std::fill_n(header.begin() + 16, 4, std::byte{});
        require(crc32(slice(header, 0, size)) == checksum && u64(header, 24) == lba, "GPT header checksum or address mismatch");
        backup = u64(header, 32);
        first = u64(header, 40);
        last = u64(header, 48);
        const U64 table = u64(header, 72);
        const U32 count = u32(header, 80);
        stride = u32(header, 84);
        require(first >= 3 && first <= last && last < std::max(lba, backup)
                && std::max(lba, backup) < input.size() / sector, "GPT disk bounds");
        require(count && count <= 16384 && stride >= 128 && stride <= 4096
                && !(stride & (stride - 1)), "Unsupported GPT entry layout");
        const U64 length = mul(count, stride);
        require(length <= 4 * 1024 * 1024, "GPT partition table exceeds limit");
        const U64 span = (length + sector - 1) / sector;
        if (lba == 1) {
            require(backup > 1 && table > 1, "Invalid primary GPT");
            range(table, span, first);
        } else {
            require(backup == 1 && table > last, "Invalid secondary GPT");
            range(table, span, lba);
        }
        entries = read(input, mul(table, sector), static_cast<std::size_t>(length));
        require(crc32(entries) == u32(header, 88), "GPT table checksum mismatch");
    }
};

std::vector<Region> parse_gpt(const Source& source, U32 sector) {
    Gpt primary(source, sector, 1);
    Gpt secondary(source, sector, primary.backup);
    require(primary.first == secondary.first && primary.last == secondary.last &&
            primary.stride == secondary.stride && primary.entries == secondary.entries &&
            std::equal(primary.header.begin() + 56, primary.header.begin() + 72, secondary.header.begin() + 56),
            "GPT copies disagree");
    std::vector<std::pair<U64, U64>> ranges;
    std::vector<Region> result;
    constexpr std::array<unsigned char, 16> apfs_type{
        0xef,0x57,0x34,0x7c,0,0,0xaa,0x11,0xaa,0x11,0,0x30,0x65,0x43,0xec,0xac};
    for (std::size_t i = 0; i < primary.entries.size(); i += primary.stride) {
        const auto e = slice(primary.entries, i, primary.stride);
        if (!u64(e, 0) && !u64(e, 8)) continue;
        const U64 start = u64(e, 32), end = u64(e, 40);
        require(start >= primary.first && start <= end && end <= primary.last, "Invalid GPT partition bounds");
        ranges.emplace_back(start, end);
        if (std::equal(apfs_type.begin(), apfs_type.end(), e.begin(),
                       [](auto a, auto b) { return a == octet(b); })) {
            result.push_back({mul(start, sector), mul(end - start + 1, sector)});
            require(result.size() <= 32, "Too many APFS partitions");
        }
    }
    std::sort(ranges.begin(), ranges.end());
    for (std::size_t i = 1; i < ranges.size(); ++i)
        require(ranges[i - 1].second < ranges[i].first, "Overlapping GPT partitions");
    require(!result.empty(), "No APFS partition in GPT");
    return result;
}
} // namespace

std::vector<Region> partitions(const Source& source) {
    auto head = read(source, 0, 8192);
    for (const U32 sector : {512U, 4096U})
        if (text(slice(head, sector, 8)) == "EFI PART") return parse_gpt(source, sector);
    require(!source.is_device() && text(slice(head, 32, 4)) == "NXSB",
            "Expected a raw APFS image or intact GPT disk (no compressed DMG, MBR or HFS+)");
    return {{0, source.size()}};
}

bool verified(Bytes b) {
    // Fletcher-64 check words cover the little-endian metadata words after o_cksum.
    if (b.size() < 32 || b.size() % 4 || b.size() > 65536) return false;
    constexpr U64 mod = 0xffffffffULL;
    U64 sum = 0, accumulated = 0;
    for (std::size_t i = 8; i < b.size(); i += 4) {
        sum += u32(b, i);
        accumulated += sum;
    }
    const U64 low = mod - (sum + accumulated) % mod;
    const U64 high = mod - (sum + low) % mod;
    return u64(b, 0) == (low | (high << 32));
}
} // namespace detail
} // namespace diskbridge::apfs
