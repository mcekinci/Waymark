"""Assemble the release downloads and verify their checksums."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile
from release_env import (
    suite, out, work, version, previous, packed, stage, setup_name, suite_zip, files_zip, pe_zip, plain_zip, shipped_files,
)
from public_drivers import public_release
from plain_portable import members as plain_members
from privacy_scan import scan
sys.path.insert(0, str(suite / "tools"))
from launch_catalog import seal, windows_launchers, windows_targets

def digest(stream):
    return hashlib.file_digest(stream, 'sha256').hexdigest()


def check_pe_catalog(payload, sources, *, verify=False):
    tools = {name for name in sources if name.startswith('Apps/')}
    launchers = tools & windows_launchers()
    seal(payload, [payload / 'WaymarkPE.exe', payload / 'Waymark-PE-x64.exe'],
         required={name for name in tools if name.endswith(('.exe', '.dll'))},
         launchers=launchers, verify=verify)


def stage_public_pe(root):
    builder = suite / 'tools/pe'
    sys.path.insert(0, str(builder))
    from build_waymark_pe import OPTIONAL, PAWNIO_FILES, PAWNIO_FOLDER, REQUIRED, WAYSENSE

    runtime = stage / 'Runtime'
    hub = work / 'WaymarkPE.exe'
    sources = {name: runtime / name for name in (*REQUIRED, WAYSENSE)}
    sources.update({'WaymarkPE.exe': hub, 'Waymark-PE-x64.exe': hub})
    companions = {name: runtime / name for name in OPTIONAL}
    if any(path.is_file() for path in companions.values()):
        sources.update(companions)
    pawnio = {name: runtime / name for name in PAWNIO_FILES}
    if any(path.is_file() for path in pawnio.values()):
        sources.update(pawnio)
    hashes = {}
    for name, source in sources.items():
        path = root / 'payload' / name
        path.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, path)
    payload = root / 'payload'
    check_pe_catalog(payload, sources)
    for name in sources:
        with (payload / name).open('rb') as stream:
            hashes[name] = digest(stream)
    for name in ('build-waymark-pe.cmd', 'build_waymark_pe.py', 'README.md'):
        shutil.copyfile(builder / name, root / name)
    shutil.copyfile(work / 'WaymarkPEBuilder.exe', root / 'WaymarkPEBuilder.exe')
    for name in ('LICENSE', 'THIRD-PARTY-NOTICES.txt'):
        shutil.copyfile(sources[name], root / name)
    (root / 'README.txt').write_text(
        f'Waymark PE Builder {version}\n\n'
        'Verify and extract the PE Builder ZIP. Keep its files together.\n'
        'Run WaymarkPEBuilder.exe to build an ISO or USB stick from your own\n'
        'Windows. It needs no Python and no ADK. The image is for your own use;\n'
        'do not share or redistribute it.\n\n'
        'The ADK builder stays for this version: run build-waymark-pe.cmd and\n'
        f'select Waymark-Suite-{version}.zip or its release folder.\n'
        'See README.md for prerequisites and examples.\n',
        encoding='utf-8')
    (root / 'payload.json').write_text(
        json.dumps({'version': version, 'files': hashes}, indent=2) + '\n', encoding='utf-8')
    members = {path.relative_to(root).as_posix(): path
               for path in sorted(root.rglob('*')) if path.is_file()}
    scan('PE builder', members, 'payload/' + PAWNIO_FOLDER + 'PawnIO_setup.exe')
    subprocess.run([sys.executable, str(Path(__file__).with_name('legacy-scan.py')),
                    str(root), '--public', *([] if previous else ['--optional'])], check=True)
    return members


def assemble(pe_members):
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
    if public_release():
        for sources in zips.values():
            sources.update(notices)
        payload = pe_members['payload/WaymarkPE.exe'].parent
        check_pe_catalog(payload, (name.removeprefix('payload/') for name in pe_members
                                   if name.startswith('payload/')), verify=True)
        zips[pe_zip] = pe_members
    zips[plain_zip] = plain_members()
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
    shipped = shipped_files()
    if found != shipped:
        raise ValueError(f'Unexpected download set: missing {shipped - found}, extra {found - shipped}')
    print('Release folder ships exactly:', ', '.join(sorted(found)))


if __name__ == '__main__':
    if public_release():
        with tempfile.TemporaryDirectory(prefix='pe-builder-', dir=out / 'Tests') as name:
            assemble(stage_public_pe(Path(name)))
    else:
        assemble({})
