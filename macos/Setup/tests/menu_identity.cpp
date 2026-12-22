// SPDX-License-Identifier: MIT
// Ad hoc test caller only. No XPC service, disk enumeration or administrator access.
#include "MenuIdentity.hpp"
#include <iostream>
#include <spawn.h>
#include <sys/wait.h>
int main(int argc,char **argv){
    if((argc!=4 && argc!=5) || getuid()==0)return 1;
    const std::string file=argv[1], expected=argv[2];
    const auto me=getpid();
    using namespace direct;
    if(std::string_view(workerBinary)!="/Applications/Disk Bridge.app/Contents/Helpers/DiskBridgeVolume"){
        std::cerr<<"worker must reside inside the main application\n";return 9;
    }
    if(!validHash(expected) || !verifiedCode(me,expected))return 2;
    auto wrong=expected;
    wrong[0]=wrong[0]=='b'?'a':'b';
    if(argc==5)return verifiedCode(getppid(),expected) && !verifiedCode(getppid(),wrong) &&
                      !approvedMenu(getppid())?0:7;
    char child[]="child";
    char *args[]={argv[0],argv[1],argv[2],argv[3],child,nullptr};
    char *env[]={nullptr};
    pid_t pid=0;
    int status=0;
    if(posix_spawn(&pid,argv[0],nullptr,nullptr,args,env)!=0 || waitpid(pid,&status,0)!=pid ||
       !WIFEXITED(status) || WEXITSTATUS(status)!=0)return 8;
    if(verifiedCode(me,wrong) || verifiedCode(0,expected) || verifiedCode(me,"invalid") ||
       verifiedCode(getppid(),expected) || verifiedCode(me,std::string(40,'z')))return 3;
    if(approvedHash(file.c_str(),getuid())!=expected || !approvedHash(file.c_str(),0).empty())return 4;
    if(!approvedHash(argv[3],getuid()).empty())return 5;
    if(approvedMenu(me) || approvedMenu(getppid()))return 6;
    std::cout<<"PASS signed parent from child, wrong seal, wrong parent, noncanonical paths and unsafe authorizations\n";
}
