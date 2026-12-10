"""Build offline driver packs from the verified Microsoft Update Catalog snapshot."""
import argparse
import hashlib
import itertools
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import struct
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request

BASE = Path(__file__).resolve().parents[1]
SNAPSHOT = BASE / 'resources/driver-packages/microsoft-update-catalog.json'
CATALOG = 'https://www.catalog.update.microsoft.com'
CAB_LIMIT = 128 * 1024**2
DIALOG_LIMIT = 2 * 1024**2
DOWNLOAD_SUFFIX = '.download.windowsupdate.com'
UPDATE_ID = re.compile(r'[a-f0-9]{8}(?:-[a-f0-9]{4}){3}-[a-f0-9]{12}')
DIALOG_URL = re.compile(
    rb"""downloadInformation\[\d+\]\.files\[\d+\]\.url\s*=\s*(['"])([^'"\s<>]+)\1\s*;""")


ROOT = BASE / 'build/EnrichedSuite/Drivers/Network'
SOURCES = BASE / 'build/NetworkDriverSources'
PACKAGES = {
    'a3642b3d-b7d6-4d76-82d5-31e87b31f7df': 'Intel-WiFi-24.10.0.4',
    'f333dd3a-bd9b-4528-90ee-a30cb6531142': 'Realtek-Ethernet-10.79.1003.2025',
    '08bd4064-8671-42b1-a57f-c656a45b5cc6': 'Intel-WiFi-22.220.1.1',
}


def sha(path):
    with path.open('rb') as stream:
        digest = hashlib.sha256()
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
        return digest.hexdigest()


def text(path):
    data = path.read_bytes()
    return data.decode('utf-16' if data.startswith((b'\xff\xfe', b'\xfe\xff')) else 'cp1252')


