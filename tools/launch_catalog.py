"""Seal the release launch catalog into reserved bytes in the native executables."""
from argparse import ArgumentParser
from hashlib import sha256
from pathlib import Path
from struct import pack, unpack_from

MAGIC = b'WAYMARK-LAUNCH-CATALOG-20261206\n'
SIZE = 49152


def slot(data, magic=MAGIC, size=SIZE, empty=False):
    start = 0
    while (offset := data.find(magic, start)) != -1:
        end = offset + size
        start_of_padding = offset + len(magic) if empty else end - 64
        if end <= len(data) and data[start_of_padding:end] == bytes(end - start_of_padding):
            return offset
        start = offset + len(magic)
    return 0


def seal_bootstrap(path):
    # Authenticode updates the checksum and certificate directory and appends its certificate.
    magic = b'WAYMARK-BOOTSTRAP-SEAL-20261206\0'
    size = 256
    data = path.read_bytes()
    pe, = unpack_from('<I', data, 0x3c)
    optional = pe + 24
    kind, = unpack_from('<H', data, optional)
    if data[pe:pe + 4] != b'PE\0\0' or kind not in (0x10b, 0x20b):
        raise ValueError(f'Invalid bootstrap image: {path}')
    checksum = optional + 64
    certificate = optional + (96 if kind == 0x10b else 112) + 4 * 8
    offset = slot(data, magic, size, empty=True)
    if not offset or certificate + 8 > offset or unpack_from('<II', data, certificate) != (0, 0):
        raise ValueError(f'Expected an unsigned bootstrap with a reserved seal: {path}')
    sha = sha256(data[:checksum] + data[checksum + 4:certificate] +
                 data[certificate + 8:offset] + data[offset + size:]).hexdigest().encode('ascii')
    expected = magic + pack('<4I', len(data), checksum, certificate, offset) + sha
    path.write_bytes(data[:offset] + expected.ljust(size, b'\0') + data[offset + size:])


def windows_targets():
    groups = {
        'Legacy': ('WaymarkHome.exe', 'WaymarkWdiag.exe', 'WaymarkWayStart.exe',
                   'Processes/WaymarkProcesses.exe', 'Processes/WaymarkProcessEnv-x64.exe',
                   'Processes/WaymarkProcessEnv-x86.exe'),
        'Workspace': ('WaymarkJob.exe',),
        'Files': ('Waymark.exe', 'WaymarkFileManager.exe', 'Archive/7z.dll'),
        'Support': ('WaymarkSupport.exe', 'WaymarkWindowsRecovery.exe', 'WaymarkDiskImageClone.exe',
                    'WaymarkNetworkRescue.exe', 'WaymarkNetworkCatalog.exe', 'WaymarkWayFix.exe',
                    'WaymarkWayClean.exe', 'WaymarkWayPrivacy.exe', 'WaymarkWayLate.exe',
                    'WaymarkWayBSOD.exe', 'WaymarkWaySense.exe', 'WaymarkWayRemove.exe'),
    }
    return {f'Apps/{group}/{arch}/{name}' for arch in ('X64', 'X86')
            for group, names in groups.items() for name in names} | {
                'Apps/Legacy/X64/PawnIO/PawnIO_setup.exe',
                # Waymark PE (x64 only): the builder and the PE hub it copies into the image.
                'Apps/Support/X64/WaymarkPEBuilder.exe', 'Apps/Support/X64/WaymarkPE.exe',
            }


def windows_launchers():
    return {path for path in windows_targets()
            if Path(path).name in {'WaymarkHome.exe', 'WaymarkWdiag.exe', 'WaymarkJob.exe',
                                   'WaymarkProcesses.exe', 'WaymarkWayLate.exe', 'WaymarkWayBSOD.exe',
                                   'WaymarkDiskImageClone.exe', 'WaymarkWindowsRecovery.exe',
                                   'WaymarkNetworkCatalog.exe', 'WaymarkFileManager.exe', 'WaymarkPE.exe'}}


def seal(root, extra=(), *, required=(), launchers=(), verify=False):
    entries = []
    names = set()
    unsealed = set(launchers)
    images = list(extra)
    for path in sorted((root / 'Apps').rglob('*')):
        if not path.is_file() or (
                path.suffix.lower() not in ('.exe', '.dll') and 'Archive' not in path.relative_to(root).parts):
            continue
        data = path.read_bytes()
        offset = slot(data)
        relative = path.relative_to(root).as_posix()
        names.add(relative)
        if offset:
            unsealed.discard(relative)
            images.append(path)
        contents = data if not offset else data[:offset] + data[offset + SIZE:]
        name = '\\'.join(path.relative_to(root).parts)
        entries.append(f'{name}\t{sha256(contents).hexdigest()}\t{offset}\n'.encode('ascii'))
    if missing := set(required) - names:
        raise ValueError(f'Missing launch catalogue files: {sorted(missing)}')
    if unsealed:
        raise ValueError(f'Missing launch catalogue slots: {sorted(unsealed)}')
    catalog = MAGIC + b''.join(entries)
    if len(catalog) > SIZE - 64 or not entries:
        raise ValueError('Launch catalog is empty or exceeds the reserved size')
    catalog = catalog.ljust(SIZE, b'\0')
    changed = set()
    for image in images:
        data = image.read_bytes()
        offset = slot(data)
        if not offset:
            raise ValueError(f'No launch catalog slot in {image}')
        patched = data[:offset] + catalog + data[offset + SIZE:]
        if patched != data:
            if verify:
                raise ValueError(f'Unsealed or stale launch catalogue: {image}')
            image.write_bytes(patched)
            if image.is_relative_to(root):
                changed.add(image.relative_to(root).as_posix())
    return changed


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path, nargs='?')
    parser.add_argument('images', type=Path, nargs='*')
    parser.add_argument('--plain', type=Path)
    args = parser.parse_args()
    if args.plain:
        import sys
        sys.path.insert(0, str(Path(__file__).resolve().parent / 'release'))
        from release_env import stage
        seal(stage / 'Runtime', [args.plain], required=windows_targets(), launchers=windows_launchers())
    elif args.root:
        seal(args.root, args.images)
    else:
        parser.error('Specify a runtime root or --plain.')
