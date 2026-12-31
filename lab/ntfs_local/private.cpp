// SPDX-License-Identifier: MIT
#include "local_export.hpp"

#ifdef DISKBRIDGE_METADATA_LAB
void enableImageMetadata(DBVolume*);
#endif

// The supplied image is restricted to this harness. Refuse special files, symlinks,
// hardlinks, other users, alternate sizes, arbitrary names, and non-private parents.
struct Image : LocalExport {
    int fd = -1;
    explicit Image(const std::string& mode) {
        readOnly = mode == "readonly";
        replaceFault = mode == "mount-replace" || mode == "replace1" || mode == "replace2";
        liveFault = replaceFault || mode == "mount-safe" || mode == "safetest1" || mode == "safetest2";
        if (mode == "safetest1" || mode == "replace1") selectedBarrier = 1;
        require(geteuid() == getuid() && getuid() != 0 && privateDirectory(".") &&
                    privateDirectory("state"),
                "private unprivileged test directory required");
        struct stat st{};
        require(lstat("test.img", &st) == 0 && S_ISREG(st.st_mode), "regular local file required");
        fd = open("test.img", O_NOFOLLOW | (readOnly ? O_RDONLY : O_RDWR) | O_CLOEXEC);
        require(fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == geteuid() &&
                    !(st.st_mode & 0077) && st.st_nlink == 1 && st.st_size == off_t(limit) &&
                    flock(fd, LOCK_EX | LOCK_NB) == 0,
                "unexpected test file");
        require(fcntl(fd, F_NOCACHE, 1) == 0, "no-cache request on backing file");
        DBDevice dev{};
        dev.context = this;
        dev.capacity = limit;
        dev.sector = 512;
        dev.read = [](void* t, u64 off, u8* p, size_t n) {
            if (off > limit || n > limit - off) return EINVAL;
            return pread(((Image*)t)->fd, p, n, off_t(off)) == ssize_t(n) ? 0 : EIO;
        };
        dev.write = [](void* t, u64 off, const u8* p, size_t n) {
            if (off > limit || n > limit - off) return EINVAL;
            return pwrite(((Image*)t)->fd, p, n, off_t(off)) == ssize_t(n) ? 0 : EIO;
        };
        dev.flush = [](void* t) {
            auto& img = *(Image*)t;
            if (img.armed && ++img.barrier == img.failAt) {
                img.poisoned = true;
                return EIO;
            }
            return fcntl(img.fd, F_FULLFSYNC) == 0 ? 0 : EIO;
        };
        if (readOnly) {
            dev.write = nullptr;
            dev.flush = nullptr;
        }
        char token[65]{}, label[1024]{};
        require(!db_identify(&dev, token, sizeof token, label, sizeof label) &&
                    std::string(label) == "DBProof",
                "not the temporary test volume");
        char base[PATH_MAX]{};
        require(realpath("state", base) != nullptr, "private journal");
        int err = db_mount(&dev, token, readOnly ? nullptr : base, 4, &v);
        if (err) throw std::runtime_error(std::string("NTFS admission refused: ") + strerror(err));
        require(!db_state(v, &info) && bool(info.writable) != readOnly, "read-only session");
#ifdef DISKBRIDGE_METADATA_LAB
        enableImageMetadata(v);
#endif
        if (mode == "subtree") {
            DBEntry folder{};
            char found[512]{};
            require(!db_lookup(v, info.root, "OnlyHere", &folder, found, sizeof found) && folder.directory,
                    "test subtree missing");
            info.root = folder.ref;
        }
        if (liveFault) {
            DBEntry original{};
            char found[512]{};
            require(!db_lookup(v, info.root, "old.bin", &original, found, sizeof found) &&
                        !original.directory && original.length == 65539,
                    "unexpected fixture");
            fixtureRef = original.ref;
        }
    }
    Image(const Image&) = delete;
    ~Image() {
        if (v) db_drop(v);
        if (fd >= 0) close(fd);
    }
};

int main(int argc, char** argv) {
    try {
        require(argc == 2, "one test mode required");
        std::string mode = argv[1];
        bool kernel = mode == "mount" || mode == "mount-safe" || mode == "mount-replace";
        require(kernel || mode == "replace1" || mode == "replace2" || mode == "batch" ||
                    mode == "safetest1" || mode == "safetest2" || mode == "client" || mode == "subtree" || mode == "readonly",
                "test mode only");
        Image image(mode);
        serve(image, mode);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
