// SPDX-License-Identifier: MIT
#pragma once
#include "reader.hpp"

#include <filesystem>
#include <optional>

namespace diskbridge::app {
namespace fs = std::filesystem;
using namespace diskbridge::apfs;

struct Input : Source {
    virtual void check_output(const fs::path& parent) const = 0;
};

std::unique_ptr<Input> open_image(const fs::path&);
std::unique_ptr<Input> open_usb(unsigned disk);
std::vector<unsigned> usb_disks();

std::string utf8(const fs::path&);
fs::path local_path(std::string_view utf8);
bool portable_name(std::string_view name);

struct Progress {
    U64 files = 0, folders = 0, bytes = 0;
};
using ProgressCallback = std::function<void(const Progress&, const Progress&)>;
Progress copy_out(const Input&, const Reader&, std::string_view source, const fs::path& new_folder,
                  const CancelCheck& = {}, const ProgressCallback& = {});
} // namespace diskbridge::app
