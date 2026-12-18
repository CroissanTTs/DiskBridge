// SPDX-License-Identifier: MIT
import Foundation
import IOKit

// Resolve only the IOMedia object already selected by FSKit. Never enumerate
// disks, open /dev, invoke diskutil or wait on Disk Arbitration during a mount.
enum MediaScope:Equatable {
    case external, image, protected

    static func classify(location:String?,bus:String?,whole:Bool,hint:String?) -> Self {
        let dataHints:Set<String>=["Windows_NTFS","Microsoft Basic Data","EBD0A0A2-B9E5-4433-87C0-68B6B72699C7"]
        // A whole NTFS superfloppy can have an empty hint. Never allow that
        // fallback for a partition, including recovery and EFI partitions.
        guard let hint,dataHints.contains(hint) || (whole && hint.isEmpty) else{return .protected}
        if location=="External" {return .external}
        if location=="File" && bus=="Virtual Interface" {return .image}
        return .protected
    }

    static func resolve(bsd:String,blockSize:UInt64,blocks:UInt64) -> Self {
        let size=blockSize.multipliedReportingOverflow(by:blocks)
        guard !size.overflow,size.partialValue>0,bsd.wholeMatch(of:/disk[0-9]+(?:s[0-9]+)?/) != nil,
              let match=IOBSDNameMatching(kIOMainPortDefault,0,bsd) else{return .protected}
        let node=IOServiceGetMatchingService(kIOMainPortDefault,match)
        guard node != 0 else{return .protected}
        defer{IOObjectRelease(node)}
        func field(_ name:String)->Any?{
            IORegistryEntryCreateCFProperty(node,name as CFString,kCFAllocatorDefault,0)?.takeRetainedValue()
        }
        guard IOObjectConformsTo(node,"IOMedia") != 0,field("BSD Name") as? String==bsd,
              field("Leaf") as? Bool==true,field("Writable") as? Bool==true,
              (field("Size") as? NSNumber)?.uint64Value==size.partialValue,
              let whole=field("Whole") as? Bool,
              let attrs=IORegistryEntrySearchCFProperty(node,kIOServicePlane,"Protocol Characteristics" as CFString,
                  kCFAllocatorDefault,IOOptionBits(kIORegistryIterateRecursively | kIORegistryIterateParents))
                as? [String:Any] else{return .protected}
        return classify(location:attrs["Physical Interconnect Location"] as? String,
                        bus:attrs["Physical Interconnect"] as? String,whole:whole,
                        hint:field("Content Hint") as? String)
    }
}
