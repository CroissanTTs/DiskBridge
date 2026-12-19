// SPDX-License-Identifier: MIT
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <iterator>

namespace local_ntfs {
// A disconnected kernel client can lose a reply after durable publication.
// Distinguish a clean Finder unmount from a missing write acknowledgement.
// The RPC thread is the sole producer. The supervisor only observes.
class Delivery {
    std::atomic<bool> active{false}, lost{false};
public:
    void begin() { active.store(true); }
    void end(bool delivered) {
        if (!delivered && active.load()) lost.store(true);
        active.store(false);
    }
    bool uncertain() const { return active.load() || lost.load(); }
};
struct Policy {
    std::size_t window, ahead;
    unsigned waitMillis;
};
// Retain indices used by saved trials. Profile 9 (80 requests) stalled
// under a kernel mount. Do not offer it for calibration or normal I/O.
inline constexpr Policy options[] = {{40, 16, 2}, {32, 0, 0}, {48, 0, 2}, {56, 8, 2},
                                     {32, 24, 2}, {64, 0, 2}, {64, 0, 5}, {48, 0, 5},
                                     {72, 0, 5},  {0, 0, 0},  {72, 0, 10}};
inline constexpr std::uint8_t defaultProfile = 10;
inline constexpr bool selectable(std::size_t i) {
    return i < std::size(options) && options[i].window != 0;
}
static_assert(selectable(defaultProfile));

// On a real macOS mount even queued writes above this limit produced
// long pauses with both the server and storage idle. Enforce in every profile.
inline constexpr std::size_t maxMountedWrites=72;
static_assert([](){
    for (const auto& p : options) if (p.window > maxMountedWrites) return false;
    return true;
}());

// One instance per group of pending NFS WRITE replies.
struct WaitBudget {
    std::uint64_t spent = 0;
    unsigned waits = 0;
    bool allow(std::size_t length, std::size_t queued, unsigned milliseconds) const {
        return queued && length >= 65536 && spent < std::uint64_t(milliseconds) * 1000000;
    }
    void account(std::uint64_t elapsed) {
        spent += elapsed;
        ++waits;
    }
};
} // namespace local_ntfs
