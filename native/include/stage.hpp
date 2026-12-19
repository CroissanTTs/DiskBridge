// SPDX-License-Identifier: MIT
#pragma once
#include "inspect.hpp"
#include <map>
#include <memory>

namespace db {
inline constexpr U64 pageBytes=4096;
using Digest=std::array<std::uint8_t,32>;
using Page=std::array<std::uint8_t,pageBytes>;
struct Edit {Page before{},after{};};
using Pages=std::map<U64,Edit>;
struct Receipt {
    U64 base;
    std::vector<Digest> hashes;
    U64 end() const {return add(base,mul(hashes.size(),pageBytes));}
};
using Receipts=std::vector<Receipt>;
Digest digest(View bytes);
void digestPages(View bytes,std::span<Digest> output);
struct Released {U64 base; U64 length;};
using Releases=std::vector<Released>;
struct Witness {
    virtual ~Witness()=default;
    virtual void prepare(const Pages& changes,const Receipts& fresh,const Releases& freed)=0;
    // Return only after both the new data and the recovery intent are
    // durable. Simple witnesses always follow the serial order.
    virtual void protect(Media& disk,const Pages& changes,const Receipts& fresh,const Releases& released) {
        disk.sync();
        prepare(changes,fresh,released);
    }
    virtual void confirm()=0;
    virtual bool ownsDirty() const {return false;}
    virtual void verifyCommitted() {}
    virtual void complete() {}
};

// Single-owner transaction staging. New ranges are unreachable from the
// durable namespace until flush. All visible pages use before/after records.
class Stage final:public Media {
    Media& raw;
    Witness& log;
    Pages saved;
    std::map<U64,std::optional<Page>> undo;
    std::map<U64,U64> reserved;
    Receipts payload;
    size_t mark=0,freeMark=0;
    Releases freed;
    U64 submitted=0;
    bool editing=false;
    bool broken=false;
    // One edit under exclusive ownership. A record or directory page
    // previously inspected by this edit is also its exact before-image.
    static constexpr size_t slots=8;
    std::array<U64,slots> sourceAt{};
    std::unique_ptr<Page[]> source;
    size_t nextSource=0;
    void dropSources() noexcept;
    const Page* known(U64 base) const;
    void readSource(U64 at,Out result);
    Edit& touch(U64 base);
public:
    explicit Stage(Media& disk,Witness& witness):raw(disk),log(witness){}
    Stage(const Stage&)=delete;
    Stage& operator=(const Stage&)=delete;
    U64 capacity() const override {return raw.capacity();}
    void read(U64 at,Out target) override;
    void readFile(U64 at,Out result,U64 end,bool leading=false) override;
    void write(U64 at,View data) override;
    void fresh(U64 at,View data);
    void relinquish(U64 at,U64 length);
    void start();
    void cancel() noexcept;
    void accept();
    void flush();
    bool failed() const override {return broken || raw.failed();}
    size_t pageCount() const {return saved.size();}
    bool ready() const {return !editing && !failed();}
    bool changed() const {return !saved.empty() || !payload.empty();}
    bool due() const {return saved.size()>=1024 || submitted>=256*1024*1024 || payload.size()>=4096;}
};
} // namespace db