def prepare():
    existing = ROOT / 'PROVENANCE.json'
    if existing.exists() and json.loads(existing.read_text()).get('schema', 1) >= 2:
        raise RuntimeError('Expanded coverage is present. Use prepare_network_expansion.py; this historical three-package inventory must not replace it.')
    members = json.loads((BASE / 'build/NETWORK-DRIVER-CATALOG-MEMBERS.json').read_text(encoding='utf-8-sig'))
    assert len(members) == 33 and all(row['catalog_member_verified'] for row in members)
    scan = json.loads((BASE / 'build/NETWORK-RESCUE-CATALOG-SCAN.json').read_text(encoding='utf-8-sig'))
    assert scan['validated_packages'] == 5 and scan['rejected_packages'] == 0
    entries = []
    for update, name in PACKAGES.items():
        folder = ROOT / 'X64' / name
        cab = SOURCES / (update + '.cab')
        download_html = (BASE / ('build/catalog-' + update + '.html')).read_text(encoding='utf-8-sig')
        url = re.search(r'https://[^\s\'"<>]+\.cab', download_html).group()
        files = []
        hardware = set()
        for path in sorted(folder.iterdir()):
            if not path.is_file():
                raise ValueError(f'Unexpected source entry: {path}')
            record = {'file': path.name, 'bytes': path.stat().st_size, 'sha256': sha(path)}
            if path.suffix.lower() == '.sys':
                data = path.read_bytes()
                offset = struct.unpack_from('<I', data, 0x3c)[0]
                assert data[offset:offset + 4] == b'PE\0\0'
                record['pe_machine'] = hex(struct.unpack_from('<H', data, offset + 4)[0])
                assert record['pe_machine'] == '0x8664'
            if path.suffix.lower() == '.inf':
                content = text(path)
                assert re.search(r'^\s*Class\s*=\s*Net\s*$', content, re.I | re.M)
                hardware.update(value.upper() for value in re.findall(r'(?im)^\s*[^;\r\n=]+=[^;\r\n]*?,\s*(PCI\\[^\s,;]+|USB\\[^\s,;]+)', content))
            files.append(record)
        entries.append({'folder': 'X64/' + name, 'catalog_update_id': update,
                        'source_page': 'https://www.catalog.update.microsoft.com/ScopedViewInline.aspx?updateid=' + update,
                        'download_url': url, 'archive_bytes': cab.stat().st_size,
                        'archive_sha256': sha(cab), 'files': files,
                        'distinct_model_hardware_ids': len(hardware),
                        'hardware_id_inventory_only': True,
                        'native_architecture': 'AMD64',
                        'catalogs_signed_by': 'Microsoft Windows Hardware Compatibility Publisher',
                        'catalog_signature_valid': True,
                        'all_non_catalog_files_verified_catalog_members': True})
    report = {'schema': 1, 'result': 'PASS', 'purpose': 'Private repair bench preparation',
              'public_redistribution_rights_asserted': False,
              'packages': entries, 'inf_count': 5, 'catalog_count': 5,
              'payload_file_count': 38, 'verified_catalog_members': 33,
              'x86_packages': 0, 'arm64_packages': 0,
              'limitations': ['Partial Intel Wi-Fi and Realtek Ethernet coverage only.',
                              'Actual Windows/architecture/model compatibility is evaluated by native SetupAPI.',
                              'No driver installed on development host; client hardware installation remains untested.',
                              'Original copyright/patent notices retained in unchanged signed INFs.',
                              'Publisher files downloaded from Microsoft Update Catalog; no general redistribution grant asserted.']}
    (ROOT / 'PROVENANCE.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    return report


def allowed_download(url):
    if any(ord(c) <= 32 or ord(c) > 126 or c == '\\' for c in url):
        return False
    try:
        parts = urllib.parse.urlsplit(url)
        host = parts.hostname or ''
        return (parts.scheme == 'https' and (host == DOWNLOAD_SUFFIX[1:] or host.endswith(DOWNLOAD_SUFFIX))
                and parts.netloc.lower() == host and parts.path.lower().endswith('.cab')
                and not parts.query and not parts.fragment)
    except ValueError:
        return False


def dialog_url(response):
    urls = {match.group(2).decode('ascii') for match in DIALOG_URL.finditer(response)}
    if len(urls) != 1 or not all(map(allowed_download, urls)):
        raise ValueError('Catalog response did not contain exactly one allowed CAB URL')
    return urls.pop()


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def accepted_status(status):
    return status == 200


def fetch(url, maximum, *, data=None, destination=None, version='0.9.7', cancel=lambda: False):
    if url != CATALOG + '/DownloadDialog.aspx' and not allowed_download(url):
        raise ValueError('URL is outside the Catalog allow-list')
    if not re.fullmatch(r'[\d.]{1,30}', version):
        raise ValueError('Invalid Waymark version')
    request = urllib.request.Request(url, data=data)
    opener = urllib.request.build_opener(NoRedirect)
    # Replace urllib's default HTTP client identifier with the Waymark version.
    opener.addheaders = [(opener.addheaders[0][0], f'Waymark/{version}')]
    expires = time.monotonic() + (120 if destination else 20)
    with opener.open(request, timeout=8) as response:
        if not accepted_status(response.status) or response.geturl() != url:
            raise ValueError('Unexpected Catalog response')
        length = response.headers.get('Content-Length')
        if length is not None and not 0 < int(length) <= maximum:
            raise ValueError('Catalog response exceeds the size limit')
        output = bytearray()
        count = 0
        while True:
            if cancel():
                raise InterruptedError('Driver pack download cancelled')
            if time.monotonic() > expires:
                raise TimeoutError('Catalog response exceeded the time limit')
            chunk = response.read1(min(64 * 1024, maximum - count + 1))
            if not chunk:
                break
            count += len(chunk)
            if count > maximum:
                raise ValueError('Catalog response exceeds the size limit')
            if destination:
                destination.write(chunk)
            else:
                output.extend(chunk)
        return bytes(output) if destination is None else count


def resolve(row, *, version, cancel):
    update = row['update_id']
    if not UPDATE_ID.fullmatch(update):
        raise ValueError('Invalid Catalog update ID')
    data = urllib.parse.urlencode({'updateIDs': json.dumps([
        {'size': 0, 'languages': '', 'uidInfo': update, 'updateID': update}
    ])}).encode('ascii')
    return dialog_url(fetch(CATALOG + '/DownloadDialog.aspx', DIALOG_LIMIT,
                            data=data, version=version, cancel=cancel))


def win_verify_trust(cabinet):
    from ctypes import (POINTER, Structure, WinDLL, byref, c_byte, c_void_p, c_wchar_p,
                        pointer, sizeof)
    from ctypes.wintypes import DWORD, HANDLE, HWND, LONG
    from uuid import UUID

    class FileInfo(Structure):
        _fields_ = [('size', DWORD), ('path', c_wchar_p), ('file', HANDLE), ('subject', c_void_p)]

    class TrustData(Structure):
        _fields_ = [('size', DWORD), ('policy', c_void_p), ('sip', c_void_p),
                    ('ui', DWORD), ('revocation', DWORD), ('choice', DWORD),
                    ('file', POINTER(FileInfo)), ('action', DWORD), ('state', HANDLE),
                    ('url', c_wchar_p), ('provider_flags', DWORD), ('context', DWORD),
                    ('signature_settings', c_void_p)]

    action = (c_byte * 16).from_buffer_copy(UUID('00aac56b-cd44-11d0-8cc2-00c04fc295ee').bytes_le)
    file = FileInfo(sizeof(FileInfo), str(cabinet), None, None)
    # WTD_UI_NONE, WTD_CHOICE_FILE. No trust-provider dialog or state to close.
    data = TrustData(sizeof(TrustData), None, None, 2, 0, 1, pointer(file), 0)
    verify = WinDLL('wintrust.dll').WinVerifyTrust
    verify.argtypes = (HWND, c_void_p, POINTER(TrustData))
    verify.restype = LONG
    return verify(None, byref(action), byref(data)) == 0


def microsoft_signature(cabinet):
    if not win_verify_trust(cabinet):
        return False
    windows = Path(os.environ['SystemRoot'])
    powershell = windows / 'System32/WindowsPowerShell/v1.0/powershell.exe'
    # Read the verified signer's subject through Windows' Authenticode provider.
    command = (
        '$s=Get-AuthenticodeSignature -LiteralPath $env:WAYMARK_VERIFY_CAB;'
        'if ($s.Status -eq "Valid" -and $s.SignerCertificate.Subject -match '
        '"(?:^|, )O=Microsoft Corporation(?:,|$)" -and $s.SignerCertificate.Subject -match '
        '"^CN=Microsoft (?:Windows Hardware Compatibility Publisher|Windows)(?:,|$)") {exit 0};'
        # Older Catalog CABs are signed CN=Microsoft Corporation; then the chain must end at Microsoft's own root.
        'if ($s.Status -eq "Valid" -and $s.SignerCertificate.Subject -match "^CN=Microsoft Corporation(?:,|$)" -and '
        '$s.SignerCertificate.Subject -match "(?:^|, )O=Microsoft Corporation(?:,|$)") {'
        '$c=New-Object Security.Cryptography.X509Certificates.X509Chain;$null=$c.Build($s.SignerCertificate);'
        'if ($c.ChainElements.Count -gt 1 -and $c.ChainElements[$c.ChainElements.Count-1].Certificate.Subject -match '
        '"(?:(?:^|, )O=Microsoft Corporation(?:,|$)|^CN=Microsoft Root Certificate Authority, DC=microsoft, DC=com$)") {exit 0}};exit 1'
    )
    result = subprocess.run([str(powershell), '-NoProfile', '-NonInteractive', '-Command', command],
                            env={**os.environ, 'WAYMARK_VERIFY_CAB': str(cabinet)}, timeout=45,
                            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0),
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return result.returncode == 0


def expand_cab(cabinet, output):
    expand = Path(os.environ['SystemRoot']) / 'System32/expand.exe'
    subprocess.run([str(expand), '-F:*', str(cabinet), str(output)], check=True, timeout=45,
                   creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0),
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def declared_models(text, architecture=None):
    # Hardware IDs from the model sections [Manufacturer] declares for this architecture, read the way
    # Windows and WayNet's install check (network_catalog::matchingInf) read them. A section the INF never
    # declares (BCM43xx 7.35.275.2 has a mistyped ID in one) must not become an expected ID.
    allowed = {'NT', 'NTAMD64'} if architecture == 'X64' else {'NT', 'NTX86'} if architecture == 'X86' else None
    token = lambda value: value.strip(' \t"').upper()
    lines, section, sections = [], '', set()
    for line in text.split('\n'):
        body = token(line.split(';', 1)[0])
        if len(body) > 2 and body[0] == '[' and body[-1] == ']':
            section = body[1:-1]
            continue
        lines.append((section, body))
        if section != 'MANUFACTURER' or '=' not in body:
            continue
        base, *decorations = (token(field) for field in body.split('=', 1)[1].split(','))
        if not base:
            continue
        if not decorations:
            sections.add(base)
        sections.update(f'{base}.{decoration}' for decoration in decorations
                        if allowed is None or decoration.split('.', 1)[0] in allowed)
    found = set()
    for section, body in lines:
        equals = body.find('=')
        comma = body.find(',', equals + 1)
        if section in sections and equals >= 0 and comma >= 0:
            found.update(value for value in (token(item) for item in body[comma + 1:].split(','))
                         if value.startswith(('PCI\\', 'USB\\')))
    return found


def network_models(output, version=None, architecture=None):
    found = set()
    for inf in output.rglob('*.inf'):
        raw = inf.read_bytes()
        encoding = 'utf-16' if raw.startswith((b'\xff\xfe', b'\xfe\xff')) else 'cp1252'
        text = raw.decode(encoding, errors='replace').replace('\r\n', '\n')
        if not re.search(r'(?im)^[^\S\r\n]*Class[^\S\r\n]*=[^\S\r\n]*Net[^\S\r\n]*(?:;.*)?$', text):
            continue
        if version is not None:
            match = re.search(r'(?im)^[ \t]*DriverVer[ \t]*=[^,\r\n]+,[ \t]*([0-9.]+)', text)
            # INFs may zero-pad parts (1126.030.0508.2026 is 1126.30.508.2026), so compare the numbers.
            if not match or [int(part) for part in match[1].split('.') if part] != [int(part) for part in version.split('.')]:
                continue
        found.update(declared_models(text, architecture))
    return found


def extract_verified(cabinet, output, row, *, verify=microsoft_signature, expand=expand_cab):
    size = cabinet.stat().st_size
    if size > CAB_LIMIT or size != row.get('archive_bytes', size) or sha(cabinet) != row['archive_sha256']:
        raise ValueError('CAB size or digest does not match the catalog inventory')
    if not verify(cabinet):
        raise ValueError('CAB Microsoft signature could not be verified')
    output.mkdir()
    expand(cabinet, output)
    found = network_models(output, architecture=row.get('architecture'))
    if not found or not set(row['hardware_ids']).issubset(found):
        raise ValueError('CAB does not contain the expected network INF hardware IDs')


def driver_machine(path):
    with path.open('rb') as stream:
        dos = stream.read(64)
        if len(dos) == 64 and dos[:2] == b'MZ':
            stream.seek(struct.unpack_from('<I', dos, 60)[0])
            pe = stream.read(6)
            if len(pe) == 6 and pe[:4] == b'PE\0\0':
                return struct.unpack_from('<H', pe, 4)[0]
    return None


def verify_candidates(rows, version):
    failures = 0
    for row in rows:
        if row.get('verified') is not False:
            continue
        print(f'Checking {row["folder"]} ({row["update_id"]})', flush=True)
        try:
            with tempfile.TemporaryDirectory(prefix='waymark-catalog-verify-') as directory:
                root = Path(directory)
                cabinet = root / 'package.cab'
                url = resolve(row, version=version, cancel=lambda: False)
                with cabinet.open('wb') as stream:
                    size = fetch(url, CAB_LIMIT, destination=stream, version=version)
                if not size or size != cabinet.stat().st_size or not microsoft_signature(cabinet):
                    raise ValueError('CAB size or Microsoft signature check failed')
                output = root / 'package'
                output.mkdir()
                expand_cab(cabinet, output)
                files = [path for path in output.rglob('*') if path.is_file()]
                extracted = sum(path.stat().st_size for path in files)
                if not 0 < extracted <= 1024**3 or not all(
                    safe_relative(path.relative_to(output).as_posix()) for path in files
                ):
                    raise ValueError('CAB expanded size or file paths are invalid')
                found = network_models(output, row['version'], row['architecture'])
                expected = {value.upper() for value in row['listing_hardware_ids']}
                if not found.intersection(expected):
                    raise ValueError('Network INF version or Catalog-listed hardware ID did not match')
                machine = {'X86': 0x14C, 'X64': 0x8664}[row['architecture']]
                if not any(driver_machine(path) == machine for path in files if path.suffix.lower() == '.sys'):
                    raise ValueError('No network driver binary matched the Catalog architecture')
                row.update(archive_sha256=sha(cabinet), archive_bytes=size,
                           extracted_bytes=extracted, hardware_ids=sorted(found), verified=True)
                print(f'  Verified {size:,} bytes and {len(found)} hardware IDs', flush=True)
        except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
            failures += 1
            print(f'  Still unverified: {error}', file=sys.stderr, flush=True)
    return failures


def matching(rows, architecture, windows, hardware_ids):
    ids = {value.upper() for value in hardware_ids}
    return [row for row in rows if row.get('verified', True) is True and row['architecture'] == architecture and windows in row['windows']
            and not ids.isdisjoint(row['hardware_ids'])]


def pack_roots(owner, local):
    usb = owner.parent / 'Waymark-Data/Drivers/Network' if owner and owner.is_absolute() else None
    fallback = local / 'Waymark/Drivers/Network' if local and local.is_absolute() else None
    return usb, fallback


def writable(path):
    try:
        path.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryFile(dir=path):
            pass
        return True
    except OSError:
        return False


def write_root(usb, fallback, can_write=writable):
    for path in (usb, fallback):
        if path is not None and can_write(path):
            return path
    raise OSError('No writable network driver pack folder is available')


def installed_package(path, row):
    try:
        data = json.loads((path / 'PROVENANCE.json').read_bytes())
        if data['origin'] != 'catalog' or data['archive_sha256'] != row['archive_sha256']:
            return False
        return bool(data['files']) and all(
            safe_relative(record['name']) and (path / record['name']).is_file()
            and sha(path / record['name']) == record['sha256'] for record in data['files'])
    except (OSError, ValueError, KeyError, TypeError):
        return False


def safe_relative(name):
    parts = name.split('/')
    return all(re.fullmatch(r'[\w. +(){}-]+', part) and part not in ('.', '..') for part in parts)


def build_catalog(rows, base, *, version, cancel, other_roots=()):
    pending = []
    for row in rows:
        architecture, name = row['folder'].split('/')
        if architecture not in ('X64', 'X86') or not safe_relative(name):
            raise ValueError('Invalid package folder in the catalog inventory')
        target = base / architecture / ('Catalog-' + name + '-' + row['archive_sha256'][:12])
        if not any(installed_package(root / target.relative_to(base), row) for root in (base, *other_roots)):
            if target.exists():
                raise ValueError(f'Existing catalog package failed validation: {target.name}')
            pending.append((row, target))
    if shutil.disk_usage(base).free < sum(row['extracted_bytes'] + row['archive_bytes'] for row, _ in pending):
        raise OSError('Insufficient free space for the driver pack')
    print(f'{len(pending)} packages to download, {sum(row["archive_bytes"] for row, _ in pending):,} bytes', flush=True)
    for i, (row, target) in enumerate(pending, 1):
        if cancel():
            raise InterruptedError('Driver pack download cancelled')
        print(f'{i}/{len(pending)} {row["folder"]}', flush=True)
        url = resolve(row, version=version, cancel=cancel)
        target.parent.mkdir(parents=True, exist_ok=True)
        # Keep incomplete content alongside Network, out of WayNet's scan.
        with tempfile.TemporaryDirectory(prefix='.waymark-catalog-', dir=base.parent) as work:
            cabinet = Path(work) / 'package.cab'
            with cabinet.open('wb') as stream:
                fetch(url, min(CAB_LIMIT, row['archive_bytes']), destination=stream,
                      version=version, cancel=cancel)
            output = Path(work) / 'package'
            extract_verified(cabinet, output, row)
            files = [{'name': f.relative_to(output).as_posix(), 'sha256': sha(f)}
                     for f in sorted(output.rglob('*')) if f.is_file()]
            if not all(safe_relative(f['name']) for f in files):
                raise ValueError('CAB contained an unsupported file path')
            record = {'origin': 'catalog', 'source_url': url, 'files': files,
                      **{key: row[key] for key in ('update_id', 'archive_sha256', 'architecture', 'date', 'version')}}
            (output / 'PROVENANCE.json').write_text(json.dumps(record, indent=2) + '\n', encoding='utf-8')
            if cancel():
                raise InterruptedError('Driver pack download cancelled')
            try:
                output.rename(target)
            except OSError:
                if not any(installed_package(root / target.relative_to(base), row) for root in (base, *other_roots)):
                    raise
    print('Driver pack is ready.', flush=True)


def main():
    parser = argparse.ArgumentParser(description='Prepare verified Microsoft Catalog drivers for WayNet.')
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--list', action='store_true')
    mode.add_argument('--cab', type=Path)
    mode.add_argument('--dry-run', action='store_true', help='Resolve up to three Catalog entries without downloading CABs')
    mode.add_argument('--build', action='store_true')
    mode.add_argument('--verify-candidates', action='store_true', help=argparse.SUPPRESS)
    mode.add_argument('--candidates', action='store_true', help=argparse.SUPPRESS)
    mode.add_argument('--estimate', action='store_true', help=argparse.SUPPRESS)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--only', type=str, metavar='UPDATE-ID')
    parser.add_argument('--adapter-request', type=Path, help=argparse.SUPPRESS)
    parser.add_argument('--cancel-file', type=Path, help=argparse.SUPPRESS)
    version_file = BASE / 'resources/build_version.hpp'
    default_version = '0.9.7.7'
    if version_file.is_file():
        default_version = re.search(r'WAYMARK_VERSION_ASCII "([\d.]+)"', version_file.read_text())[1]
    parser.add_argument('--version', default=default_version)
    args = parser.parse_args()
    original = SNAPSHOT.read_bytes()
    rows = json.loads(original)
    if args.verify_candidates:
        selected = [row for row in rows if not args.only or row['update_id'] == args.only.lower()]
        if not selected:
            parser.error('Unknown Catalog update ID')
        pending = sum(row.get('verified') is False for row in selected)
        failed = verify_candidates(selected, args.version)
        if pending > failed:
            separator = b'\r\n' if b'\r\n' in original else b'\n'
            updated = separator.join([b'[', b',\n'.join(
                json.dumps(row, separators=(',', ':')).encode() for row in rows
            ).replace(b'\n', separator), b']', b''])
            with tempfile.TemporaryDirectory(dir=SNAPSHOT.parent) as directory:
                replacement = Path(directory) / SNAPSHOT.name
                replacement.write_bytes(updated)
                if SNAPSHOT.read_bytes() != original:
                    raise OSError('Catalog inventory changed during verification. Run again.')
                os.replace(replacement, SNAPSHOT)
        print(f'{pending - failed} promoted, {failed} still unverified.', flush=True)
        return int(bool(failed))
    rows = [row for row in rows if row.get('verified', True) is True]
    if args.only:
        rows = [row for row in rows if row['update_id'] == args.only.lower()]
        if not rows:
            parser.error('Unknown Catalog update ID')
    if args.list:
        for row in rows:
            print(row['folder'], row['source_page'])
        return 0
    if args.estimate:
        print(sum(row['archive_bytes'] for row in rows))
        return 0
    try:
        if args.cab:
            if args.output is None or args.output.exists():
                parser.error('--cab requires a new --output directory')
            output = args.output.resolve()
            output.parent.mkdir(parents=True, exist_ok=True)
            with tempfile.TemporaryDirectory(dir=output.parent) as work:
                cabinet = Path(work) / 'package.cab'
                if args.cab.stat().st_size > CAB_LIMIT:
                    raise ValueError('CAB exceeds the size limit')
                shutil.copyfile(args.cab, cabinet)
                digest = sha(cabinet)
                row = next((row for row in rows if row['archive_sha256'] == digest), None)
                if not row:
                    raise ValueError('CAB digest does not match the catalog inventory')
                extracted = Path(work) / 'package'
                extract_verified(cabinet, extracted, row)
                extracted.rename(output)
            print(output)
            return 0
        cancel = lambda: args.cancel_file is not None and args.cancel_file.exists()
        if args.candidates:
            if not args.adapter_request or args.adapter_request.stat().st_size > 16384:
                raise ValueError('Missing or oversized adapter request')
            lines = args.adapter_request.read_text(encoding='utf-8').splitlines()
            if len(lines) < 2:
                raise ValueError('Incomplete adapter request')
            candidates = matching(rows, lines[0], int(lines[1]), lines[2:])
            for row in sorted(candidates, key=lambda r: tuple(map(int, r['version'].split('.'))), reverse=True):
                print('\t'.join([row['update_id'], row['folder'].split('/')[1], row['version'],
                                 row['date'], str(row['archive_bytes'])]), flush=True)
            return 0
        if args.dry_run:
            for row in itertools.islice(rows, 3):
                print(f'Checking {row["folder"]} ({row["update_id"]})', flush=True)
                print(f'  {row["archive_bytes"]:,} bytes: {resolve(row, version=args.version, cancel=cancel)}', flush=True)
            return 0
        owner, local = (os.environ.get(key) for key in ('WAYMARK_OWNER_EXE', 'LOCALAPPDATA'))
        usb, fallback = pack_roots(Path(owner) if owner else None, Path(local) if local else None)
        base = args.output.resolve() if args.output else write_root(usb, fallback)
        if usb and base == fallback:
            print('The portable folder is read-only. Saving to this PC instead.', flush=True)
        base.mkdir(parents=True, exist_ok=True)
        other_roots = [root for root in (usb, fallback) if root and root != base] if not args.output else []
        build_catalog(rows, base, version=args.version, cancel=cancel, other_roots=other_roots)
        return 0
    except (OSError, ValueError, subprocess.SubprocessError, UnicodeError) as error:
        print(f'Driver pack: {error}', file=sys.stderr, flush=True)
        return 1


if __name__ == '__main__' and len(sys.argv) > 1:
    sys.exit(main())
elif __name__ == '__main__':
    report = prepare()
    print(json.dumps({key: report[key] for key in ('result', 'inf_count', 'catalog_count', 'payload_file_count', 'verified_catalog_members')}))
