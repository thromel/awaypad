#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
"""Stage and audit the standalone Apple Silicon app, without deployment helpers."""
from pathlib import Path
import argparse
import os
import plistlib
import re
import shutil
import subprocess
import tempfile


def output(*args):
    return subprocess.check_output(args, text=True).strip()


def run(*args):
    subprocess.run(args, check=True)


def imports(path):
    return [line.strip().split(' (compatibility')[0] for line in output('otool', '-L', path).splitlines()[1:]]


def system(link):
    return link.startswith(('/System/Library/', '/usr/lib/'))


def version(path):
    return tuple(map(int, re.search(r'\bminos ([\d.]+)', output('vtool', '-show-build', path))[1].split('.')))


def sign(path, identity):
    flags = ['--timestamp=none'] if identity == '-' else ['--options', 'runtime', '--timestamp']
    run('codesign', '--force', '--sign', identity, *flags, path)


def notices(resources, inputs):
    folder = resources / 'Notices'
    folder.mkdir()
    for name, source in {
        'Chiaki-OpenSSL': 'LICENSES/AGPL-3.0-only-OpenSSL.txt',
        'AUTHORS': 'AUTHORS.md',
        'curl': 'third-party/curl/COPYING',
        'nanopb': 'third-party/nanopb/LICENSE.txt',
        'gf-complete': 'third-party/gf-complete/License.txt',
        'jerasure': 'third-party/jerasure/License.txt',
    }.items():
        shutil.copyfile(source, folder / (name + '.txt'))
    for path in inputs:
        if path.suffix != '.dylib':
            continue
        keg = path.parent.parent
        license_path = next((keg / n for n in ('LICENSE', 'LICENSE.txt', 'COPYING')
                             if (keg / n).is_file()), None)
        if not license_path:
            raise ValueError('Missing notice for ' + path.name)
        shutil.copyfile(license_path, folder / (keg.parent.name + '-' + keg.name + '.txt'))


def stage(app, out, identity):
    contents = app / 'Contents'
    frameworks = contents / 'Frameworks'
    resources = contents / 'Resources'
    main = contents / 'MacOS/AwayPad'
    for folder in (resources, frameworks, main.parent):
        folder.mkdir(parents=True)
    shutil.copyfile('gui/awaypad.icns', resources / 'awaypad.icns')
    shutil.copyfile('COPYING', resources / 'COPYING')
    stack = [(out / 'macos/AwayPad', main)]
    sources = {}
    while stack:
        source, destination = stack.pop()
        if destination in sources:
            if sources[destination] != source.resolve():
                raise ValueError('Conflicting dependency names')
            continue
        sources[destination] = source.resolve()
        shutil.copyfile(source, destination)
        destination.chmod(0o755)
        flags = []
        for link in imports(source):
            if system(link):
                continue
            dep = Path(link)
            if dep.name == source.name and destination != main:
                continue
            if not dep.is_absolute() or not dep.is_file():
                raise ValueError('Unresolved build dependency ' + link)
            stack.append((dep, frameworks / dep.name))
            flags.extend(['-change', link, '@executable_path/../Frameworks/' + dep.name])
        if destination != main:
            flags.extend(['-id', '@executable_path/../Frameworks/' + source.name])
        for path in re.findall(r'cmd LC_RPATH\s+cmdsize \d+\s+path (.*?) \(offset', output('otool', '-l', source)):
            if os.path.isabs(path) and not system(path):
                flags.extend(['-delete_rpath', path])
        if flags:
            run('install_name_tool', *flags, destination)
        if destination != main:
            sign(destination, identity)
    notices(resources, sources.values())
    minimum = '.'.join(map(str, max(map(version, sources))))
    info = dict(CFBundleExecutable='AwayPad', CFBundlePackageType='APPL', CFBundleName='AwayPad Native',
                CFBundleDisplayName='AwayPad Native', CFBundleIdentifier='com.thromel.AwayPad.Native',
                CFBundleShortVersionString='1.10.1', CFBundleVersion='8', CFBundleIconFile='awaypad.icns',
                LSMinimumSystemVersion=minimum, NSHighResolutionCapable=True, NSPrincipalClass='NSApplication',
                NSHumanReadableCopyright='AwayPad · Based on Chiaki and chiaki-ng · AGPLv3',
                NSMicrophoneUsageDescription='Send your microphone audio to your console when you unmute.',
                NSLocalNetworkUsageDescription='Find and connect to PlayStation consoles on your local network.')
    (contents / 'Info.plist').write_bytes(plistlib.dumps(info))
    for path in sources:
        run('lipo', '-verify_arch', 'arm64', path)
        for link in imports(path):
            if re.search('Qt[A-Z0-9]|qml|SDL|MoltenVK|vulkan|placebo|libavcodec|libavutil', link, re.I):
                raise ValueError('Unexpected client framework ' + link)
            if not system(link) and (not link.startswith('@executable_path/../Frameworks/')
                                     or (frameworks / Path(link).name) not in sources):
                raise ValueError('Unbundled dependency ' + link)
    sign(app, identity)
    run('codesign', '--verify', '--deep', '--strict', app)
    run(main, '--self-test')
    print(f'Checked {len(sources)} ARM64 Mach-O files, minimum macOS {minimum}, no Qt dependencies.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--identity', default='-', help='Developer ID Application identity for distribution')
    identity = parser.parse_args().identity
    if identity != '-' and not identity.startswith('Developer ID Application: '):
        parser.error('Specify a Developer ID Application identity')
    os.chdir(Path(__file__).resolve().parents[1])
    directory = Path('build/standalone').resolve()
    target = directory / 'AwayPad Native.app'
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        staged = Path(tmp) / target.name
        stage(staged, directory, identity)
        if target.exists():
            target.rename(Path(tmp) / 'previous.app')
        staged.rename(target)
