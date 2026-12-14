"""The public seed: the few redistributable inputs a clean public build cannot make from source.

make   builds build/Waymark-Public-Seed-<n>.zip from the pinned upstream inputs (see tools/release/README.md) and
       records it in public-seed-manifest.json. The seed is not published; each builder makes their own.
verify checks the seed zip against public-seed-manifest.json offline and extracts it to build/PublicSeed-<n>.
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path, PurePosixPath
import shutil
import stat
import sys
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

ROOT = Path(__file__).resolve().parents[2]
MANIFEST = Path(__file__).with_name('public-seed-manifest.json')
SCHEMA = 1


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def load(path=MANIFEST):
    manifest = json.loads(Path(path).read_text(encoding='utf-8'))
    if manifest.get('schema') != SCHEMA or not isinstance(manifest.get('seed'), int) or manifest['seed'] < 1:
        raise ValueError('Unsupported public seed manifest')
    return manifest


def asset(manifest):
    return f"Waymark-Public-Seed-{manifest['seed']}.zip"


def comment(manifest):
    return f"Waymark public seed {manifest['seed']}".encode()


def folder(manifest, build=ROOT / 'build'):
    return build / f"PublicSeed-{manifest['seed']}"


def inputs():
    """Seed path -> (source file, expected SHA-256, provenance, notice), checked against the existing pins."""
    engine = json.loads((ROOT / 'tools/archive_engine_manifest.json').read_text(encoding='utf-8'))
    spec = importlib.util.spec_from_file_location('fetch_pawnio', Path(__file__).with_name('fetch-pawnio.py'))
    fetch = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(fetch)
    pawnio = fetch.DIGESTS
    seven = f"WaymarkFiles/third_party/7zip-{engine['version']}/License.txt"
    entries = {}
    for arch in ('X64', 'X86'):
        entries[f'ArchiveEngine/{arch}/7z.dll'] = (
            ROOT / f"build/ReviewInputs/ArchiveEngine-{engine['version']}/runtime/{arch}/7z.dll",
            engine['runtime'][arch]['sha256'], engine['official_download_page'], seven)
    for name, notice in (('PawnIO_setup.exe', 'resources/pawnio/COPYING-driver.txt'),
                         ('IntelMSR.bin', 'resources/pawnio/COPYING-modules.txt'),
                         ('AMDFamily17.bin', 'resources/pawnio/COPYING-modules.txt'),
                         ('LpcIO.bin', 'resources/pawnio/COPYING-modules.txt'),
                         ('SmbusI801.bin', 'resources/pawnio/COPYING-modules.txt'),
                         ('SmbusPIIX4.bin', 'resources/pawnio/COPYING-modules.txt')):
        source = ROOT / 'resources/pawnio' / name
        if not source.is_file():
            source = ROOT / 'build/PawnIO' / name
        entries[f'PawnIO/{name}'] = (source, pawnio[name], 'https://github.com/namazso/', notice)
    return entries


def make(seed):
    """Write the seed zip with fixed timestamps and order, then record it in the manifest."""
    manifest = {'schema': SCHEMA, 'seed': seed, 'files': []}
    target = ROOT / 'build' / asset(manifest)
    if target.exists():
        raise ValueError(f'{target} already exists; verify it, or delete it to make it again')
    payloads = {}
    for path, (source, expected, origin, notice) in sorted(inputs().items()):
        payloads[path] = source.read_bytes()
        if sha256(payloads[path]) != expected:
            raise ValueError(f'Seed input differs from its pin: {source}')
        manifest['files'].append({'path': path, 'sha256': expected, 'bytes': len(payloads[path]),
                                  'origin': origin, 'notice': notice})
    target.parent.mkdir(parents=True, exist_ok=True)
    with ZipFile(target, 'x', ZIP_DEFLATED, compresslevel=9) as z:
        z.comment = comment(manifest)
        for path, payload in payloads.items():
            info = ZipInfo(path, date_time=(2026, 1, 1, 0, 0, 0))  # fixed time, so the same inputs give the same zip
            info.compress_type = ZIP_DEFLATED
            info.external_attr = (stat.S_IFREG | 0o644) << 16
            z.writestr(info, payload)
    manifest['asset_sha256'] = sha256(target.read_bytes())
    MANIFEST.write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    return target


def check_name(name):
    path = PurePosixPath(name)
    if ('\\' in name or ':' in name or name.startswith('/') or not path.parts
            or any(part in ('', '.', '..') for part in path.parts) or str(path) != name):
        raise ValueError(f'Unsafe path in public seed: {name!r}')


def verify(zip_path, manifest, destination):
    """Check everything before writing anything, then extract into a fresh folder."""
    data = Path(zip_path).read_bytes()
    if sha256(data) != manifest.get('asset_sha256'):
        raise ValueError('Public seed zip does not match the pinned SHA-256')
    expected = {entry['path']: entry for entry in manifest['files']}
    contents = {}
    with ZipFile(zip_path) as z:
        if z.comment != comment(manifest):
            raise ValueError('Public seed zip is for another seed version')
        seen = set()
        for info in z.infolist():
            check_name(info.filename)
            if info.is_dir() or stat.S_ISLNK(info.external_attr >> 16):
                raise ValueError(f'Public seed holds a folder entry or link: {info.filename}')
            if info.filename.casefold() in seen:
                raise ValueError(f'Duplicate path in public seed: {info.filename}')
            seen.add(info.filename.casefold())
            contents[info.filename] = z.read(info)
    missing, extra = set(expected) - set(contents), set(contents) - set(expected)
    if missing or extra:
        raise ValueError(f'Public seed files differ: missing {sorted(missing)}, extra {sorted(extra)}')
    for name, entry in expected.items():
        if len(contents[name]) != entry['bytes'] or sha256(contents[name]) != entry['sha256']:
            raise ValueError(f'Public seed file changed: {name}')
    destination = Path(destination)
    if destination.exists():
        shutil.rmtree(destination)
    for name, payload in contents.items():
        target = destination / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(payload)
    return destination


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest='command', required=True)
    sub.add_parser('make').add_argument('seed', type=int, help='new seed number')
    check = sub.add_parser('verify')
    check.add_argument('zip', type=Path, nargs='?', help='seed zip (default build/Waymark-Public-Seed-<n>.zip)')
    options = parser.parse_args()
    try:
        if options.command == 'make':
            print('Wrote', make(options.seed))
        else:
            pinned = load()
            target = verify(options.zip or ROOT / 'build' / asset(pinned), pinned, folder(pinned))
            print(f"Public seed {pinned['seed']} verified: {len(pinned['files'])} files in {target}")
    except (OSError, ValueError, KeyError) as error:
        sys.exit(f'Public seed error: {error}')
