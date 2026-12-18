#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the original NTFS core, FSKit module and desktop control helper."""

import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / ".work"
OUT = WORK / "release"
PRODUCT = "DiskBridgeNTFS"
MINIMUM = "26.4"


def need(ok, message):
    if not ok:
        raise RuntimeError(message)


def run(*argv, capture=False):
    args = [str(a) for a in argv]
    return subprocess.run(
        args,
        cwd=ROOT,
        stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE if capture else None,
        check=True,
    ).stdout


def engine():
    run(
        "cmake",
        "-S",
        ROOT,
        "-B",
        OUT,
        "-DCMAKE_BUILD_TYPE=Release",
        f"-DCMAKE_OSX_DEPLOYMENT_TARGET={MINIMUM}",
    )
    run("cmake", "--build", OUT, "--parallel", "4", "--target", "bridgefs")


def build(callback_tests=False):
    engine()
    options = [
        "xcrun",
        "swiftc",
        "-swift-version",
        "6",
        "-parse-as-library",
        "-warnings-as-errors",
        "-O",
        "-target",
        "arm64-apple-macos" + MINIMUM,
        "-framework",
        "FSKit",
    ]
    common = sorted((ROOT / "macos/Common").glob("*.swift"))
    run(
        *options,
        "-application-extension",
        # Match the entry point Xcode chooses for com.apple.product-type.extensionkit-extension.
        # A standalone Swift main returns before FSKit receives its probe.
        "-Xlinker", "-e", "-Xlinker", "_NSExtensionMain",
        "-I",
        ROOT / "native/public",
        "-module-name",
        PRODUCT,
        *common,
        *sorted((ROOT / "macos/Extension").glob("*.swift")),
        OUT / "native/libbridgefs.a",
        "-lc++",
        "-o",
        OUT / PRODUCT,
    )
    run(
        *options,
        *common,
        *sorted((ROOT / "macos/HostShared").glob("*.swift")),
        *sorted((ROOT / "macos/Control").glob("*.swift")),
        "-o",
        OUT / "DiskBridgeControl",
    )
    shared=sorted((ROOT / "macos/HostShared").glob("*.swift"))
    run(*options,*common,*shared,*sorted((ROOT/"macos/Menu").glob("*.swift")),"-o",OUT/"DiskBridge")
    if callback_tests:
        run(*options,*common,*shared,*[ROOT/"macos/Menu"/(component+".swift") for component in ("Inventory","Companion","MenuModel")],
            *sorted((ROOT/"macos/MenuTests").glob("*.swift")),"-o",OUT/"MenuCase")
        run(OUT/"MenuCase")
        run(*options, "-I", ROOT/"native/public", *common,
            *[ROOT / "macos/Extension" / (name+".swift") for name in ("Device", "Volume", "Metadata")],
            *sorted((ROOT/"macos/Tests").glob("*.swift")),
            OUT/"native/libbridgefs.a", "-lc++", "-o", OUT/"native/volume_case")
    symbols = run("xcrun", "nm", "-g", OUT / PRODUCT, capture=True).decode().splitlines()
    need(any(line.endswith(" U _NSExtensionMain") for line in symbols)
        and any(line.endswith(" T _main") for line in symbols), "Missing extension launcher or Swift entry")
    libraries = (
        run("/usr/bin/otool", "-L", OUT / PRODUCT, capture=True)
        .decode()
        .splitlines()[1:]
    )
    need(
        all(
            line.strip().startswith(
                ("/System/Library/", "/usr/lib/", "@rpath/libswift")
            )
            for line in libraries
        ),
        "Unexpected library in native driver",
    )
    need(any("FSKit.framework" in line for line in libraries), "Missing FSKit")
    print("Native arm64 driver built with system libraries only", flush=True)


