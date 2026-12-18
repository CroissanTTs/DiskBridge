// SPDX-License-Identifier: MIT
#pragma once
#include "layout.hpp"

namespace db {
inline constexpr unsigned si=0x10, attrList=0x20, filename=0x30, objectId=0x40, security=0x50,
    volumeLabel=0x60, volumeInfo=0x70, dataType=0x80, indexRoot=0x90,
    indexStore=0xa0, bitmap=0xb0, reparse=0xc0;
inline constexpr auto directoryTree=u"$I30";
inline constexpr auto objectTree=u"$O";
inline constexpr U64 refIndex(U64 ref) { return ref&0xffffffffffffULL; }
inline constexpr unsigned refSerial(U64 ref) { return unsigned(ref>>48); }
inline U64 reference(U64 index,unsigned sequence) {
    check(index==refIndex(index) && sequence<=65535,EOVERFLOW,"file reference overflow");
    return index|(U64(sequence)<<48);
}

struct Attribute {
    unsigned type=0, flags=0, instance=0, residentFlags=0;
    std::u16string name;
    bool external=false;
    Bytes value;
    Runs runs;
    U64 allocated=0, logical=0, valid=0, lowest=0;
    Bytes original;
    U64 size() const { return external?logical:value.size(); }
    U64 space() const { return external?allocated:up(value.size(),8); }
    void setValue(Bytes bytes);
    void setRuns(Runs mapping,U64 len,U64 initialized,U64 cluster);
    Bytes representation() const;
};
Attribute newResident(unsigned type,std::u16string name,Bytes value);

struct Record {
    U64 index=0;
    Bytes prefix;
    std::vector<Attribute> attrs;
    static Record fresh(const Geometry& g,U64 number,unsigned sequence,bool folder);
    static Record parse(const Geometry& g,View bytes,U64 expected);
    Bytes wire(const Geometry& g) const;
    U64 reference() const { return db::reference(index,read16(prefix,16)); }
    unsigned flags() const {return read16(prefix,22);}
    unsigned links() const {return read16(prefix,18);}
    // A DOS name and a Win32 name can describe one directory link.
    // Mutators must also check the two actual directory index entries.
    bool dosPair() const;
    U64 base() const {return read64(prefix,32);}
    bool directory() const {return (flags()&2u)!=0;}
    bool live() const {return (flags()&1u)!=0;}
    Attribute* find(unsigned type,std::u16string_view name={});
    const Attribute* find(unsigned type,std::u16string_view name={}) const;
    Attribute& need(unsigned type,std::u16string_view name={});
    const Attribute& need(unsigned type,std::u16string_view name={}) const;
    void insert(Attribute item);
    void erase(unsigned type,std::u16string_view name={});
};
} // namespace db
