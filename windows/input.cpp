// SPDX-License-Identifier: MIT
#include "platform.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace diskbridge::app {
std::string utf8(const fs::path& path) {
    auto raw = path.u8string();
    return {reinterpret_cast<const char*>(raw.data()), raw.size()};
}

fs::path local_path(std::string_view path) {
    if (!valid_utf8(path)) throw Error("Invalid UTF-8 path");
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size()));
}

namespace {
void bounds(U64 size, U64 offset, std::size_t length) {
    if (offset > size || length > size - offset) throw Error("Read outside the source");
}

#ifdef _WIN32
struct Handle {
    HANDLE h = INVALID_HANDLE_VALUE;
    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    void open(const fs::path& path, DWORD access, DWORD share, DWORD flags = 0) {
        h = CreateFileW(path.c_str(), access, share, nullptr, OPEN_EXISTING, flags, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            const DWORD code = GetLastError();
            if (code == ERROR_ACCESS_DENIED)
                throw Error("Access denied. For a physical USB disk use an administrator session, or open an image instead");
            throw Error("Cannot open local input. Windows error " + std::to_string(code));
        }
    }
    DWORD query(DWORD op, void* out, DWORD size, void* arg = nullptr, DWORD length = 0) const {
        DWORD used = 0;
        if (!DeviceIoControl(h, op, arg, length, out, size, &used, nullptr))
            throw Error("Cannot verify disk details. Windows error " + std::to_string(GetLastError()));
        return used;
    }
    void exact(U64 offset, void* buf, DWORD bytes) const {
        LARGE_INTEGER pos{};
        pos.QuadPart = static_cast<LONGLONG>(offset);
        DWORD got = 0;
        if (!SetFilePointerEx(h, pos, nullptr, FILE_BEGIN) || !ReadFile(h, buf, bytes, &got, nullptr)
            || got != bytes) throw Error("Input read failed. Check the disk connection");
    }
};

constexpr DWORD shared = FILE_SHARE_READ | FILE_SHARE_WRITE;
bool drive_letter(std::wstring_view path) {
    return path.size() >= 3 && ((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) &&
           path[1] == L':' && path[2] == L'\\' && path.find(L':', 2) == path.npos;
}

fs::path ordinary_path(const fs::path& path) {
    auto full = fs::absolute(path).lexically_normal();
    if (!drive_letter(full.native())) throw Error("Select a local path on a drive, without streams or device syntax");
    const auto type = GetDriveTypeW(full.root_path().c_str());
    if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE) throw Error("Only local drives are supported");
    for (const auto& part : full.relative_path())
        if (!portable_name(utf8(part))) throw Error("Invalid Windows path component");
    return full;
}

class Image final : public Input {
    Handle file;
    U64 length = 0;
    U64 inspect() const {
        BY_HANDLE_FILE_INFORMATION info{};
        if (GetFileType(file.h) != FILE_TYPE_DISK || !GetFileInformationByHandle(file.h, &info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE)))
            throw Error("Select a regular local image file");
        return (U64(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    }
public:
    explicit Image(const fs::path& path) {
        file.open(ordinary_path(path), GENERIC_READ, FILE_SHARE_READ, FILE_FLAG_OPEN_REPARSE_POINT);
        length = inspect();
    }
    U64 size() const override { return length; }
    void check() const override { if (inspect() != length) throw Error("Image size changed"); }
    void read(U64 pos, std::span<std::byte> out) const override {
        bounds(length, pos, out.size());
        if (out.size() > MAXDWORD) throw Error("Excessive read");
        file.exact(pos, out.data(), static_cast<DWORD>(out.size()));
    }
    void check_output(const fs::path& parent) const override { (void)ordinary_path(parent); }
};

fs::path disk_path(unsigned number) {
    if (number > 4095) throw Error("Invalid physical disk number");
    return L"\\\\.\\PhysicalDrive" + std::to_wstring(number);
}

void check_usb(const Handle& file, unsigned number) {
    STORAGE_PROPERTY_QUERY q{};
    q.PropertyId = StorageDeviceProperty;
    q.QueryType = PropertyStandardQuery;
    alignas(STORAGE_DEVICE_DESCRIPTOR) std::array<std::byte, 4096> data{};
    const auto got = file.query(IOCTL_STORAGE_QUERY_PROPERTY, data.data(), static_cast<DWORD>(data.size()),
                                &q, sizeof(q));
    STORAGE_DEVICE_DESCRIPTOR desc{};
    if (got < sizeof(desc)) throw Error("Short storage descriptor");
    std::memcpy(&desc, data.data(), sizeof(desc));
    STORAGE_DEVICE_NUMBER id{};
    if (desc.BusType != BusTypeUsb || desc.DeviceType != 0 ||
        file.query(IOCTL_STORAGE_GET_DEVICE_NUMBER, &id, sizeof(id)) < sizeof(id) ||
        id.DeviceType != FILE_DEVICE_DISK || id.DeviceNumber != number)
        throw Error("Only an identified external USB disk is supported");
}

void reject_same_disk(const fs::path& path, unsigned number) {
    const auto full = ordinary_path(path);
    std::array<wchar_t, MAX_PATH + 1> mount{};
    if (!GetVolumePathNameW(full.c_str(), mount.data(), static_cast<DWORD>(mount.size())) ||
        _wcsicmp(mount.data(), full.root_path().c_str()) != 0) throw Error("Unknown or nested destination volume");
    Handle volume;
    volume.open(L"\\\\.\\" + full.root_name().wstring(), 0, shared);
    VOLUME_DISK_EXTENTS extents{};
    if (volume.query(IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, &extents, sizeof(extents)) < sizeof(extents) ||
        extents.NumberOfDiskExtents != 1 || extents.Extents[0].DiskNumber == number)
        throw Error("System and output volumes must be separate from the source disk");
}

class Usb final : public Input {
    Handle file;
    unsigned number;
    DWORD sector = 0;
    U64 length = 0;
    // A page-aligned staging area keeps all raw device reads sector aligned.
    struct Aligned {
        void* data = nullptr;
        ~Aligned() { if (data) VirtualFree(data, 0, MEM_RELEASE); }
    } scratch;
    static constexpr DWORD capacity = (4U << 20) + 8192;

