// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

namespace direct {
using std::string_view;

inline bool positive(string_view s) {
    return !s.empty() && s.size() <= 6 && s.front() != '0' &&
           s.find_first_not_of("0123456789") == string_view::npos;
}
inline bool partition(string_view s) {
    auto pos = s.find('s', 4);
    return s.starts_with("disk") && pos != string_view::npos &&
           positive(s.substr(4, pos - 4)) && positive(s.substr(pos + 1));
}
inline bool external(string_view location, string_view bus) {
    return location == "External" &&
           (bus == "USB" || bus == "Thunderbolt" || bus == "PCI-Express");
}
inline bool allowedContent(string_view content) {
    return content == "EBD0A0A2-B9E5-4433-87C0-68B6B72699C7" || content == "Windows_NTFS";
}
enum class Access { inspect, write };
enum class Use { unknown, other, nativeReadOnly, unmounted };
inline bool available(Use use, Access request) {
    return (request == Access::inspect && use == Use::nativeReadOnly) ||
           (request == Access::write && use == Use::unmounted);
}
struct MediaID {
    std::string child, whole;
    uint64_t media = 0, parent = 0, bytes = 0, offset = 0, sector = 0, raw = 0;
    bool operator==(const MediaID&) const = default;
    bool coherent() const {
        return partition(child) && whole == child.substr(0, child.find('s', 4)) &&
               media && parent && parent != media && raw && (sector == 512 || sector == 4096) &&
               bytes >= (16ull << 20) && offset >= sector && bytes % sector == 0 &&
               offset % sector == 0 && offset <= INT64_MAX && bytes <= INT64_MAX - offset;
    }
};
inline bool volumeName(string_view s) {
    // One directory component. Never interpret a volume label as options or a path.
    return !s.empty() && s.size() <= 120 && s.front() != '.' && s.front() != ' ' &&
           s.front() != '-' && s.back() != ' ' && s.find_first_of("/:,") == string_view::npos &&
           std::none_of(s.begin(), s.end(), [](unsigned char c) {return c < 32 || c == 127;});
}
}