def credential(module_id):
    profile = (
        Path(
            os.environ.get("DISKBRIDGE_PROFILE", WORK / "config/fskit.provisionprofile")
        )
        .expanduser()
        .resolve()
    )
    need(
        profile.is_file(),
        "Set DISKBRIDGE_PROFILE to the local macOS FSKit development profile",
    )
    packet = plistlib.loads(
        run("/usr/bin/security", "cms", "-D", "-i", profile, capture=True)
    )
    values = packet["Entitlements"]
    team = values["com.apple.developer.team-identifier"]
    need(
        re.fullmatch(r"[A-Z0-9]{10}", team)
        and packet["ExpirationDate"] > datetime.datetime.utcnow(),
        "Invalid or expired development profile",
    )
    need(
        values.get("com.apple.application-identifier") == f"{team}.{module_id}"
        and values.get("com.apple.developer.fskit.fsmodule") is True,
        "Profile needs this module and FSKit",
    )
    current = run(
        "/usr/bin/security", "find-identity", "-v", "-p", "codesigning", capture=True
    ).decode()
    choices = {
        hashlib.sha1(cert).hexdigest().upper()
        for cert in packet["DeveloperCertificates"]
    }
    # security find-identity identifies certificates by their SHA-1 fingerprint.
    matches = [
        key
        for key in choices
        if re.search(r"\b" + key + r' "Apple Development:', current)
    ]
    need(
        len(matches) == 1,
        "Expected one usable Apple Development identity in this profile",
    )
    return profile, team, matches[0]


def definition(app, identifier):
    entries = {}
    for hint in [
        "Windows_NTFS",
        "EBD0A0A2-B9E5-4433-87C0-68B6B72699C7",
        "Partitionless",
    ]:
        match = {"Leaf": True}
        if hint == "Partitionless":
            match["Whole"] = True
        else:
            match["Content Hint"] = hint
        entries[hint] = {"FSProbeOrder": 100, "FSMediaProperties": match}
    return {
        "CFBundleIdentifier": identifier,
        "CFBundleDevelopmentRegion": "en",
        "DTPlatformName": "macosx",
        "DTPlatformVersion": run(
            "xcrun", "--sdk", "macosx", "--show-sdk-version", capture=True
        )
        .decode()
        .strip(),
        "DTSDKName": "macosx"
        + run("xcrun", "--sdk", "macosx", "--show-sdk-version", capture=True)
        .decode()
        .strip(),
        "DTSDKBuild": run(
            "xcrun", "--sdk", "macosx", "--show-sdk-build-version", capture=True
        )
        .decode()
        .strip(),
        "CFBundleVersion": app["CFBundleVersion"],
        "CFBundleShortVersionString": app["CFBundleShortVersionString"],
        "CFBundleName": PRODUCT,
        "CFBundleDisplayName": "盘桥 NTFS",
        "CFBundleExecutable": PRODUCT,
        "CFBundlePackageType": "XPC!",
        "CFBundleInfoDictionaryVersion": "6.0",
        "CFBundleSupportedPlatforms": ["MacOSX"],
        "LSMinimumSystemVersion": MINIMUM,
        "EXAppExtensionAttributes": {
            "EXExtensionPointIdentifier": "com.apple.fskit.fsmodule",
            "FSShortName": "diskbridgentfs",
            "FSActivateOptionSyntax": {"shortOptions": "g:m:o:u:"},
            "FSCheckOptionSyntax": {"shortOptions": "nq"},
            "FSPersonalities": {
                "DiskBridgeNTFS": {
                    "FSName": "盘桥 NTFS",
                    "FSfileObjectsAreCaseSensitive": False,
                }
            },
            "FSSupportsBlockResources": True,
            "FSSupportsKernelOffloadedIO": False,
            "FSVolumeAlwaysIgnoreOwnership": True,
            "FSSupportsGenericURLResources": False,
            "FSSupportsPathURLs": False,
            "FSSupportsServerURLs": False,
            "FSMediaTypes": entries,
        },
    }


