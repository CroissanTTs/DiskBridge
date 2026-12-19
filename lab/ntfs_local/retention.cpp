// SPDX-License-Identifier: MIT
// Large-session journal test. The real image is opened read-only. The two
// synthetic zero ranges are never written to it and do not represent I/O rates.
#include "interruption.hpp"
#include "ledger.hpp"
#include "writer.hpp"
#include <iostream>
#include <csignal>
#include <sys/resource.h>
using namespace db;
namespace {
constexpr U64 MiB = 1ull << 20, GiB = 1024 * MiB;
constexpr U64 first = GiB + 3 * GiB / 4;
struct Logical : RAMChanges {
    using RAMChanges::RAMChanges;
    U64 payload = 0;
    bool damaged = false;
    void readFile(U64 at, Out out, U64, bool = false) override {
        if ((at >= first && at + out.size() <= first + 3 * GiB) ||
            (at >= 6 * GiB && at + out.size() <= 9 * GiB)) {
            payload += out.size();
            base.read(at, out);
            if (damaged && at == first) out.front() = 1;
        } else
            RAMChanges::read(at, out);
    }
};
// Simulate a short write in the unpublished generation. The soft limit and
// signal disposition apply to this test process only and are restored before
// recovery. Neither the base image nor the mounted drive is opened for writing.
void interruptedRotation(Image& source) {
    Logical disk(source);
    Home home;
    std::filesystem::path directory;
    {
        Ledger log(home.folder, disk);
        log.recover();
        Writer writer(disk, log);
        writer.start();
        Pages unchanged;
        for (U64 at = 0; at < 4 * MiB; at += pageBytes) {
            auto& p = unchanged[at];
            disk.read(at, p.before);
            p.after = p.before;
        }
        const auto zero = digest(Page{});
        for (U64 i = 0; i < 4; ++i) {
            Receipt run{first + i * 256 * MiB, std::vector<Digest>(256 * MiB / pageBytes, zero)};
            log.prepare(unchanged, {run}, {});
            log.confirm();
        }
        for (unsigned j = 0; j < 3; ++j) {
            log.prepare(unchanged, {}, {});
            log.confirm();
        }
        for (auto& entry : std::filesystem::directory_iterator(home.folder))
            if (entry.is_directory()) directory = entry.path();
        auto session = directory / "session";
        struct stat before{}, after{};
        CHECK(lstat(session.c_str(), &before) == 0 && S_ISDIR(before.st_mode));
        struct rlimit normal{};
        CHECK(!getrlimit(RLIMIT_FSIZE, &normal) && normal.rlim_cur > MiB);
        auto small = normal;
        small.rlim_cur = MiB;
        auto handler = signal(SIGXFSZ, SIG_IGN);
        CHECK(handler != SIG_ERR && !setrlimit(RLIMIT_FSIZE, &small));
        bool refused = false;
        try {
            log.prepare(unchanged, {}, {});
        } catch (const Fault& error) {
            refused = error.number == EFBIG;
        }
        CHECK(!setrlimit(RLIMIT_FSIZE, &normal) && signal(SIGXFSZ, handler) != SIG_ERR);
        CHECK(refused && std::filesystem::is_directory(directory / "rotation"));
        CHECK(!lstat(session.c_str(), &after) && before.st_ino == after.st_ino);
        CHECK(!std::filesystem::exists(session / "pending"));
    }
    CHECK(Ledger::review(home.folder, disk));
    Ledger reboot(home.folder, disk);
    CHECK(!std::filesystem::exists(directory / "rotation"));
    auto recovered = reboot.recover();
    CHECK(recovered.adoptDirty && !recovered.rolledBack && recovered.verified >= GiB / pageBytes);
    Writer reopened(disk, reboot);
    reopened.start();
    reopened.finish();
    CHECK(!reboot.hasHistory());
    std::cout << "PASS partial rotation refused, original generation recovered and checked\n";
}
} // namespace
int main(int argc, char** argv) try {
    CHECK(argc == 2);
    Image source(argv[1]);
    CHECK(source.capacity() == 10 * GiB);
    Logical disk(source);
    Inspector fs(disk);
    auto empty = audit(fs);
    Home home;
    Ledger log(home.folder, disk);
    log.recover();
    Writer writer(disk, log);
    writer.start();
    // 24 batches covering two disjoint 3 GiB extents. Keep the real MFT
    // and its mirror outside the synthetic data. Record the actual boot page.
    Pages same;
    disk.read(0, same[0].before);
    same[0].after = same[0].before;
    auto zero = digest(Page{});
    for (U64 start : {first, 6 * GiB}) {
        for (auto at = start; at < start + 3 * GiB; at += fs.g.cluster)
            CHECK(!bit(empty.allocation, at / fs.g.cluster));
        for (U64 i = 0; i < 12; ++i) {
            Receipt r{start + i * 256 * MiB, std::vector<Digest>(256 * MiB / pageBytes, zero)};
            log.prepare(same, {std::move(r)}, {});
            log.confirm();
        }
    }
    // Grow the history past its automatic compaction threshold using real
    // unchanged pages. Compaction must keep the old authenticated digests.
    Pages pressure;
    for (U64 at = 0; at < 4 * MiB; at += pageBytes) {
        auto& p = pressure[at];
        disk.read(at, p.before);
        p.after = p.before;
    }
    disk.payload = 0;
    for (unsigned i = 0; i < 3; ++i) {
        log.prepare(pressure, {}, {});
        log.confirm();
    }
    std::cout << "Payload bytes reread while compacting: " << disk.payload << std::endl;
    CHECK(disk.payload == 0);
    // One more full 3,800 MiB replacement must fit after a packing pass.
    // Pin the old directory so inode reuse cannot hide another rotation.
    std::filesystem::path session;
    for (auto& entry : std::filesystem::directory_iterator(home.folder))
        if (entry.is_directory()) session = entry.path() / "session";
    int pinned = open(session.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    struct stat prior{}, current{};
    CHECK(pinned >= 0 && fstat(pinned, &prior) == 0);
    for (U64 j = 0; j < 3800; j += 64) {
        const auto base = j < 3072 ? first + j * MiB : 6 * GiB + (j - 3072) * MiB;
        const auto n = std::min<U64>(3800 - j, 64);
        Receipts replacements;
        for (U64 i = 0; i < n; ++i)
            replacements.push_back({base + i * MiB, std::vector<Digest>(MiB / pageBytes, zero)});
        log.prepare(same, replacements, {});
        log.confirm();
    }
    CHECK(lstat(session.c_str(), &current) == 0 && close(pinned) == 0);
    CHECK(prior.st_dev == current.st_dev && prior.st_ino == current.st_ino);
    CHECK(disk.payload == 0);
    std::cout << "PASS 3,800 MiB replacement fits without a second packing pass\n";
    disk.damaged = true;
    REJECT(EIO, log.verifyCommitted());
    disk.damaged = false;
    disk.payload = 0;
    writer.finish();
    CHECK(disk.payload >= 6 * GiB);
    std::cout << "PASS compacted receipt survived, damage rejected, clean close checked 6 GiB\n";
    interruptedRotation(source);
} catch (const Fault& f) {
    std::cerr << f.what() << " " << f.number << std::endl;
    return 1;
}
