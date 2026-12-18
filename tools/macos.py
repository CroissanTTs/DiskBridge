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
            *[ROOT / "macos/Extension" / (name+".swift") for name in ("MediaScope", "Device", "Volume", "Metadata")],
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


def make_icon(stage, output):
    """Render the repository SVG with system tools, without fetching Electron."""
    icons = stage / "DiskBridge.iconset"
    icons.mkdir()
    for width in (16, 32, 128, 256, 512):
        for scale in (1, 2):
            if width * scale > 512:  # Menu extra draws its own template at screen scale.
                continue
            size = str(width * scale)
            suffix = "@2x" if scale == 2 else ""
            name = icons / f"icon_{width}x{width}{suffix}.png"
            run("/usr/bin/sips", "-s", "format", "png", "-z", size, size,
                ROOT / "assets/icon.svg", "--out", name, capture=True)
    run("/usr/bin/iconutil", "-c", "icns", icons, "-o", output)


def lite_host(stage):
    package = json.loads((ROOT / "package.json").read_text())
    app = stage / "dist/DiskBridge.app"
    app.mkdir(parents=True)
    contents = app / "Contents"
    res = contents / "Resources"
    res.mkdir(parents=True)
    make_icon(stage, res / "DiskBridge.icns")
    shutil.copyfile(ROOT / "docs/开始使用.txt", res / "开始使用.txt")
    shutil.copyfile(ROOT / "LICENSE", res / "LICENSE.txt")
    info = {
        "CFBundleIdentifier": "app.diskbridge.desktop",
        "CFBundlePackageType": "APPL",
        "CFBundleName": "DiskBridge",
        "CFBundleDisplayName": "盘桥",
        "CFBundleExecutable": "DiskBridge",
        "CFBundleIconFile": "DiskBridge.icns",
        "CFBundleVersion": package["macOSBuild"],
        "CFBundleShortVersionString": package["version"],
        "CFBundleDevelopmentRegion": "zh_CN",
        "NSPrincipalClass": "NSApplication",
        "LSMinimumSystemVersion": MINIMUM,
        "LSUIElement": True,
        "LSMultipleInstancesProhibited": True,
        "NSHighResolutionCapable": True,
        "LSApplicationCategoryType": "public.app-category.utilities",
        "NSRemovableVolumesUsageDescription": "核对外接卷的身份、读写偏好和当前挂载状态。",
    }
    (contents / "Info.plist").write_bytes(plistlib.dumps(info))
    return app


def native_payload(app, profile):
    contents = app / "Contents"
    info = plistlib.loads((contents / "Info.plist").read_bytes())
    module = info["CFBundleIdentifier"] + ".filesystem"
    (contents / "MacOS").mkdir()
    shutil.copy2(OUT / "DiskBridge", contents / "MacOS/DiskBridge")
    plug = contents / "Extensions" / f"{PRODUCT}.appex"
    pc = plug / "Contents"
    (pc / "MacOS").mkdir(parents=True)
    (pc / "Info.plist").write_bytes(plistlib.dumps(definition(info, module)))
    shutil.copy2(OUT / PRODUCT, pc / "MacOS" / PRODUCT)
    if profile is not None:
        shutil.copy2(profile, pc / "embedded.provisionprofile")
    control = contents / "Helpers/DiskBridgeControl"
    control.parent.mkdir(exist_ok=True)
    shutil.copy2(OUT / "DiskBridgeControl", control)
    return plug, control


