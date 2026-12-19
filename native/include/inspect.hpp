// SPDX-License-Identifier: MIT
#pragma once
#include "record.hpp"
#include <optional>

namespace db {
// Exact byte ranges, short reads are errors. The FSKit adapter is responsible
// for translating unaligned caller ranges to the logical device sector size.
struct Media {
    virtual ~Media()=default;
    virtual U64 capacity() const=0;
    virtual void read(U64 offset,Out result)=0;
    virtual void readFile(U64 offset,Out result,U64,bool=false){read(offset,result);}
    virtual void writeNew(U64 offset,View source){write(offset,source);}
    // Only after durable rollback intent and a completed payload barrier.
    // All pages are disjoint. Return with no borrowed buffer or I/O in flight.
    virtual bool parallelPublication()const{return false;}
    struct ProtectedPage { U64 base; View data; };
    virtual void writeProtected(std::span<const ProtectedPage> pages) {
        for(auto& page:pages)write(page.base,page.data);
    }
    virtual void drain(){}
    virtual bool failed()const{return false;}
    virtual void write(U64,View){fail(EROFS,"read only media");}
    virtual void sync(){fail(EROFS,"read only media");}
    Bytes get(U64 offset,U64 n) {
        check(n<=64*1024*1024 && within(capacity(),offset,n),EIO,"outside media");
        Bytes bytes(n);
        if(n) read(offset,bytes);
        return bytes;
    }
};

struct Entry {
    U64 ref=0;
    Bytes key;
    // Position relative to the index allocation or to the resident root.
    U64 page=hole,offset=0;
    std::u16string name() const {return readName(key,66,read8(key,64));}
    unsigned space() const {return read8(key,65);}
    bool user() const {return refIndex(ref)>=24 && space()!=2;}
    bool directory() const {return (read32(key,56)&0x10000000u)!=0;}
};

struct Piece { U64 physical; U64 length; };
Piece translate(const Geometry& g,const Attribute& a,U64 offset);
bool bit(View bytes,U64 index);
void setBit(Out bytes,U64 index,bool enabled);
struct Inspector {
    Media& media;
    Geometry g;
    Record mft;
    unsigned version=0,flags=0;
    std::u16string label;
    std::u16string upcase;
    explicit Inspector(Media&);
    void range(const Attribute& a,U64 offset,Out out,bool fileData=false) const;
    Bytes get(const Attribute& a,U64 maximum=1024*1024) const;
    Record slot(U64 n) const;
    Record open(U64 ref) const;
    size_t readFile(const Record& r,U64 offset,Out out) const;
    std::vector<Entry> directory(const Record& folder) const;
    std::vector<Entry> objectIndex(const Record& store) const;
    Entry lookup(const Record& folder,std::u16string_view name) const;
    bool belongs(const Record& r,U64 parent,std::u16string_view name) const;
    int compare(std::u16string_view a,std::u16string_view b) const;
    // Keep the existing 8.3 naming preference unchanged on Windows media.
    // Only the dirty bit may be toggled, and it must belong to this ledger.
    bool dirty()const{return (flags&1u)!=0;}
    bool recognizedState()const{return !(flags & ~0x81u);}
    U64 indexUnit() const { return g.index>=g.cluster?g.cluster:g.sector; }
    U64 mirrorCount() const { return std::max<U64>(4,g.cluster/g.record); }
};
} // namespace db
