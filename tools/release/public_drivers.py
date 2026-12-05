"""Network package policy for the opt-in public Windows stage."""
import hashlib
import json
from pathlib import PurePosixPath
import os


# Confirm the terms for an exact package before adding its folder and every
# approved filename and SHA-256 from the verified distribution, including the
# applicable licence file. A signed catalog alone grants no redistribution rights.
APPROVED_PACKAGES = {}


def public_release(environ=os.environ):
    return environ.get('WAYMARK_PUBLIC_RELEASE') == '1'


def filter_network(runtime, *, enabled):
    if not enabled:
        return set(), set()

    network = runtime / 'Drivers/Network'
    provenance = network / 'PROVENANCE.json'
    coverage = network / 'COVERAGE.md'
    network.mkdir(parents=True, exist_ok=True)
    retained = []
    kept = set()
    if APPROVED_PACKAGES and provenance.is_file():
        packages = json.loads(provenance.read_text(encoding='utf-8-sig'))['packages']
        seen = set()
        for package in packages:
            folder = package['folder']
            if folder not in APPROVED_PACKAGES:
                continue
            parts = PurePosixPath(folder).parts
            if (len(parts) != 2 or any(part in ('.', '..') or any(c in part for c in '\\:')
                                       for part in parts) or '/'.join(parts) != folder):
                raise ValueError('Invalid approved network folder')
            if folder in seen:
                raise ValueError(f'Duplicate network package: {folder}')
            seen.add(folder)
            records = package['files']
            approved = APPROVED_PACKAGES[folder]
            recorded = {record['file']: record['sha256'] for record in records}
            if not approved or len(records) != len(recorded) or approved != recorded:
                raise ValueError(f'Network package manifest differs from approval: {folder}')
            for name, expected in approved.items():
                if PurePosixPath(name).name != name or any(c in name for c in '\\:') or name in ('.', '..'):
                    raise ValueError('Invalid approved network filename')
                path = network / folder / name
                with path.open('rb') as stream:
                    if hashlib.file_digest(stream, 'sha256').hexdigest() != expected:
                        raise ValueError(f'Network package digest mismatch: {name}')
                kept.add(path.relative_to(network).as_posix().casefold())
            retained.append(package)
    removed = set()
    for path in sorted(network.rglob('*'), key=lambda item: len(item.parts), reverse=True):
        if path in (provenance, coverage):
            continue
        if path.is_dir():
            if not any(path.iterdir()):
                path.rmdir()
        elif path.relative_to(network).as_posix().casefold() not in kept:
            removed.add(path.relative_to(runtime).as_posix())
            path.unlink()

    coverage_text = ''.join(f"- {package['folder']}\n" for package in retained)
    if not coverage_text:
        coverage_text = 'No network driver packs are bundled. In WayNet, use Add drivers to load a vendor package.\n'
    changed = set()
    for path, content in (
        (provenance, json.dumps({'schema': 2, 'packages': retained}, indent=2) + '\n'),
        (coverage, '# Bundled network packages\n\n' + coverage_text),
    ):
        data = content.encode('utf-8')
        if not path.exists() or path.read_bytes() != data:
            path.write_bytes(data)
            changed.add(path.relative_to(runtime).as_posix())
    return removed, changed
