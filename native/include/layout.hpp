// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <exception>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace db {
using U64 = std::uint64_t;
using Bytes = std::vector<std::uint8_t>;
using View = std::span<const std::uint8_t>;
using Out = std::span<std::uint8_t>;

struct Fault final: std::exception {
    int number;
    const char* why;
    explicit Fault(int n, const char* w): number(n), why(w) {}
    const char* what() const noexcept override { return why; }
};

[[noreturn]] inline void fail(int error, const char* detail) {
    throw Fault(error,detail);
}
inline void check(bool condition,int error,const char* detail) {
    if(!condition) fail(error,detail);
}
inline U64 add(U64 a,U64 b) {
    check(b<=UINT64_MAX-a,EOVERFLOW,"range overflow");
    return a+b;
}
inline U64 mul(U64 a,U64 b) {
    check(!a || b<=UINT64_MAX/a,EOVERFLOW,"size overflow");
    return a*b;
}
inline U64 ceilDiv(U64 a,U64 b) {
    check(b!=0,EIO,"zero divisor");
    return a/b + (a%b!=0);
}
inline U64 up(U64 a,U64 b) { return mul(ceilDiv(a,b),b); }
inline bool within(U64 limit,U64 at,U64 n) { return at<=limit && n<=limit-at; }
inline View slice(View data,U64 at,U64 n) {
    check(within(data.size(),at,n),EIO,"short input");
    return data.subspan(at,n);
}
inline Out spanOut(Out data,U64 at,U64 n) {
    check(within(data.size(),at,n),EIO,"short output");
    return data.subspan(at,n);
}
inline std::uint8_t read8(View b,U64 p) { return slice(b,p,1)[0]; }
inline std::uint16_t read16(View b,U64 p) {
    auto v=slice(b,p,2);
    return std::uint16_t(v[0] | (unsigned(v[1]) << 8));
}
inline std::uint32_t read32(View b,U64 p) {
    auto v=slice(b,p,4);
    return read16(v,0) | (std::uint32_t(read16(v,2)) << 16);
}
inline U64 read64(View b,U64 p) {
    auto v=slice(b,p,8);
    return read32(v,0) | (U64(read32(v,4)) << 32);
}
inline void put8(Out b,U64 p,U64 n) {
    check(n<=UINT8_MAX,EOVERFLOW,"byte overflow");
    spanOut(b,p,1)[0]=std::uint8_t(n);
}
inline void put16(Out b,U64 p,U64 n) {
    check(n<=UINT16_MAX,EOVERFLOW,"short overflow");
    auto v=spanOut(b,p,2);
    v[0]=std::uint8_t(n); v[1]=std::uint8_t(n>>8);
}
inline void put32(Out b,U64 p,U64 n) {
    check(n<=UINT32_MAX,EOVERFLOW,"word overflow");
    auto v=spanOut(b,p,4);
    put16(v,0,n&65535); put16(v,2,n>>16);
}
inline void put64(Out b,U64 p,U64 n) {
    auto v=spanOut(b,p,8);
    put32(v,0,n&UINT32_MAX); put32(v,4,n>>32);
}
inline Bytes copyOf(View v) { return Bytes(v.begin(),v.end()); }
inline void copyIn(Out dest,U64 at,View src) {
    auto s=spanOut(dest,at,src.size());
    if(!s.empty()) std::memmove(s.data(),src.data(),s.size());
}
inline void copyText(Out out,U64 at,std::string_view s) {
    auto part=spanOut(out,at,s.size());
    if(!s.empty()) std::memcpy(part.data(),s.data(),s.size());
}
inline bool same(View a,View b) { return a.size()==b.size() && std::equal(a.begin(),a.end(),b.begin()); }
inline bool has(View a,U64 at,std::string_view s) {
    return within(a.size(),at,s.size()) && (s.empty() || std::memcmp(a.data()+at,s.data(),s.size())==0);
}
std::string encode(std::u16string_view s);
std::u16string decode(std::string_view s);
std::u16string readName(View b,U64 at,U64 len);
void putName(Out b,U64 at,std::u16string_view name);

struct Geometry {
    U64 sector=0, cluster=0, record=0, index=0;
    U64 sectors=0, blocks=0, mft=0, mirror=0, serial=0;
    static Geometry from(View b,U64 bytes);
};

Bytes restore(View wire,std::string_view magic);
Bytes protect(View plain);

inline constexpr U64 hole=UINT64_MAX;
struct Run {
    U64 vcn;
    U64 lcn;
    U64 count;
    bool operator==(const Run&) const=default;
};
using Runs=std::vector<Run>;
// Endpoints are exclusive: [start, end).
Runs unpackRuns(View pairs,U64 start,U64 end,U64 blocks);
Bytes packRuns(const Runs& ranges);

} // namespace db
