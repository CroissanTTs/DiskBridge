// SPDX-License-Identifier: MIT
#include "writer.hpp"
#ifdef DISKBRIDGE_METADATA_LAB
#include "appledouble.hpp"
#endif
namespace db {
namespace {
constexpr std::u16string_view storeName=u".DS_Store", storeSidecar=u"._.DS_Store";
bool finderStore(std::u16string_view name) {
    return name==storeName || name==storeSidecar;
}

U64 big32(View bytes,unsigned at) {
    return U64(bytes[at])<<24 | U64(bytes[at+1])<<16 | U64(bytes[at+2])<<8 | bytes[at+3];
}

// AppleDouble v2 (RFC 1740, appendices A and B). Only inspect the header and
// standard entry descriptors. A dot-underscore name or file size alone tells
// us nothing about whether the file holds Mac metadata.
bool appleDouble(const Inspector& fs,const Attribute& data,View prefix) {
    constexpr unsigned header=26,descriptor=12,maxEntries=14; // Standard IDs 2..15.
    const auto size=data.size();
    if(size<header+descriptor || (data.external && data.valid<size))return false;
    std::array<std::uint8_t,header+descriptor*maxEntries> buf;
    const auto wanted=std::min<U64>(buf.size(),size);
    if(prefix.size()<wanted){
        // Split writes and renames need the current transactional view.
        fs.range(data,0,Out(buf).first(wanted));
        prefix=View(buf).first(wanted);
    }
    auto be32=[&](unsigned at){return big32(prefix,at);};
    if(be32(0)!=0x00051607 || be32(4)!=0x00020000)return false;
    const unsigned count=unsigned(prefix[24])*256+prefix[25];
    const unsigned start=header+count*descriptor;
    if(!count || count>maxEntries || start>size)return false;
    unsigned seen=0;
    bool metadata=false;
    for(unsigned pos=header;pos<start;pos+=descriptor){
        const auto id=be32(pos),off=be32(pos+4),len=be32(pos+8);
        // A data fork (ID 1) belongs to AppleSingle, never to AppleDouble.
        if(id<2 || id>15 || id==7 || (seen&(1u<<id)))return false;
        seen|=1u<<id;
        if(off<start || !within(size,off,len) || (id==9 && len<32))return false;
        if(len && (id==2 || id==9))metadata=true;
        for(unsigned other=header;len && other<pos;other+=descriptor){
            const auto base=be32(other+4),bytes=be32(other+8);
            if(bytes && off<base+bytes && base<off+len)return false;
        }
    }
    return metadata;
}

// The Finder store starts with a Bud1 header and two copies of its allocator
// offset, relative to byte 4. A reserved name alone only earns legacy HIDDEN.
bool budStore(const Inspector& fs,const Attribute& data,View prefix) {
    std::array<std::uint8_t,20> header;
    if(data.size()<header.size() || (data.external && data.valid<data.size()))return false;
    if(prefix.size()<header.size()){
        fs.range(data,0,header);
        prefix=header;
    }
    const auto off=big32(prefix,8),length=big32(prefix,12);
    return big32(prefix,0)==1 && has(prefix,4,"Bud1") && off==big32(prefix,16) &&
           off>=32 && length && within(data.size()-4,off,length);
}

enum class FinderFile { other, reserved, metadata };
// Use the long name after any rename. Never interpret a DOS alias as metadata.
FinderFile finderFile(const Inspector& fs,const Record& file,View prefix={}) {
    for(const auto& a:file.attrs)if(a.type==filename && read8(a.value,65)!=2){
        const auto n=read8(a.value,64);
        if(n<3 || read16(a.value,66)!=u'.')break;
        if(n==storeName.size() && readName(a.value,66,n)==storeName)
            return budStore(fs,file.need(dataType),prefix)?FinderFile::metadata:FinderFile::reserved;
        if(read16(a.value,68)!=u'_')break;
        if(appleDouble(fs,file.need(dataType),prefix))return FinderFile::metadata;
        if(n==storeSidecar.size() && readName(a.value,66,n)==storeSidecar)return FinderFile::reserved;
        break;
    }
    return FinderFile::other;
}

// Do not promote a file with a foreign stream, including a case-only collision.
bool hasOtherStream(const Record& r,const Attribute* except=nullptr) {
    for(const auto& a:r.attrs)if(a.type==dataType && &a!=except && !a.name.empty() &&
                                a.name!=macStream)return true;
    return false;
}

// The caller has already checked the original record in regular(). A content
// change, truncation or rename may have made this an ordinary file again.
unsigned finderFlags(const Inspector& fs,Record& file,unsigned flags,View prefix) {
    auto kind=finderFile(fs,file,prefix);
    if(flags&4u){
        const auto& stamp=file.need(dataType,finderStream);
        if(kind==FinderFile::metadata){
            // A longer name or a transferred stream can consume the last
            // space in this record. Never evict user metadata for a marker.
            if(!hasOtherStream(file,&stamp)){
                try{(void)file.wire(fs.g);return flags;}
                catch(const Fault& f){if(f.number!=ENOSPC)throw;}
            }
            file.erase(dataType,finderStream);
            return flags&~4u;
        }
        flags=(flags&~6u)|read8(stamp.value,5);
        file.erase(dataType,finderStream);
    }
    if(kind==FinderFile::other)return flags;
#ifndef DISKBRIDGE_METADATA_LAB
    // The packing-only lab uses its original four-attribute fixture. Production
    // keeps real metadata files, with a small resident marker or HIDDEN only.
    if(kind==FinderFile::metadata && !hasOtherStream(file)){
        Bytes stamp(24);
        copyText(stamp,0,"DBFM");stamp[4]=1;stamp[5]=flags&2u;
        put64(stamp,8,fs.g.serial);put64(stamp,16,file.reference());
        auto trial=file;
        try{
            trial.insert(newResident(dataType,finderStream,std::move(stamp)));
            (void)trial.wire(fs.g);
            file=std::move(trial);
            return flags|6u;
        }catch(const Fault& f){if(f.number!=ENOSPC)throw;}
    }
#endif
    return flags|2u;
}
}

const Attribute* finderStamp(const Inspector& fs,const Record& file) {
    if(file.directory() || (read32(file.need(si).value,32)&6u)!=6u)return nullptr;
    auto stamp=file.find(dataType,finderStream);
    if(!stamp || stamp->external || stamp->flags || stamp->residentFlags || stamp->lowest ||
       stamp->value.size()!=24 || hasOtherStream(file,stamp))return nullptr;
    const auto& b=stamp->value;
    if(!has(b,0,"DBFM") || b[4]!=1 || (b[5]&~2u) || read16(b,6) ||
       read64(b,8)!=fs.g.serial || read64(b,16)!=file.reference())return nullptr;
    for(const auto& a:file.attrs)if(a.type==filename && (read32(a.value,56)&6u)!=6u)return nullptr;
    return stamp;
}

Writer::Writer(Media& disk,Witness& log):journal(log),tx(disk,log),view(tx),pool(tx,view,audit(view,log.ownsDirty())),
    rootID(view.slot(5).reference()) {}

void Writer::edit(const std::function<void()>& action) {
    check(active(),EROFS,"no writable session");
    if(tx.due())sync();
    auto mft=view.mft;
    tx.start();
    pool.begin();
    try {
        action();
        tx.accept();
        pool.accept();
    } catch(...) {
        hints={};writeStream={};
        pool.cancel();
        tx.cancel();
        view.mft=std::move(mft);
        throw;
    }
}
void Writer::sync() {
    check(active(),EIO,"inactive writer");
    hints={};writeStream={};
    tx.flush();
    pool.releaseCommitted();
}
void Writer::start() {
    check(!live && !closed,EBUSY,"session already used");
    live=true;
    try {if(!view.dirty())changeFlag(true);}catch(...){closed=true;throw;}
}
void Writer::finish() {
    check(active(),EIO,"unfinished writer");
    sync();
    try {
        journal.verifyCommitted();
        changeFlag(false);
        journal.complete();
    } catch(...) {closed=true;throw;}
    closed=true;
}
void Writer::changeFlag(bool dirty) {
    edit([&]{
        auto volume=view.slot(3);
        auto& a=volume.need(volumeInfo);
        Bytes body=a.value;
        check(read16(body,10)==view.flags && view.dirty()!=dirty && view.recognizedState(),EROFS,"unexpected volume state");
        put16(body,10,view.flags^1u);
        a.setValue(std::move(body));
        save(volume);
    });
    sync();
    view.flags^=1u;
}
// Separate transaction after the file-serving writer verified its data.
// Try serialization before marking the volume dirty, including when the
// original has no $VOLUME_NAME attribute. Re-read the record after start()
// so the dirty bit and the latest update sequence are preserved.
void Writer::renameVolume(std::u16string_view expected,std::u16string_view desired) {
    check(!live && !closed && !view.dirty() && !pending(),EBUSY,"clean volume required");
    checkLabel(desired);
    check(expected==view.label,ESTALE,"volume label changed");
    if(expected==desired)return;
    std::u16string next(desired);
    auto changed=[&]{
        auto item=view.slot(3);
        check(item.live() && !item.base() && !item.directory() && !item.find(attrList),
              ENOTSUP,"unsupported volume record");
        auto& info=item.need(volumeInfo);
        check(!info.external && !info.flags && read16(info.value,10)==view.flags,ESTALE,"volume flags changed");
        auto* name=item.find(volumeLabel);
        for(auto& a:item.attrs){
            check((a.type!=volumeLabel || &a==name) && (a.type!=volumeInfo || &a==&info),
                  ENOTSUP,"ambiguous volume record");
        }
        Bytes data(next.size()*2);
        putName(data,0,next);
        if(name){
            check(!name->external && !name->flags && name->size()==expected.size()*2 &&
                  readName(name->value,0,expected.size())==expected,ESTALE,"unexpected old label");
            name->setValue(std::move(data));
        }else{
            check(expected.empty(),ESTALE,"missing label");
            item.insert(newResident(volumeLabel,{},std::move(data)));
        }
        return item;
    };
    (void)changed().wire(view.g);
    start();
    edit([&]{auto item=changed();save(item);});
    sync();
    view.label.swap(next);
    finish();
}
// Project builds and disk images can grow many files in lockstep. When a
// new run would overflow an otherwise valid, single-record file, coalesce a
// bounded group of adjacent virtual extents. Never rewrite a whole large file
// or allocate an attribute list. Before publication, the old extents still
// belong to the previous version and cannot be reused in this transaction.
bool Writer::coalesce(Record& item) {
    auto& stream=item.need(dataType);
    const auto& runs=stream.runs;
    const auto& g=view.g;
    if(!stream.external || stream.flags || stream.lowest || runs.size()<2)return false;
    constexpr U64 budget=16*1024*1024;
    size_t begin=0,stop=0,left=0;
    U64 total=0,best=0;
    for(size_t i=0;i<runs.size();++i) {
        if(!runs[i].count || runs[i].lcn==hole)return false;
        total=add(total,runs[i].count);
        while(total>budget/g.cluster)total-=runs[left++].count;
        const auto count=i+1-left;
        if(count>stop-begin || (count==stop-begin && total<best)){
            begin=left;stop=i+1;best=total;
        }
    }
    if(stop-begin<2)return false;
    const auto first=runs[begin].vcn;
    auto location=pool.contiguous(best,add(runs.back().lcn,runs.back().count));
    if(!location)return false;
    Runs merged,retired;
    for(size_t i=0;i<runs.size();++i){
        if(i==begin)append(merged,{{first,*location,best}});
        if(i>=begin && i<stop)retired.push_back(runs[i]);
        else append(merged,{runs[i]});
    }
    Record trial=item;
    auto& next=trial.need(dataType);
    next.setRuns(std::move(merged),stream.logical,stream.valid,g.cluster);
    check(next.allocated==stream.allocated,EIO,"coalesced extent length");
    try{(void)trial.wire(g);}catch(const Fault& f){if(f.number==ENOSPC)return false;throw;}

    const U64 start=mul(first,g.cluster);
    const U64 visible=start<stream.valid?std::min(stream.valid-start,mul(best,g.cluster)):0;
    Bytes copy(up(visible,g.cluster));
    if(visible)view.range(stream,start,Out(copy).first(visible));
    const auto taken=pool.take(best,first,*location);
    check(taken.size()==1 && taken.front().lcn==*location,EIO,"coalesced allocation changed");
    if(visible)tx.fresh(mul(*location,g.cluster),copy);
    pool.give(retired);
    stream=std::move(next);
    return true;
}

void Writer::save(Record& r,bool growing) {
    for(auto& hint:hints)if(hint.mapping && refIndex(hint.parent)==r.index)hint.mapping.reset();
    auto& g=view.g;
    Bytes raw;
    for(;;){
        try {raw=r.wire(g);break;}
        catch(const Fault& e) {
            if(e.number!=ENOSPC || r.index<32)throw;
            // A formerly empty file can grow after its resident xattrs have
            // filled the record. Move only values whose representation can
            // change without invalidating the parent's cached file size.
            Attribute* candidate=nullptr;
            for(auto& a:r.attrs){
                if(a.external || a.flags || a.value.size()<=64)continue;
                if(a.type!=security && !(a.type==dataType && a.name==macStream))continue;
                if(!candidate || a.value.size()>candidate->value.size())candidate=&a;
            }
            if(!candidate){
                if(growing && coalesce(r)){growing=false;continue;}
                throw;
            }
            auto bytes=std::move(candidate->value);
            resizeMapping(pool,g,*candidate,bytes.size(),bytes.size());
            mappedWrite(tx,g,*candidate,0,bytes);
        }
    }
    auto at=mul(r.index,g.record);
    mappedWrite(tx,g,view.mft.need(dataType),at,raw);
    if(r.index<view.mirrorCount())tx.write(add(mul(g.mirror,g.cluster),at),raw);
    auto fixed=restore(raw,"FILE");
    r.prefix=copyOf(slice(fixed,0,r.prefix.size()));
}

void Writer::slotBit(U64 n,SlotChange change) {
    const bool set=change!=SlotChange::release;
    bool mftChanged=change==SlotChange::extend;
    check(n>=(set?64u:32u) && n<2097152,ENOSPC,"unsupported record count");
    auto& bitmapAttr=view.mft.need(bitmap);
    auto map=view.get(bitmapAttr,1024*1024);
    auto start=n/8;
    if(start>=map.size()) {
        check(set && bitmapAttr.external,EIO,"invalid MFT bitmap");
        mftChanged=true;
        auto before=map.size();
        map.resize(up(start+1,8));
        resizeMapping(pool,view.g,bitmapAttr,map.size(),map.size(),true);
        mappedWrite(tx,view.g,bitmapAttr,before,View(map).subspan(before));
    }
    check(bit(map,n)!=set,EIO,"inconsistent MFT bitmap");
    setBit(map,n,set);
    if(bitmapAttr.external)mappedWrite(tx,view.g,bitmapAttr,start,slice(map,start,1));
    else {
        bitmapAttr.setValue(std::move(map));
        mftChanged=true;
    }
    // Updating a bit in an existing nonresident bitmap changes its data
    // page only. Keep record zero and its mirror intact unless an attribute
    // or the MFT itself also changed.
    if(mftChanged)save(view.mft);
}

Record Writer::reserve(bool folder) {
    auto& g=view.g;
    auto& file=view.mft.need(dataType);
    auto map=view.get(view.mft.need(bitmap),1024*1024);
    auto current=file.valid/g.record;
    U64 n=64;
    for(;n<current && bit(map,n);++n){}
    if(n>=current) {
        U64 total=up(n+1,16);
        U64 size=mul(total,g.record);
        check(size<=2ULL*1024*1024*1024,ENOSPC,"MFT capacity");
        // Keep any already-reserved extents when extending valid data.
        if(size>file.allocated)resizeMapping(pool,g,file,size,size,true);
        else file.setRuns(file.runs,size,size,g.cluster);
        for(auto i=current;i<total;++i) {
            auto empty=Record::fresh(g,i,1,false);
            put16(empty.prefix,18,0);put16(empty.prefix,22,0);
            save(empty);
        }
    }
    Bytes previous(g.record);
    view.range(file,n*g.record,previous);
    // Windows can preallocate completely zero, unclaimed slots. Preserve
    // sequence numbers on deleted entries and reject damaged nonzero ones.
    auto r=Record::fresh(g,n,1,folder);
    if(std::any_of(previous.begin(),previous.end(),[](auto b){return b!=0;})) {
        auto old=Record::parse(g,previous,n);
        check(!old.live(),EIO,"cannot reuse live record");
        put16(r.prefix,16,std::max(1u,refSerial(old.reference())));
        put16(r.prefix,48,read16(old.prefix,read16(old.prefix,4)));
    }
    slotBit(n,n>=current?SlotChange::extend:SlotChange::reuse);
    return r;
}

void Writer::verifyPair(const Record& r) {
    check(r.dosPair(),ENOTSUP,"ambiguous file links");
    auto parent=read64(r.need(filename).value,0);
    // A namespace edit, failure or sync invalidates both hints. Each INDX
    // page is checked again against the exact name and reference on update.
    if(std::all_of(hints.begin(),hints.end(),[&](const auto& h){
        return h.child==r.reference() && h.parent==parent;
    }))return;
    auto dir=view.open(parent);
    directory(dir);
    auto entries=view.directory(dir);
    const Entry* keys[2]={};
    for(auto& e:entries)if(e.ref==r.reference()){
        check(e.space()==1 || e.space()==2,EIO,"unexpected additional filename");
        unsigned i=e.space()-1;
        check(!keys[i] && read64(e.key,0)==parent,EIO,"duplicate or misplaced filename");
        keys[i]=&e;
    }
    check(keys[0] && keys[1] && view.compare(keys[0]->name(),keys[1]->name())!=0,
          EIO,"missing or ambiguous short filename");
    for(auto& a:r.attrs)if(a.type==filename){
        unsigned i=read8(a.value,65)-1;
        auto& e=*keys[i];
        check(same(View(e.key).subspan(64),View(a.value).subspan(64)),EIO,"filename alias mismatch");
        hints[i]={parent,e.ref,e.page,e.offset,{}};
    }
}

void Writer::regular(const Record& r) {
    check(!r.directory(),EISDIR,"regular file required");
    check(r.index>=32 && r.live() && !r.find(reparse) && !r.find(attrList) &&
          r.flags()==1 && !r.need(dataType).flags,EOPNOTSUPP,"unsupported file for writing");
    if(r.links()!=1)verifyPair(r);
    else check(std::count_if(r.attrs.begin(),r.attrs.end(),[](const auto& a){return a.type==filename;})==1 &&
               read8(r.need(filename).value,65)!=2,ENOTSUP,"ambiguous file links");
    const auto flags=read32(r.need(si).value,32);
    check(!(flags&0x4e01u) && (!(flags&4u) ||
          (finderStamp(view,r) && finderFile(view,r)==FinderFile::metadata)),EACCES,"protected file");
}
void Writer::directory(const Record& r) const {
    check(r.directory(),ENOTDIR,"directory required");
    check((r.index>=32 || r.reference()==rootID) && r.live() && !r.find(reparse) && !r.find(attrList),
          EOPNOTSUPP,"unsupported directory for editing");
    if(r.index!=5)check(!(read32(r.need(si).value,32)&0x4e04u),EACCES,"protected directory");
}
void Writer::addSecurity(Record& child,const Record& parent) {
    auto bytes=inheritBasicRights(securityDescriptor(view,parent),child.directory());
    auto a=newResident(security,{},bytes);
    child.insert(std::move(a));
    try{(void)child.wire(view.g);}
    catch(const Fault& f){
        if(f.number!=ENOSPC)throw;
        auto& descriptor=child.need(security);
        resizeMapping(pool,view.g,descriptor,bytes.size(),bytes.size());
        mappedWrite(tx,view.g,descriptor,0,bytes);
    }
}

void Writer::touch(Record& item,Touch reason,View writtenPrefix) {
    auto info=item.need(si).value;
    auto now=fileTimeNow();
    put64(info,16,now);
    if(reason==Touch::content)put64(info,8,now);
    // Content writes and renames also publish the flags in the parent index.
    // A standalone extended attribute edit leaves that index untouched.
    if(!item.directory() && reason!=Touch::xattr){
        unsigned flags=read32(info,32);
        if(reason==Touch::content)flags|=32u;
        put32(info,32,finderFlags(view,item,flags,writtenPrefix));
    }
    auto& standard=item.need(si); // finderFlags may have inserted or removed a stream.
    standard.setValue(std::move(info));
    if(!item.directory())for(auto& attr:item.attrs)if(attr.type==filename){
        auto key=attr.value;
        const auto& data=item.need(dataType);
        copyIn(key,8,slice(standard.value,0,32));
        put64(key,40,data.space());put64(key,48,data.size());
        put32(key,56,read32(standard.value,32));
        attr.setValue(std::move(key));
    }
}
void Writer::updateParent(Record& child) {
    for(auto& a:child.attrs)if(a.type==filename)
        updateKey(child,a.value,hints[read8(a.value,65)==2?1:0]);
}
void Writer::updateKey(const Record& child,View key,KeyHint& hint) {
    const auto parentRef=read64(key,0);
    const bool located=hint.parent==parentRef && hint.child==child.reference();
    // A child data update cannot relocate its parent's external index. Keep
    // only the checked mapping for this batch. Always validate the INDX page,
    // child reference, exact key and namespace again before changing a byte.
    auto patch=[&](Out page){
        auto start=hint.offset;
        check(read64(page,start)==hint.child && read16(page,start+10)==key.size() &&
              !(read16(page,start+12)&2u),EIO,"directory key moved");
        auto stored=spanOut(page,start+16,key.size());
        check(read64(stored,0)==hint.parent && key.size()>=68 &&
              same(stored.subspan(64),View(key).subspan(64)),EIO,"directory key mismatch");
        copyIn(stored,8,slice(key,8,56));
    };
    if(!located || !hint.mapping) {
        auto parent=view.open(parentRef);
        directory(parent);
        if(!located) {
            auto entries=view.directory(parent);
            auto name=readName(key,66,read8(key,64));
            auto found=std::find_if(entries.begin(),entries.end(),[&](const auto& e){
                return e.ref==child.reference() && e.name()==name;
            });
            check(found!=entries.end(),EIO,"missing parent key");
            hint={parent.reference(),child.reference(),found->page,found->offset,{}};
        }
        if(hint.page==hole){
            auto& index=parent.need(indexRoot,directoryTree);
            auto bytes=index.value;
            patch(bytes);index.setValue(std::move(bytes));save(parent);
            return;
        }
        hint.mapping=parent.need(indexStore,directoryTree);
    }
    const auto& allocation=*hint.mapping;
    Bytes wire(view.g.index);
    view.range(allocation,hint.page,wire);
    auto page=restore(wire,"INDX");
    check(read64(page,16)==hint.page/view.indexUnit(),EIO,"mismatched directory page");
    patch(page);
    mappedWrite(tx,view.g,allocation,hint.page,protect(page));
}
#ifdef DISKBRIDGE_METADATA_LAB
U64 Writer::create(U64 parentRef,std::u16string_view name,bool folder,const FileChanges& attrs,
                   U64* companionOwner) {
    U64 document=0;
#else
U64 Writer::create(U64 parentRef,std::u16string_view name,bool folder,const FileChanges& attrs) {
#endif
    checkName(name);
    U64 created=0;
    edit([&]{
        hints={};
        auto parent=view.open(parentRef);
        directory(parent);
        auto entries=view.directory(parent);
        for(auto& e:entries)check(view.compare(e.name(),name)!=0,EEXIST,"name conflict");
#ifdef DISKBRIDGE_METADATA_LAB
        // The current transaction already has a checked, complete directory.
        // Resolve the owner here, before allocating or changing any keys.
        if(companionOwner){
            auto probe=AppleDouble::lookup(view,parent,entries,name);
            check(!probe.projected,EEXIST,"Mac metadata exists");
            document=probe.document;
        }
#endif
        auto item=reserve(folder);
        auto now=fileTimeNow();
        Bytes info(48),key(66+name.size()*2);
        for(U64 i=0;i<4;++i){put64(info,i*8,now);put64(key,8+i*8,now);}
        const bool hide=folder ? parentRef==rootID && name==u".fseventsd" : finderStore(name);
        const unsigned hidden=hide?2u:0u;
        put32(info,32,0x20u|hidden);
        put64(key,0,parentRef);
        put32(key,56,(folder?0x10000000u:0x20u)|hidden);
        put8(key,64,name.size());
        put8(key,65,1);
        putName(key,66,name);
        item.insert(newResident(si,{},std::move(info)));
        item.insert(newResident(filename,{},key));
        if(folder)item.insert(newResident(indexRoot,directoryTree,emptyTree(view)));
        else item.insert(newResident(dataType,{},{}));
        addSecurity(item,parent);
        save(item);
        created=item.reference();
        entries.push_back({created,std::move(key)});
        writeTree(view,tx,pool,parent,entries);
        touch(parent);save(parent);
        apply(item,attrs);
    });
#ifdef DISKBRIDGE_METADATA_LAB
    if(companionOwner)*companionOwner=document;
#endif
    return created;
}

void Writer::write(U64 ref,U64 offset,View bytes) {
    check(bytes.size()<=16*1024*1024,EFBIG,"one file operation exceeds limit");
    edit([&]{
        auto item=view.open(ref);
        regular(item);
        if(bytes.empty())return;
        auto size=std::max(item.need(dataType).size(),add(offset,bytes.size()));
        // Keep only a sequential hint, never user data. Isolated small
        // random edits stay in the page journal to bound fragmentation.
        const bool consecutive=writeStream.ref==ref && writeStream.offset==offset;
        auto span=consecutive?writeStream.run:0;
        bool stable=size==item.need(dataType).size();
        changeData(item,offset,bytes,size);
        if(stable)writeStream={ref,offset+bytes.size(),span+bytes.size()};
        else writeStream={};
    });
}
void Writer::resize(U64 ref,U64 bytes) {
    writeStream={};
    edit([&]{
        auto item=view.open(ref);
        regular(item);
        if(item.need(dataType).size()==bytes)return;
        changeData(item,0,{},bytes);
    });
}
// Replace the complete clusters inside an initialized range. The old
// mapping stays on the device through the payload barrier. The same journal
// frame commits the new runlist, both bitmap changes and parent keys.
bool Writer::redirect(Record& item,U64 offset,View input) {
    const auto& g=view.g;
    auto& data=item.need(dataType);
    bool linear=writeStream.ref==item.reference() && writeStream.offset==offset &&
        writeStream.run>=65536 && !(offset%g.cluster) && !(input.size()%g.cluster);
    U64 minimum=linear?g.cluster:65536;
    if(!data.external || data.lowest || input.size()<minimum ||
       !within(data.valid,offset,input.size()))return false;
    U64 first=ceilDiv(offset,g.cluster),end=(offset+input.size())/g.cluster;
    if(end<=first || (end-first)*g.cluster<minimum)return false;
    U64 count=end-first;
    check(!data.runs.empty() && data.runs.back().lcn!=hole,EIO,"invalid final data extent");
    const auto& last=data.runs.back();
    auto place=pool.contiguous(count,add(last.lcn,last.count));
    if(!place)return false;

    Runs next,old;
    for(auto r:data.runs){
        U64 stop=add(r.vcn,r.count);
        if(stop<=first || r.vcn>=end) {
            append(next,{r});continue;
        }
        check(r.lcn!=hole,EIO,"uninitialized source mapping");
        if(r.vcn<first)append(next,{{r.vcn,r.lcn,first-r.vcn}});
        if(r.vcn<=first)append(next,{{first,*place,count}});
        U64 start=std::max(r.vcn,first);
        append(old,{{start,r.lcn+(start-r.vcn),std::min(stop,end)-start}});
        if(stop>end)append(next,{{end,r.lcn+(end-r.vcn),stop-end}});
    }

    // Probe the exact record before touching the allocator. Never evict an
    // ACL or another attribute solely to optimize a fragmented overwrite.
    Record trial=item;
    auto& proposed=trial.need(dataType);
    proposed.setRuns(std::move(next),data.logical,data.valid,g.cluster);
    check(proposed.allocated==data.allocated && !old.empty(),EIO,"invalid replacement span");
    try {
        auto wire=trial.wire(g);
        // Random edits can spend every spare byte of the MFT record on
        // redirected runs. Leave room for later growth and metadata. A
        // rewrite that rejoins old fragments needs no extra reservation.
        if(proposed.runs.size()>data.runs.size() && proposed.runs.size()>4 &&
           g.record-read32(wire,24)<256)return false;
    }catch(const Fault& f){if(f.number==ENOSPC)return false;throw;}

    auto allocation=pool.take(count,first,*place);
    check(allocation.size()==1 && allocation.front().lcn==*place,EIO,"allocation probe changed");
    pool.give(old);
    data=std::move(proposed);
    U64 head=first*g.cluster-offset,length=count*g.cluster;
    // Keep edge clusters on the existing before/after path. Prior writes in
    // this transaction are visible there and their neighbours must survive.
    if(head)mappedWrite(tx,g,data,offset,input.first(head));
    if(head+length<input.size())mappedWrite(tx,g,data,end*g.cluster,input.subspan(head+length));
    tx.fresh(mul(*place,g.cluster),input.subspan(head,length));
    return true;
}

void Writer::changeData(Record& item,U64 offset,View input,U64 size) {
    auto& g=view.g;
    auto& a=item.need(dataType);
    auto publish=[&](bool growing=false){
        touch(item,Touch::content,offset==0?input:View{});
        save(item,growing);
        updateParent(item);
    };
    check(size<=mul(g.cluster,g.blocks) && size<=INT64_MAX,EFBIG,"unsupported file length");
    if(size<=384) {
        Bytes bytes(size);
        auto n=std::min(a.size(),size);
        view.range(a,0,Out(bytes).first(n));
        if(!input.empty())copyIn(bytes,offset,input);
        auto prev=a;
        a.setValue(std::move(bytes));
        bool fits=true;
        try{(void)item.wire(g);}catch(const Fault& f){if(f.number!=ENOSPC)throw;fits=false;}
        if(fits) {
            if(prev.external)pool.give(prev.runs);
            publish();return;
        }
        a=std::move(prev);
    }
    if(!input.empty() && size==a.size() && redirect(item,offset,input)){
        publish();return;
    }
    auto old=std::min(size,a.external?a.valid:a.size());
    auto visible=input.empty()?old:std::max(old,offset+input.size());
    auto resident=std::move(a.value);
    resizeMapping(pool,g,a,size,visible);
    if(!resident.empty())mappedWrite(tx,g,a,0,View(resident).first(old));
    const auto directFrom=up(old,g.cluster);
    auto writePart=[&](U64 pos,View bytes){
        while(!bytes.empty()) {
            auto piece=translate(g,a,pos);
            check(piece.physical!=hole,EIO,"invalid data run");
            U64 n=std::min(U64(bytes.size()),piece.length);
            // Only whole clusters beyond the old valid data length are safe
            // to send before publishing the new length. Preserve partial
            // neighbours and all initialized bytes through the undo log.
            if(pos>=directFrom && !(pos%g.cluster) && n>=g.cluster) {
                n-=n%g.cluster;
                tx.fresh(piece.physical,bytes.first(n));
            }else{
                U64 limit=pos<directFrom?directFrom-pos:g.cluster-pos%g.cluster;
                n=std::min(n,limit);
                tx.write(piece.physical,bytes.first(n));
            }
            pos+=n;bytes=bytes.subspan(n);
        }
    };
    if(!input.empty()){
        if(offset>old) {
            check(offset-old<=32*1024*1024,EFBIG,"write gap too large");
            Bytes zeros(std::min<U64>(1024*1024,offset-old));
            for(auto pos=old;pos<offset;) {
                auto count=std::min(offset-pos,U64(zeros.size()));
                writePart(pos,View(zeros).first(count));
                pos+=count;
            }
        }
        writePart(offset,input);
    }
    publish(true);
}
} // namespace db
