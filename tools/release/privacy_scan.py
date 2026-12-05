"""Check public runtime files and release notes before Windows packaging."""
import hashlib
import runpy
from pathlib import Path

# Pinned stock installer contains a public signer address and coincidental binary text.
PAWNIO_SETUP = 'Apps/Legacy/X64/PawnIO/PawnIO_setup.exe'
PAWNIO_HASH = '1f519a22e47187f70a1379a48ca604981c4fcf694f4e65b734aaa74a9fba3032'


# The mixed-width Windows import bytes below look like addresses only when
# decoded as UTF-16. Keep the exceptions tied to the exact payload paths.
IMPORT_BYTES = {
    'Apps/Files/X86/WaymarkFileManager.exe': bytes.fromhex('c0ab40006f006c006500330032002e0064006c006c00'),
    'Apps/Legacy/X86/WaymarkWayStart.exe':
        bytes.fromhex('704900407049004973576f77363450726f6365737332006b00650072006e0065006c00330032002e0064006c006c00'),
    **{f'Apps/Legacy/{arch}/Processes/WaymarkProcessEnv-x86.exe':
       bytes.fromhex('805540004973576f77363450726f6365737332006b00650072006e0065006c00330032002e0064006c006c00')
       for arch in ('X64', 'X86')},
}


def scan(label, members, setup_member):
    privacy_hits = runpy.run_path(str(Path(__file__).with_name('make-public-tree.py')))['privacy_hits']
    hits = 0
    for name, path in members.items():
        data = path.read_bytes()
        if name == setup_member and hashlib.sha256(data).hexdigest() == PAWNIO_HASH:
            for value in (b'j' + b'@' + b'8.mt', ('admin' + '@' + 'namazso.eu').encode('utf-16-le')):
                data = data.replace(value, bytes(len(value)))
        import_bytes = IMPORT_BYTES.get(name)
        if import_bytes is not None:
            data = data.replace(import_bytes, bytes(len(import_bytes)))
        hits += privacy_hits(name, data)
    print(f'{label} privacy scan: {len(members)} files, {hits} hits.', flush=True)
    if hits:
        raise ValueError(f'{label} failed the public privacy scan')


if __name__ == '__main__':
    from release_env import stage, work

    runtime = stage / 'Runtime'
    files = {path.relative_to(runtime).as_posix(): path
             for path in sorted(runtime.rglob('*')) if path.is_file()}
    scan('Windows payload', {**files, 'CHANGES.txt': work / 'CHANGES.txt', 'Waymark.exe': work / 'Plain-Waymark.exe'}, PAWNIO_SETUP)
