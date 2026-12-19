// SPDX-License-Identifier: MIT
#include "collect.hpp"
#include "check.hpp"
using local_ntfs::WaitBudget;

int main() {
    constexpr std::size_t large = 1u << 20;
    // A simple count of polls can end a busy batch after only tens of
    // microseconds. The adaptive mode must allow another short gap.
    WaitBudget bulk;
    for (unsigned i = 0; i < 12; ++i) {
        CHECK(bulk.allow(large, 4 + i, 2));
        bulk.account(75000);
    }
    CHECK(!bulk.allow(16384, 1, 2));
    bulk.account(1100000);
    CHECK(!bulk.allow(large, 20, 2));
    CHECK(!bulk.allow(large, 2, 2));

    WaitBudget control;
    CHECK(!control.allow(large, 16, 0));
    CHECK(!control.allow(4096, 1, 0));
    CHECK(control.allow(65536, 1, 2));
    control.account(2000000);
    CHECK(!control.allow(65536, 2, 2));
    using namespace local_ntfs;
    CHECK(defaultProfile == 10 && selectable(defaultProfile));
    CHECK(!selectable(11));  // Avoid stalls seen with 80+ pending requests.
    CHECK(!selectable(9) && !selectable(255));
    const auto policy = options[defaultProfile];
    CHECK(policy.window == 72 && policy.ahead == 0 && policy.waitMillis == 10);
    for (const auto& v : options) CHECK(v.window <= 72);
    Delivery state;
    CHECK(!state.uncertain());
    state.begin();
    CHECK(state.uncertain());
    state.end(true);
    CHECK(!state.uncertain());
    state.end(false); // Dropped read-only reply.
    CHECK(!state.uncertain());
    state.begin();
    state.begin(); // Multiple WRITE calls in a group.
    state.end(false);
    state.begin();
    state.end(true);
    CHECK(state.uncertain()); // A later reply cannot certify the lost one.
    // Never allow a queued prefix to exceed the calibrated 72-request ceiling.
    static_assert(options[defaultProfile].window<=72);
    WaitBudget paced;
    CHECK(!paced.allow(large, 0, policy.waitMillis));
    for (unsigned i = 1; i <= 20; ++i) {
        CHECK(!paced.allow(4096, i, policy.waitMillis));
        CHECK(paced.allow(large, i, policy.waitMillis));
        paced.account(500000);
    }
    CHECK(!paced.allow(large, 21, policy.waitMillis));
    std::cout << "PASS bounded active-stream wait, elapsed-time limit, no small-edit delay\n";
}
