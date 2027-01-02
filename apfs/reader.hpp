// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace diskbridge::apfs {
using U64 = std::uint64_t;
using Bytes = std::span<const std::byte>;

class Error : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// A source has no write operation. read() must fill the entire buffer or throw.
// The caller owns it for the lifetime of any readers. Calls are serialized.
struct Source {
    virtual ~Source() = default;
    virtual U64 size() const = 0;
    virtual void read(U64 offset, std::span<std::byte> bytes) const = 0;
    virtual void check() const {}
    virtual bool is_device() const { return false; }
};

struct Volume {
    std::string name, unavailable;
    U64 offset = 0;
    U64 length = 0;
    U64 checkpoint = 0;
    U64 transaction = 0;
    U64 oid = 0;
    std::uint32_t slot = 0;
    std::string uuid;
    bool available() const { return unavailable.empty(); }
    bool operator==(const Volume&) const = default;
};

enum class Kind { folder, file, unsupported };
struct Entry {
    U64 id, size;
    Kind kind;
    std::string name, reason;
};

using Sink = std::function<void(Bytes)>;
using CancelCheck = std::function<void()>;

// Only live, unencrypted, non-system data volumes are eligible for access.
std::vector<Volume> volumes(const Source&, const CancelCheck& = {});
bool valid_utf8(std::string_view text) noexcept;
constexpr U64 root_directory = 2;

class Reader {
public:
    Reader(const Source&, const Volume&, const CancelCheck& = {});
    ~Reader();
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;
    Entry find(std::string_view absolute) const;
    std::vector<Entry> children(U64 directory) const;
    void stream(U64 file, const Sink&) const;
    void range(U64 file, U64 offset, U64 length, const Sink&) const;
    // Recheck the input at publication time, including the active checkpoint.
    void check() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace diskbridge::apfs
