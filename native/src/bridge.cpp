// SPDX-License-Identifier: MIT
#include "db_bridge.h"
#include "channel.hpp"
#include "ledger.hpp"
#include "writer.hpp"
#include <atomic>
#ifdef DISKBRIDGE_METADATA_LAB
#include "appledouble.hpp"
#endif

using namespace db;
namespace {
constexpr U64 limit=1024*1024;
void require(bool condition) { check(condition,EINVAL,"invalid argument"); }
void status(int error) { if(error)fail(error>0?error:EIO,"device request failed"); }
void stringOut(char* dest,size_t capacity,std::string_view s) {
    require(dest);
    check(s.size()<capacity && s.find('\0')==s.npos,ENAMETOOLONG,"invalid output string");
    std::memcpy(dest,s.data(),s.size());
    dest[s.size()]=0;
}
std::string_view plain(const char* str) {
    require(str);
    auto n=strnlen(str,1024);
    check(n && n<1024,EINVAL,"invalid name length");
    return {str,n};
}

class Resource final:public Media {
    DBDevice io;
    void aligned(U64 pos,Out dest) {
        while(!dest.empty()){
            auto n=std::min<U64>(limit,dest.size());
            status(io.read(io.context,pos,dest.data(),n));
            readBytes.fetch_add(n,std::memory_order_relaxed);
            readOps.fetch_add(1,std::memory_order_relaxed);
            dest=dest.subspan(n);pos+=n;
        }
    }
public:
    std::atomic<U64> readBytes{},writeBytes{},readOps{},writeOps{};
    explicit Resource(const DBDevice& config):io(config) {
        require(io.read && io.sector>=512 && io.sector<=4096 && std::has_single_bit(io.sector) &&
            io.capacity && io.capacity<=INT64_MAX && !(io.capacity%io.sector));
    }
    U64 capacity()const override{return io.capacity;}
    void read(U64 pos,Out dest)override {
        check(within(capacity(),pos,dest.size()),EIO,"device read overflow");
        if(dest.empty())return;
        if(!((pos|dest.size())%io.sector)){aligned(pos,dest);return;}
        // Bounce at most the two boundary sectors. No read-modify-write is
        // allowed here, even when a caller asks for an unaligned range.
        Page boundary;
        if(auto offset=pos%io.sector){
            aligned(pos-offset,Out(boundary).first(io.sector));
            auto count=std::min<U64>(dest.size(),io.sector-offset);
            copyIn(dest,0,slice(boundary,offset,count));
            dest=dest.subspan(count);pos+=count;
        }
        auto bulk=dest.size()-dest.size()%io.sector;
        if(bulk){aligned(pos,dest.first(bulk));pos+=bulk;dest=dest.subspan(bulk);}
        if(!dest.empty()){
            aligned(pos,Out(boundary).first(io.sector));
            copyIn(dest,0,View(boundary).first(dest.size()));
        }
    }
    void write(U64 pos,View b)override {
        check(io.write && io.flush,EROFS,"missing write authorization");
        check(!((pos|b.size())%io.sector) && within(capacity(),pos,b.size()),EIO,"invalid write range");
        while(!b.empty()){
            auto n=std::min<U64>(limit,b.size());
            status(io.write(io.context,pos,b.data(),n));
            writeBytes.fetch_add(n,std::memory_order_relaxed);
            writeOps.fetch_add(1,std::memory_order_relaxed);
            pos+=n;b=b.subspan(n);
        }
    }
    void sync()override{
        check(io.flush,EROFS,"no synchronization support");
        status(io.flush(io.context));
    }
    std::string token(){
        auto boot=get(0,512);
        auto layout=Geometry::from(boot,io.capacity);
        check(layout.sector>=io.sector,ENOTSUP,"logical sector mismatch");
        boot.resize(520);put64(boot,512,capacity());
        auto hash=digest(boot);
        constexpr std::string_view alphabet="0123456789abcdef";
        std::string s;
        for(auto b:hash){s.push_back(alphabet[b>>4]);s.push_back(alphabet[b&15]);}
        return s;
    }
};

FileChanges convert(const DBUpdates* u){
    if(!u)return {};
    return {u->size,u->birth,u->modified,u->changed,u->accessed,u->hidden};
}
U64 available(const Inspector& fs) {
    auto map=fs.get(fs.slot(6).need(dataType),64*1024*1024);
    auto n=fs.g.blocks;
    check(map.size()>=ceilDiv(n,8),EIO,"short volume bitmap");
    U64 count=0;
    for(U64 i=0;i<n/8;++i)count+=unsigned(8-std::popcount(map[i]));
    for(U64 i=n-n%8;i<n;++i)count+=!bit(map,i);
    return count;
}
} // namespace

