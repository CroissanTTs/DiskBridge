// SPDX-License-Identifier: MIT
import Foundation

@main struct SetupTests {
    static func main() {
        // A trial activation cannot silently broaden access to whole volumes.
        let whole = AccessScope.whole
        precondition(whole.key != AccessScope.trial.key && whole.key != "automaticExternalNTFS")
        precondition(whole.explanation.simplified.contains("整卷") && !whole.explanation.simplified.contains("Bench"))
        precondition(AccessScope.trial.explanation.simplified.contains("Bench"))
        let old: [String: Bool] = ["trialExternalNTFS": true, "trialExternalNTFS.authorized": true,
                                   "automaticExternalNTFS": true, "automaticExternalNTFS.authorized": true]
        precondition(!whole.approved(in: { old[$0] == true }))
        precondition(AccessScope.trial.approved(in: { old[$0] == true }))
        precondition(!whole.approved(in: { $0 == whole.key }))
        precondition(whole.approved(in: { $0 == whole.approvedKey }))
        precondition(AccessScope.current == whole)
        var s = AccessSetup()
        precondition(s.phase == .intro && !s.complete && s.confirm() == nil)
        precondition(s.begin(attached: true) == nil)
        s.openSettings()
        precondition(s.phase == .settings && s.confirm() == nil && !s.complete)
        s.verify()
        precondition(s.phase == .searching && s.wantsDrive && !s.complete)
        s.catalogUnavailable()
        precondition(s.phase == .unavailable && !s.complete)
        s.verify()
        precondition(s.begin(attached: false) == nil && s.phase == .waiting)
        precondition(s.confirm() == nil && !s.complete)
        s.verify()
        precondition(s.phase == .searching && s.confirm() == nil)
        precondition(s.begin(attached: false) == nil && s.phase == .waiting)
        s.postpone()
        precondition(s.phase == .intro && s.begin(attached: true) == nil && !s.complete)
        s.verify()
        precondition(s.begin(attached: false) == nil && s.phase == .waiting)
        let stale = s.begin(attached: true)!
        precondition(s.phase == .checking && s.confirm() == nil && s.begin(attached: true) == nil)
        s.postpone()
        precondition(!s.result(.granted, ticket: stale) && !s.complete)
        precondition(s.begin(attached: true) == nil)
        for _ in 0..<4 {
            s.openSettings()
            precondition(s.phase == .settings && s.begin(attached: true) == nil)
            s.verify()
            let ticket = s.begin(attached: true)!
            precondition(s.result(.denied, ticket: ticket))
            precondition(s.confirm() == nil && !s.complete && s.phase == .denied)
            precondition(!s.result(.granted, ticket: ticket))
        }
        for failure in [AccessSetup.Result.unavailable, .changed] {
            s.verify()
            let ticket = s.begin(attached: true)!
            precondition(s.result(failure, ticket: ticket))
            precondition(!s.complete && s.confirm() == nil)
        }
        s.verify()
        let valid = s.begin(attached: true)!
        precondition(!s.result(.granted, ticket: stale))
        precondition(s.result(.granted, ticket: valid) && s.phase == .verified)
        // Revocation, unplugging and delayed replies between Verify and
        // Finish must not unlock automatic mounts.
        let refused = s.confirm()!
        precondition(s.phase == .checking && !s.complete && s.confirm() == nil)
        precondition(s.result(.denied, ticket: refused) && !s.complete)
        s.verify()
        let again = s.begin(attached: true)!
        precondition(s.result(.granted, ticket: again))
        let interrupted = s.confirm()!
        s.postpone()
        precondition(!s.result(.granted, ticket: interrupted) && !s.complete)
        s.verify()
        let last = s.begin(attached: true)!
        precondition(s.result(.granted, ticket: last) && !s.complete)
        let fresh = s.confirm()!
        precondition(!s.result(.granted, ticket: last) && !s.complete)
        precondition(s.result(.granted, ticket: fresh) && s.complete)
        s.openSettings()
        s.postpone()
        precondition(s.complete)
        s.revoke()
        precondition(s.phase == .denied && !s.complete && s.confirm() == nil)
        let saved = AccessSetup(complete: true)
        precondition(saved.complete)
        print("PASS delayed opt-in, no hardware, retries, postponed/stale probes, real confirmation, revocation")
    }
}
