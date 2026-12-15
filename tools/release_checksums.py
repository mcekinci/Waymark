"""Write and verify complete top-level release checksums (Tests is not shipped)."""
import argparse
import hashlib
import os
from pathlib import Path

NAME = 'SHA256SUMS.txt'

def files(root):
    root = Path(root)
    if not root.is_dir():
        raise ValueError('Release folder is missing')
    result = {}
    for path in root.iterdir():
        if path.is_symlink():
            raise ValueError(f'Release symlink is not allowed: {path.name}')
        if path.is_dir():
            if path.name != 'Tests':
                raise ValueError(f'Unexpected release directory: {path.name}')
            continue
        if path.name.casefold().endswith('.private'):
            raise ValueError('Private file in release')
        if path.name in (NAME, NAME + '.sig'):
            continue
        if path.name == NAME + '.new':
            raise ValueError('Incomplete checksum write remains')
        if any(c in path.name for c in '\r\n'):
            raise ValueError('Release filename contains a newline')
        result[path.name] = path
    if not result:
        raise ValueError('Release has no shipped files')
    return result

def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()

def verify(root):
    root = Path(root)
    expected = files(root)
    rows = {}
    for line in (root / NAME).read_text(encoding='utf-8').splitlines():
        value, sep, name = line.partition('  ')
        if not sep or len(value) != 64 or any(c not in '0123456789abcdef' for c in value) or name in rows:
            raise ValueError('Malformed or duplicate checksum row')
        rows[name] = value
    if rows.keys() != expected.keys():
        raise ValueError('Checksum coverage differs from shipped files')
    for name, path in expected.items():
        if digest(path) != rows[name]:
            raise ValueError(f'Checksum mismatch: {name}')
    return len(rows)

def write(root):
    root = Path(root)
    side = root / (NAME + '.new')
    expected = files(root)
    try:
        with side.open('w', encoding='utf-8', newline='\n') as stream:
            for name, path in sorted(expected.items()):
                stream.write(f'{digest(path)}  {name}\n')
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(side, root / NAME)
        return verify(root)
    finally:
        side.unlink(missing_ok=True)

def copy_candidate(candidate, output):
    private = Path(__file__).with_name('private') / 'candidate_checksums.py'
    if not private.is_file():
        raise ValueError('Historical candidate verification requires the maintainer helper')
    from private.candidate_checksums import copy_candidate as copy
    return copy(candidate, output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--verify', action='store_true')
    mode.add_argument('--copy-candidate', type=Path)
    args = parser.parse_args()
    if args.copy_candidate is not None:
        copy_candidate(args.copy_candidate, args.root)
        raise SystemExit(0)
    print(f'Checksums verified: {(verify if args.verify else write)(args.root)} shipped files')
