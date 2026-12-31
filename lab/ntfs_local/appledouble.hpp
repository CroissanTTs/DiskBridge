// SPDX-License-Identifier: MIT
#pragma once
#include "writer.hpp"
#include "db_bridge.h"

namespace db {
// This adapter is only linked into the image lab. While NFS is serving a
// directory, writes always use real files. Packing is allowed only after the
// last request. A new session projects managed streams without writing.
class AppleDouble {
    static constexpr U64 virtualBit=U64{1}<<47;
    // No user content, names or paths are kept in these indexes.
    struct Candidate {
        U64 parent,document;
        bool hasAttribute=false,otherAttribute=false;
    };
    std::map<U64,Candidate> candidates; // new companion -> parent and original owner
    std::map<U64,U64> aliases;    // both directions, only after expansion
public:
    static constexpr auto stream=u"DiskBridge.AD.v1";
    static constexpr size_t limit=65536;
    static constexpr size_t budget=4096;
    struct Companion {
        Bytes info;
        Bytes data;
        DBEntry describe(U64 ref,U64 parent) const;
        Bytes encode() const;
        static std::optional<Companion> parse(Bytes bytes);
    };
    static bool supported(View bytes);
    static constexpr bool synthetic(U64 ref){return (ref&virtualBit)!=0;}
    static constexpr U64 owner(U64 ref){return ref&~virtualBit;}
    static constexpr U64 id(U64 ref){return ref|virtualBit;}
    U64 physical(U64 ref) const;
    U64 visible(U64 ref) const;
    static std::optional<Companion> load(const Inspector&,const Record&);
    static std::optional<DBEntry> project(const Inspector&,const Record&,const std::vector<Entry>&,
                                          U64 parent,std::u16string_view name);
    struct Projection {
        U64 owner,parent;
        Companion companion;
        DBEntry describe() const {return companion.describe(owner,parent);}
    };
    struct Lookup {
        Entry physical;
        std::optional<Projection> projected;
        std::string label;
        U64 document=0;
    };
    static Lookup lookup(const Inspector&,const Record&,const std::vector<Entry>&,std::u16string_view name);
    void created(U64 ref,U64 parent,U64 document) noexcept;
    void written(U64 ref,U64 offset,View bytes) noexcept;
    U64 writable(Writer&,U64 ref,bool namespaceChange=false);
    void retired(U64 ref);
    void moved(U64 ref,U64 parent);
    void pack(Writer&);
};
} // namespace db
