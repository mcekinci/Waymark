"""Assemble the release downloads and verify their checksums."""
import hashlib
import shutil
import subprocess
import sys
from zipfile import ZIP_DEFLATED, ZipFile
from release_env import (
    suite, out, work, packed, stage, setup_name, suite_zip, files_zip, plain_zip, shipped_files,
)
from public_drivers import public_release
from plain_portable import members as plain_members
sys.path.insert(0, str(suite / "tools"))
from launch_catalog import seal, windows_launchers, windows_targets

def digest(stream):
    return hashlib.file_digest(stream, 'sha256').hexdigest()


def verify_distribution(path, expected):
    # Map only the resources. Never execute a launcher during assembly.
    import ctypes as c
    kernel, user = c.WinDLL('kernel32'), c.WinDLL('user32')
    kernel.LoadLibraryExW.restype = c.c_void_p
    image = kernel.LoadLibraryExW(str(path), None, 0x60)
    if not image:
        raise ValueError(f'Cannot read distribution for {path.name}')
    try:
        value = c.create_unicode_buffer(32)
        user.LoadStringW(c.c_void_p(image), 4901, value, len(value))
        if value.value != expected:
            raise ValueError(f'Expected {expected} distribution in {path.name}')
    finally:
        kernel.FreeLibrary(c.c_void_p(image))


def assemble():
    setup = out / 'Tests/Waymark-Setup.exe'
    if not setup.is_file():
        raise ValueError('Setup was not built')
    shutil.copy2(setup, out / setup_name)
    shutil.copyfile(work / 'CHANGES.txt', out / 'CHANGES.txt')

    portable = {
        suite_zip: ('Waymark.exe', 'File Manager.exe'),
        files_zip: ('File Manager.exe',),
    }
    notices = {name: stage / 'Runtime' / name for name in ('LICENSE', 'THIRD-PARTY-NOTICES.txt')}
    zips = {archive: {name: packed / name for name in members}
            for archive, members in portable.items()}
    zips[suite_zip]['File Manager.exe'] = packed / 'Suite Files.exe'
    if public_release():
        for sources in zips.values():
            sources.update(notices)
    zips[plain_zip] = plain_members()
    verify_distribution(setup, 'setup')
    verify_distribution(zips[suite_zip]['Waymark.exe'], 'suite')
    verify_distribution(zips[suite_zip]['File Manager.exe'], 'suite')
    verify_distribution(zips[files_zip]['File Manager.exe'], 'filemanager')
    verify_distribution(zips[plain_zip]['Waymark.exe'], 'plain')
    seal(stage / 'Runtime', [zips[plain_zip]['Waymark.exe']], required=windows_targets(),
         launchers=windows_launchers(), verify=True)
    for archive, sources in zips.items():
        with ZipFile(out / archive, 'x', ZIP_DEFLATED, compresslevel=5) as z:
            for name, source in sources.items():
                z.write(source, name)
        with ZipFile(out / archive) as z:
            if tuple(z.namelist()) != tuple(sources) or z.testzip() is not None:
                raise ValueError(f'Invalid archive members: {archive}')
            for name, source in sources.items():
                with z.open(name) as zipped, source.open('rb') as original:
                    if digest(zipped) != digest(original):
                        raise ValueError(f'Archive hash mismatch: {archive}/{name}')
        print(archive, 'passed archive integrity and member SHA-256 checks')
    for args in ([], ['--verify']):
        subprocess.run([sys.executable, str(suite / 'tools/release_checksums.py'), str(out), *args], check=True)
    found = {p.name for p in out.iterdir() if p.is_file()}
    shipped = shipped_files() - {'SHA256SUMS.txt.sig'}  # release.ps1 signs next
    if found != shipped:
        raise ValueError(f'Unexpected download set: missing {shipped - found}, extra {found - shipped}')
    print('Release folder ships exactly:', ', '.join(sorted(found)))


if __name__ == '__main__':
    assemble()
