#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Offline review of tracked native source inputs. Not a provenance or legal opinion."""
import ast
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[1]
SYSTEM_HEADERS = set("""
AppKit/AppKit.h CommonCrypto/CommonDigest.h CommonCrypto/CommonHMAC.h CoreServices/CoreServices.h
DiskArbitration/DiskArbitration.h Foundation/Foundation.h IOKit/IOBSD.h IOKit/IOKitLib.h
Security/Security.h SystemConfiguration/SystemConfiguration.h algorithm array atomic bit cassert
cctype cerrno charconv chrono climits commctrl.h condition_variable csignal cstddef cstdint cstdio
cstdlib cstring dirent.h dispatch/dispatch.h exception fcntl.h filesystem fstream functional future
iostream iterator libproc.h limits limits.h map memory mutex numeric optional poll.h pthread/qos.h
pwd.h random set shobjidl.h signal.h span spawn.h sstream stddef.h stdexcept stdint.h stdio.h
string string_view sys/clonefile.h sys/disk.h sys/file.h sys/ioctl.h sys/mount.h sys/resource.h
sys/socket.h sys/stat.h sys/types.h sys/uio.h sys/un.h sys/wait.h sysexits.h system_error thread
time.h unistd.h utility uuid/uuid.h vector windows.h winioctl.h xpc/xpc.h zlib.h
""".split())
SWIFT = set("""
FSKit AVFoundation AppKit CoreText CryptoKit Darwin DiskBridgeCore Foundation IOKit OSLog PDFKit
Security ServiceManagement Synchronization UniformTypeIdentifiers UserNotifications os
""".split())
# Explicit for Xcode's Python 3.9, which lacks sys.stdlib_module_names.
STANDARD = set("""
argparse ast binascii bz2 collections concurrent contextlib copy csv ctypes dataclasses datetime errno
fcntl gzip hashlib html io json lzma math mmap os pathlib platform plistlib random re resource secrets
select shlex shutil signal socket sqlite3 stat statistics string struct subprocess sys tarfile
tempfile time types typing unittest uuid wave xml zipfile zlib
""".split())
MANIFESTS = {"package.json", "package-lock.json", "yarn.lock", "Package.swift", "Package.resolved",
             "vcpkg.json", "conanfile.txt", "conanfile.py", "pyproject.toml", "Pipfile", "Cargo.toml", ".gitmodules"}
NATIVE = {".c", ".cpp", ".h", ".hpp", ".m", ".mm", ".swift", ".rc", ".py", ".cmake", ".modulemap"}


def issues(path, content, modules):
    if path.name in MANIFESTS or path.name.startswith("requirements") or path.suffix.lower() in {
        ".exe", ".dll", ".sys", ".dylib", ".o", ".obj", ".a", ".lib", ".so", ".pkg", ".dmg", ".zip", ".asar"
    } or set(path.parts) & {"third_party", "vendor", "node_modules"}:
        yield "review dependency, archive or compiled input"
    if path.name != "CMakeLists.txt" and path.suffix not in NATIVE:
        return
    data = content.decode("utf-8")
    for license_id in re.findall(r"(?m)^\s*(?://|#|/\*)\s*SPDX-License-Identifier:\s*([^\n*]+)", data):
        if license_id.strip() != "MIT":
            yield f"review license {license_id}"
    if path.suffix == ".py":
        names = set()
        for node in ast.walk(ast.parse(data, filename=str(path))):
            if isinstance(node, ast.Import):
                names.update(alias.name.split(".")[0] for alias in node.names)
            elif isinstance(node, ast.ImportFrom):
                names.add((node.module or "").split(".")[0])
        for name in sorted(names - STANDARD - modules):
            yield "unknown Python import " + name
    elif path.suffix == ".swift":
        imports = set(re.findall(r"(?m)^\s*(?:@\w+\s+)?(?:(?:public|private|internal)\s+)?import\s+(\w+)", data))
        for name in sorted(imports - SWIFT):
            yield "unknown Swift module " + name
    elif path.name == "CMakeLists.txt" or path.suffix == ".cmake":
        if re.search(r"(?i)FetchContent|ExternalProject|find_package\s*\(|file\s*\(\s*download", data):
            yield "review new CMake dependency"
    else:
        includes = set(re.findall(r"(?m)^\s*#\s*(?:include|import)\s*<([^>]+)>", data))
        for name in sorted(includes - SYSTEM_HEADERS):
            yield "unknown native header " + name


def main():
    listed = subprocess.check_output(["git", "ls-files", "--stage", "-z"], cwd=ROOT)
    paths = {}
    errors = []
    for entry in listed.rstrip(b"\0").split(b"\0"):
        meta, name = entry.split(b"\t", 1)
        mode, _, stage = meta.split()
        path = Path(name.decode("utf-8"))
        if mode not in (b"100644", b"100755") or stage != b"0":
            errors.append(f"{path}: unexpected link, unresolved entry or submodule")
        else:
            paths[path] = ROOT / path
    modules = {p.stem for p in paths if p.suffix == ".py"}
    for path, local in paths.items():
        if local.is_symlink() or not local.is_file():
            errors.append(f"{path}: missing or symlinked")
            continue
        for issue in issues(path, local.read_bytes(), modules):
            errors.append(f"{path}: {issue}")
    if not (ROOT / "LICENSE").read_text(encoding="utf-8").startswith("MIT License\n"):
        errors.append("Unrecognized root license")
    if errors:
        raise SystemExit("\n".join(errors))
    print(f"PASS {len(paths)} tracked paths. MIT root, reviewed imports and no dependency manifests or bundled executables.")


if __name__ == "__main__":
    main()
