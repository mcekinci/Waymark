"""Offline signing and updater integration. Pass signer and test executables."""
from pathlib import Path
import hashlib
import subprocess
import sys
import tempfile
import zipfile

def run(*args, success=True):
    result = subprocess.run(args, stderr=None if success else subprocess.PIPE)
    if (result.returncode == 0) != success:
        raise RuntimeError(f'Unexpected status {result.returncode} for {args[0]}')

signer = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(dir=signer.parent) as scratch:
    root = Path(scratch)
    (root / 'resources').mkdir()
    pub = root / 'resources/update_public_key.inc'
    private = root / 'fixture.private'
    run(signer, 'make-key', private, pub)
    run(signer, 'make-key', private, pub, success=False)
    run(signer, 'make-key', root / 'second.private', root / 'other.inc')
    archive = root / 'Waymark-Suite-9.zip'
    with zipfile.ZipFile(archive, 'x', zipfile.ZIP_DEFLATED) as z:
        z.writestr('Waymark.exe', 'new')
        z.writestr('Apps/file.txt', 'tool')
    with zipfile.ZipFile(root / 'Waymark-File-Manager-9.zip', 'x') as z:
        z.writestr('File Manager.exe', 'new files')
        z.writestr('Waymark.exe', 'wrong package')
    (root / 'fake-setup.exe').write_bytes(b'setup')
    sums = root / 'SHA256SUMS.txt'
    sig = root / 'SHA256SUMS.txt.sig'
    sums.write_bytes((hashlib.sha256(archive.read_bytes()).hexdigest()+'  '+archive.name+'\n').encode())
    run(signer, 'sign', private, sums, sig)
    run(signer, 'sign', private, sums, sig, success=False)
    run(sys.argv[2], root)
    # Build, scan and upload share the same file-set and locked-hash checks.
    downloads = root / 'Downloads'
    downloads.mkdir()
    (root / 'tools').mkdir()
    script = Path('tools/release_checksums.py')
    (root / script).write_bytes(script.read_bytes())
    for name in ('CHANGES.txt', 'Waymark-Suite-9.zip', 'Waymark-File-Manager-9.zip',
                 'Waymark-Portable-Plain-9.zip', 'Waymark-Setup-9.exe'):
        (downloads / name).write_bytes(name.encode())
    run(sys.executable, '-B', script, downloads)
    gate = ['powershell.exe', '-NoProfile', '-Command',
            "$ErrorActionPreference='Stop'; . .\\tools\\release\\release-scan-common.ps1; "
            "Set-ReleaseEdition Public; $env:WAYMARK_RELEASE_VERSION='9'; "
            f"$path='{downloads}'; $names=Get-ShippedFiles (Resolve-Path tools/release).Path $path; "
            "if ($names.Count -ne 7) {throw 'Wrong file count'}; "
            "$files=[Collections.ArrayList]::new(); "
            "try { $null=Get-LockedReleaseHashes $path $names $files '" + str(root) + "' } "
            "finally { foreach($stream in $files){$stream.Dispose()} }"]
    run(*gate, success=False)
    run(signer, 'sign', private, downloads / sums.name, downloads / sig.name)
    run(*gate)
    (downloads / sig.name).write_bytes(bytes(64))
    run(*gate, success=False)
    verify = ['powershell.exe','-NoProfile','-Command',
              "$ErrorActionPreference='Stop'; . .\\tools\\release\\release-scan-common.ps1; "
              f"Assert-UpdateSignature '{root}' '{root}'"]
    run(*verify)
    sums.write_bytes(sums.read_bytes()+b'\n')
    run(*verify, success=False)
print('PASS: throwaway keys, overwrite protection and release signature gate')
