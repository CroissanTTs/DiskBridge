// SPDX-License-Identifier: MIT
#pragma once
#include "inspect.hpp"
#include <memory>

namespace db {
struct Counters {
    U64 directBytes=0, speculative=0, hits=0, misses=0, retries=0;
    U64 streamed=0, stored=0, writes=0, barriers=0, waitNanos=0;
};
// Called from one serialized volume owner. Worker threads touch only the
// byte device and a single exclusively-owned buffer. No file state escapes.
class Channel final:public Media {
    struct Core;
    std::unique_ptr<Core> core;
    const bool grouped;
public:
    explicit Channel(Media& backing,unsigned parallelism=6,bool parallelPages=false);
    ~Channel() override;
    U64 capacity()const override;
    void read(U64 offset,Out result)override;
    void readFile(U64 offset,Out result,U64 end,bool leading=false)override;
    void write(U64 offset,View source)override;
    void writeNew(U64 offset,View source)override;
    bool parallelPublication()const override{return grouped;}
    void writeProtected(std::span<const ProtectedPage> pages)override;
    void drain() override;
    void sync()override;
    bool failed()const override;
    Counters metrics()const;
#ifdef DISKBRIDGE_QUEUE_TRIAL
    void trialQueue(unsigned workers,size_t bytes,bool aligned=false);
#endif
};
} // namespace db
