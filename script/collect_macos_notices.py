#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
"""Collect evidence and notice texts for a local, signed Apple Silicon build. No network."""

import argparse
from collections import defaultdict
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tarfile
import tempfile

import inspect_macos_bundle
import prepare_moltenvk as molten

ROOT = Path(__file__).resolve().parents[1]
PROJECT = {
    "Chiaki.txt": "COPYING",
    "AGPL-3.0-only-OpenSSL.txt": "LICENSES/AGPL-3.0-only-OpenSSL.txt",
    "cpp-steam-tools.txt": "third-party/cpp-steam-tools/LICENSE",
    "curl.txt": "third-party/curl/COPYING",
    "gf-complete.txt": "third-party/gf-complete/License.txt",
    "jerasure.txt": "third-party/jerasure/License.txt",
    "nanopb.txt": "third-party/nanopb/LICENSE.txt",
}
NOTICE = re.compile(r"(?:licen[sc]e|copying|copyright|notices?|patents?|[al]?gpl|ftl|readme\.ijg)"
                    r"(?:[.-][A-Za-z0-9.\-]+)?$", re.I)


def digest(path):
    result = hashlib.sha256()
    with path.open("rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            result.update(block)
    return result.hexdigest()


def identities(paths):
    # Relocation and ad-hoc signing change whole-file hashes. Compare the ARM64
    # linker UUID and both LC_ID_DYLIB versions, excluding the rewritten path.
    paths = sorted(set(paths))
    result = {}
    for start in range(0, len(paths), 48):
        batch = paths[start:start + 48]
        text = subprocess.check_output(["/usr/bin/otool", "-arch", "arm64", "-l", *batch],
                                       text=True, stderr=subprocess.PIPE)
        for section in re.split(r"(?=^/)", text, flags=re.M):
            header, _, body = section.partition("\n")
            path = Path(header.removesuffix(":").removesuffix(" (architecture arm64)"))
            if path not in batch:
                continue
            uuids = re.findall(r"^\s*uuid ([\da-fA-F-]{36})$", body, re.M)
            install = re.search(r"cmd LC_ID_DYLIB\n(?:[^\n]*\n){3}\s*current version ([\d.]+)"
                                r"\s+compatibility version ([\d.]+)", body)
            if len(uuids) != 1 or ("cmd LC_ID_DYLIB" in body and not install):
                continue
            uuid_hash = hashlib.sha256(uuids[0].lower().encode()).hexdigest()
            result[path] = (uuid_hash, install.groups() if install else None)
    return result


def local_inputs(names, cellar, temp, issues):
    # A basename only selects candidates. Never infer a package from the name.
    choices = defaultdict(set)
    sources = {}
    if cellar.is_dir():
        for root, _, files in os.walk(cellar):
            for name in names.intersection(files):
                path = (Path(root) / name).resolve()
                if not path.is_relative_to(cellar) or not path.is_file():
                    continue
                rel = path.relative_to(cellar)
                if len(rel.parts) < 3:
                    continue
                with path.open("rb") as file:
                    if file.read(4) not in inspect_macos_bundle.MAGIC:
                        continue
                keg = cellar.joinpath(*rel.parts[:2])
                choices[name].add(path)
                sources[path] = ("brew/" + str(keg.relative_to(cellar)), keg)
    else:
        issues.append("Homebrew Cellar unavailable. No formula matches attempted.")
    for label, rel in [("chiaki", "build/gui/chiaki.app/Contents/MacOS/chiaki"),
                       ("cpp-steam-tools", "build/third-party/cpp-steam-tools/libcpp-steam-tools.dylib")]:
        path = ROOT / rel
        if path.is_file() and path.resolve().is_relative_to(ROOT):
            choices[path.name].add(path)
            sources[path] = ("project/" + label, ROOT)
    # Deliberately avoid get_archive(), which can download missing files.
    archive = ROOT / "build/deps" / f"MoltenVK-macos-{molten.VERSION}.tar"
    try:
        molten.verify_archive(archive)
        molten.extract(archive, temp)
    except (OSError, ValueError, KeyError, tarfile.TarError):
        issues.append("Pinned MoltenVK archive missing or invalid. No driver origin assigned.")
    else:
        path = temp / molten.LIBRARY
        choices[path.name].add(path)
        sources[path] = ("Khronos/MoltenVK/" + molten.VERSION, temp)
    return choices, sources


def formula_metadata(keg):
    # Copy only the formula's own SPDX expression. Full receipts can contain
    # local build paths, and other packages in the SBOM have different terms.
    file = keg / "sbom.spdx.json"
    if not file.is_file() or file.is_symlink():
        return {}
    try:
        expressions = {item.get("licenseConcluded") for item in json.loads(file.read_bytes())["packages"]
                       if item.get("name") == keg.parent.name and item.get("versionInfo") == keg.name}
    except (KeyError, ValueError, TypeError):
        return {}
    if len(expressions) != 1:
        return {}
    value = expressions.pop()
    if not value or value in ("NOASSERTION", "NONE") or not re.fullmatch(r"[A-Za-z0-9. ()+\-]+", value):
        return {}
    return {"homebrew_license_concluded": value, "sbom_sha256": digest(file)}


def formula_files(keg):
    for path in sorted(keg.iterdir()):
        if NOTICE.fullmatch(path.name) and path.suffix.lower() != ".cfg":
            yield path
    for subdir in ("share/doc", "share/licenses", "LICENSES"):
        for path in sorted((keg / subdir).rglob("*")):
            if NOTICE.fullmatch(path.name):
                yield path


def copy_notice(source, root, output, relative):
    if not source.is_file() or not source.resolve().is_relative_to(root):
        return None
    data = source.read_bytes()
    if not data.strip() or b"\x00" in data or b"/Users/" in data or b"/private/var/" in data:
        return None
    dest = output / "notices" / relative
    dest.parent.mkdir(parents=True, exist_ok=True)
    with dest.open("xb") as target:
        target.write(data)
    return {"file": str(dest.relative_to(output)), "sha256": hashlib.sha256(data).hexdigest()}


def collect(contents, graph, cellar, output, temp):
    issues = []
    names = {Path(row["path"]).name for row in graph["mach_o"]}
    choices, sources = local_inputs(names, cellar, temp, issues)
    installed = [contents / row["path"] for row in graph["mach_o"]]
    ids = identities([*installed, *sources])
    matched, unresolved, roots = [], [], {}
    for row, binary in zip(graph["mach_o"], installed):
        key = ids.get(binary)
        matches = [p for p in choices[binary.name] if key and ids.get(p) == key]
        item = {"binary": row["path"], "sha256": row["sha256"]}
        if len(matches) != 1:
            item["reason"] = ("missing ARM64 identity" if not key else
                              "multiple matches" if matches else "no matching local input")
            unresolved.append(item)
            continue
        source = matches[0]
        package, root = sources[source]
        item.update(package=package, source=str(source.relative_to(root)), source_sha256=digest(source),
                    arm64_uuid_sha256=key[0], current_and_compatibility_versions=key[1])
        matched.append(item)
        roots[package] = root

    packages = {}
    for name, root in sorted(roots.items()):
        info = {"matched_files": sum(item["package"] == name for item in matched)}
        if name.startswith("brew/"):
            info.update(formula_metadata(root))
            if "homebrew_license_concluded" not in info:
                issues.append(f"{name} has no unambiguous matching SPDX expression.")
            texts = []
            for path in formula_files(root):
                entry = copy_notice(path, root, output, Path(name) / path.relative_to(root))
                if entry:
                    texts.append(entry)
            info["notices"] = texts
            if not texts:
                issues.append(f"{name} has no matching local notice text.")
            if root.parent.name == "freetype" and not any(
                    t["file"].lower().endswith("/ftl.txt") for t in texts):
                issues.append("FreeType's license overview refers to FTL.TXT, which was not collected.")
            if root.parent.name == "qtwebengine":
                issues.append("Review Qt WebEngine and Chromium third-party credits separately.")
        elif name.startswith("Khronos/"):
            info["archive_sha256"] = molten.SHA256
        packages[name] = info

    bundled = {}
    inputs = {name: (ROOT / rel, ROOT, Path("source") / rel) for name, rel in PROJECT.items()}
    if any(name.startswith("Khronos/") for name in packages):
        inputs["MoltenVK.txt"] = (temp / "LICENSE", temp, Path("source/MoltenVK/LICENSE"))
    else:
        inputs["MoltenVK.txt"] = None
    directory = contents / "Resources/Licenses"
    for name, candidate in inputs.items():
        shipped = copy_notice(directory / name, contents, output, Path("bundle") / name)
        local = copy_notice(candidate[0], candidate[1], output, candidate[2]) if candidate else None
        same = bool(local and shipped and local["sha256"] == shipped["sha256"])
        bundled[name] = {"installed": shipped, "reference": local, "identical": same}
        if not same:
            issues.append(f"{name} is missing or differs from the local reference.")
    if directory.is_dir() and any(p.name not in inputs for p in directory.iterdir()):
        issues.append("Additional installed license files require manual review.")
    return {"architecture": "arm64", "matched": matched, "unresolved": unresolved,
            "packages": packages, "bundled_notices": bundled, "review": issues}


def write_report(report, output):
    packages = report["packages"]
    formulas = [p for key, p in packages.items() if key.startswith("brew/")]
    expected = report["bundled_notices"]
    total = len(report["matched"]) + len(report["unresolved"])
    lines = [f'{len(report["matched"])}/{total} ARM64 binaries matched a unique local input.',
             f'{sum(bool(f["notices"]) for f in formulas)}/{len(formulas)} matched formulae supplied notice files.',
             f'{sum(item["identical"] for item in expected.values())}/{len(expected)} expected app notices matched.']
    gaps = [f'{item["binary"]} ({item["reason"]})' for item in report["unresolved"]] + report["review"]
    review = ["# Local notice review", "", *lines, "", "## Items to review", "",
              *["- " + issue for issue in gaps],
              "- Verify static code, fonts, assets, codec terms and corresponding source separately.",
              "- Formula SPDX metadata describes packages. Notice presence alone does not establish coverage.", ""]
    (output / "manifest.json").write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")
    (output / "REVIEW.md").write_text("\n".join(review))
    files = sorted(path for path in output.rglob("*") if path.is_file())
    sums = "".join(f"{digest(path)}  {path.relative_to(output)}\n" for path in files)
    (output / "SHA256SUMS").write_text(sums)
    print("\n".join(lines))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path)
    parser.add_argument("output", type=Path, help="new directory outside any checkout")
    parser.add_argument("--cellar", type=Path, default=Path("/opt/homebrew/Cellar"))
    args = parser.parse_args()
    os.umask(0o077)
    app, cellar = args.app.resolve(strict=True), args.cellar.resolve()
    output = args.output.absolute()
    if output.exists() or output.is_symlink() or not output.parent.is_dir():
        parser.error("Choose a new directory in an existing parent.")
    output = output.resolve()
    if (output.is_relative_to(ROOT) or output.is_relative_to(cellar) or output.is_relative_to(app)
            or any(p.suffix.lower() == ".app" or p.name == ".git" or (p / ".git").exists()
                   for p in output.parents)):
        parser.error("Use a destination outside Git, app bundles and the Cellar.")
    graph = inspect_macos_bundle.inspect(app)
    output.mkdir(mode=0o700)
    with tempfile.TemporaryDirectory() as temp:
        report = collect(app / "Contents", graph, cellar, output, Path(temp).resolve())
    write_report(report, output)


if __name__ == "__main__":
    try:
        main()
    except (OSError, KeyError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"Collection failed ({type(error).__name__}). Verify inputs and discard incomplete output.")
