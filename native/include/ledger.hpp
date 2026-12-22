// SPDX-License-Identifier: MIT
#pragma once
#include "stage.hpp"

namespace db {
struct Recovery {
    bool adoptDirty=false;
    bool rolledBack=false;
    U64 verified=0;
};
class Ledger final:public Witness {
    struct Impl;
    std::unique_ptr<Impl> state;
    static Recovery examine(Impl&,bool);
    void rotate(bool automatic);
    void frame(const Pages&,const Receipts&,const Releases&,Media*);
public:
    Ledger(const std::string& privateDirectory,Media& raw);
    ~Ledger() override;
    Ledger(const Ledger&)=delete;
    Ledger& operator=(const Ledger&)=delete;
    // Inspect an interrupted, authenticated session through its old pages.
    // Changes neither the local journal nor the device.
    static bool review(const std::string& privateDirectory,Media& raw);
    Recovery recover();
    void prepare(const Pages&,const Receipts&,const Releases&) override;
    void protect(Media&,const Pages&,const Receipts&,const Releases&) override;
    void confirm() override;
    void verifyCommitted() override;
    void checkpoint();
    void complete() override;
    void beginClean();
    bool ownsDirty() const override;
    bool hasHistory() const;
};
} // namespace db
