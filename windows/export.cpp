// SPDX-License-Identifier: MIT
#include "platform.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <limits>
#include <random>
#include <set>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace diskbridge::app {
bool portable_name(std::string_view name) {
    if (name.empty() || !valid_utf8(name) || name.back() == '.' || name.back() == ' ' ||
        name.find_first_of("<>:\"/\\|?*") != name.npos) return false;
    unsigned units = 0;
    for (auto ch : name) {
        auto c = static_cast<unsigned char>(ch);
        if (c < 32 || c == 127) return false;
        if ((c & 0xc0) != 0x80) units += c >= 0xf0 ? 2U : 1U;
    }
    if (units > 255) return false;
    auto base = std::string(name.substr(0, name.find('.')));
    while (!base.empty() && base.back() == ' ') base.pop_back();
    for (auto& c : base)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    if (base == "CON" || base == "NUL" || base == "AUX" || base == "PRN" || base == "CONIN$" ||
        base == "CONOUT$" || base == "CLOCK$") return false;
    if (base.starts_with("COM") || base.starts_with("LPT")) {
        auto end = base.substr(3);
        if ((end.size() == 1 && end[0] >= '0' && end[0] <= '9') ||
            end == "\xc2\xb9" || end == "\xc2\xb2" || end == "\xc2\xb3") return false;
    }
    return true;
}

namespace {
void poll(const CancelCheck& cancel) { if (cancel) cancel(); }

struct File {
#ifdef _WIN32
    HANDLE h = INVALID_HANDLE_VALUE;
    explicit File(const fs::path& p) {
        h = CreateFileW(p.c_str(), GENERIC_WRITE | GENERIC_READ, 0, nullptr, CREATE_NEW,
                        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (h == INVALID_HANDLE_VALUE) throw Error("Cannot create a new output file. Check names and permissions");
    }
    ~File() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    void write(Bytes bytes) {
        DWORD n = 0;
        if (!WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &n, nullptr) || n != bytes.size())
            throw Error("Output write failed");
    }
    void rewind() {
        LARGE_INTEGER zero{};
        if (!FlushFileBuffers(h) || !SetFilePointerEx(h, zero, nullptr, FILE_BEGIN))
            throw Error("Output flush or rewind failed");
    }
    void read(std::span<std::byte> bytes) {
        DWORD n = 0;
        if (!ReadFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &n, nullptr) || n != bytes.size())
            throw Error("Output verification read failed");
    }
    void close() {
        auto handle = h;
        h = INVALID_HANDLE_VALUE;
        if (!CloseHandle(handle)) throw Error("Output close failed");
    }
#else
    int fd = -1;
    explicit File(const fs::path& p) {
        fd = ::open(p.c_str(), O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd < 0) throw Error("Cannot create output file. Check names and permissions");
    }
    ~File() { if (fd >= 0) ::close(fd); }
    void write(Bytes bytes) {
        while (!bytes.empty()) {
            const auto n = ::write(fd, bytes.data(), bytes.size());
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) throw Error("Output write failed");
            bytes = bytes.subspan(static_cast<std::size_t>(n));
        }
    }
    void rewind() {
        if (::fsync(fd) || ::lseek(fd, 0, SEEK_SET) != 0) throw Error("Output flush or rewind failed");
    }
    void read(std::span<std::byte> bytes) {
        while (!bytes.empty()) {
            const auto n = ::read(fd, bytes.data(), bytes.size());
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) throw Error("Output verification read failed");
            bytes = bytes.subspan(static_cast<std::size_t>(n));
        }
    }
    void close() {
        const int old = fd;
        fd = -1;
        if (::close(old)) throw Error("Output close failed");
    }
#endif
    File(const File&) = delete;
    File& operator=(const File&) = delete;
};