    U64 disk_size() const {
        GET_LENGTH_INFORMATION value{};
        if (file.query(IOCTL_DISK_GET_LENGTH_INFO, &value, sizeof(value)) < sizeof(value) || value.Length.QuadPart <= 0)
            throw Error("Cannot read disk capacity");
        return static_cast<U64>(value.Length.QuadPart);
    }
public:
    explicit Usb(unsigned n) : number(n) {
        std::array<wchar_t, MAX_PATH + 1> windows{};
        const auto len = GetSystemWindowsDirectoryW(windows.data(), static_cast<UINT>(windows.size()));
        if (!len || len >= windows.size()) throw Error("Cannot identify system volume");
        // Reject non-USB targets before requesting any read access, even when
        // the CLI was given a physical number directly. Check again after open.
        Handle probe;
        probe.open(disk_path(number), 0, shared);
        check_usb(probe, number);
        reject_same_disk(windows.data(), number);
        file.open(disk_path(number), GENERIC_READ, shared);
        check_usb(file, number);
        DISK_GEOMETRY geom{};
        if (file.query(IOCTL_DISK_GET_DRIVE_GEOMETRY, &geom, sizeof(geom)) < sizeof(geom) ||
            (geom.BytesPerSector != 512 && geom.BytesPerSector != 4096))
            throw Error("Unsupported USB disk sector size");
        sector = geom.BytesPerSector;
        length = disk_size();
        if (length % sector) throw Error("Invalid USB disk capacity");
        scratch.data = VirtualAlloc(nullptr, capacity, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!scratch.data) throw Error("Cannot allocate an aligned disk buffer");
    }
    U64 size() const override { return length; }
    bool is_device() const override { return true; }
    void check() const override {
        check_usb(file, number);
        if (disk_size() != length) throw Error("USB disk changed");
    }
    void read(U64 pos, std::span<std::byte> out) const override {
        bounds(length, pos, out.size());
        const U64 start = pos - pos % sector;
        const auto padding = static_cast<std::size_t>(pos - start);
        if (out.size() > capacity - 8192) throw Error("Excessive USB request");
        const auto count = ((padding + out.size() + sector - 1) / sector) * sector;
        bounds(length, start, count);
        file.exact(start, scratch.data, static_cast<DWORD>(count));
        std::memcpy(out.data(), static_cast<const std::byte*>(scratch.data) + padding, out.size());
    }
    void check_output(const fs::path& parent) const override { reject_same_disk(parent, number); }
};
#else
class Image final : public Input {
    int fd = -1;
    struct stat original{};
public:
    explicit Image(const fs::path& image) {
        struct stat before{};
        if (::lstat(image.c_str(), &before) || !S_ISREG(before.st_mode))
            throw Error("Select a regular image file");
        fd = ::open(image.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
        if (fd < 0) throw Error("Cannot open image");
        if (::fstat(fd, &original) || !S_ISREG(original.st_mode) || original.st_size < 0 ||
            original.st_ino != before.st_ino || original.st_dev != before.st_dev) {
            ::close(fd);
            throw Error("Image identity changed");
        }
    }
    ~Image() override { ::close(fd); }
    U64 size() const override { return static_cast<U64>(original.st_size); }
    void read(U64 pos, std::span<std::byte> out) const override {
        bounds(size(), pos, out.size());
        while (!out.empty()) {
            auto n = ::pread(fd, out.data(), out.size(), static_cast<off_t>(pos));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) throw Error("Short image read");
            out = out.subspan(static_cast<std::size_t>(n));
            pos += static_cast<U64>(n);
        }
    }
    void check() const override {
        struct stat now{};
        if (::fstat(fd, &now) || now.st_size != original.st_size
#ifdef __APPLE__
            || now.st_mtimespec.tv_sec != original.st_mtimespec.tv_sec ||
               now.st_mtimespec.tv_nsec != original.st_mtimespec.tv_nsec
#else
            || now.st_mtim.tv_sec != original.st_mtim.tv_sec || now.st_mtim.tv_nsec != original.st_mtim.tv_nsec
#endif
        ) throw Error("Source image changed");
    }
    void check_output(const fs::path&) const override {}
};
#endif
} // namespace

std::unique_ptr<Input> open_image(const fs::path& path) { return std::make_unique<Image>(path); }

std::unique_ptr<Input> open_usb(unsigned disk) {
#ifdef _WIN32
    return std::make_unique<Usb>(disk);
#else
    (void)disk;
    throw Error("Raw USB input is only available on Windows");
#endif
}

std::vector<unsigned> usb_disks() {
    std::vector<unsigned> ids;
#ifdef _WIN32
    // Zero desired access for enumeration. Only the selected USB device may
    // be opened for reading. Never elevate, change the mount state or lock it.
    for (unsigned n = 0; n < 64; ++n) {
        try {
            Handle file;
            file.open(disk_path(n), 0, shared);
            check_usb(file, n);
            ids.push_back(n);
        } catch (const Error&) {}
    }
#endif
    return ids;
}
} // namespace diskbridge::app
