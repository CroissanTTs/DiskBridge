// SPDX-License-Identifier: MIT
#pragma once
#ifndef DISKBRIDGE_QUEUE_TRIAL
#error "Only the dedicated queue experiment can collect samples"
#endif
#include <algorithm>
#include <array>
#include <cstdint>

namespace local_ntfs {
// Passive calibration for one private bench mount. No synthetic writes, no
// extra file access. Only complete 72 MiB *durable* groups enter the study.
// The beginning of a freshly connected SSD can be much faster than its
// steady state. Skip 13.5 GiB, measure each option in three different orders,
// then stop for the rest of this mount. No values come from NFS or settings.
class TestQueue {
public:
    struct Choice { unsigned depth,bytes; bool aligned; };
    static constexpr unsigned MiB=1u<<20;
    static constexpr std::array<Choice,10> choices{{
        // Paired control and aligned requests, with identical worker counts.
        {6,MiB,false},{6,MiB,true},{4,MiB,false},{4,MiB,true},
        {8,MiB,false},{8,MiB,true},{6,MiB/2,false},{6,MiB/2,true},
        {6,MiB/4,false},{6,MiB/4,true}
    }};
private:
    using Nanos=std::uint64_t;
    static constexpr unsigned runs=3,units=7;
    static constexpr auto length=choices.size();
    struct Profile {
        std::array<Nanos,runs> time{};
        Nanos peak=0;
    };
    std::array<Profile,length> sample{};
    std::array<Nanos,units> times{};
    unsigned warm=192,round=0,leg=0,step=0,active=0;
    bool complete=false;

    unsigned winner() const noexcept {
        unsigned found=0;
        Nanos best=0;
        for(auto n:sample.front().time)best+=n;
        for(unsigned i=1;i<length;++i){
            unsigned improved=0;
            Nanos sum=0;
            for(unsigned j=0;j<runs;++j){
                const Nanos v=sample[i].time[j];
                if(v*100<sample[0].time[j]*97)++improved;
                sum+=v;
            }
            if(improved>=2 && sum<best && sample[i].peak*4<=sample[0].peak*5){
                found=i;
                best=sum;
            }
        }
        Nanos base=0;
        for(auto n:sample[0].time)base+=n;
        return best*100<base*97?found:0;
    }
public:
    unsigned index() const noexcept{return active;}
    bool done() const noexcept{return complete;}
    void stop(unsigned previous) noexcept{
        active=previous<length?previous:0;
        complete=true;
    }
    bool next(unsigned count,Nanos bytes,Nanos duration) noexcept{
        if(complete || count!=72 || bytes!=72*MiB)return false;
        if(warm){--warm;return false;}
        const auto was=active;
        if(!duration || duration>500'000'000){
            stop(0);
            return was!=active;
        }
        if(++step==1)return false; // absorb worker startup and one queue fill
        auto& slot=sample[active];
        slot.peak=std::max(slot.peak,duration);
        times[step-2]=duration;
        if(step<units+1)return false;
        std::sort(times.begin(),times.end());
        slot.time[round]=times[units/2];
        step=0;
        if(++leg==length){leg=0;++round;}
        if(round==runs)stop(winner());
        else if(round==0)active=leg;
        else if(round==1)active=unsigned(length)-1-leg;
        else active=(leg+5)%unsigned(length);
        return was!=active;
    }
};
} // namespace local_ntfs
