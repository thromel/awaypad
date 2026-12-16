#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
"""Stage one ARM64 Vulkan driver into a fresh app bundle without an existing Chiaki install."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile

# Public asset digest from https://api.github.com/repos/KhronosGroup/MoltenVK/releases/tags/v1.4.2
VERSION = "v1.4.2"
URL = f"https://github.com/KhronosGroup/MoltenVK/releases/download/{VERSION}/MoltenVK-macos.tar"
SHA256 = "f95765a6229cb7b915990a2890ce12ebe36a730b021545d3d52ae69ce4c4024e"
LIBRARY = "libMoltenVK.dylib"
MANIFEST = "MoltenVK_icd.json"
CONTENTS = "MoltenVK/MoltenVK/dynamic/dylib/macOS"


def verify_archive(path):
    with path.open("rb") as stream:
        digest = hashlib.sha256()
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    if digest.hexdigest() != SHA256:
        raise ValueError(f"MoltenVK {VERSION} SHA-256 mismatch, refusing {path}")


def get_archive(cache):
    local = os.getenv("CHIAKI_MOLTENVK_ARCHIVE")
    path = Path(local) if local else cache / f"MoltenVK-macos-{VERSION}.tar"
    if local or path.exists():
        verify_archive(path)
    else:
        cache.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=cache) as tmp:
            download = Path(tmp) / "download.tar"
            print(f"Downloading Khronos MoltenVK {VERSION} for macOS", flush=True)
            subprocess.run(["/usr/bin/curl", "-qfsSL", "--proto", "=https", "--proto-redir", "=https",
                            "--retry", "2", "--connect-timeout", "15", "--max-time", "180",
                            "-o", download, URL], check=True)
            verify_archive(download)
            download.replace(path)
    return path


def extract(archive, directory):
    # Only copy the three named regular files. The upstream tar also contains symlinks.
    with tarfile.open(archive, "r:") as source:
        for name in [f"{CONTENTS}/{LIBRARY}", f"{CONTENTS}/{MANIFEST}", "MoltenVK/LICENSE"]:
            item = source.getmember(name)
            if not item.isfile():
                raise ValueError(f"Unexpected MoltenVK archive entry {name}")
            with source.extractfile(item) as src, (directory / Path(name).name).open("xb") as dst:
                shutil.copyfileobj(src, dst)


def validate(directory):
    manifest = json.loads((directory / MANIFEST).read_text(encoding="utf-8"))
    driver = manifest["ICD"]
    if (driver["library_path"] not in (LIBRARY, "./" + LIBRARY)
            or driver.get("is_portability_driver") is not True):
        raise ValueError("Expected a portable MoltenVK ICD with an adjacent libMoltenVK.dylib")
    lib = directory / LIBRARY
    subprocess.run(["lipo", "-verify_arch", "arm64", lib], check=True)
    subprocess.run(["codesign", "--verify", "--strict", "--all-architectures", lib], check=True)
    symbol_table = subprocess.check_output(["nm", "-arch", "arm64", "-gU", lib], text=True)
    exports = {line.split()[-1] for line in symbol_table.splitlines() if line.strip()}
    if not {"_vk_icdGetInstanceProcAddr", "_vk_icdNegotiateLoaderICDInterfaceVersion"} <= exports:
        raise ValueError("Library is missing Vulkan ICD entry points")


def stage(cache, resources):
    override = os.getenv("CHIAKI_MOLTENVK_DIR")
    if override and os.getenv("CHIAKI_MOLTENVK_ARCHIVE"):
        raise ValueError("Choose just one MoltenVK input")
    with tempfile.TemporaryDirectory() as tmp:
        if override:
            source = Path(override)
            print("Using explicitly supplied MoltenVK directory. Archive digest verification is unavailable.")
        else:
            source = Path(tmp)
            extract(get_archive(cache), source)
            print(f"Verified Khronos MoltenVK {VERSION} archive")
        validate(source)
        dest = resources / "vulkan" / "icd.d"
        dest.mkdir(parents=True, exist_ok=False)
        shutil.copyfile(source / MANIFEST, dest / MANIFEST)
        lib = source / LIBRARY
        if subprocess.check_output(["lipo", "-archs", lib], text=True).strip() == "arm64":
            shutil.copyfile(lib, dest / LIBRARY)
        else:
            subprocess.run(["lipo", lib, "-thin", "arm64", "-output", dest / LIBRARY], check=True)
        (dest / LIBRARY).chmod(0o755)
        if not override:
            notices = resources / "Licenses"
            notices.mkdir(exist_ok=True)
            shutil.copyfile(source / "LICENSE", notices / "MoltenVK.txt")
        validate(dest)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cache", type=Path)
    parser.add_argument("resources", type=Path)
    args = parser.parse_args()
    try:
        stage(args.cache, args.resources)
    except (ValueError, KeyError, TypeError, OSError, tarfile.TarError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"MoltenVK staging failed. {exc}\n")
