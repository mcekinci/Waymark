"""Prove the shipped Setup carries the payload cabinets, the uninstaller and the release version."""
from ctypes import WinDLL, c_void_p, c_wchar_p, c_ulong, string_at
import hashlib
import subprocess
from release_env import out as release, packed, setup_name, version

kernel = WinDLL('kernel32', use_last_error=True)
api = {
    'LoadLibraryExW': ([c_wchar_p, c_void_p, c_ulong], c_void_p),
    'FindResourceW': ([c_void_p, c_void_p, c_void_p], c_void_p),
    'SizeofResource': ([c_void_p, c_void_p], c_ulong),
    'LoadResource': ([c_void_p, c_void_p], c_void_p),
    'LockResource': ([c_void_p], c_void_p),
    'FreeLibrary': ([c_void_p], c_ulong),
}
for name, (args, result) in api.items():
    func = getattr(kernel, name)
    func.argtypes, func.restype = args, result
setup = release / 'Tests/Waymark-Setup.exe'
handle = kernel.LoadLibraryExW(str(setup), None, 2 | 32)
if not handle:
    raise ValueError('Could not load Setup as a resource file')
try:
    for resource, path in [(200 + i, packed / f'group-{i}/payload.cab') for i in range(4)] + [(300, release / 'Tests/Uninstall Waymark.exe')]:
        info = kernel.FindResourceW(handle, resource, 10)
        if not info:
            raise ValueError((resource, path))
        size = kernel.SizeofResource(handle, info)
        data = kernel.LockResource(kernel.LoadResource(handle, info))
        if not (data and size == path.stat().st_size):
            raise ValueError((resource, path))
        with path.open('rb') as stream:
            if not (hashlib.sha256(string_at(data, size)).hexdigest() == hashlib.file_digest(stream, 'sha256').hexdigest()):
                raise ValueError(path)
finally:
    kernel.FreeLibrary(handle)
for exe in (setup, release / 'Tests/Uninstall Waymark.exe'):
    shown = subprocess.run(['powershell', '-NoProfile', '-Command', f"(Get-Item -LiteralPath '{exe}').VersionInfo.ProductVersion"], capture_output=True, text=True, check=True).stdout.strip()
    if shown != version:
        raise ValueError(f'{exe.name} reports version {shown}, expected {version}')
print(f'{setup_name} embeds all four verified payload cabinets and the expected uninstaller; both say version {version}.')
