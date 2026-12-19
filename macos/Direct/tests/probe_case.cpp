// SPDX-License-Identifier: MIT
#include "check.hpp"
#if __has_include("Media.hpp")
#include "Media.hpp"
using namespace direct;
int main(int argc,char **argv){
    CHECK(getuid()!=0 && argc==2);
    OwnedFD fd(open(argv[1],O_RDONLY|O_NOFOLLOW|O_CLOEXEC));
    struct stat before{},after{};
    CHECK(fd.fd>=0 && !fstat(fd.fd,&before) && S_ISREG(before.st_mode) && before.st_size==(160LL<<30));
    auto bytes=uint64_t(before.st_size);
    Disc disk(fd.fd,bytes,512);
    auto ro=disk.callbacks(false);
    CHECK(ro.flush==nullptr && ro.write==nullptr);
    std::array<uint8_t,4096> page{};
    CHECK(ro.read(&disk,1,page.data(),512)==EIO);
    CHECK(ro.read(&disk,0,page.data(),1000)==EIO);
    CHECK(ro.read(&disk,bytes,page.data(),512)==EIO);
    CHECK(ro.read(&disk,UINT64_MAX-511,page.data(),512)==EIO);
    auto guard=disk.callbacks(true);
    CHECK(guard.write(&disk,0,page.data(),512)==EROFS && guard.flush(&disk)==EROFS);
    const auto temp=getenv("TMPDIR");
    CHECK(temp && *temp=='/');
    std::string journal=std::string(temp)+"/probe-XXXXXX";
    CHECK(mkdtemp(journal.data()));
    auto proof=probe(disk,journal);
    CHECK(proof.token.size()==64 && !proof.recover && proof.label=="DBProof");
    CHECK(!disk.failed && !disk.touched && !disk.admitted);
    CHECK(!fstat(fd.fd,&after) && before.st_size==after.st_size &&
          !memcmp(&before.st_mtimespec,&after.st_mtimespec,sizeof(timespec)));
    CHECK(!rmdir(journal.c_str()));
    CHECK(requireSpace(5ull<<30) && !requireSpace((5ull<<30)-1));
    std::cout<<"PASS read-only preflight on 160 GiB geometry, bounds, write lock, journal headroom\n";
}
#else
int main(){std::cerr<<"FAIL missing media preflight\n";return 1;}
#endif
