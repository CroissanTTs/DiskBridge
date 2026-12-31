// SPDX-License-Identifier: MIT
// Local NFSv3 subset over AF_UNIX only. The transport never opens a disk.
#pragma once
#include "db_bridge.h"
#include <CommonCrypto/CommonHMAC.h>
#include "collect.hpp"
#include "windows_finder.hpp"
#if defined(DISKBRIDGE_DIRECT_TRIAL) && defined(DISKBRIDGE_QUEUE_TRIAL)
#include "trial_queue.hpp"
#endif
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/file.h>
#include <sys/uio.h>
#include <pthread/qos.h>
#include <memory>
#include <thread>
#include <atomic>
#include <cerrno>
#include <utility>
#include <limits.h>
#include <poll.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>
#include <span>
#include <algorithm>
#include <array>
#include <limits>
#include <iostream>
#include <functional>
using u8 = uint8_t;
using u32 = uint32_t;
using u64 = uint64_t;
using View = std::span<const u8>;
using Bytes = std::vector<u8>;
constexpr u32 chunk = 1u << 20;
constexpr u32 maxFrame = chunk + 4096;
constexpr size_t maxCalls = 128;
static u64 nanos() {
    return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
}
static void require(bool ok, const char* msg) {
    if (!ok) throw std::runtime_error(msg);
}
struct BadXdr {};
struct Fault {
    u32 code;
};
static void guard(bool ok, u32 err = 22) {
    if (!ok) throw Fault{err};
}
static void check(int e) {
    if (e == 0) return;
    switch (e) {
    case EPERM:
    case ENOENT:
    case EIO:
    case ENXIO:
    case EACCES:
    case EEXIST:
    case EXDEV:
    case ENOTDIR:
    case EISDIR:
    case EINVAL:
    case EFBIG:
    case ENOSPC:
    case EROFS:
    case EMLINK:
    case ENAMETOOLONG:
    case ENOTEMPTY:
    case ESTALE:
    case EDQUOT:
        throw Fault{u32(e)};
    case EOPNOTSUPP:
    case ENOTSUP:
        throw Fault{10004};
    default:
        throw Fault{5};
    }
}
struct In {
    View b;
    View take(size_t n) {
        if (b.size() < n) throw BadXdr{};
        auto out = b.first(n);
        b = b.subspan(n);
        return out;
    }
    u32 i() {
        auto p = take(4);
        return (u32(p[0]) << 24) | (u32(p[1]) << 16) | (u32(p[2]) << 8) | p[3];
    }
    u64 q() {
        u64 hi = i();
        return (hi << 32) | i();
    }
    View opaque(u32 max) {
        u32 n = i();
        if (n > max) throw BadXdr{};
        auto x = take(n);
        take((4 - n % 4) % 4);
        return x;
    }
    std::string name(bool dots = false) {
        auto a = opaque(1023);
        guard(!a.empty());
        std::string s((const char*)a.data(), a.size());
        guard(s.find('/') == s.npos && s.find('\0') == s.npos && (dots || (s != "." && s != "..")));
        return s;
    }
    bool flag() {
        u32 v = i();
        if (v > 1) throw BadXdr{};
        return v;
    }
    void end() const {
        if (!b.empty()) throw BadXdr{};
    }
};
struct Out {
    Bytes b;
    template <typename... T> void i(u32 n, T... rest) {
        b.push_back(u8(n >> 24));
        b.push_back(u8(n >> 16));
        b.push_back(u8(n >> 8));
        b.push_back(u8(n));
        if constexpr (sizeof...(rest) > 0) i(rest...);
    }
    void q(u64 n) { i(u32(n >> 32), u32(n)); }
    void add(View a) { b.insert(b.end(), a.begin(), a.end()); }
    void blob(View a) {
        i(u32(a.size()));
        add(a);
        align();
    }
    void align() {
        while (b.size() % 4) b.push_back(0);
    }
};
static u64 random64() {
    u64 x;
    arc4random_buf(&x, sizeof(x));
    return x;
}
static bool privateDirectory(const char* dir) {
    struct stat st{};
    return lstat(dir, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == geteuid() && !(st.st_mode & 0077);
}
// The socket server has no path to a backing store. The owner supplies
// an admitted volume and keeps the handle alive until the service returns.
struct LocalExport {
#ifdef DISKBRIDGE_IMAGE_LAB
    std::string_view exportName = "/DBProof";
#else
    std::string_view exportName;
#endif
    DBVolume* v = nullptr;
    DBState info{};
    bool readOnly = false, poisoned = false;
    local_ntfs::Delivery delivery;
#ifdef DISKBRIDGE_DIRECT_TRIAL
#ifdef DISKBRIDGE_QUEUE_TRIAL
    local_ntfs::TestQueue study;
#endif
    // Private experiments can release their own authenticated, empty
    // markers after unmount. No callback exists in a general build.
    std::function<void()> onTrialClosed;
    FILE* samples = nullptr;
    const std::atomic<uint64_t>* flushTime = nullptr;
#endif
    // Read only after the server has joined. No names or content are retained.
    u64 completedGroups = 0, largestGroup = 0, totalConfirmed = 0;
    std::array<u64, 22> procedures{};
#ifdef DISKBRIDGE_IMAGE_LAB
    bool liveFault = false;
    u64 fixtureRef = 0;
    int failAt = 0, barrier = 0;
    bool armed = false, replaceFault = false;
    static constexpr std::string_view marker = "DBProof-synthetic-sync-failure-end";
    int selectedBarrier = 2;
#endif
    void finish() {
#ifdef DISKBRIDGE_IMAGE_LAB
        if (failAt && poisoned) {
            require(barrier == failAt, "wrong simulated barrier");
            std::cout << "Simulated error reported at barrier " << barrier << ". ";
            return;
        }
        require(!failAt, "missing simulated sync error");
#else
        require(!poisoned, "previous sync failed");
#endif
#ifdef DISKBRIDGE_DIRECT_TRIAL
        if (onTrialClosed) onTrialClosed();
#endif
#if defined(DISKBRIDGE_IMAGE_LAB) && defined(DISKBRIDGE_METADATA_LAB)
        DBMetrics before{};
        require(!db_metrics(v, &before), "pre-close metrics");
#endif
        require(!db_sync(v) && !db_finish(v), "NTFS final sync/verification failed");
#ifdef DISKBRIDGE_IMAGE_LAB
        DBMetrics m{};
        require(!db_metrics(v, &m), "metrics");
#ifdef DISKBRIDGE_METADATA_LAB
        std::cout << "closeReads=" << m.deviceReads - before.deviceReads
                  << " closeBytes=" << m.deviceReadBytes - before.deviceReadBytes
                  << " deviceReads=" << m.deviceReads << " deviceBytes=" << m.deviceReadBytes << " ";
#endif
        std::cout << "readBytes=" << m.readBytes << " writeBytes=" << m.writeBytes
                  << " barriers=" << m.barriers << " ";
#endif
    }
};
static constexpr u64 epoch = 11644473600ull;
static void fileTime(Out& r, u64 t) {
    u64 s = t / 10000000;
    r.i(u32(s < epoch ? 0 : std::min(s - epoch, u64(UINT32_MAX))), u32((t % 10000000) * 100));
}
static DBUpdates changes(In& p, u64 ceiling, const std::function<bool(u32)>& sameMode = {}) {
    DBUpdates h{UINT64_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX, 0};
    if (p.flag()) {
        const u32 mode = p.i();
        // Preview replays st_mode (including S_IFREG) on its safe-save copy.
        // Only SETATTR can echo an existing mode. CREATE must use bare permissions.
        guard((mode & ~0777u) == 0 || (sameMode && sameMode(mode)), 1);
    }
    if (p.flag()) guard(p.i() == getuid(), 1);
    if (p.flag()) guard(p.i() == getgid(), 1);
    if (p.flag()) {
        h.size = p.q();
        guard(h.size <= ceiling, 27);
    }
    auto timeValue = [&]() -> u64 {
        u32 v = p.i();
        if (!v) return UINT64_MAX;
        if (v == 1) {
            timespec t{};
            clock_gettime(CLOCK_REALTIME, &t);
            return (u64(t.tv_sec) + epoch) * 10000000 + u64(t.tv_nsec) / 100;
        }
        guard(v == 2);
        auto sec = p.i();
        auto ns = p.i();
        guard(ns < 1000000000);
        return (u64(sec) + epoch) * 10000000 + ns / 100;
    };
    h.accessed = timeValue();
    h.modified = timeValue();
    return h;
}
struct Server {
    explicit Server(LocalExport& target) : img(target) {
        DBState state{};
        require(!db_state(v, &state), "missing volume root");
        volumeRoot = state.root;
        require(state.blockSize && state.blocks <= INT64_MAX / state.blockSize, "invalid file limit");
        maxFile = state.blocks * state.blockSize;
        arc4random_buf(handleKey.data(), handleKey.size());
    }
    std::unique_ptr<u8[]> frameSpace = std::make_unique_for_overwrite<u8[]>(maxFrame);
#ifdef DISKBRIDGE_IMAGE_LAB
    // Optional pilot configurations apply to the whole lab session, outside
    // the mounted namespace. None changes the required durability level.
    int tune = -1;
    u8 profile = local_ntfs::defaultProfile;
    local_ntfs::Policy policy = local_ntfs::options[local_ntfs::defaultProfile];
    ~Server() {
        if (tune != -1) close(tune);
    }
    void enablePilot() {
        tune = open("tuning", O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
        struct stat st{};
        require(tune >= 0 && fstat(tune, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == getuid() &&
                    st.st_nlink == 1 && !(st.st_mode & 0077) && st.st_size == 1,
                "invalid tuning file");
        refresh();
    }
    void refresh() {
        if (tune == -1) return;
        require(pread(tune, &profile, 1, 0) == 1 && local_ntfs::selectable(profile),
                "invalid tuning choice");
        policy = local_ntfs::options[profile];
    }
    bool timings = getenv("DBPROOF_TIMINGS") != nullptr;
#else
    static constexpr auto profile = local_ntfs::defaultProfile;
    static constexpr auto policy = local_ntfs::options[profile];
    static constexpr bool timings = false;
    void refresh() const {}
#endif
    LocalExport& img;
    DBVolume* v = img.v;
    u64 maxFile = 0, verf = random64(), fsid = random64() >> 4;
    using Tag = std::array<u8, 32>;
    Tag handleKey{};
    Tag tag(u64 ref) const {
        Tag mac{};
        CCHmac(kCCHmacAlgSHA256, handleKey.data(), handleKey.size(), &ref, sizeof ref, mac.data());
        return mac;
    }
    std::array<u64, 22> counts{};
    u64 stableWrites = 0;
    u32 maxWrite = 0, maxRead = 0;
    bool pending = false;
    u32 submitted = 0;
    u64 batches = 0, confirmed = 0, rejected = 0, longest = 0;
#ifdef DISKBRIDGE_IMAGE_LAB
    bool trace = getenv("DBPROOF_TRACE") != nullptr;
#else
    static constexpr bool trace = false;
#endif
    u64 root = img.info.root, volumeRoot = 0;
    using Entry = DBEntry;
    using Finder = local_ntfs::WindowsFinder;
    void handle(Out& r, u64 ref) {
        guard(ref != volumeRoot || root == volumeRoot, 13);
        // NTFS references include their record sequence. A per-mount key
        // binds each issued reference to this export without retaining a
        // pair of maps for every file a project enumerates.
        r.i(8 + sizeof(Tag));
        r.q(ref);
        r.add(tag(ref));
    }
    u64 get(In& p) {
        auto raw = p.opaque(64);
        guard(raw.size() == 8 + sizeof(Tag), 70);
        In f{raw};
        u64 id = f.q();
        auto mac = tag(id);
        guard(timingsafe_bcmp(f.take(mac.size()).data(), mac.data(), mac.size()) == 0, 70);
        return id;
    }
    // Called only after an ordinary lookup has found no real sidecar.
    bool finderInfo(u64 id, Entry& result, std::string* spelling = nullptr) {
        if (!Finder::virtualFile(id) || root != volumeRoot) return false;
        auto folder = Finder::folders[id-Finder::first];
        char actual[1024]{};
        Entry e{};
        int status = db_lookup(v, root, folder.data(), &e, actual, sizeof actual);
        if (status == ENOENT) return false;
        check(status);
        if (!e.directory || !(e.flags & 2u) || Finder::folderID(actual) != id) return false;
        if (spelling) *spelling = std::string("._") + actual;
        e.ref = id;
        e.directory = 0;
        e.length = Finder::bytes.size();
        e.allocated = 0;
        result = e;
        return true;
    }
    Entry stat(u64 ref) {
        Entry e{};
        if (Finder::virtualFile(ref)) {
            guard(finderInfo(ref,e),70);
            return e;
        }
        int status = db_stat(v, ref, &e);
        if (status == ENOENT) throw Fault{70};
        check(status);
        return e;
    }
    Entry lookup(u64 par, const std::string& name, std::string* spelling = nullptr) {
        if (name == ".") return stat(par);
        if (name == "..") return stat(par == root ? root : stat(par).parent);
        Entry e{};
        char actual[1024]{};
        int status = db_lookup(v, par, name.c_str(), &e, actual, sizeof actual);
        if (status == ENOENT && par == root && finderInfo(Finder::candidate(name),e,spelling)) return e;
        check(status);
        return e;
    }
    static u32 reportedMode(const Entry& e) {
        return e.directory ? (S_IFDIR | 0700u) : (S_IFREG | (Finder::virtualFile(e.ref) ? 0400u : 0600u));
    }
    void attrs(Out& r, const Entry& e) {
        r.i(e.directory ? 2 : 1, reportedMode(e) & 0777u,
            e.directory ? 2 : 1, getuid(), getgid());
        r.q(e.directory ? 512 : e.length);
        r.q(e.directory ? 512 : e.allocated);
        r.q(0);
        r.q(fsid);
        r.q(e.ref);
        fileTime(r, e.accessed);
        fileTime(r, e.modified);
        fileTime(r, e.changed);
    }
    void post(Out& r, const Entry& e) {
        r.i(1);
        attrs(r, e);
    }
    void wcc(Out& r, u64 ref) {
        r.i(0);
        post(r, stat(ref));
    }
    bool iter(Out& out, u64 dir, u64 pos, bool plus, size_t bytes) {
        struct State {
            Server* self;
            Out* r;
            bool plus;
            size_t bytes;
            DBEntry directory;
            bool last = true;
            bool hasWindowsFolder = false;
        };
        State t{this, &out, plus, bytes, stat(dir)};
        auto visit = [](void* ctx, const char* name, const DBEntry* entry, u64 idx) -> int {
            auto& s = *static_cast<State*>(ctx);
            auto& r = *s.r;
            // The NTFS directory listing includes the real parent. A subtree
            // export must never issue its file ID or an actionable handle.
            if (s.directory.ref == s.self->root && !strcmp(name, "..")) entry = &s.directory;
            if (entry->directory && (entry->flags & 2u) && Finder::folderID(name))
                s.hasWindowsFolder = true;
            size_t n = strlen(name);
            if (r.b.size() + n + 172 > s.bytes) {
                s.last = false;
                return 1;
            }
            r.i(1);
            r.q(entry->ref);
            r.blob(View((const u8*)name, n));
            r.q(idx);
            if (s.plus) {
                s.self->post(r, *entry);
                r.i(1);
                s.self->handle(r, entry->ref);
            }
            return 0;
        };
        // Finder only asks for metadata that it saw in READDIR. Append it
        // after all real entries, with cookies outside the NTFS index range.
        // A resumed page may have already passed the matching directory.
        constexpr u64 firstCookie = 1ull << 48;
        if (pos < firstCookie) check(db_list(v, dir, pos, 1, 1, &t, visit));
        if (t.last && dir == root && root == volumeRoot && (pos || t.hasWindowsFolder)) {
            for (size_t i=0; i<Finder::folders.size(); ++i) {
                if (pos >= firstCookie+i) continue;
                auto label = std::string("._") + std::string(Finder::folders[i]);
                try {
                    auto e = lookup(dir,label,&label);
                    if (Finder::virtualFile(e.ref) && visit(&t,label.c_str(),&e,firstCookie+i)) break;
                } catch (Fault f) {
                    if (f.code != 2) throw;
                }
            }
        }
        return t.last;
    }
    static void errorBody(Out& r, u32 op, u32 error) {
        r.i(error);
        switch (op) {
        case 1:
        case 0:
            break;
        case 2:
        case 7:
        case 8:
        case 9:
        case 10:
        case 11:
        case 12:
        case 13:
        case 21:
            r.q(0);
            break;
        case 14:
            r.q(0);
            r.q(0);
            break;
        case 15:
            r.i(0, 0, 0);
            break;
        default:
            r.i(0);
        }
    }
    int persist() {
        if (img.poisoned) return EIO;
        int status = db_sync(v);
        if (status) img.poisoned = true;
        return status;
    }
    void perform(In& p, Out& r, u32 op) {
        if (!op) return;
        u64 ref = get(p);
        r.i(0);
        if (Finder::virtualFile(ref)) guard(op == 1 || op == 4 || op == 6, 30);
        if (op == 2 || (op >= 7 && op <= 15) || op == 21) {
            guard(!img.readOnly, 30);
            guard(!img.poisoned, 5);
        }
        switch (op) {
        case 1: {
            p.end();
            attrs(r, stat(ref));
            break;
        }
        case 2: {
            DBUpdates h = changes(p, maxFile, [&](u32 mode) {
                return mode == reportedMode(stat(ref));
            });
            if (p.flag()) {
                auto e = stat(ref);
                Out test;
                fileTime(test, e.changed);
                auto expected = p.take(8);
                guard(std::equal(test.b.begin(), test.b.end(), expected.begin()), 10002);
            }
            p.end();
            Entry e{};
            check(db_update(v, ref, &h, &e));
            r.i(0);
            post(r, e);
            break;
        }
        case 3: {
            auto name = p.name(true);
            p.end();
            auto e = lookup(ref, name);
            handle(r, e.ref);
            post(r, e);
            post(r, stat(ref));
            break;
        }
        case 4: {
            auto mask = p.i();
            p.end();
            auto e = stat(ref);
            post(r, e);
            r.i(mask & (e.directory ? 0x1fu : Finder::virtualFile(ref) ? 1u : 0x1du));
            break;
        }
        case 6: {
            u64 off = p.q();
            u32 len = std::min(p.i(), chunk);
            p.end();
            auto e = stat(ref);
            guard(!e.directory, 21);
            maxRead = std::max(maxRead, len);
            if (off >= e.length)
                len = 0;
            else
                len = u32(std::min<u64>(len, e.length - off));
            post(r, e);
            r.i(len, off >= e.length || len >= e.length - off, len);
            auto start = r.b.size();
            r.b.resize(start + len);
            size_t n = 0;
            if (len && Finder::virtualFile(ref)) {
                std::memcpy(r.b.data()+start,Finder::bytes.data()+off,len);
                n=len;
            } else if (len) check(db_read(v, ref, off, r.b.data() + start, len, &n));
            guard(n == len, 5);
            r.align();
            break;
        }
        case 7: {
            auto off = p.q();
            auto size = p.i();
            auto stable = p.i();
            auto buf = p.opaque(chunk);
            p.end();
            guard(stable <= 2 && size == buf.size());
            guard(off <= maxFile && size <= maxFile - off, 27);
#ifdef DISKBRIDGE_IMAGE_LAB
            // Trigger the fault only on the reserved marker in the corpus fixture.
            constexpr auto marker = LocalExport::marker;
            if (img.liveFault && !img.replaceFault && ref == img.fixtureRef && off <= 16384 &&
                16384 + marker.size() <= off + buf.size() &&
                memcmp(buf.data() + (16384 - off), marker.data(), marker.size()) == 0 && img.failAt == 0) {
                // The injected failure must apply to the entire unacknowledged batch.
                img.failAt = img.selectedBarrier;
                std::cerr << "Injecting a backing image sync error on the controlled edit.\n";
            }
#endif
            if (size) check(db_write(v, ref, off, buf.data(), size));
#ifdef DISKBRIDGE_IMAGE_LAB
            if (img.failAt) img.armed = true;
#endif
            if (stable) ++stableWrites;
            maxWrite = std::max(maxWrite, size);
            wcc(r, ref);
            r.i(size, 2);
            r.q(verf);
            // A FILE_SYNC reply stays private until persist() succeeds.
            pending = true;
            submitted = size;
            break;
        }
        case 8:
        case 9: {
            std::string name = p.name();
            auto mode = op == 8 ? p.i() : 1u;
            guard(mode <= 2, 10004);
            DBUpdates updates{UINT64_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX, 0};
            // Exclusive create never truncates an existing name. A retry fails closed.
            if (mode == 2)
                (void)p.q();
            else
                updates = changes(p, maxFile);
            p.end();
            Entry e{};
            if (ref == root && Finder::candidate(name)) {
                try { guard(!Finder::virtualFile(lookup(ref,name).ref),30); }
                catch (Fault f) { if (f.code != 2) throw; }
            }
            int result = db_create(v, ref, name.c_str(), op == 9, &updates, &e);
            if (!mode && result == EEXIST) {
                auto old = lookup(ref, name);
                guard(!old.directory, 21);
                check(db_update(v, old.ref, &updates, &e));
            } else
                check(result);
            r.i(1);
            handle(r, e.ref);
            post(r, e);
            wcc(r, ref);
            break;
        }
        case 12:
        case 13: {
            auto s = p.name();
            p.end();
            auto e = lookup(ref, s);
            guard(!Finder::virtualFile(e.ref),30);
            guard((op == 13) == bool(e.directory), e.directory ? 21 : 20);
            check(db_remove(v, ref, s.c_str(), e.ref));
            wcc(r, ref);
            break;
        }
        case 14: {
            auto name = p.name();
            auto d = get(p);
            auto dest = p.name();
            p.end();
            auto old = lookup(ref, name);
            guard(!Finder::virtualFile(d) && !Finder::virtualFile(old.ref),30);
            u64 repl = 0;
            try {
                repl = lookup(d, dest).ref;
            } catch (Fault f) {
                if (f.code != 2) throw;
            }
            guard(!Finder::virtualFile(repl),30);
            if (repl == old.ref) repl = 0;
#ifdef DISKBRIDGE_IMAGE_LAB
            bool inject = false;
            if (img.replaceFault && !img.failAt && d == root && dest == "old.bin" &&
                repl == img.fixtureRef && !old.directory && old.length == 65539) {
                std::array<u8, LocalExport::marker.size()> sample{};
                size_t read = 0;
                check(db_read(v, old.ref, 16384, sample.data(), sample.size(), &read));
                inject =
                    read == sample.size() && !memcmp(sample.data(), LocalExport::marker.data(), sample.size());
                if (inject) check(persist());
            }
#endif
            check(db_rename(v, ref, name.c_str(), old.ref, d, dest.c_str(), repl));
#ifdef DISKBRIDGE_IMAGE_LAB
            if (inject) {
                // All the draft bytes must already match. Fail only the device
                // barrier for publishing that draft over the test document.
                img.failAt = img.selectedBarrier;
                img.armed = true;
                std::cerr << "Injecting a backing image sync error on the controlled replacement.\n";
            }
#endif
            wcc(r, ref);
            wcc(r, d);
            break;
        }
        case 16:
        case 17: {
            u64 pos = p.q();
            (void)p.q();
            bool plus = op == 17;
            if (plus) (void)p.i();
            auto bytes = std::min(p.i(), chunk);
            p.end();
            guard(bytes >= 300, 10005);
            post(r, stat(ref));
            r.q(0);
            bool last = iter(r, ref, pos, plus, bytes);
            r.i(0, last);
            break;
        }
        case 18: {
            p.end();
            DBState s{};
            check(db_state(v, &s));
            post(r, stat(ref));
            r.q(s.blocks * s.blockSize);
            r.q(s.freeBlocks * s.blockSize);
            r.q(s.freeBlocks * s.blockSize);
            r.q(s.blocks);
            r.q(s.freeBlocks);
            r.q(s.freeBlocks);
            r.i(0);
            break;
        }
        case 19: {
            p.end();
            post(r, stat(ref));
            r.i(chunk, chunk, 512, chunk, chunk, 512, 32768);
            r.q(maxFile);
            r.i(0, 100, 24);
            break;
        }
        case 20: {
            p.end();
            post(r, stat(ref));
            r.i(1, 255, 1, 1, 1, 1);
            break;
        }
        case 21: {
            (void)p.q();
            (void)p.i();
            p.end();
            check(persist());
            wcc(r, ref);
            r.q(verf);
            break;
        }
        default:
            throw Fault{10004};
        }
    }
    Bytes request(View msg) {
        pending = false;
        submitted = 0;
        In p{msg};
        Out r;
        u32 xid = p.i();
        r.i(xid, 1, 0, 0, 0);
        if (p.i() != 0 || p.i() != 2) throw BadXdr{};
        u32 prog = p.i(), vers = p.i(), op = p.i();
        auto flavor = p.i();
        In cred{p.opaque(400)};
        (void)p.i();
        (void)p.opaque(400);
        if (flavor == 1) {
            (void)cred.i();
            (void)cred.opaque(255);
            u32 uid = cred.i();
            if (uid != 0 && uid != getuid() && op != 0) {
                if (trace) std::cerr << "unexpected RPC uid\n";
                return {};
            }
        } else if (op && flavor != 0)
            throw BadXdr{};
        if (prog == 100005) {
            r.i(0);
            if (op == 1 && vers == 3) {
                auto a = p.opaque(1024);
                p.end();
                if (std::string_view((const char*)a.data(), a.size()) != img.exportName) {
                    r.i(13);
                    return r.b;
                }
                r.i(0);
                handle(r, root);
                r.i(1, 1);
            } else if (op != 0 && op != 3)
                throw BadXdr{};
            return r.b;
        }
        if (prog != 100003) {
            r.i(1);
            return r.b;
        }
        if (vers != 3) {
            r.i(2, 3, 3);
            return r.b;
        }
        if (op >= counts.size()) {
            r.i(3);
            return r.b;
        }
        counts[op]++;
        if (op == 2 || op == 7 || op == 8 || op == 9 || op == 12 || op == 13 || op == 14 || op == 21)
            img.delivery.begin();
        Out body;
        try {
            perform(p, body, op);
            if (op == 2 || op == 8 || op == 9 || op == 12 || op == 13 || op == 14) check(persist());
        } catch (Fault f) {
            if (trace && f.code != 2) std::cerr << "op " << op << " error " << f.code << "\n";
            body.b.clear();
            errorBody(body, op, f.code);
        } catch (BadXdr) {
            r.i(4);
            return r.b;
        }
        r.i(0);
        r.add(body.b);
        return r.b;
    }
    void report() {
        img.finish();
        img.completedGroups = batches;
        img.largestGroup = longest;
        img.totalConfirmed = confirmed;
        img.procedures = counts;
#ifdef DISKBRIDGE_IMAGE_LAB
        std::cout << "durableGroups=" << batches << " confirmed=" << confirmed << " refused=" << rejected
                  << " largest=" << longest << " ";
        std::cout << "stableWrites=" << stableWrites << " maxWrite=" << maxWrite << " maxRead=" << maxRead
                  << " ";
        for (size_t i = 0; i < counts.size(); ++i)
            if (counts[i]) std::cout << i << ":" << counts[i] << " ";
        std::cout << "\n";
#endif
    }
};
// One reader at a time on this stream. During a bulk commit the helper
// can drain future bytes into a bounded slab. It cannot access the volume,
// issue replies or decide which request to execute. Join before parsing.
struct Input {
    static constexpr size_t capacity = 24 * chunk;
    std::unique_ptr<u8[]> slab;
    int fd = -1;
    size_t begin = 0, end = 0;
    std::thread reader;
    std::atomic<bool> stop{false};
    ~Input() { join(); }
    void reset(int socket) {
        join();
        begin = end = 0;
        fd = socket;
    }
    void join() {
        if (reader.joinable()) {
            stop.store(true);
            reader.join();
        }
    }
    bool available() const { return end > begin; }
    void start(size_t mib) {
        const size_t bound = std::min(mib * chunk, capacity);
        const auto remainder = end - begin;
        if (remainder >= bound) return;
        if (!slab) slab.reset(new (std::nothrow) u8[capacity]);
        if (!slab) return;
        if (remainder && begin) memmove(slab.get(), slab.get() + begin, remainder);
        begin = 0;
        end = remainder;
        stop.store(false);
        try {
            reader = std::thread([this, bound]() {
                (void)pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
                while (end < bound && !stop.load()) {
                    ssize_t n = recv(fd, slab.get() + end, bound - end, MSG_DONTWAIT);
                    if (n > 0) {
                        end += size_t(n);
                        continue;
                    }
                    if (n == 0) break;
                    if (errno == EINTR) continue;
                    if (errno != EAGAIN && errno != EWOULDBLOCK) break;
                    pollfd ready{fd, POLLIN, 0};
                    if (poll(&ready, 1, 1) <= 0 || !(ready.revents & POLLIN)) break;
                }
            });
        } catch (const std::system_error&) {
            // If no worker is available, the main thread reads as usual.
        }
    }
    bool receive(u8* ptr, size_t n) {
        const size_t copied = std::min(n, end - begin);
        if (copied) {
            memcpy(ptr, slab.get() + begin, copied);
            begin += copied;
            ptr += copied;
            n -= copied;
        }
        while (n) {
            auto r = recv(fd, ptr, n, 0);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) return false;
            ptr += r;
            n -= size_t(r);
        }
        return true;
    }
    bool frame(u8* buf, View& data) {
        size_t used = 0;
        for (unsigned parts = 0;; parts++) {
            u8 h[4];
            if (parts > 48 || !receive(h, 4)) return false;
            u32 marker = In{h}.i(), len = marker & 0x7fffffff;
            if (len > maxFrame - used || !receive(buf + used, len)) return false;
            used += len;
            if (marker >> 31) break;
        }
        data = View(buf, used);
        return true;
    }
};
static bool deliver(int fd, Bytes& a) {
    Out header;
    header.i(0x80000000u | u32(a.size()));
    iovec parts[2]{{header.b.data(), 4}, {a.data(), a.size()}};
    for (int pos = 0; pos < 2;) {
        auto sent = writev(fd, parts + pos, 2 - pos);
        if (sent < 0 && errno == EINTR) continue;
        if (sent <= 0) return false;
        size_t n = size_t(sent);
        while (pos < 2 && n >= parts[pos].iov_len) {
            n -= parts[pos].iov_len;
            ++pos;
        }
        if (n && pos < 2) {
            parts[pos].iov_base = (u8*)parts[pos].iov_base + n;
            parts[pos].iov_len -= n;
        }
    }
    return true;
}
static bool writeMessage(View data) {
    if (data.size() < 24) return false;
    In p{data.subspan(4)};
    return p.i() == 0 && p.i() == 2 && p.i() == 100003 && p.i() == 3 && p.i() == 7;
}
// Fixed reply budget. Complete this socket's prior writes before any read,
// namespace operation or COMMIT, even when future packets are already buffered.
struct Group {
    std::array<Bytes, maxCalls> responses;
    Input& stream;
    local_ntfs::WaitBudget budget;
    size_t count = 0;
    u64 bytes = 0, begin = nanos(), engine = 0;
    explicit Group(Input& input) : stream(input) {}
    void add(Bytes packet, u32 size) {
        responses[count++] = std::move(packet);
        bytes += size;
    }
    bool complete(int fd, Server& host, const char* reason) {
        if (!count) return true;
        const u64 pending = nanos();
        if (count >= host.policy.window && bytes >= 4 * chunk) stream.start(host.policy.ahead);
        const bool success = host.persist() == 0;
        const u64 synced = nanos();
        ++host.batches;
        host.longest = std::max<u64>(host.longest, count);
        if (success)
            host.confirmed += count;
        else {
            host.rejected += count;
            std::cerr << "op 7 error 5, failed group of " << count << "\n";
        }
        // Send complete RPC records individually after persisting. Coalescing
        // replies is unnecessary and makes individual responses harder to trace.
        bool sent = true;
        for (size_t i = 0; i < count; i++) {
            auto& packet = responses[i];
            if (!success) {
                Out r;
                r.i(In{packet}.i(), 1, 0, 0, 0, 0);
                Server::errorBody(r, 7, 5);
                packet = std::move(r.b);
            }
            if (!deliver(fd, packet)) {
                sent = false;
                break;
            }
        }
        host.img.delivery.end(sent);
        stream.join();
#ifdef DISKBRIDGE_DIRECT_TRIAL
        FILE* output = host.img.samples;
        const bool sample = output && host.batches <= 16384;
#else
        FILE* output = stderr;
        const bool sample = host.timings;
#endif
        if (sample) {
            DBMetrics m{};
            db_metrics(host.v, &m);
            fprintf(output, "group %llu %llu %zu %llu %llu %llu %llu %s %d %llu %llu %zu %u %u %llu\n",
                    begin, nanos(), count, bytes, pending - begin - engine, engine, synced - pending,
                    reason, int(success && sent), m.deviceWriteBytes, m.barriers, stream.end - stream.begin,
                    unsigned(host.profile), budget.waits, static_cast<unsigned long long>(budget.spent));
#ifdef DISKBRIDGE_DIRECT_TRIAL
            fprintf(output, "io %llu %llu %llu %llu %llu %llu\n", m.deviceReads, m.deviceWrites, m.stored,
                    m.streamed, m.waitNanos, host.img.flushTime ? host.img.flushTime->load() : 0ull);
#endif
        }
#if defined(DISKBRIDGE_DIRECT_TRIAL) && defined(DISKBRIDGE_QUEUE_TRIAL)
        // The completed group is already durable and its replies are sent.
        // Never change a busy queue, on an error or without the private log.
        if (sample && sent && success && !host.img.study.done()) {
            auto& study = host.img.study;
            unsigned prev = study.index();
            int status = 0;
            if (study.next(unsigned(count), bytes, synced - begin)) {
                auto option = study.choices[study.index()];
                status = db_trial_queue_mode(host.v, option.depth, option.bytes, option.aligned);
                if (status) study.stop(prev);
            }
            if (prev != study.index() || study.done()) {
                fprintf(output, "queue %llu %u %u %d %d\n", host.batches, prev, study.index(),
                        int(study.done()), status);
            }
        }
#endif
        count = 0;
        return sent;
    }
};
static bool reply(Input& in, Server& host) {
    const int fd = in.fd;
    host.refresh();
    Group group(in);
    for (;;) {
        View data;
        if (!in.frame(host.frameSpace.get(), data)) {
            (void)group.complete(fd, host, "eof");
            return false;
        }
        if (group.count && !writeMessage(data) && !group.complete(fd, host, "fence")) return false;
        Bytes response;
        const auto start = nanos();
        try {
            response = host.request(data);
        } catch (BadXdr) {
            (void)group.complete(fd, host, "invalid");
            return false;
        }
        group.engine += nanos() - start;
        if (!host.pending) {
            const bool sent = group.complete(fd, host, "other") && !response.empty() && deliver(fd, response);
            host.img.delivery.end(sent);
            return sent;
        }
        group.add(std::move(response), host.submitted);
        if (group.count >= host.policy.window) return group.complete(fd, host, "limit");
        if (in.available()) continue;
        pollfd ready{fd, POLLIN, 0};
        int status = poll(&ready, 1, 0);
        if (!status && group.budget.allow(host.submitted, group.count, host.policy.waitMillis)) {
            // Charge actual waiting time, not the number of context switches.
            // Each poll waits at most one tick, only on a large WRITE.
            const u64 before = nanos();
            status = poll(&ready, 1, 1);
            group.budget.account(nanos() - before);
        } else if (!status && host.submitted >= 65536) {
            return group.complete(fd, host, "budget");
        }
        if (status <= 0 || !(ready.revents & POLLIN)) return group.complete(fd, host, "idle");
    }
}
static void serve(LocalExport& target, const std::string& mode, int stop = STDIN_FILENO,
                  const std::function<void()>& onReady = {}, const std::string& socketDir = ".") {
    require(getuid() != 0 && geteuid() == getuid() && privateDirectory(socketDir.c_str()),
            "private unprivileged socket directory required");
#ifdef DISKBRIDGE_IMAGE_LAB
    require(socketDir == "." && privateDirectory("state"), "private journal required");
    const bool kernel = mode == "mount" || mode == "mount-safe" || mode == "mount-replace";
#else
    constexpr bool kernel = true;
    require(mode == "mount" && stop >= 0 && onReady && target.exportName.starts_with("/DiskBridge-"),
            "local kernel mount required");
#endif
    require(target.v && target.info.root, "missing export root");
    // This worker serves active foreground file I/O only. No system tuning.
    (void)pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
    umask(0077);
    signal(SIGPIPE, SIG_IGN);
    Server h(target);
    Input in;
#ifdef DISKBRIDGE_IMAGE_LAB
    if (!kernel && getenv("DBPROOF_TEST_WIDE")) h.policy = {maxCalls, 0, 2};
    if (getenv("DBPROOF_CALIBRATE") && (mode == "batch" || mode == "mount-safe" || mode == "mount")) h.enablePilot();
#endif
    int listener = socket(AF_UNIX, SOCK_STREAM, 0);
    require(listener >= 0, "AF_UNIX");
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    a.sun_len = sizeof a;
    const auto socketPath = socketDir == "." ? "svc" : socketDir + "/svc";
    require(socketPath.size() < sizeof(a.sun_path), "private endpoint too long");
    memcpy(a.sun_path, socketPath.c_str(), socketPath.size() + 1);
    require(bind(listener, (sockaddr*)&a, sizeof a) == 0 && listen(listener, 8) == 0, "private socket");
    std::vector<pollfd> all = {{stop, POLLIN, 0}, {listener, POLLIN, 0}};
#ifdef DISKBRIDGE_IMAGE_LAB
    if (onReady) onReady();
    else std::cout << "ready" << std::endl;
#else
    onReady();
#endif
    for (;;) {
        int n = poll(all.data(), unsigned(all.size()), in.slab ? 1000 : -1);
        if (n == 0) {
            in.slab.reset();
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        require(n > 0, "poll");
        if (all.front().revents) break;
        for (size_t i = all.size(); i-- > 2;) {
            if (!all[i].revents) continue;
            in.reset(all[i].fd);
            bool live = true;
            do {
                live = reply(in, h);
            } while (live && in.available());
            if (!live) {
                close(all[i].fd);
                all.erase(all.begin() + i);
            }
        }
        if (all[1].revents) {
            int fd = accept(listener, nullptr, nullptr);
            if (fd < 0) continue;
            uid_t uid;
            gid_t gid;
            timeval tv{3, 0};
            if (all.size() >= 16 || getpeereid(fd, &uid, &gid) != 0 || uid != (kernel ? 0 : getuid()) ||
                setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) ||
                setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv)) {
                close(fd);
                continue;
            }
            // Use macOS defaults. Altering these on an accepted local socket
            // also changes backpressure seen by the kernel sender.
            all.push_back({fd, POLLIN, 0});
        }
    }
    for (size_t i = 1; i < all.size(); ++i) close(all[i].fd);
    unlink(socketPath.c_str());
    h.report();
}
