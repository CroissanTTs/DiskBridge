// SPDX-License-Identifier: MIT
#pragma once
#include "Policy.hpp"
#include "db_bridge.h"
#include <array>
#include <limits.h>
#include <optional>
#include <sys/ioctl.h>
#include <unistd.h>

namespace direct {
// The menu sends a single atomic pipe write: 'n', two byte lengths, exact
// old and new UTF-8 labels, zero padding. No path or disk selector is sent.
struct LabelChange {
    std::string before,after;
    static constexpr size_t limit=32*3;
    static std::optional<std::string> current(DBVolume* v) {
        char text[limit+1]{};
        if(db_label(v,text,sizeof text) || (*text && db_check_label(text)))return {};
        return std::string(text);
    }
    static std::optional<LabelChange> receive(int fd) {
        std::array<uint8_t,2+2*limit> bytes{};
        static_assert(bytes.size()+1<=PIPE_BUF);
        int available=0;
        if(ioctl(fd,FIONREAD,&available) || available<int(bytes.size()) ||
           read(fd,bytes.data(),bytes.size())!=ssize_t(bytes.size()))return {};
        const auto a=bytes[0],b=bytes[1];
        if(a>limit || !b || b>limit)return {};
        auto names=reinterpret_cast<const char*>(bytes.data()+2);
        if(std::any_of(names+a+b,names+2*limit,[](char c){return c!=0;}))return {};
        LabelChange change{{names,a},{names+a,b}};
        if(change.before.find('\0')!=std::string::npos || change.after.find('\0')!=std::string::npos ||
           (a && db_check_label(change.before.c_str())) || db_check_label(change.after.c_str()) ||
           change.before==change.after || !volumeName(change.after))return {};
        return change;
    }
};
}