def embed(path):
    app = Path(path).resolve(strict=True)
    base = app.parent.parent
    need(
        base.parent == ROOT / ".runtime"
        and base.name.startswith("bundle-")
        and app == base / "dist/DiskBridge.app",
        "Sign only inside a new package staging directory",
    )
    contents = app / "Contents"
    info = plistlib.loads((contents / "Info.plist").read_bytes())
    host = info["CFBundleIdentifier"]
    module = host + ".filesystem"
    need(
        host == "app.diskbridge.desktop"
        and info["CFBundleShortVersionString"]
        == json.loads((ROOT / "package.json").read_text())["version"],
        "Bundle identity mismatch",
    )
    profile, team, identity = credential(module)
    build()
    tools=app.parent/"DiskBridgeTools.app"
    need(tools.is_dir() and not tools.is_symlink() and info.get("LSUIElement") is True and
        plistlib.loads((tools/"Contents/Info.plist").read_bytes())["CFBundleIdentifier"]==host+".tools",
        "Invalid native host or tools")
    (contents/"MacOS").mkdir()
    shutil.copy2(OUT/"DiskBridge",contents/"MacOS/DiskBridge")
    plug = contents / "Extensions" / f"{PRODUCT}.appex"
    pc = plug / "Contents"
    (pc / "MacOS").mkdir(parents=True)
    (pc / "Info.plist").write_bytes(plistlib.dumps(definition(info, module)))
    shutil.copy2(OUT / PRODUCT, pc / "MacOS" / PRODUCT)
    shutil.copy2(profile, pc / "embedded.provisionprofile")
    control = contents / "Helpers/DiskBridgeControl"
    control.parent.mkdir(exist_ok=True)
    shutil.copy2(OUT / "DiskBridgeControl", control)
    group = {"com.apple.security.application-groups": [f"{team}.{host}"]}
    privileges = {
        **group,
        "com.apple.security.app-sandbox": True,
        "com.apple.developer.fskit.fsmodule": True,
        "com.apple.developer.team-identifier": team,
        "com.apple.application-identifier": f"{team}.{module}",
    }
    with tempfile.TemporaryDirectory(dir=WORK) as folder:

        def sign(target, key, rules):
            name = Path(folder) / (key + ".entitlements")
            name.write_bytes(plistlib.dumps(rules))
            run(
                "/usr/bin/codesign",
                "--force",
                "--sign",
                identity,
                "--timestamp=none",
                "--identifier",
                key,
                "--entitlements",
                name,
                "--generate-entitlement-der",
                target,
            )
            run("/usr/bin/codesign", "--verify", "--strict", target)

        # Electron ships binaries with linker signatures. Re-seal each
        # nested bundle before signing the host, preserving its identifier.
        for nested in sorted((tools / "Contents/Frameworks").iterdir()):
            if nested.suffix in {".app", ".framework"}:
                need(
                    not nested.is_symlink() and nested.is_dir(),
                    "Invalid embedded bundle",
                )
                run(
                    "/usr/bin/codesign",
                    "--force",
                    "--sign",
                    identity,
                    "--timestamp=none",
                    nested,
                )
                run("/usr/bin/codesign", "--verify", "--strict", nested)
        sign(tools,host+'.tools',{})
        sign(plug, module, privileges)
        sign(control, host + ".control", group)
        sign(app, host, group)
        run("/usr/bin/codesign", "--verify", "--deep", "--strict", app)


def main():
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("operation", choices=["build", "test", "full", "embed"])
    parser.add_argument("bundle", nargs="?")
    args = parser.parse_args()
    need(
        sys.platform == "darwin" and os.geteuid() != 0,
        "Use a non-root macOS developer account",
    )
    WORK.mkdir(exist_ok=True)
    if args.operation == "embed":
        need(args.bundle, "Expected a newly built bundle")
        embed(args.bundle)
        return
    build(callback_tests=args.operation=="full")
    if args.operation != "build":
        run("cmake", "--build", OUT, "--parallel", "4")
        run("ctest", "--test-dir", OUT, "--output-on-failure")
        if args.operation == "full":
            directory = ROOT / ".runtime/driver"
            extra = ["--tools", directory] if (directory / "mkntfs").is_file() else []
            run(sys.executable, "-B", "tools/images.py", "--matrix", "--callbacks", *extra)


if __name__ == "__main__":
    main()
