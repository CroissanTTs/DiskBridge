// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>

// Only receipt-heavy histories on larger volumes use these limits. The
// on-disk format and every data, metadata and directory barrier stay intact.
namespace db::journal_limits {
using Size=std::uint64_t;
inline constexpr Size MiB=1ull<<20;
inline constexpr Size maxFrame=160*MiB;
inline constexpr Size frameCount=12288;
inline constexpr Size byteLimit=2816*MiB;
inline constexpr Size retainedBytes=1216*MiB;
inline constexpr Size reserve=5120*MiB;
static_assert(reserve>=byteLimit+maxFrame+retainedBytes+512*MiB);

constexpr bool due(Size frames,Size bytes,Size receipts){
    return frames>=frameCount || bytes>=byteLimit || receipts>=400000;
}
// A single file and a project of 64 GiB each need 1 GiB of live digests.
// Keep headroom for the rest of the volume's edited pages and the anchors.
constexpr bool retain(Size pages,Size ranges){
    return pages<=retainedBytes/32 && ranges<=100000;
}
}
