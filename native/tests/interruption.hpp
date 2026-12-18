// SPDX-License-Identifier: MIT
#pragma once
#include "test_device.hpp"
#include <filesystem>
namespace db {
struct Home {
    std::string folder;
    Home() {
        folder=(std::filesystem::temp_directory_path()/"bridge-native-XXXXXX").string();
        CHECK(mkdtemp(folder.data()));
    }
    ~Home(){std::filesystem::remove_all(folder);}
};

struct Interrupt:RAMChanges{
    int until=-1;
    bool split=false;
    using RAMChanges::RAMChanges;
    void write(U64 at,View bytes) override {
        if(until==0){
            if(split)RAMChanges::write(at,bytes.first(512));
            fail(EIO,"simulated interruption");
        }
        if(until>0)--until;
        RAMChanges::write(at,bytes);
    }
};

} // namespace db