struct DBVolume {
    Resource medium;
    Channel pipe;
    std::unique_ptr<Ledger> ledger;
    std::unique_ptr<Writer> writer;
    std::unique_ptr<Inspector> reader;
    std::string writerIdentity;
    bool labelAttempted=false;
    U64 root=0,free=0;
    std::optional<Record> recent;
#ifdef DISKBRIDGE_METADATA_LAB
    std::optional<AppleDouble> metadata;
    // NFS looks up the parent after each LOOKUP. Keep one decoded stream
    // independently of the record cache, keyed by the full NTFS reference.
    std::optional<AppleDouble::Projection> recentCompanion;
    const AppleDouble::Projection& projection(U64 ref) {
        usable();
        auto owner=AppleDouble::owner(ref);
        if(!recentCompanion || recentCompanion->owner!=owner){
            const auto& record=fetch(owner);
            auto item=AppleDouble::load(fs(),record);
            check(item.has_value(),ESTALE,"AppleDouble no longer present");
            recentCompanion=AppleDouble::Projection{owner,describe(record).parent,std::move(*item)};
        }
        return *recentCompanion;
    }
#endif
    DBMetrics counters{};
    const char* error="";
    bool started=false,done=false,recovered=false;
    bool stopped()const{return pipe.failed() || (writer && (writer->failed() || (started && !writer->active())));}
    const Inspector& fs()const{return writer?writer->fs():*reader;}
    explicit DBVolume(const DBDevice& dev,const char* ident,const char* folder,unsigned workers):
#if defined(DISKBRIDGE_QUEUE_TRIAL) || defined(DISKBRIDGE_DIRECT_IO)
        medium(dev),pipe(medium,workers,true) {
#else
        medium(dev),pipe(medium,workers) {
#endif
        check(ident && medium.token()==ident,ESTALE,"device identity changed");
        if(folder){
            check(dev.write && dev.flush,EROFS,"read only resource");
            writerIdentity=ident;
            ledger=std::make_unique<Ledger>(folder,pipe);
            auto result=ledger->recover();
            recovered=result.adoptDirty || result.rolledBack;
            writer=std::make_unique<Writer>(pipe,*ledger);
            root=writer->root();
            if(result.adoptDirty){started=true;writer->start();}
        }else{
            reader=std::make_unique<Inspector>(pipe);
            root=reader->slot(5).reference();
            free=available(*reader);
        }
        check(fs().open(root).directory(),EIO,"invalid root");
    }
    void usable()const{check(!done && !stopped(),EIO,"inactive filesystem");}
    void publicRef(U64 ref)const {
        check(ref==root || refIndex(ref)>=24,EPERM,"protected NTFS metadata");
    }
    Writer& edit(){
        usable();
        check(bool(writer),EROFS,"volume is read-only");
#ifdef DISKBRIDGE_METADATA_LAB
        recentCompanion.reset();
#endif
        recent.reset();
        if(!started){started=true;writer->start();}
        return *writer;
    }
    const Record& fetch(U64 ref){
        usable();publicRef(ref);
        if(!recent || recent->reference()!=ref)recent=fs().open(ref);
        return *recent;
    }
    DBEntry describe(const Record& r,U64 container=0)const{
        auto ref=r.reference();
        publicRef(ref);
        auto& info=r.need(si).value;
        U64 parent=container;
        if(ref==root)parent=root;
        else if(!parent){
            for(auto& a:r.attrs)if(a.type==filename && read8(a.value,65)!=2) {
                parent=read64(a.value,0);break;
            }
        }
        auto data=r.find(dataType);
        U64 length=0,allocated=0;
        if(!r.directory() && data){length=data->size();allocated=data->space();}
#ifdef DISKBRIDGE_METADATA_LAB
        if(metadata)ref=metadata->visible(ref);
#endif
        return {ref,parent,length,allocated,read64(info,0),read64(info,8),read64(info,16),read64(info,24),
                read32(info,32),r.dosPair()?1u:r.links(),r.directory()};
    }
};
#ifdef DISKBRIDGE_METADATA_LAB
void enableImageMetadata(DBVolume* v){v->metadata.emplace();}
#endif
namespace {
template<class Op> int route(DBVolume* volume,Op&& perform)noexcept {
    if(!volume)return EINVAL;
    try {perform();return 0;}
    catch(const Fault& e){volume->error=e.why;return e.number;}
    catch(const std::bad_alloc&){volume->error="allocation failed";return ENOMEM;}
    catch(...){volume->error="unexpected boundary failure";return EIO;}
}
template<class Op> int initial(Op&& perform)noexcept {
    try {perform();return 0;}
    catch(const Fault& e){return e.number;}
    catch(const std::bad_alloc&){return ENOMEM;}
    catch(...){return EIO;}
}
std::string fileName(const Entry& entry){
    auto s=encode(entry.name());
    check(!s.empty() && s.size()<1024 && s!="." && s!=".." && s.find('/')==s.npos &&
          s.find('\0')==s.npos,EIO,"invalid directory component");
    return s;
}
} // namespace

extern "C" {
int db_identify(const DBDevice* io,char* key,size_t keySize,char* label,size_t labelSize) {
    return initial([&]{
        require(io);
        Resource dev(*io);
        stringOut(key,keySize,dev.token());
        std::string name="NTFS";
        try {
            Inspector reader(dev);
            auto text=encode(reader.label);
            if(!text.empty() && text!="." && text!=".." && text.find_first_of("/:\r\n")==text.npos &&
                text.find('\0')==text.npos)name=text;
        }catch(const Fault&){}
        stringOut(label,labelSize,name);
    });
}
int db_mount(const DBDevice* io,const char* key,const char* folder,unsigned workers,DBVolume** volume){
    if(!volume || !io)return EINVAL;
    *volume=nullptr;
    return initial([&]{*volume=new DBVolume(*io,key,folder,workers);});
}
void db_drop(DBVolume* volume){delete volume;}
int db_finish(DBVolume* v){
    return route(v,[&]{
        if(v->done)return;
        v->usable();
        v->pipe.drain();
#ifdef DISKBRIDGE_METADATA_LAB
        if(v->metadata){
            v->recent.reset();
            v->recentCompanion.reset();
            if(v->started)v->metadata->pack(*v->writer);
        }
#endif
        if(v->started)v->writer->finish();
        v->done=true;
    });
}
int db_sync(DBVolume* v){
    return route(v,[&]{
        v->usable();
        if(v->started)v->writer->sync();
    });
}
int db_label(DBVolume* v,char* label,size_t size){
    return route(v,[&]{
        v->usable();
        stringOut(label,size,encode(v->fs().label));
    });
}
int db_check_label(const char* desired){
    return initial([&]{checkLabel(decode(plain(desired)));});
}
int db_rename_closed(DBVolume* v,const char* expected,const char* desired){
    return route(v,[&]{
        check(v->writer && v->ledger,EROFS,"writable handle required");
        check(v->done && !v->labelAttempted,EBUSY,"finish required before rename");
        require(expected);
        auto before=*expected?decode(plain(expected)):std::u16string{};
        auto after=decode(plain(desired));
        checkLabel(after);
        check(v->fs().label==before && v->medium.token()==v->writerIdentity,ESTALE,"volume changed");
        if(before==after)return;
        v->labelAttempted=true;
        v->pipe.drain();
        v->ledger->beginClean();
        // Fresh audit against the same descriptor under the same lease.
        // The closed file API remains closed throughout, even on failure.
        v->writer=std::make_unique<Writer>(v->pipe,*v->ledger);
        v->writer->renameVolume(before,after);
        Inspector verified(v->medium);
        check(verified.label==after && !verified.dirty() && v->medium.token()==v->writerIdentity,
              EIO,"volume label verification failed");
        (void)audit(verified);
    });
}
#ifdef DISKBRIDGE_QUEUE_TRIAL
int db_trial_queue(DBVolume* v,unsigned workers,size_t bytes){
    return db_trial_queue_mode(v,workers,bytes,0);
}
int db_trial_queue_mode(DBVolume* v,unsigned workers,size_t bytes,int alignStreams){
    return route(v,[&]{
        v->usable();
        check(v->writer && v->started && !v->writer->pending(),EBUSY,"commit required");
        check(alignStreams==0 || alignStreams==1,EINVAL,"invalid trial alignment");
        v->pipe.trialQueue(workers,bytes,alignStreams==1);
    });
}
#endif
int db_review(const DBDevice* io,const char* expected,const char* folder){
    return initial([&]{
        require(io && expected && folder && !io->write && !io->flush);
        Resource device(*io);
        check(device.token()==expected,ESTALE,"unexpected volume identity");
        check(Ledger::review(folder,device),ENOENT,"no interrupted transaction");
    });
}
int db_readable(DBVolume* v){
    return route(v,[&]{
        v->usable();
        (void)v->fs().directory(v->fs().open(v->root));
    });
}
int db_preflight(DBVolume* v){
    return route(v,[&]{
        v->usable();
        if(!v->writer)(void)audit(v->fs());
    });
}
int db_state(DBVolume* v,DBState* result) {
    return route(v,[&]{
        require(result);
        auto& fs=v->fs();
        *result={v->root,fs.g.blocks,v->writer?v->writer->freeCount():v->free,fs.g.cluster,fs.g.serial,
            fs.flags,v->writer && !v->done && !v->stopped(),v->started && !v->done,v->stopped() || v->done,v->recovered,v->writer && v->writer->pending()};
    });
}
int db_metrics(DBVolume* v,DBMetrics* result){
    return route(v,[&]{
        require(result);
        auto p=v->pipe.metrics();
        auto& c=v->counters;
        *result={p.directBytes,p.speculative,p.hits,p.misses,p.retries,p.streamed,p.stored,p.writes,p.barriers,p.waitNanos,
          c.readBytes,c.writeBytes,c.readRequests,c.writeRequests,v->medium.readBytes.load(),v->medium.writeBytes.load(),
          v->medium.readOps.load(),v->medium.writeOps.load()};
    });
}
const char* db_detail(const DBVolume* v){return v?v->error:"missing volume";}

int db_stat(DBVolume* v,U64 ref,DBEntry* out) {
    return route(v,[&]{
        require(out);
#ifdef DISKBRIDGE_METADATA_LAB
        if(v->metadata){
            ref=v->metadata->physical(ref);
            if(AppleDouble::synthetic(ref)){
                *out=v->projection(ref).describe();
                return;
            }
        }
#endif
        *out=v->describe(v->fetch(ref));
    });
}
int db_lookup(DBVolume* v,U64 parent,const char* name,DBEntry* out,char* actual,size_t capacity){
    return route(v,[&]{
        require(out);
#ifdef DISKBRIDGE_METADATA_LAB
        Entry entry;
        if(v->metadata && plain(name).starts_with("._")){
            const auto& folder=v->fetch(parent);
            auto result=AppleDouble::lookup(v->fs(),folder,v->fs().directory(folder),decode(plain(name)));
            if(result.projected){
                stringOut(actual,capacity,result.label);
                *out=result.projected->describe();
                v->recentCompanion=std::move(result.projected);
                return;
            }
            check(result.physical.ref!=0,ENOENT,"name absent");
            entry=std::move(result.physical);
        }else entry=v->fs().lookup(v->fetch(parent),decode(plain(name)));
#else
        auto entry=v->fs().lookup(v->fetch(parent),decode(plain(name)));
#endif
        auto label=fileName(entry);
        auto& item=v->fetch(entry.ref);
        check(v->fs().belongs(item,parent,entry.name()),EIO,"unconfirmed parent entry");
        *out=v->describe(item,parent);
        stringOut(actual,capacity,label);
    });
}
int db_list(DBVolume* v,U64 parent,U64 start,int dots,int details,void* ctx,DBVisit fn){
    return route(v,[&]{
        require(fn);
        auto& folder=v->fetch(parent);
        auto entries=v->fs().directory(folder);
        auto self=v->describe(folder);
        U64 index=0;
        auto emit=[&](const char* text,const DBEntry& attrs){
            ++index;
            return index<=start || !fn(ctx,text,&attrs,index);
        };
        if(dots) {
            if(!emit(".",self))return;
            if(!emit("..",self.parent==parent?self:v->describe(v->fetch(self.parent))))return;
        }
        for(auto& e:entries) {
            if(!e.user())continue;
#ifdef DISKBRIDGE_METADATA_LAB
            if(v->metadata && details){
                // Reserve the even cookie for the companion. A resumed page
                // after the ordinary item can still start with its metadata.
                if(index+2<=start){index+=2;continue;}
                auto label=fileName(e);
                const auto& r=v->fetch(e.ref);
                check(v->fs().belongs(r,parent,e.name()),EIO,"stale index entry");
                auto projected=AppleDouble::project(v->fs(),r,entries,parent,e.name());
                if(!emit(label.c_str(),v->describe(r,parent)))return;
                if(!projected)++index;
                else if(!emit(("._"+label).c_str(),*projected))return;
                continue;
            }
#endif
            if(index<start){++index;continue;}
            auto name=fileName(e);
            DBEntry entry{};
            if(details) {
                auto& r=v->fetch(e.ref);
                check(v->fs().belongs(r,parent,e.name()),EIO,"stale index entry");
                entry=v->describe(r,parent);
            }else{
                entry.ref=e.ref;entry.directory=e.directory();entry.parent=parent;
            }
            if(!emit(name.c_str(),entry))return;
        }
        check(start<=index,EINVAL,"invalid directory cursor");
    });
}
int db_read(DBVolume* v,U64 ref,U64 offset,uint8_t* dest,size_t length,size_t* count) {
    return route(v,[&]{
        require((dest || !length) && count);
        *count=0;
#ifdef DISKBRIDGE_METADATA_LAB
        if(v->metadata){
            ref=v->metadata->physical(ref);
            if(AppleDouble::synthetic(ref)){
                const auto& item=v->projection(ref).companion;
                if(offset<item.data.size()){
                    *count=std::min(length,item.data.size()-size_t(offset));
                    copyIn(Out(dest,length),0,slice(item.data,offset,*count));
                }
                v->counters.readBytes+=*count;++v->counters.readRequests;
                return;
            }
        }
#endif
        *count=v->fs().readFile(v->fetch(ref),offset,Out(dest,length));
        v->counters.readBytes+=*count;++v->counters.readRequests;
    });
}
int db_write(DBVolume* v,U64 ref,U64 offset,const uint8_t* src,size_t length) {
    return route(v,[&]{
        require(src || !length);
        v->publicRef(ref);
#ifdef DISKBRIDGE_METADATA_LAB
        if(v->metadata && AppleDouble::synthetic(ref))ref=v->metadata->writable(v->edit(),ref);
#endif
        v->edit().write(ref,offset,View(src,length));
#ifdef DISKBRIDGE_METADATA_LAB
        if(v->metadata)v->metadata->written(ref,offset,View(src,length));
#endif
        v->counters.writeBytes+=length;++v->counters.writeRequests;
    });
}
int db_create(DBVolume* v,U64 parent,const char* name,int directory,const DBUpdates* update,DBEntry* result) {
    return route(v,[&]{
        require(result);
        v->publicRef(parent);
#ifdef DISKBRIDGE_METADATA_LAB
        auto title=decode(plain(name));
        U64 document=0;
        const bool companion=v->metadata && title.starts_with(u"._");
        const bool inEdit=companion && v->started;
        // Fail a collision with a projection on an idle volume without
        // setting the dirty bit. Active writers check in create() itself.
        if(companion && !inEdit){
            const auto& folder=v->fetch(parent);
            auto probe=AppleDouble::lookup(v->fs(),folder,v->fs().directory(folder),title);
            check(!probe.projected,EEXIST,"Mac metadata exists");
            document=probe.document;
        }
        auto ref=v->edit().create(parent,title,directory!=0,convert(update),inEdit?&document:nullptr);
        if(document && !directory)v->metadata->created(ref,parent,document);
#else
        auto ref=v->edit().create(parent,decode(plain(name)),directory!=0,convert(update));
#endif
        *result=v->describe(v->fetch(ref),parent);
    });
}
int db_update(DBVolume* v,U64 ref,const DBUpdates* update,DBEntry* result) {
#ifdef DISKBRIDGE_METADATA_LAB
    // A client may replay the mode it just read. It is already checked by
    // the transport and carries no NTFS edits. Keep this a read-only lookup.
    if(v && v->metadata && v->writer && AppleDouble::synthetic(ref) && update &&
       update->size==UINT64_MAX && update->birth==UINT64_MAX && update->modified==UINT64_MAX &&
       update->changed==UINT64_MAX && update->accessed==UINT64_MAX && !update->hidden)
        return db_stat(v,ref,result);
#endif
    return route(v,[&]{
        require(update && result);
        v->publicRef(ref);
#ifdef DISKBRIDGE_METADATA_LAB
        if(v->metadata && AppleDouble::synthetic(ref))ref=v->metadata->writable(v->edit(),ref);
#endif
        v->edit().update(ref,convert(update));
        *result=v->describe(v->fetch(ref));
    });
}
int db_remove(DBVolume* v,U64 parent,const char* name,U64 ref){
    return route(v,[&]{
        v->publicRef(ref);v->publicRef(parent);
#ifdef DISKBRIDGE_METADATA_LAB
        if(v->metadata)ref=v->metadata->writable(v->edit(),ref,true);
#endif
        v->edit().remove(parent,decode(plain(name)),ref);
#ifdef DISKBRIDGE_METADATA_LAB
        if(v->metadata)v->metadata->retired(ref);
#endif
    });
}
int db_rename(DBVolume* v,U64 from,const char* oldName,U64 ref,U64 to,const char* newName,U64 replacement){
    return route(v,[&]{
        v->publicRef(from);v->publicRef(ref);v->publicRef(to);
        if(replacement)v->publicRef(replacement);
#ifdef DISKBRIDGE_METADATA_LAB
        if(v->metadata){
            ref=v->metadata->writable(v->edit(),ref,true);
            if(replacement)replacement=v->metadata->writable(v->edit(),replacement,true);
        }
#endif
        v->edit().move(from,decode(plain(oldName)),ref,to,decode(plain(newName)),replacement);
#ifdef DISKBRIDGE_METADATA_LAB
        if(v->metadata){
            if(replacement && replacement!=ref)v->metadata->retired(replacement);
            v->metadata->moved(ref,to);
        }
#endif
    });
}
int db_properties(DBVolume* v,U64 ref,const char* name,void* ctx,DBProperty callback) {
    return route(v,[&]{
        require(callback);
        auto attributes=xattrs(v->fs(),v->fetch(ref));
        if(name) {
            auto it=attributes.find(std::string(plain(name)));
            check(it!=attributes.end(),ENOATTR,"attribute not present");
            auto& [key,data]=*it;
            (void)callback(ctx,key.c_str(),data.data(),data.size());
        }else{
            for(auto& [key,data]:attributes)
                if(callback(ctx,key.c_str(),data.data(),data.size()))break;
        }
    });
}
int db_set_property(DBVolume* v,U64 ref,const char* name,const uint8_t* src,size_t length,unsigned policy){
    return route(v,[&]{
        require((src || !length) && policy<=3);
        check(length<=8*1024*1024,E2BIG,"extended attribute too large");
        v->publicRef(ref);
        std::optional<Bytes> bytes;
        if(policy!=3)bytes=length?copyOf(View(src,length)):Bytes{};
        else require(!length);
        v->edit().setXattr(ref,plain(name),std::move(bytes),policy==3?0:policy);
    });
}
} // extern "C"
