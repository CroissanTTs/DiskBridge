// SPDX-License-Identifier: MIT
#pragma once
#ifndef DISKBRIDGE_DIRECT_TRIAL
#error The public app does not record trace data
#endif
#include "Device.hpp"
#include <cstdio>
#include <memory>

namespace direct {
// Only the private test build. Never overwrite a previous run. No file
// names, identifiers, mount points, personal data or file offsets.
using TrialSink=std::unique_ptr<FILE,decltype(&std::fclose)>;
inline TrialSink timingFile(const std::string& root) {
    TrialSink result(nullptr,&std::fclose);
    OwnedFD dir(open(root.c_str(),O_CLOEXEC|O_NOFOLLOW|O_DIRECTORY|O_RDONLY));
    struct stat st{};
    if(!getuid() || getuid()!=geteuid() || dir.fd<0 || fstat(dir.fd,&st) ||
       st.st_uid!=getuid() || (st.st_mode&0077))return result;
    const int stream=openat(dir.fd,"trial-groups.log",O_CLOEXEC|O_NOFOLLOW|O_CREAT|O_EXCL|O_WRONLY,0600);
    if(stream<0)return result;
    result.reset(fdopen(stream,"w"));
    if(!result)close(stream);
    return result;
}
}
