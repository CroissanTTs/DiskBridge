// SPDX-License-Identifier: MIT
import Foundation
import Security

// Finder volumes and the driver work without the optional desktop tools.
enum Companion {
    enum Failure:Error{case missing,untrusted}
    static func location(host:URL)->URL{
        host.deletingLastPathComponent().appendingPathComponent("DiskBridgeTools.app",isDirectory:true)
    }
    static func verified(host:URL=Bundle.main.bundleURL,info:[String:Any]=Bundle.main.infoDictionary ?? [:])throws->URL {
        let url=location(host:host)
        guard FileManager.default.fileExists(atPath:url.path) else{throw Failure.missing}
        let id="app.diskbridge.desktop.tools"
        guard url.resolvingSymlinksInPath().path.utf8.elementsEqual(url.path.utf8),
              let version=info["CFBundleShortVersionString"] as? String,
              let build=info["CFBundleVersion"] as? String,
              let meta=Bundle(url:url)?.infoDictionary,
              meta["CFBundleIdentifier"] as? String==id,
              meta["CFBundleExecutable"] as? String=="DiskBridgeTools",
              meta["CFBundleShortVersionString"] as? String==version,
              meta["CFBundleVersion"] as? String==build,
              let task=SecTaskCreateFromSelf(nil),
              let groups=SecTaskCopyValueForEntitlement(task,"com.apple.security.application-groups" as CFString,nil) as? [String],
              groups.count==1,let team=groups.first?.split(separator:".").first,
              team.wholeMatch(of:/[A-Z0-9]{10}/) != nil,
              groups[0]=="\(team).app.diskbridge.desktop" else{throw Failure.untrusted}
        let rule="anchor apple generic and identifier \"\(id)\" and certificate leaf[subject.OU] = \"\(team)\""
        var code:SecStaticCode?
        var requirement:SecRequirement?
        let flags=SecCSFlags(rawValue:0)
        guard SecStaticCodeCreateWithPath(url as CFURL,flags,&code)==errSecSuccess,let code,
              SecRequirementCreateWithString(rule as CFString,flags,&requirement)==errSecSuccess,let requirement,
              SecStaticCodeCheckValidity(code,SecCSFlags(rawValue:kSecCSStrictValidate|kSecCSCheckNestedCode),requirement)==errSecSuccess
        else{throw Failure.untrusted}
        return url
    }
}
