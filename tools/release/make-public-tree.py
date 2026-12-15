"""Copy the reviewed source inventory into a fresh local public repository."""
from pathlib import Path, PurePosixPath
import os
import re
import shutil
import stat
import subprocess
import sys


SUITE = Path(__file__).resolve().parents[2]
MAX_BYTES = 5_000_000
FORBIDDEN = {'.exe', '.dll', '.sys', '.cat', '.inf', '.bin', '.obj', '.res',
             '.cab', '.zip', '.iso', '.wim', '.dmp', '.mdmp', '.log', '.bak', '.pyc'}
# The public author handle mcekinci and https://github.com/mcekinci are valid.
# Search the original text so adjacent private names, paths and emails still fail.
PRIVACY = {
    'personal name': re.compile('meh' + 'met', re.I),
    'user profile path': re.compile(r'[a-z]:[\\/]+us' + r'ers[\\/]+', re.I),
    'email address': re.compile(r'[\w.%+-]+@[\w-]+(?:\.[\w-]+)*\.[a-z]{2,}\b', re.I),
    'sync configuration': re.compile('r' + 'clone', re.I),
    'application credentials': re.compile(r'\bclient_' + r'(?:id|secret)\b', re.I),
    'credential field': re.compile(
        r'''[?&"']to''' + r'''ken["']?\s*[:=]|'''
        r'''^[ \t]*to''' + r'''ken[ \t]*[:=][ \t]*(?:["']|[a-z0-9._~+/-]+[ \t]*$)|'''
        r'''\bBearer\s+[a-z0-9._~+/-]{12,}''',
        re.I | re.M),
    'credential assignment': re.compile(
        r'\b(?:[a-z0-9_]+_to' + r'ken|(?:[a-z0-9_]+_)?api_' + r'key)[ \t]*=[ \t]*\S', re.I),
    'document share URL': re.compile(r'https?://(?:dr' + r'ive|do' + r'cs)\.google\.com/', re.I),
    'private key': re.compile(r'-{5}BEGIN [A-Z0-9 ]*PRIVATE ' + r'KEY-{5}'),
}


def privacy_hits(relative, data):
    values = [relative, data.decode('utf-8', errors='replace')]
    if b'\0' in data:
        values.extend(data[offset:].decode(encoding, errors='replace')
                      for offset in (0, 1) for encoding in ('utf-16-le', 'utf-16-be'))
    hits = 0
    for label, pattern in PRIVACY.items():
        if any(pattern.search(value) for value in values):
            print(f'PRIVACY {label}: {relative}')
            hits += 1
    return hits


def checked(path):
    attributes = getattr(path.lstat(), 'st_file_attributes', 0)
    if path.is_symlink() or attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT:
        raise ValueError(f'linked path refused: {path.name}')
    return path


def inventory():
    entries = {}
    for number, line in enumerate(Path(__file__).with_name('public-allowlist.txt').read_text(
            encoding='utf-8-sig').splitlines(), 1):
        if not line or line.startswith('#'):
            continue
        name, _, reason = line.partition('\t')
        relative = PurePosixPath(name)
        if (not relative.parts or relative.as_posix() != name or relative.is_absolute()
                or any(part in ('.', '..') or ':' in part or chr(92) in part
                       or part.endswith(('.', ' ')) for part in relative.parts)
                or any(part.casefold() in ('.git', '.planning', 'build', 'work', 'inputs', 'private')
                       for part in relative.parts)
                or name.casefold().endswith('.private')
                or name.casefold() in entries):
            raise ValueError(f'invalid or duplicate inventory entry on line {number}')
        if name == 'resources/update_public_key.inc' and not (SUITE / name).exists():
            continue
        source = SUITE
        for part in relative.parts:
            source = checked(source / part)
        if not source.is_file():
            raise ValueError(f'inventory entry is not a regular file: {name}')
        entries[name.casefold()] = (relative, source, reason.strip())
    if not entries:
        raise ValueError('empty public source inventory')
    return entries.values()


def scan_files(output, entries):
    privacy = binary = 0
    for relative, _, reason in entries:
        path = output / relative
        data = path.read_bytes()
        privacy += privacy_hits(relative.as_posix(), data)
        if (path.suffix.lower() in FORBIDDEN or '.bak' in path.name.lower()
                or data.startswith((b'MZ', b'MSCF', b'MDMP', b'PK\x03\x04', b'PK\x05\x06', b'PK\x07\x08'))
                or data[0x8001:0x8006] == b'CD001'
                or (len(data) > MAX_BYTES and not reason)):
            print(f'BINARY or oversized: {relative} ({len(data)} bytes)')
            binary += 1
        if len(data) > MAX_BYTES and reason:
            print(f'ALLOWED size: {relative} ({len(data)} bytes): {reason}')
    print(f'Privacy scan: {len(entries)} files, {privacy} hits.')
    print(f'Binary and size scan: {len(entries)} files, {binary} hits.')
    return privacy + binary


def check_index(output, entries, scanner):
    # Use only the generated repository and avoid host filters, templates and hooks.
    env = {key: value for key, value in os.environ.items() if not key.startswith('GIT_')}
    env.update(GIT_CONFIG_NOSYSTEM='1', GIT_CONFIG_GLOBAL=os.devnull)
    git = ['git', '-C', str(output)]
    subprocess.run([*git, 'init', '--quiet', '--template=', '--initial-branch=main'],
                   check=True, env=env)
    subprocess.run([*git, '-c', 'core.autocrlf=false', 'add', '--', '.'], check=True, env=env)
    actual = set(subprocess.check_output([*git, 'ls-files', '-z'], env=env).split(b'\0')) - {b''}
    expected = {relative.as_posix().encode('utf-8') for relative, _, _ in entries}
    if actual != expected:
        raise ValueError('the git index does not match the public inventory')
    subprocess.run([*scanner, '--index', '--match-files'], check=True, env=env)


def main():
    if len(sys.argv) != 1:
        raise ValueError('the destination is fixed at build/public-repo')
    entries = list(inventory())
    build = SUITE / 'build'
    build.mkdir(exist_ok=True)
    output = checked(build) / 'public-repo'
    output.mkdir()
    success = False
    try:
        for relative, source, _ in entries:
            destination = output / relative
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, destination)
        hits = scan_files(output, entries)
        sys.stdout.flush()
        scanner = [sys.executable, str(Path(__file__).with_name('legacy-scan.py')), str(output), '--public']
        legacy = subprocess.run(scanner, check=False).returncode
        if not (hits or legacy):
            check_index(output, entries, scanner)
            success = True
        print(f'Public tree: {len(entries)} files. Checks {"passed" if success else "failed"}.')
        return int(not success)
    finally:
        if not success:
            shutil.rmtree(output)


if __name__ == '__main__':
    try:
        raise SystemExit(main())
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        print(f'Public tree error: {error}', file=sys.stderr)
        raise SystemExit(1)
