// SPDX-License-Identifier: MIT
#pragma once
#include "db_bridge.h"
#include <array>
#include <cstdint>
#include <string_view>

namespace local_ntfs {
// Finder requests AppleDouble metadata by name on NFSv3. Answer only for
// known, hidden Windows folders at the root. Never modify the NTFS namespace.
struct WindowsFinder {
    static constexpr std::array<std::string_view,4> folders{
        "System Volume Information", "$RECYCLE.BIN", "RECYCLER", "RECYCLED"
    };
    // NTFS record slots 16..19 are reserved. DBVolume::publicRef forbids
    // returning any of these as an ordinary file. Only the transport ever
    // interprets these IDs, behind the same per-export handles as real files.
    static constexpr uint64_t first = 0xffff000000000010ULL;
    static constexpr bool virtualFile(uint64_t ref) {
        return ref >= first && ref-first < folders.size();
    }
    static constexpr uint64_t folderID(std::string_view name) {
        for (size_t i=0; i<folders.size(); ++i) {
            auto key = folders[i];
            if (key.size() != name.size()) continue;
            auto upper = [](char c) { return c >= 'a' && c <= 'z' ? c-'a'+'A' : int(c); };
            size_t j=0;
            while (j<key.size() && upper(key[j]) == upper(name[j])) ++j;
            if (j==key.size()) return first+i;
        }
        return 0;
    }
    static constexpr uint64_t candidate(std::string_view name) {
        return name.starts_with("._") ? folderID(name.substr(2)) : 0;
    }
    // AppleDouble v2: FinderInfo at byte 50, an empty extended-attributes
    // header and an empty resource fork. kIsInvisible is the only Finder flag.
    static constexpr auto bytes = [] {
        std::array<uint8_t,120> data{};
        auto word = [&](size_t offset, uint32_t value) {
            for (unsigned i=0; i<4; ++i) data[offset+i] = uint8_t(value >> (24-8*i));
        };
        word(0,0x00051607);
        word(4,0x00020000);
        constexpr std::string_view platform="Mac OS X        ";
        for (size_t i=0; i<platform.size(); ++i) data[8+i]=uint8_t(platform[i]);
        data[25]=2;
        word(26,9); word(30,50); word(34,data.size()-50);
        word(38,2); word(42,data.size());
        data[58]=0x40;
        word(84,0x41545452); // ATTR
        word(92,data.size()); word(96,data.size());
        return data;
    }();
};
} // namespace local_ntfs
