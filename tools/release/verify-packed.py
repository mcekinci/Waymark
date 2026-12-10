"""Verify packed extraction or check the layout of the assembled downloads."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from zipfile import ZipFile
from public_drivers import public_release
from release_env import files_zip, out, packed, pe_zip, plain_zip, suite, suite_zip, version, work
from plain_portable import members as plain_members


def validate_members(archive, expected):
    names = archive.namelist()
    if len(names) != len(expected) or set(names) != expected:
        raise ValueError(f'Unexpected or duplicate members in {archive.filename}')


def verify_downloads():
    if (out / 'CHANGES.txt').read_bytes() != (work / 'CHANGES.txt').read_bytes():
        raise ValueError('Download notes differ from the staged release notes')
    public = public_release()
    notices = {'LICENSE', 'THIRD-PARTY-NOTICES.txt'}
    for name, expected in ((suite_zip, {'Waymark.exe', 'File Manager.exe'}),
                           (files_zip, {'File Manager.exe'})):
        if public:
            expected.update(notices)
        with ZipFile(out / name) as archive:
            validate_members(archive, expected)

    rows = json.loads((packed / 'payload-manifest.json').read_text(encoding='utf-8'))
    with (work / 'Plain-Waymark.exe').open('rb') as stream:
        hashes = {'Waymark.exe': hashlib.file_digest(stream, 'sha256').hexdigest()}
    hashes.update({row['path']: row['sha256'] for row in rows})
    with ZipFile(out / plain_zip) as archive:
        validate_members(archive, plain_members().keys())
        for name, expected in hashes.items():
            with archive.open(name) as stream:
                if hashlib.file_digest(stream, 'sha256').hexdigest() != expected:
                    raise ValueError(f'Plain portable hash mismatch: {name}')
    if public:
        sys.path.insert(0, str(suite / 'tools/pe'))
        from build_waymark_pe import payload_manifest

        with ZipFile(out / pe_zip) as archive:
            payload_version, files = payload_manifest(
                lambda name: archive.read(name.removeprefix('PE/')))
            if payload_version != version:
                raise ValueError(payload_version)
            expected = notices | {'README.txt', 'README.md', 'build-waymark-pe.cmd',
                                  'build_waymark_pe.py', 'payload.json', 'WaymarkPEBuilder.exe'}
            expected.update('payload/' + name for name in files)
            validate_members(archive, expected)
    elif (out / pe_zip).exists():
        raise ValueError('Private download set contains the public PE Builder ZIP')
    print('Download layout verified')


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--downloads', action='store_true', help='Check the assembled ZIP layouts')
if parser.parse_args().downloads:
    verify_downloads()
    raise SystemExit(0)

manifest = {r['path']: r for r in json.loads((packed / 'payload-manifest.json').read_text())}

files_manifest = {r['path']: r for r in json.loads((packed / 'files-manifest.json').read_text())}

def verify(test):
    component, platform, groups, exe = test
    arch = {'x86': 1, 'x64': 2}[platform]
    rows = files_manifest if component == 'files' else manifest
    expected = {p for p, r in rows.items() if r['group'] in groups and r['arch'] in (0, arch)}
    with tempfile.TemporaryDirectory(prefix='waymark-release-check-') as base:
        out = Path(base) / 'extracted'
        if len(str(out)) > 120:
            raise ValueError('Packed verification needs a shorter Windows temp directory')
        subprocess.run([str(packed / exe), '--extract-only', str(out), '--test-arch', platform, '--test-component', component], check=True, timeout=360)
        got = {f.relative_to(out).as_posix(): f for f in out.rglob('*') if f.is_file()}
        if set(got) != expected:
            raise ValueError((test, expected - set(got), set(got) - expected))
        for name, f in got.items():
            r = rows[name]
            with f.open('rb') as stream:
                if not (f.stat().st_size == r['bytes'] and hashlib.file_digest(stream, 'sha256').hexdigest() == r['sha256']):
                    raise ValueError(name)
    return {'component': component, 'architecture': platform, 'files': len(expected), 'hashMismatches': 0}

subprocess.run([str(packed / 'extract-test.exe'), '--self-test'], check=True, timeout=20)
tests = []
for platform in ('x86', 'x64'):
    tests += [(c, platform, g, e) for c, g, e in (
        ('files', {0}, 'files-extract-test.exe'),
        ('core', {0, 1, 3}, 'extract-test.exe'),
        ('network', {2}, 'extract-test.exe'),
    )]
with ThreadPoolExecutor(max_workers=2) as pool:
    report = list(pool.map(verify, tests))
(packed / 'PACKED-VERIFY.json').write_text(json.dumps({'status': 'PASS', 'extraction': report}, indent=2))
for result in report:
    print(result)
