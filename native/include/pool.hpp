// SPDX-License-Identifier: MIT
#pragma once
#include "stage.hpp"

namespace db {
struct Preflight {
    Attribute clusters;
    Bytes allocation;
    U64 free=0;
    U64 live=0;
    U64 dataStart=0;
};
Preflight audit(const Inspector& fs,bool ownedDirty=false);
void mappedWrite(Stage& tx,const Geometry& g,const Attribute& map,U64 offset,View data);
void append(Runs& dst,const Runs& from);

// The on-disk allocation bitmap is authoritative only after the independent
// record scan. A release becomes reusable after the corresponding commit.
class Pool {
    Stage& tx;
    const Geometry& g;
    Attribute attr;
    Bytes used;
    Bytes held;
    struct Step {U64 at,n; bool taking;};
    std::vector<Step> steps;
    Runs retired;
    U64 cursor=0,oldCursor=0;
    U64 available;
    static constexpr U64 regionSize=8192;
    struct Region {
        std::uint16_t prefix=0,suffix=0,longest=UINT16_MAX,offset=0;
    };
    mutable std::vector<Region> regions;
    void invalidate(U64 at,U64 count) noexcept;
    std::optional<U64> distant(U64 count) const;
    size_t mark=0;
    bool active=false;
    void change(U64 at,U64 count,bool taking);
public:
    Pool(Stage&,const Inspector&,Preflight facts);
    void begin();
    void cancel() noexcept;
    void accept();
    void releaseCommitted();
    std::optional<U64> contiguous(U64 count,U64 following) const;
    Runs take(U64 count,U64 first,U64 preferred=0,bool forMft=false);
    void give(const Runs& ranges);
    U64 count()const{return available;}
};
} // namespace db
