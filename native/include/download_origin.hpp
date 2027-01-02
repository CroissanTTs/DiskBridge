// SPDX-License-Identifier: MIT
#pragma once
#include "writer.hpp"

// Direct replacement preserves supported NTFS streams in the same transaction
// as the new file. AppleDouble companions stay separate.
namespace db::download {
inline constexpr U64 limit=65536;
inline bool plain(const Record& r) {
    return r.index>=32 && r.flags()==1 && (r.links()==1 || r.dosPair()) &&
           !r.base() && !r.find(attrList) && !r.find(reparse) && r.find(dataType) &&
           !r.need(dataType).flags;
}
inline bool named(const Attribute& a) {return a.type==dataType && !a.name.empty();}
inline constexpr auto zone=u"Zone.Identifier";
inline bool bounded(const Attribute& a) {
    return !a.flags && !a.lowest && !a.residentFlags && a.size()<=limit &&
           (!a.external || a.valid==a.size());
}
inline bool origin(const Attribute& a) {
    return a.type==dataType && a.name==zone && bounded(a);
}
inline void checkStreams(const Inspector& fs,const Record& file,bool document) {
    const auto stamp=finderStamp(fs,file);
    for(auto& a:file.attrs) {
        if(!named(a) || &a==stamp)continue;
        // Check exact spelling and uniqueness, even on a case-insensitive volume.
        check(file.find(dataType,a.name)==&a && bounded(a) &&
              ((document && a.name==zone) || a.name==macStream),ENOTSUP,"unsupported replacement stream");
    }
    if(!file.find(dataType,macStream))return;
    // Older Disk Bridge writers stored attributes in DBXA. Verify the whole
    // record. System attributes and resource forks can be content-specific.
    auto fields=xattrs(fs,file);
    check(!fields.empty() && std::all_of(fields.begin(),fields.end(),[document](const auto& field){
        // A blank FinderInfo block is also valid on Finder's own sidecars.
        if(field.first=="com.apple.FinderInfo")return field.second==Bytes(32,0);
        return document && (!field.first.starts_with("com.apple.") ||
                            field.first=="com.apple.metadata:_kMDItemUserTags");
    }),ENOTSUP,"unsupported legacy Mac metadata");
}

// Preserve streams within the same edit as a direct document replacement.
// Writer::retire verifies both target index keys before publication.
inline void preserveStreams(const Inspector& fs,Record& item,Record& victim,bool document) {
    // The target's validated marker dies with that record. touch() determines
    // whether the replacement qualifies independently, using its final name.
    const auto stamp=finderStamp(fs,victim);
    if(std::none_of(victim.attrs.begin(),victim.attrs.end(),[stamp](const auto& a){
        return named(a) && &a!=stamp;
    }))return;
    check(plain(item) && plain(victim) && item.links()==1 &&
          securityDescriptor(fs,item)==securityDescriptor(fs,victim),
          ENOTSUP,"cannot preserve Windows named streams during replacement");
    checkStreams(fs,victim,document);
    checkStreams(fs,item,document);
    for(auto name:{zone,macStream}) {
        auto original=victim.find(dataType,name);
        if(!original)continue;
        if(auto own=item.find(dataType,name)){
            // The application already copied this stream. Keep the draft's
            // allocation only after checking every byte, including the last.
            check(own->size()==original->size() && fs.get(*own,limit)==fs.get(*original,limit),
                  ENOTSUP,"conflicting Windows named streams during replacement");
        }else{
            // Record::insert assigns a fresh instance ID. The original runs
            // now belong to item, so retire() must not release them.
            item.insert(*original);
            victim.erase(dataType,name);
        }
    }
}
} // namespace db::download
