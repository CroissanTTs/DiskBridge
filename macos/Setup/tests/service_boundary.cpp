// SPDX-License-Identifier: MIT
// Disposable files only. No real service, XPC registration or disk access.
#include "MenuIdentity.hpp"
#include <cassert>
#include <fstream>
#include <iostream>

int main(int argc,char** argv) {
    using namespace direct;
    if(argc!=2 || !getuid())return 1;
    const std::string base=argv[1],menu=base+"/menu",worker=base+"/worker",pin=base+"/record";
    auto executable=[](const std::string& filename){
        std::ofstream(filename)<<"placeholder";
        assert(!chmod(filename.c_str(),0755));
    };
    executable(menu);executable(worker);
    std::ofstream(pin)<<std::string(40,'a');
    assert(!chmod(pin.c_str(),0644));
    InstalledCopy files(menu.c_str(),worker.c_str(),pin.c_str());
    assert(files.present());
    assert(!rename(menu.c_str(),(menu+".old").c_str()));
    assert(!files.present());
    executable(menu);
    assert(!files.present()); // Replacement cannot inherit a live volume.
    assert(!unlink(menu.c_str()));
    assert(!rename((menu+".old").c_str(),menu.c_str()));
    assert(files.present());
    assert(!chmod(worker.c_str(),0777) && !files.present());
    assert(!chmod(worker.c_str(),0755) && files.present());
    assert(!link(worker.c_str(),(worker+".alias").c_str()) && !files.present());
    assert(!unlink((worker+".alias").c_str()) && files.present());
    assert(!unlink(pin.c_str()) && !files.present());
    assert(!symlink(worker.c_str(),pin.c_str()));
    assert(!InstalledCopy(menu.c_str(),worker.c_str(),pin.c_str()).present());
    // A stale timer must never shut down a later connection.
    ServiceActivity use;
    auto startup=use.ticket();
    assert(use.idle(startup));
    use.open();
    auto first=use.ticket();
    use.open();
    use.close();
    assert(!use.idle(first) && !use.idle(use.ticket()));
    use.close();
    auto last=use.ticket();
    assert(use.idle(last) && !use.idle(startup));
    use.open();
    assert(!use.idle(last));
    use.close();
    assert(!use.idle(last) && use.idle(use.ticket()));
    std::cout<<"PASS removed/replaced app, weakened worker, missing grant, busy and idle daemon\n";
}
