// SPDX-License-Identifier: MIT
// Run two ad hoc, unprivileged fixture binaries. The test build substitutes
// only the temporary installation root and owner in copies of the headers.
#include "MenuIdentity.hpp"
#include <cassert>
#include <iostream>
#include <spawn.h>
#include <sys/wait.h>

int main(int argc,char** argv) {
    using namespace direct;
    if(!getuid() || getuid()!=geteuid() || argc!=2)return 1;
    if(std::string_view(argv[1])=="child"){
        if(!installed(getpid(),workerBinary)){
            std::array<char,PROC_PIDPATHINFO_MAXSIZE> current{};
            struct stat st{};
            std::cerr<<"pid path result "<<proc_pidpath(getpid(),current.data(),int(current.size()))
                     <<" exact="<<(std::string_view(current.data())==workerBinary)
                     <<" local="<<localFile(workerBinary,st,true)
                     <<" mode="<<std::oct<<st.st_mode<<" links="<<st.st_nlink<<"\n";
            return 2;
        }
        if(!approvedMenu(getppid()))return 3;
        if(!approvedWorker(getpid(),getuid()))return 4;
        if(approvedWorker(getpid(),0) || approvedWorker(getppid(),getuid()))return 5;
        return 0;
    }
    auto child=[]{
        pid_t pid=-1;
        int status=0;
        std::string executable=workerBinary;
        char flag[]="child";
        char* args[]={executable.data(),flag,nullptr};
        char* env[]={nullptr};
        assert(!posix_spawn(&pid,executable.c_str(),nullptr,nullptr,args,env));
        assert(waitpid(pid,&status,0)==pid && WIFEXITED(status));
        return WEXITSTATUS(status);
    };
    const std::string_view scenario=argv[1];
    const int result=child();
    if((scenario=="ok" && result==0) || (scenario=="denied" && result==3))return 0;
    std::cerr<<"Unexpected live parent result "<<result<<" for "<<scenario<<"\n";
    return 6;
}
