"""Paths shared by the release steps. release.ps1 sets the two variables."""
import os
from pathlib import Path
import release_guard
from public_drivers import public_release

suite = Path(__file__).resolve().parents[2]
build = suite / 'build'
version = os.environ['WAYMARK_RELEASE_VERSION']
# Empty: a clean public build from the verified public seed, with no previous release (public edition only).
previous = os.environ.get('WAYMARK_RELEASE_PREVIOUS', '')  # PowerShell removes a variable set to ''
if not previous and not public_release():
    raise SystemExit('A build without a previous release is only for the public edition')
work = build / f'Release-{version}'
out = work / 'Downloads'
stage = build / f'NativeUnifiedArchiveWorkspace-{version}'
packed = build / f'NativeUnifiedArchivePacked-{version}'
previous_stage = build / f'NativeUnifiedArchiveWorkspace-{previous}' if previous else None
previous_packed = build / f'NativeUnifiedArchivePacked-{previous}' if previous else None
notes = suite / 'release-notes' / f'{version}.txt'

setup_name = f'Waymark-Setup-{version}.exe'
suite_zip = f'Waymark-Suite-{version}.zip'
files_zip = f'Waymark-File-Manager-{version}.zip'
plain_zip = f'Waymark-Portable-Plain-{version}.zip'


def shipped_files():
    # The PE Builder ships inside Waymark since 0.9.8.5 (Home > Waymark PE), so there is no separate PE Builder ZIP.
    return {setup_name, suite_zip, files_zip, plain_zip, 'CHANGES.txt', 'SHA256SUMS.txt'} | ({'SHA256SUMS.txt.sig'} if public_release() else set())
