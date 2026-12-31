// SPDX-License-Identifier: MIT
#include "appledouble.hpp"
#include "download_origin.hpp"
#include <set>
#include <zlib.h>

namespace db {
namespace {
constexpr std::string_view magic="DBADv001";
constexpr std::string_view tag="com.apple.metadata:_kMDItemUserTags";
constexpr U64 header=44,checksum=12,infoLength=48;
constexpr unsigned hiddenArchive=0x22;

bool eligibleName(std::u16string_view name) {
    return !name.empty() && name.size()<=253 && name.front()!=u'.' && name.front()!=u'$';
}
using download::named;
using download::origin;
using download::plain;
// The index is sorted using the volume's own case table. Do not let a
// differently cased physical name or a DOS alias become a second projection.
const Entry* lower(const Inspector& fs,const std::vector<Entry>& entries,std::u16string_view name) {
    auto it=std::lower_bound(entries.begin(),entries.end(),name,[&](const Entry& e,auto n){
        return fs.compare(e.name(),n)<0;
    });
    return it!=entries.end() && !fs.compare(it->name(),name) ? &*it : nullptr;
}
bool unique(const Inspector& fs,const std::vector<Entry>& entries,const Entry* entry) {
    if(!entry)return false;
    return entry+1==entries.data()+entries.size() || fs.compare(entry->name(),(entry+1)->name())!=0;
}
bool recognizedInfo(View info) {
    return info.size()==infoLength && read32(info,32)==hiddenArchive &&
           std::all_of(info.begin()+36,info.end(),[](auto byte){return byte==0;});
}
// Flags, name length and the NUL-terminated name of the only allowed key.
constexpr auto tagField=[]{
    std::array<uint8_t,tag.size()+4> field{};
    field[2]=tag.size()+1;
    std::copy(tag.begin(),tag.end(),field.begin()+3);
    return field;
}();
}

// Deliberately narrower than build 62's hidden-attribute rule. Only accept
// complete Mac OS X two-entry layouts with an empty ATTR table or one Finder
// tag attribute. Never move quarantine, provenance, permissions or unknown
// attributes out of the namespace used by a Mac without this adapter.
bool AppleDouble::supported(View b) {
    if(b.size()<120 || b.size()>limit || !has(b,8,"Mac OS X        ") || !has(b,84,"ATTR"))return false;
    auto word=[&](U64 at){return (U64(b[at])<<8)|b[at+1];};
    auto number=[&](U64 at){return (word(at)<<16)|word(at+2);};
    if(number(0)!=0x51607 || number(4)!=0x20000 || word(24)!=2 || number(26)!=9 ||
       number(30)!=50 || number(38)!=2)return false;
    auto fork=number(42),start=number(96),len=number(100),count=word(118);
    if(fork!=50+number(34) || fork+number(46)!=b.size() || number(92)!=fork ||
       start<120 || !within(fork,start,len) || word(116) || count>1)return false;
    if(!count)return len==0;
    return up(128+tagField.size(),4)<=start && number(120)==start && number(124)==len &&
           same(b.subspan(128,tagField.size()),tagField) && len>=40 && has(b,start,"bplist00");
}

DBEntry AppleDouble::Companion::describe(U64 ref,U64 parent) const {
    return {id(ref),parent,data.size(),data.size(),read64(info,0),read64(info,8),
            read64(info,16),read64(info,24),hiddenArchive,1,0};
}

// The lab uses the system zlib so common tags can reside in the existing
// file record. Never compress file contents. The digest detects corruption,
// it cannot establish who wrote the stream.
Bytes AppleDouble::Companion::encode() const {
    check(recognizedInfo(info) && supported(data),EINVAL,"not Mac metadata");
    Bytes plain=info;
    plain.insert(plain.end(),data.begin(),data.end());
    auto bytes=compressBound(plain.size());
    Bytes b(header+bytes);
    auto status=compress2(b.data()+header,&bytes,plain.data(),plain.size(),5);
    check(status==Z_OK,status==Z_MEM_ERROR?ENOMEM:EIO,"metadata compression failed");
    b.resize(header+bytes);
    copyText(b,0,magic);
    put32(b,8,data.size());
    copyIn(b,checksum,digest(b));
    return b;
}
std::optional<AppleDouble::Companion> AppleDouble::Companion::parse(Bytes b) {
    if(b.size()<=header || b.size()>header+limit || !has(b,0,magic))return {};
    U64 size=read32(b,8);
    if(size<120 || size>limit)return {};
    auto expected=copyOf(slice(b,checksum,32));
    copyIn(b,checksum,Digest{});
    if(!same(digest(b),expected))return {};
    Bytes plain(infoLength+size);
    uLong output=plain.size(),input=b.size()-header;
    auto status=uncompress2(plain.data(),&output,b.data()+header,&input);
    check(status!=Z_MEM_ERROR,ENOMEM,"metadata decompression failed");
    if(status!=Z_OK || input!=b.size()-header || output!=plain.size())return {};
    auto info=View(plain).first(infoLength),data=View(plain).subspan(infoLength);
    if(!recognizedInfo(info) || !supported(data))return {};
    return Companion{copyOf(info),copyOf(data)};
}

U64 AppleDouble::physical(U64 ref) const {
    if(synthetic(ref))if(auto it=aliases.find(ref);it!=aliases.end())return it->second;
    return ref;
}
U64 AppleDouble::visible(U64 ref) const {
    if(!synthetic(ref))if(auto it=aliases.find(ref);it!=aliases.end())return it->second;
    return ref;
}

std::optional<AppleDouble::Companion> AppleDouble::load(const Inspector& fs,const Record& r) {
    auto a=r.find(dataType,stream);
    if(!a || !plain(r) || a->flags || a->lowest || a->size()>header+limit ||
       (a->external && a->valid!=a->size()))return {};
    for(const auto& attr:r.attrs)if(attr.type==dataType && &attr!=a &&
        fs.compare(attr.name,stream)==0)return {};
    return Companion::parse(fs.get(*a,header+limit));
}

std::optional<DBEntry> AppleDouble::project(const Inspector& fs,const Record& r,
    const std::vector<Entry>& entries,U64 parent,std::u16string_view name) {
    if(!r.find(dataType,stream) || !eligibleName(name))return {};
    auto base=lower(fs,entries,name);
    if(!unique(fs,entries,base) || base->ref!=r.reference() || !base->user() ||
       lower(fs,entries,u"._"+std::u16string(name)))return {};
    auto ad=load(fs,r);
    if(!ad)return {};
    return ad->describe(r.reference(),parent);
}

AppleDouble::Lookup AppleDouble::lookup(const Inspector& fs,const Record& folder,
                                       const std::vector<Entry>& entries,std::u16string_view name) {
    Lookup result;
    if(auto real=lower(fs,entries,name)){
        // Reuse this scan for an ordinary hit. Let the standard lookup
        // resolve ambiguous case variants and short-name collisions.
        if(real->user() && unique(fs,entries,real))result.physical=*real;
        else result.physical=fs.lookup(folder,name);
        return result;
    }
    if(!name.starts_with(u"._") || !eligibleName(name.substr(2)))return {};
    auto base=lower(fs,entries,name.substr(2));
    if(!unique(fs,entries,base) || !base->user() || base->directory())return {};
    auto file=fs.open(base->ref);
    auto title=base->name();
    if(!fs.belongs(file,folder.reference(),title))return {};
    if(title==name.substr(2))result.document=base->ref;
    if(auto ad=load(fs,file)){
        result.label="._"+encode(title);
        result.projected=Projection{file.reference(),folder.reference(),std::move(*ad)};
    }
    return result;
}
void AppleDouble::created(U64 ref,U64 parent,U64 document) noexcept {
    if(!document || candidates.size()>=budget)return;
    // Tracking is optional. File creation has already succeeded and must
    // not be reported as failed just because we cannot queue a candidate.
    try{candidates.emplace(ref,Candidate{parent,document});}
    catch(const std::bad_alloc&){}
}

// A negative hint only. Once the Mac writes a table we cannot move, keep
// this companion portable for the whole session, even after a later edit.
// Use only bytes already accepted by the writer. A fragmented table that
// cannot be classified here still gets the full on-disk check in pack().
void AppleDouble::written(U64 ref,U64 offset,View bytes) noexcept {
    constexpr U64 end=128+tagField.size();
    if(offset>=end || candidates.empty())return;
    const auto stop=offset+std::min<U64>(bytes.size(),end-offset);
    if(stop<=116)return;
    auto pos=candidates.find(ref);
    if(pos==candidates.end())return;
    auto& seen=pos->second;
    // Flags and count are big-endian. Any nonzero high byte is unsupported.
    for(U64 at=std::max<U64>(offset,116);at<std::min<U64>(120,stop);++at){
        auto byte=bytes[at-offset];
        if(!byte)continue;
        if(at!=119 || byte!=1){
            candidates.erase(pos);
            return;
        }
        seen.hasAttribute=true;
    }
    // Count and key may arrive out of order. Never retain their contents.
    const auto begin=std::max<U64>(offset,128);
    if(begin<stop && !same(bytes.subspan(begin-offset,stop-begin),
                          View(tagField).subspan(begin-128,stop-begin)))seen.otherAttribute=true;
    if(seen.hasAttribute && seen.otherAttribute)candidates.erase(pos);
}

void AppleDouble::retired(U64 ref) {
    candidates.erase(ref);
    if(auto it=aliases.find(ref);it!=aliases.end()){
        aliases.erase(it->second);
        aliases.erase(it);
    }
}
void AppleDouble::moved(U64 ref,U64 parent) {
    if(auto it=candidates.find(ref);it!=candidates.end())it->second.parent=parent;
}

// XNU can rename the main file and its AppleDouble file with two independent
// operations. Before either name changes, restore the original pair in one
// edit. An already issued handle stays usable even after a directory move.
U64 AppleDouble::writable(Writer& w,U64 ref,bool namespaceChange) {
    const auto real=physical(ref);
    if(real!=ref || (!synthetic(ref) && !namespaceChange))return real;
    auto& fs=w.view;
    auto main=owner(ref);
    auto file=fs.open(main);
    auto ad=load(fs,file);
    if(!ad){
        check(!synthetic(ref),ESTALE,"AppleDouble no longer present");
        return ref;
    }
    check(aliases.size()/2<budget,ENOSPC,"too many materialized handles");
    auto virt=id(main);
    U64 restored=0;
    try {
        w.edit([&]{
            w.hints={};
            w.regular(file);
            auto link=std::find_if(file.attrs.begin(),file.attrs.end(),[](const auto& a){
                return a.type==filename && read8(a.value,65)!=2;
            });
            check(link!=file.attrs.end(),ESTALE,"unlinked document");
            auto& key=link->value;
            auto parent=read64(key,0);
            auto title=readName(key,66,read8(key,64));
            check(eligibleName(title),ENOTSUP,"unsupported Mac file name");
            auto name=u"._"+title;
            checkName(name);
            auto folder=fs.open(parent);
            w.directory(folder);
            auto entries=fs.directory(folder);
            auto base=lower(fs,entries,title);
            check(unique(fs,entries,base) && base->ref==main && base->user() && base->name()==title,
                  ESTALE,"stale owner entry");
            check(!lower(fs,entries,name),EEXIST,"a physical companion already exists");
            check(securityDescriptor(fs,file)==inheritBasicRights(securityDescriptor(fs,folder),false),
                  EACCES,"permission change requires review");
            auto side=w.reserve(false);
            restored=side.reference();
            Bytes child(66+name.size()*2);
            put64(child,0,parent);
            copyIn(child,8,View(ad->info).first(32));
            put32(child,56,hiddenArchive);
            put8(child,64,name.size());put8(child,65,1);putName(child,66,name);
            side.insert(newResident(si,{},ad->info));
            side.insert(newResident(filename,{},child));
            side.insert(newResident(dataType,{},{}));
            w.addSecurity(side,folder);
            auto& payload=side.need(dataType);
            bool fits=false;
            if(ad->data.size()<=384){
                payload.setValue(ad->data);
                try{(void)side.wire(fs.g);fits=true;}
                catch(const Fault& err){if(err.number!=ENOSPC)throw;}
            }
            if(!fits){
                resizeMapping(w.pool,fs.g,payload,ad->data.size(),ad->data.size());
                mappedWrite(w.tx,fs.g,payload,0,ad->data);
            }
            put64(child,40,payload.space());put64(child,48,payload.size());
            side.need(filename).setValue(child);
            w.save(side);
            check(fs.get(fs.open(restored).need(dataType),limit)==ad->data,
                  EIO,"companion readback failed");
            entries.push_back({restored,std::move(child)});
            writeTree(fs,w.tx,w.pool,folder,entries);
            w.save(folder);
            w.pool.give(file.need(dataType,stream).runs);
            file.erase(dataType,stream);
            w.save(file);
            check(!aliases.contains(virt) && !aliases.contains(restored),ESTALE,"handle still issued");
            aliases.emplace(virt,restored);
            aliases.emplace(restored,virt);
            created(restored,parent,main);
        });
    }catch(...){
        if(restored && physical(virt)==restored){
            aliases.erase(virt);aliases.erase(restored);
            candidates.erase(restored);
        }
        throw;
    }
    return synthetic(ref)?restored:main;
}

// Only consider references created by this image session, after all client
// writes have been made durable. Every directory batch is one rollback unit.
void AppleDouble::pack(Writer& w) {
    if(candidates.empty())return;
    w.sync();
    std::map<U64,std::vector<U64>> groups;
    for(auto [ref,candidate]:candidates)groups[candidate.parent].push_back(ref);
    for(auto& [parent,refs]:groups){
        for(size_t begin=0;begin<refs.size();begin+=64){
            auto last=std::min(refs.size(),begin+64);
            try {
                w.edit([&]{
                    w.hints={};
                    auto& fs=w.view;
                    auto dir=fs.open(parent);
                    w.directory(dir);
                    auto entries=fs.directory(dir);
                    std::set<U64> drop;
                    auto inherited=inheritBasicRights(securityDescriptor(fs,dir),false);
                    for(const auto& e:entries) {
                        if(!e.user() || e.directory() || !std::binary_search(
                            refs.data()+begin,refs.data()+last,e.ref))continue;
                        auto name=e.name();
                        if(!name.starts_with(u"._") || !eligibleName(name.substr(2)) ||
                           !unique(fs,entries,lower(fs,entries,name)))continue;
                        auto base=lower(fs,entries,name.substr(2));
                        if(!unique(fs,entries,base) || !base->user() || base->directory() ||
                           base->ref==e.ref || base->name()!=name.substr(2) ||
                           base->ref!=candidates.at(e.ref).document)continue;
                        auto file=fs.open(base->ref),side=fs.open(e.ref);
                        if(!plain(file) || !plain(side) || side.links()!=1 || file.links()!=1 ||
                           !fs.belongs(file,parent,base->name()) || !fs.belongs(side,parent,name) ||
                           !recognizedInfo(side.need(si).value) || (read32(file.need(si).value,32)&0x4e05u) ||
                           !side.find(security) || side.attrs.size()!=4 ||
                           securityDescriptor(fs,side)!=inherited ||
                           securityDescriptor(fs,file)!=inherited)continue;
                        // A captured Windows origin can coexist unchanged.
                        // Never overwrite an unknown or differently cased stream.
                        auto marker=std::find_if(file.attrs.begin(),file.attrs.end(),named);
                        if(marker!=file.attrs.end() && (!origin(*marker) ||
                           std::any_of(marker+1,file.attrs.end(),named)))continue;
                        const auto& a=side.need(dataType);
                        if(a.size()>limit || (a.external && a.valid!=a.size()))continue;
                        auto raw=fs.get(a,limit);
                        if(!supported(raw))continue;
                        w.regular(file);
                        w.regular(side);
                        auto packed=Companion{side.need(si).value,std::move(raw)}.encode();
                        if(packed.size()>header+limit)continue;
                        auto restored=Companion::parse(packed);
                        check(restored && restored->info==side.need(si).value &&
                              restored->data==fs.get(a,limit),EIO,"metadata packing mismatch");
                        file.insert(newResident(dataType,stream,{}));
                        auto& attr=file.need(dataType,stream);
                        auto room=[&]{
                            try{return read32(file.wire(fs.g),24)+128<=fs.g.record;}
                            catch(const Fault& err){if(err.number!=ENOSPC)throw;return false;}
                        };
                        if(packed.size()<=512)attr.setValue(packed);
                        if(attr.value.empty() || !room()){
                            // Never consume more data clusters than the original file.
                            if(up(packed.size(),fs.g.cluster)>a.space())continue;
                            attr.setValue({});
                            resizeMapping(w.pool,fs.g,attr,packed.size(),packed.size());
                            check(room(),ENOSPC,"insufficient space in owner record");
                            mappedWrite(w.tx,fs.g,attr,0,packed);
                        }
                        w.save(file);
                        auto checkBack=load(fs,fs.open(base->ref));
                        check(checkBack && checkBack->data==restored->data &&
                              checkBack->info==restored->info,EIO,"metadata readback failed");
                        w.retire(side);
                        drop.insert(e.ref);
                    }
                    if(drop.empty())return;
                    auto removed=std::erase_if(entries,[&](const Entry& e){return drop.contains(e.ref);});
                    check(removed==drop.size(),EIO,"ambiguous AppleDouble name");
                    writeTree(fs,w.tx,w.pool,dir,entries);
                    w.save(dir);
                });
            } catch(const Fault& error) {
                // Lack of space or unsupported layouts leave the complete,
                // hidden companion intact. Never suppress an I/O failure.
                if(!w.active() || (error.number!=ENOSPC && error.number!=EACCES &&
                   error.number!=ENOTSUP && error.number!=EOPNOTSUPP && error.number!=ESTALE))throw;
            }
        }
    }
    candidates.clear();
}
} // namespace db
