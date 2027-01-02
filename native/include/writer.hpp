// SPDX-License-Identifier: MIT
#pragma once
#include "tree.hpp"
#include <functional>

namespace db {
void checkName(std::u16string_view name);
void checkLabel(std::u16string_view label);
Bytes securityDescriptor(const Inspector&,const Record&);
Bytes inheritBasicRights(View sd,bool isDir);
U64 fileTimeNow();
inline constexpr auto macStream=u"DiskBridge.Mac.v1";
inline constexpr auto finderStream=u"DiskBridge.Finder.v1";
// A resident record-local marker. It must never follow an atomic replacement.
const Attribute* finderStamp(const Inspector&,const Record&);
using Properties=std::map<std::string,Bytes>;
Properties xattrs(const Inspector&,const Record&);
struct FileChanges {
    U64 size=UINT64_MAX,birth=UINT64_MAX,modified=UINT64_MAX,changed=UINT64_MAX,accessed=UINT64_MAX;
    unsigned hidden=0; // 0 unchanged, 1 set, 2 clear
};
class Writer {
#ifdef DISKBRIDGE_METADATA_LAB
    friend class AppleDouble;
#endif
    Witness& journal;
    Stage tx;
    Inspector view;
    Pool pool;
    U64 rootID;
    struct KeyHint {
        U64 parent=0,child=0,page=hole,offset=0;
        std::optional<Attribute> mapping;
    };
    std::array<KeyHint,2> hints{};
    struct {U64 ref=0,offset=0,run=0;} writeStream;
    bool live=false;
    bool closed=false;
    void retire(Record&,Record* replacement=nullptr,bool document=false);
    void changeFlag(bool dirty);
    void edit(const std::function<void()>& action);
    bool coalesce(Record&);
    void save(Record&,bool growing=false);
    enum class SlotChange { release, reuse, extend };
    void slotBit(U64 number,SlotChange change);
    Record reserve(bool folder);
    void addSecurity(Record& child,const Record& parent);
    void updateParent(Record& child);
    void updateKey(const Record&,View,KeyHint&);
    void verifyPair(const Record&);
    enum class Touch { content, rename, xattr };
    void touch(Record& item,Touch reason=Touch::content,View writtenPrefix={});
    void regular(const Record&);
    void directory(const Record&) const;
    void apply(Record&,const FileChanges&);
    bool redirect(Record&,U64 offset,View bytes);
    void changeData(Record& item,U64 offset,View bytes,U64 size);
public:
    explicit Writer(Media&,Witness&);
    const Inspector& fs() const {return view;}
    U64 root() const {return rootID;}
    U64 freeCount() const {return pool.count();}
    bool active() const {return live && !closed && !tx.failed();}
    bool pending() const {return tx.changed();}
    bool failed() const {return tx.failed();}
    void start();
    void finish();
    void renameVolume(std::u16string_view expected,std::u16string_view desired);
    void sync();
#ifdef DISKBRIDGE_METADATA_LAB
    U64 create(U64 parent,std::u16string_view name,bool folder,const FileChanges& attrs={},
               U64* companionOwner=nullptr);
#else
    U64 create(U64 parent,std::u16string_view name,bool folder,const FileChanges& attrs={});
#endif
    void write(U64 ref,U64 offset,View bytes);
    void resize(U64 ref,U64 bytes);
    void move(U64 parent,std::u16string_view from,U64 ref,U64 destination,std::u16string_view to,U64 replacement);
    void remove(U64 parent,std::u16string_view name,U64 ref);
    void update(U64 ref,const FileChanges& attrs);
    void setTimes(U64 ref,U64 birth,U64 modified,U64 changed,U64 accessed);
    void setXattr(U64 ref,std::string_view key,std::optional<Bytes> value,unsigned policy);
};
} // namespace db