#ifdef _WIN32
// Hold parent directories without sharing delete access while creating files.
// Reject reparse points rather than following a junction out of the copy tree.
struct Directory {
    HANDLE h = INVALID_HANDLE_VALUE;
    explicit Directory(const fs::path& path) {
        h = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        BY_HANDLE_FILE_INFORMATION info{};
        if (h == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(h, &info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != FILE_ATTRIBUTE_DIRECTORY) {
            if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
            throw Error("Cannot secure local output directory or junction detected");
        }
    }
    ~Directory() { CloseHandle(h); }
    Directory(const Directory&) = delete;
    Directory& operator=(const Directory&) = delete;
};
#else
struct Directory {
    explicit Directory(const fs::path& p) {
        if (fs::symlink_status(p).type() != fs::file_type::directory)
            throw Error("Destination is not a plain directory");
    }
};
#endif

void make_folder(const fs::path& p) {
#ifdef _WIN32
    if (!CreateDirectoryW(p.c_str(), nullptr))
#else
    if (::mkdir(p.c_str(), 0700) != 0)
#endif
        throw Error("New folder creation failed. Check name collisions, permissions and available space");
}

void publish(const fs::path& stage, const fs::path& output) {
#ifdef _WIN32
    if (!MoveFileExW(stage.c_str(), output.c_str(), MOVEFILE_WRITE_THROUGH))
#elif defined(__APPLE__)
    if (renamex_np(stage.c_str(), output.c_str(), RENAME_EXCL) != 0)
#elif defined(__linux__)
    if (renameat2(AT_FDCWD, stage.c_str(), AT_FDCWD, output.c_str(), RENAME_NOREPLACE) != 0)
#else
#error A no-replace directory rename is required for verified exports
#endif
        throw Error("Cannot publish export. Destination exists or does not support an exclusive rename");
}

std::string folded(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

class Copy {
    const Reader& reader;
    const CancelCheck& cancel;
    const ProgressCallback& progress;
    std::set<U64> directories;
    std::vector<std::byte> scratch;
    Progress done;

    void file(const Entry& item, const fs::path& path) {
        File out(path);
        U64 count = 0;
        reader.stream(item.id, [&](Bytes part) {
            poll(cancel);
            out.write(part);
            count += part.size();
            done.bytes += part.size();
            if (progress) progress(done, total);
        });
        if (count != item.size) throw Error("File length mismatch");
        out.rewind();
        // Re-read both sides after flush. APFS metadata checksums do not
        // authenticate ordinary user file contents.
        U64 verified = 0;
        reader.stream(item.id, [&](Bytes part) {
            poll(cancel);
            if (scratch.size() < part.size()) scratch.resize(part.size());
            auto block = std::span<std::byte>(scratch).first(part.size());
            out.read(block);
            if (!std::equal(part.begin(), part.end(), block.begin()))
                throw Error("Output content does not match source");
            verified += part.size();
        });
        if (verified != count) throw Error("Incomplete verification");
        out.close();
        ++done.files;
        if (progress) progress(done, total);
    }

    void walk(const Entry& item, const fs::path& folder, bool write, std::size_t depth) {
        poll(cancel);
        if (depth > 128) throw Error("Folder nesting exceeds preview limit");
        if (item.kind == Kind::unsupported) throw Error("Cannot export this item: " + item.reason);
        if (item.kind == Kind::file) {
            if (!portable_name(item.name)) throw Error("File name cannot be represented safely on Windows");
            if (write) file(item, folder / local_path(item.name));
            else {
                if (item.size > std::numeric_limits<U64>::max() - total.bytes) throw Error("Copy size overflow");
                total.bytes += item.size;
                ++total.files;
            }
            return;
        }
        if (!directories.insert(item.id).second) throw Error("Repeated or cyclic folder");
        std::set<std::string> names;
        for (const auto& entry : reader.children(item.id)) {
            if (!portable_name(entry.name)) throw Error("Folder contains a name that Windows cannot represent safely");
            if (!names.emplace(folded(entry.name)).second)
                throw Error("Names differ only in case. Copy them separately to new folders");
            if (entry.kind == Kind::folder) {
                auto path = folder / local_path(entry.name);
                if (write) {
                    make_folder(path);
                    Directory hold(path);
                    walk(entry, path, true, depth + 1);
                    ++done.folders;
                } else {
                    ++total.folders;
                    walk(entry, path, false, depth + 1);
                }
            } else walk(entry, folder, write, depth + 1);
        }
    }

public:
    Progress total;
    Copy(const Reader& r, const CancelCheck& c, const ProgressCallback& p) : reader(r), cancel(c), progress(p) {}
    void plan(const Entry& entry) {
        walk(entry, {}, false, 0);
        directories.clear();
        if (progress) progress(done, total);
    }
    void run(const Entry& entry, const fs::path& path) {
        Directory hold(path);
        walk(entry, path, true, 0);
        poll(cancel);
        if (done.files != total.files || done.folders != total.folders || done.bytes != total.bytes)
            throw Error("Incomplete export");
        reader.check();
    }
};
} // namespace

Progress copy_out(const Input& source, const Reader& reader, std::string_view path, const fs::path& destination,
                  const CancelCheck& cancel, const ProgressCallback& progress) {
    if (destination.empty() || !portable_name(utf8(destination.filename())))
        throw Error("Choose a new folder with a valid Windows name");
    auto parent = fs::absolute(destination).lexically_normal().parent_path();
    source.check_output(parent);
    const auto output = parent / destination.filename();
    std::vector<std::unique_ptr<Directory>> held;
    auto current = parent.root_path();
    for (const auto& component : parent.relative_path()) {
        current /= component;
        held.push_back(std::make_unique<Directory>(current));
    }
    if (fs::symlink_status(output).type() != fs::file_type::not_found)
        throw Error("Destination already exists. Choose a new folder");
    const auto entry = reader.find(path);
    Copy operation(reader, cancel, progress);
    operation.plan(entry);
    if (fs::space(parent).available < operation.total.bytes) throw Error("Insufficient free space for expanded files");
    reader.check();
    poll(cancel);
    std::random_device random;
    auto stage = parent / (".DiskBridge-" + std::to_string(random()) + "-" + std::to_string(random()) + ".partial");
    make_folder(stage);
    try {
        operation.run(entry, stage);
        poll(cancel);
        publish(stage, output);
    } catch (const std::exception& e) {
        // Do not recursively delete a tree that could have been externally modified.
        throw Error(std::string(e.what()) + ". Unpublished data may remain in " + utf8(stage.filename()));
    }
    return operation.total;
}
} // namespace diskbridge::app
