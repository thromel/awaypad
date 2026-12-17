#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
"""Validate the deployed ARM64 dependency graph and write a path-independent inventory."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import subprocess
import sys

import prepare_moltenvk

MAGIC = {b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe", b"\xca\xfe\xba\xbf"}
SYSTEM = ("/System/", "/usr/lib/")
COMMAND = re.compile(r"^\s*cmd (LC_\w+)\n\s*cmdsize \d+\n\s*(?:name|path) (.+) \(offset \d+\)", re.M)


def check_classic(contents, framework):
    helper = framework / "QtWebEngineCore.framework/Versions/A/Helpers/QtWebEngineProcess.app/Contents"
    main = contents / "MacOS" / "chiaki"
    required = [main, helper / "MacOS/QtWebEngineProcess", contents / "MacOS/libSDL3.dylib",
                framework / "libSDL2-2.0.0.dylib", framework / "libvulkan.1.dylib",
                contents / "PlugIns/platforms/libqcocoa.dylib", contents / "Resources/qml/QtWebEngine/qmldir"]
    for path in required:
        if not path.is_file():
            raise ValueError(f"Missing {path.relative_to(contents)}")
    if not (helper / "Frameworks").samefile(framework):
        raise ValueError("Incorrect framework link for QtWebEngineProcess")
    if not (framework / "vulkan").samefile(framework / "libvulkan.1.dylib"):
        raise ValueError("Incorrect Vulkan loader link")
    prepare_moltenvk.validate(contents / "Resources/vulkan/icd.d")
    return main


def inspect(app):
    contents = (app / "Contents").resolve(strict=True)
    framework = contents / "Frameworks"
    with (contents / "Info.plist").open("rb") as source:
        info = plistlib.load(source)
    native = info["CFBundleIdentifier"] == "com.thromel.AwayPad.Native"
    if native:
        main = contents / "MacOS/AwayPad"
        if not main.is_file() or not (contents / "Resources/Notices/Chiaki-OpenSSL.txt").is_file():
            raise ValueError("Native executable or notices missing")
    else:
        main = check_classic(contents, framework)
    if info["CFBundleExecutable"] != main.name:
        raise ValueError("Unexpected main executable")
    subprocess.run(["codesign", "--verify", "--deep", "--strict", app], check=True)
    records = []
    for path in sorted(contents.rglob("*")):
        if native and path.is_symlink():
            raise ValueError("Unexpected symbolic link in native bundle")
        if path.is_symlink():
            if os.path.isabs(os.readlink(path)) or not path.resolve(strict=True).is_relative_to(contents):
                raise ValueError(f"Non-relocatable symlink at {path.relative_to(contents)}")
            continue
        if not path.is_file():
            continue
        with path.open("rb") as source:
            if source.read(4) not in MAGIC:
                continue
            source.seek(0)
            digest = hashlib.sha256()
            for chunk in iter(lambda: source.read(1024 * 1024), b""):
                digest.update(chunk)
        relative = str(path.relative_to(contents))
        header = subprocess.check_output(["otool", "-arch", "arm64", "-l", path], text=True)
        if "Load command 0" not in header:
            raise ValueError(f"Missing ARM64 Mach-O slice at {relative}")
        if native:
            if path != main and (path.parent != framework or path.suffix != ".dylib"):
                raise ValueError(f"Unexpected native code at {relative}")
            if re.search(r"Qt[A-Z0-9]|qml|SDL|MoltenVK|vulkan|placebo|libavcodec|libavutil", path.name, re.I):
                raise ValueError(f"Unexpected framework at {relative}")
            minimum = re.search(r"\bminos ([\d.]+)", header)
            if not minimum or tuple(map(int,minimum[1].split("."))) > tuple(map(int,info["LSMinimumSystemVersion"].split("."))):
                raise ValueError(f"Incompatible macOS deployment target at {relative}")
        embedded = []
        for command, ref in COMMAND.findall(header):
            if ref.startswith(SYSTEM):
                continue
            if command == "LC_RPATH":
                if ref.startswith("/"):
                    raise ValueError(f"External runtime search path in {relative}")
                continue
            if not command.endswith("_DYLIB") or command == "LC_ID_DYLIB":
                continue
            # package_macos.sh adds @executable_path/../Frameworks to both
            # executables. The WebEngine helper's Frameworks link points there.
            root, _, suffix = ref.partition("/")
            base = {"@rpath": framework, "@executable_path": main.parent,
                    "@loader_path": path.parent}.get(root)
            if base is None:
                raise ValueError(f"External dependency in {relative} ({Path(ref).name})")
            target = (base / suffix).resolve()
            if not target.is_relative_to(contents) or not target.is_file():
                raise ValueError(f"Missing or external dependency {ref} in {relative}")
            embedded.append(str(target.relative_to(contents)))
        records.append({"path": relative, "sha256": digest.hexdigest(), "dependencies": sorted(embedded)})
    return {"bundle": info["CFBundleIdentifier"], "minimum_macos": info["LSMinimumSystemVersion"],
            "architecture_checked": "arm64", "mach_o": records}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path)
    args = parser.parse_args()
    try:
        graph = inspect(args.app)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"Bundle check failed. {exc}\n")
    print(f"Verified {len(graph['mach_o'])} ARM64 Mach-O files and embedded dependencies.", file=sys.stderr)
    print(json.dumps(graph, indent=2))