def verify_lite(app, signed):
    plug = f"Extensions/{PRODUCT}.appex/Contents/"
    expected = {
        "Info.plist", "MacOS/DiskBridge", "Helpers/DiskBridgeControl",
        "Resources/DiskBridge.icns", "Resources/LICENSE.txt", "Resources/开始使用.txt",
        plug + "Info.plist", plug + "MacOS/" + PRODUCT,
    }
    if signed:
        expected |= {"_CodeSignature/CodeResources", plug + "_CodeSignature/CodeResources",
                     plug + "embedded.provisionprofile"}
    files = set()
    for item in app.rglob("*"):
        need(not item.is_symlink(), "Unexpected symlink in native app")
        if not item.is_dir():
            need(item.is_file() and item.stat().st_size > 0, "Invalid native component")
            files.add(item.relative_to(app).as_posix())
    need(files == {"Contents/" + name for name in expected}, "Unexpected native app contents")
    if signed:
        run("/usr/bin/codesign", "--verify", "--strict", "--deep", app)


def lite_package(check_only):
    cache = ROOT / ".runtime"
    cache.mkdir(exist_ok=True)
    need(cache.resolve() == cache, "Unexpected development cache")
    with tempfile.TemporaryDirectory(prefix="bundle-lite-", dir=cache) as parent:
        stage = Path(parent)
        app = lite_host(stage)
        if check_only:
            build()
            native_payload(app, None)
        else:
            embed(app, lite=True)
        verify_lite(app, signed=not check_only)
        archive = stage / "lite.zip"
        run("/usr/bin/ditto", "-c", "-k", "--norsrc", "--keepParent", app, archive)
        test = stage / "inspection"
        run("/usr/bin/ditto", "-x", "-k", archive, test)
        verify_lite(test / "DiskBridge.app", signed=not check_only)
        size = sum(f.stat().st_size for f in app.rglob("*") if f.is_file())
        print(f"Native host, module and helper: {size:,} bytes, ZIP: {archive.stat().st_size:,} bytes")
        if check_only:
            print("Package layout verified without signing or installing. Temporary app discarded.")
            return
        info = plistlib.loads((app / "Contents/Info.plist").read_bytes())
        name = "DiskBridge-{CFBundleShortVersionString}-{CFBundleVersion}-mac-arm64-lite.zip".format(**info)
        dest = WORK / "lite"
        dest.mkdir(exist_ok=True)
        need(dest.resolve() == dest and not (dest / name).is_symlink(), "Invalid lite output path")
        archive.replace(dest / name)
        print("Local development only:", dest / name)


def embed(path, *, lite=False):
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
    package = json.loads((ROOT / "package.json").read_text())
    need(info.get("LSUIElement") is True and info["CFBundleVersion"] == package["macOSBuild"],
         "Invalid host build")
    tools = app.parent / "DiskBridgeTools.app"
    if lite:
        need(not os.path.lexists(tools) and base.name.startswith("bundle-lite-"), "Unexpected companion")
    else:
        need(tools.is_dir() and not tools.is_symlink(), "Missing file tools")
        companion = plistlib.loads((tools / "Contents/Info.plist").read_bytes())
        need(companion["CFBundleIdentifier"] == host + ".tools"
             and companion["CFBundleVersion"] == info["CFBundleVersion"]
             and companion["CFBundleShortVersionString"] == info["CFBundleShortVersionString"],
             "Invalid companion identity")
    profile, team, identity = credential(module)
    build()
    plug, control = native_payload(app, profile)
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
        for nested in ([] if lite else sorted((tools / "Contents/Frameworks").iterdir())):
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
        if not lite:
            sign(tools, host + ".tools", {})
        sign(plug, module, privileges)
        sign(control, host + ".control", group)
        sign(app, host, group)
        run("/usr/bin/codesign", "--verify", "--deep", "--strict", app)


def main():
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("operation", choices=["build", "test", "full", "embed", "lite", "lite-check"])
    parser.add_argument("bundle", nargs="?")
    args = parser.parse_args()
    need(
        sys.platform == "darwin" and os.geteuid() != 0,
        "Use a non-root macOS developer account",
    )
    WORK.mkdir(exist_ok=True)
    if args.operation in ("lite", "lite-check"):
        need(args.bundle is None, "Lite builds always use a private staging directory")
        lite_package(args.operation == "lite-check")
        return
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
