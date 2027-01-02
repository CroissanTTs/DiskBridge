// SPDX-License-Identifier: MIT
#include "writer.hpp"
#include "download_origin.hpp"
#include <set>
namespace db {
namespace {
auto matchKey(std::vector<Entry>& entries,std::u16string_view name,U64 ref) {
    auto found=std::find_if(entries.begin(),entries.end(),[&](auto& e){
        return e.ref==ref && e.name()==name && e.user();
    });
    check(found!=entries.end(),ESTALE,"directory entry changed");
    return found;
}

constexpr U64 attrLimit=8*1024*1024;
void validKey(std::string_view key) {
    check(!key.empty() && key.size()<=255 && key.find('\0')==std::string_view::npos,EINVAL,"invalid attribute name");
    (void)decode(key);
    for(auto reserved:{"com.apple.system.Security","com.apple.decmpfs","com.apple.fscompression"})
        check(key!=reserved,ENOTSUP,"protected system attribute");
}

Bytes pack(const Properties& attrs) {
    Bytes bytes(8);
    copyText(bytes,0,"DBXA");
    put16(bytes,4,1);put16(bytes,6,attrs.size());
    for(auto& [key,value]:attrs) {
        validKey(key);
        auto at=bytes.size();
        check(key.size()+value.size()+at+6<=attrLimit,E2BIG,"extended attributes limit");
        bytes.resize(at+6+key.size()+value.size());
        put16(bytes,at,key.size());put32(bytes,at+2,value.size());
        copyText(bytes,at+6,key);
        copyIn(bytes,at+6+key.size(),value);
    }
    return bytes;
}
}

Properties xattrs(const Inspector& fs,const Record& r) {
    auto stream=r.find(dataType,macStream);
    if(!stream)return {};
    auto blob=fs.get(*stream,attrLimit);
    check(has(blob,0,"DBXA") && read16(blob,4)==1,EIO,"unknown Mac metadata stream");
    Properties result;
    U64 at=8;
    for(unsigned i=0;i<read16(blob,6);++i) {
        auto size=read16(blob,at);
        auto len=read32(blob,at+2);
        auto name=slice(blob,at+6,size);
        std::string key(name.begin(),name.end());
        validKey(key);
        at+=6u+size;
        check(result.emplace(key,copyOf(slice(blob,at,len))).second,EIO,"duplicate xattr");
        at+=len;
    }
    check(blob.size()==at,EIO,"trailing xattr data");
    return result;
}

void Writer::setXattr(U64 ref,std::string_view key,std::optional<Bytes> bytes,unsigned policy) {
    validKey(key);
    check(policy<=2,EINVAL,"unknown extended attribute policy");
    if(bytes)check(bytes->size()<=attrLimit,E2BIG,"extended attribute size");
    edit([&]{
        auto item=view.open(ref);
        if(item.directory())directory(item);else regular(item);
        for(auto& a:item.attrs)if(a.type==dataType && a.name!=macStream)
            check(view.compare(a.name,macStream)!=0,ENOTSUP,"reserved data stream exists");
        auto attrs=xattrs(view,item);
        auto name=std::string(key);
        if(policy==1)check(!attrs.contains(name),EEXIST,"attribute present");
        if(policy==2 || !bytes)check(attrs.contains(name),ENOATTR,"attribute missing");
        if(bytes)attrs[name]=std::move(*bytes);else attrs.erase(name);
        if(attrs.empty()){
            pool.give(item.need(dataType,macStream).runs);
            item.erase(dataType,macStream);
        }else{
            auto blob=pack(attrs);
            if(!item.find(dataType,macStream))item.insert(newResident(dataType,macStream,{}));
            auto& stream=item.need(dataType,macStream);
            bool resident=false;
            if(!stream.external && blob.size()<512) {
                stream.setValue(blob);
                try{(void)item.wire(view.g);resident=true;}
                catch(const Fault& e){if(e.number!=ENOSPC)throw;}
            }
            if(!resident){
                resizeMapping(pool,view.g,stream,blob.size(),blob.size());
                mappedWrite(tx,view.g,stream,0,blob);
            }
        }
        touch(item,Touch::xattr);
        save(item);
    });
}
void Writer::apply(Record& item,const FileChanges& changes) {
    if(!item.directory() && changes.size!=UINT64_MAX && item.need(dataType).size()!=changes.size)
        changeData(item,0,{},changes.size);
    std::array<U64,4> times{changes.birth,changes.modified,changes.changed,changes.accessed};
    check(changes.hidden<=2,EINVAL,"invalid hidden attribute");
    auto value=item.need(si).value;
    unsigned mask=2u;
    if(changes.hidden){
        check(item.reference()!=rootID,EPERM,"cannot hide mount point");
        if(item.directory() && item.links()!=1)verifyPair(item);
        unsigned old=read32(value,32);
        unsigned flags=(old&~2u)|(changes.hidden==1?2u:0u);
        if(changes.hidden==2 && finderStamp(view,item)){
            // Never leave an unmarked SYSTEM file behind on explicit unhide.
            item.erase(dataType,finderStream);
            flags&=~4u;
            mask|=4u;
        }
        if(flags!=old){
            put32(value,32,flags);
            if(times[2]==UINT64_MAX)times[2]=fileTimeNow();
        }
    }
    if(std::all_of(times.begin(),times.end(),[](U64 t){return t==UINT64_MAX;}))return;
    for(size_t i=0;i<times.size();++i)if(times[i]!=UINT64_MAX)put64(value,i*8,times[i]);
    auto& a=item.need(si);
    a.setValue(std::move(value));
    if(item.reference()!=rootID && (!item.directory() || item.links()==1 || changes.hidden)) {
        for(auto& name:item.attrs)if(name.type==filename){
            auto data=name.value;
            copyIn(data,8,slice(a.value,0,32));
            if(changes.hidden)put32(data,56,(read32(data,56)&~mask)|(read32(a.value,32)&mask));
            name.setValue(std::move(data));
        }
        updateParent(item);
    }
    save(item);
}
void Writer::update(U64 ref,const FileChanges& attrs) {
    edit([&]{
        auto item=view.open(ref);
        if(item.directory())directory(item);else regular(item);
        apply(item,attrs);
    });
}
void Writer::setTimes(U64 ref,U64 birth,U64 modified,U64 changed,U64 accessed) {
    update(ref,{UINT64_MAX,birth,modified,changed,accessed});
}
void Writer::retire(Record& item,Record* replacement,bool document) {
    check(item.index>=32 && (!item.directory() || item.links()==1) && !item.base(),EPERM,"unsupported deletion");
    if(item.directory()) {
        directory(item);
        check(view.directory(item).empty(),ENOTEMPTY,"directory not empty");
    }else regular(item);
    // Validate the target before interpreting or moving any named streams.
    if(replacement)download::preserveStreams(view,*replacement,item,document);
    if(item.find(objectId)){
        auto updated=releaseObjectId(view,tx,pool,item);
        save(updated);
    }
    for(auto& a:item.attrs) {
        check((a.type==objectId && a.name.empty() && !a.external) || a.type==si || a.type==filename || a.type==security || a.type==dataType ||
              (item.directory() && (a.type==indexRoot || a.type==indexStore || a.type==bitmap)),
              ENOTSUP,"cannot remove an indexed system attribute");
        check(!a.flags,ENOTSUP,"special attributes");
        pool.give(a.runs);
    }
    auto seq=refSerial(item.reference());
    auto vacant=Record::fresh(view.g,item.index,seq==65535?1:seq+1,false);
    put16(vacant.prefix,18,0);put16(vacant.prefix,22,0);
    put16(vacant.prefix,48,read16(item.prefix,read16(item.prefix,4)));
    save(vacant);
    slotBit(item.index,SlotChange::release);
}
void Writer::remove(U64 parent,std::u16string_view name,U64 ref) {
    edit([&]{
        hints={};
        auto folder=view.open(parent);
        directory(folder);
        auto entries=view.directory(folder);
        matchKey(entries,name,ref);
        auto r=view.open(ref);
        check(view.belongs(r,parent,name),ESTALE,"stale parent link");
        retire(r);
        check(std::erase_if(entries,[&](auto& e){return e.ref==ref;})==r.links(),
              EIO,"inconsistent deletion keys");
        writeTree(view,tx,pool,folder,entries);
        touch(folder);save(folder);
    });
}

void Writer::move(U64 parent,std::u16string_view oldName,U64 ref,U64 destination,
                  std::u16string_view newName,U64 replace) {
    checkName(newName);
    edit([&]{
        hints={};
        auto oldDir=view.open(parent);
        directory(oldDir);
        auto from=view.directory(oldDir);
        matchKey(from,oldName,ref);
        auto item=view.open(ref);
        check((!item.directory() || item.links()==1) && item.index>=32 && view.belongs(item,parent,oldName),ESTALE,"source changed");
        if(item.directory()) {
            directory(item);
            U64 walk=destination;
            std::set<U64> seen;
            while(walk!=rootID) {
                check(walk!=ref,EINVAL,"directory cycle");
                check(seen.insert(walk).second && seen.size()<=4096,EIO,"invalid parent chain");
                auto dir=view.open(walk);
                directory(dir);
                walk=read64(dir.need(filename).value,0);
            }
        } else regular(item);
        if(parent==destination && oldName==newName && (!replace || replace==ref))return;
        check(std::erase_if(from,[&](auto& e){return e.ref==ref;})==item.links(),
              EIO,"inconsistent source keys");
        // An old DOS alias belongs to the former name, not the new one.
        if(item.links()==2){
            std::erase_if(item.attrs,[](auto& a){return a.type==filename && read8(a.value,65)==2;});
            put16(item.prefix,18,1);
        }
        std::optional<std::u16string> retainedAlias;
        bool sameParent=parent==destination;
        auto toDir=sameParent?oldDir:view.open(destination);
        directory(toDir);
        auto to=sameParent?from:view.directory(toDir);
        auto it=std::find_if(to.begin(),to.end(),[&](const Entry& e){return view.compare(e.name(),newName)==0;});
        if(it!=to.end()) {
            check(replace,EEXIST,"target exists");
            check(it->user() && it->ref==replace && replace!=ref,ESTALE,"replacement changed");
            auto victim=view.open(replace);
            check(view.belongs(victim,destination,it->name()),ESTALE,"target parent mismatch");
            check(item.directory()==victim.directory(),victim.directory()?EISDIR:ENOTDIR,"target type differs");
            retire(victim,&item,!oldName.starts_with(u"._") && !newName.starts_with(u"._"));
            if(victim.links()==2) {
                auto paired=std::find_if(to.begin(),to.end(),[&](auto& e){
                    return e.ref==replace && e.space()==2;
                });
                check(paired!=to.end(),EIO,"replacement alias missing");
                retainedAlias=paired->name();
            }
            check(std::erase_if(to,[&](auto& e){return e.ref==replace;})==victim.links(),
                  EIO,"inconsistent replacement keys");
        } else check(!replace || (sameParent && replace==ref),ESTALE,"target disappeared");
        auto& name=item.need(filename);
        auto key=name.value;
        key.resize(66+newName.size()*2);
        put64(key,0,destination);
        put8(key,64,newName.size());put8(key,65,1);putName(key,66,newName);
        name.setValue(std::move(key));
        // Atomic save: keep the target's short alias with the new contents.
        if(retainedAlias) {
            auto dos=name.value;
            dos.resize(66+2*retainedAlias->size());
            put8(dos,64,retainedAlias->size());put8(dos,65,2);putName(dos,66,*retainedAlias);
            item.insert(newResident(filename,{},std::move(dos)));
            put16(item.prefix,18,2);
        }
        touch(item,Touch::rename);
        save(item);
        for(auto& a:item.attrs)if(a.type==filename)to.push_back({ref,a.value});
        if(!sameParent) {
            writeTree(view,tx,pool,oldDir,from);
            touch(oldDir);save(oldDir);
        }
        writeTree(view,tx,pool,toDir,to);
        touch(toDir);save(toDir);
        hints={};
    });
}
} // namespace db
