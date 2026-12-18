#pragma once
#include "stage.hpp"
#include "check.hpp"
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
namespace db {
struct Image:Media {
    int fd;
    U64 length;
    explicit Image(const char* path):fd(open(path,O_RDONLY|O_NOFOLLOW|O_CLOEXEC)),length(0) {
        struct stat st{};
        CHECK(fd>=0 && fstat(fd,&st)==0 && S_ISREG(st.st_mode) && st.st_size>=0);
        length=U64(st.st_size);
    }
    Image(const Image&)=delete;
    ~Image(){close(fd);}
    U64 capacity() const override {return length;}
    void read(U64 offset,Out dest) override {
        CHECK(within(length,offset,dest.size()));
        CHECK(pread(fd,dest.data(),dest.size(),off_t(offset))==ssize_t(dest.size()));
    }
};
struct RAMChanges:Media {
    Media& base;
    std::map<U64,Page> diff;
    explicit RAMChanges(Media& b):base(b){}
    void reset(){diff.clear();}
    U64 capacity()const override{return base.capacity();}
    void read(U64 at,Out target) override{
        CHECK(within(capacity(),at,target.size()));
        while(!target.empty()) {
            auto offset=at%pageBytes, n=std::min(pageBytes-offset,U64(target.size()));
            auto p=diff.find(at-offset);
            if(p!=diff.end())copyIn(target,0,slice(p->second,offset,n));
            else base.read(at,target.first(n));
            target=target.subspan(n);at+=n;
        }
    }
    void write(U64 at,View input) override {
        CHECK(within(capacity(),at,input.size()));
        while(!input.empty()){
            auto offset=at%pageBytes,n=std::min(pageBytes-offset,U64(input.size()));
            auto [p,added]=diff.try_emplace(at-offset);
            if(added)base.read(at-offset,p->second);
            copyIn(p->second,offset,input.first(n));
            at+=n;input=input.subspan(n);
        }
    }
    void sync() override {}
};
struct Observer final:Witness {
    unsigned saves=0,completions=0;
    void prepare(const Pages&,const Receipts&,const Releases&) override {++saves;}
    void confirm() override {++completions;}
};
} // namespace db
