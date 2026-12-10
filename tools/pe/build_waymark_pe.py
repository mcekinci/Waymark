"""Build Waymark recovery media using the Windows ADK installed on this PC."""

import argparse
from contextlib import contextmanager
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import signal
import stat
import subprocess
import sys
import tempfile
import time
from xml.etree import ElementTree
from zipfile import BadZipFile, ZipFile


ADK_PAGE = 'https://learn.microsoft.com/en-us/windows-hardware/get-started/adk-install'
ADK_VERSION = '10.1.26100.9457'
MIN_FREE = 8 << 30
COMPONENTS = ('WinPE-WMI', 'WinPE-SecureStartup')
REQUIRED = (
    'WaymarkPE.exe',
    'Waymark-PE-x64.exe',
    'Apps/Files/X64/WaymarkFileManager.exe',
    'Apps/Legacy/X64/WaymarkWdiag.exe',
    'Apps/Support/X64/WaymarkWayBSOD.exe',
    'Apps/Support/X64/WaymarkNetworkRescue.exe',
    'Apps/Support/X64/WaymarkDiskImageClone.exe',
    'Apps/Support/X64/WaymarkWindowsRecovery.exe',
    'LICENSE',
    'THIRD-PARTY-NOTICES.txt',
)
WAYSENSE = "Apps/Support/X64/WaymarkWaySense.exe"
OPTIONAL = tuple('Apps/Files/X64/Archive/' + name
                 for name in ('7z.dll', 'License.txt', 'readme.txt', 'SOURCE.txt'))
PAWNIO_FOLDER = 'Apps/Legacy/X64/PawnIO/'
# Match the pinned files in release staging and the setup hash enforced by WDIAG.
PAWNIO_PINS = {
    'PawnIO_setup.exe': '1f519a22e47187f70a1379a48ca604981c4fcf694f4e65b734aaa74a9fba3032',
    'IntelMSR.bin': '30a5a302283de1e080dfee99e686eca91d7e53e911095cb91a320fb961f1ce12',
    'AMDFamily17.bin': 'dae74615761b78bdf064dfb3e136252ddcc6fc727d88f14738d0e5800d427a91',
    'COPYING-modules.txt': '1e7e6bae5a5bde32f1ae5a7c37a082d1ab03cf89354f7f936ac40be9e39a6531',
    'COPYING-driver.txt': 'dd3ce02338c3a48abb6ba59b48809f7108a8bd242cb0cc8be90daafa30707c28',
}
PAWNIO_FILES = tuple(PAWNIO_FOLDER + name for name in PAWNIO_PINS)
WLAN_FILES = ('net.exe', 'netsh.exe', 'wlanapi.dll', 'wlanhlp.dll',
              'wlanmsm.dll', 'wlansec.dll', 'wlansvc.dll')
STARTUP = (
    '[LaunchApps]\r\n'
    '%SYSTEMROOT%\\System32\\wpeinit.exe\r\n'
    '%SYSTEMDRIVE%\\Waymark\\Waymark-PE-x64.exe\r\n'
    '%SYSTEMROOT%\\System32\\cmd.exe\r\n'
)


class Adk:
    def __init__(self, root, winre=False):
        self.root = root
        self.deployment = root / 'Deployment Tools'
        self.pe = root / 'Windows Preinstallation Environment'
        self.environment = self.deployment / 'DandISetEnv.bat'
        self.copy = self.pe / 'copype.cmd'
        self.media = self.pe / 'MakeWinPEMedia.cmd'
        self.dism = system_tool('dism.exe') if winre else self.deployment / 'amd64/DISM/dism.exe'
        self.winre = winre
        self.oscdimg = self.deployment / 'amd64/Oscdimg/oscdimg.exe'
        self.boot_media = self.pe / 'amd64/Media'
        self.wim = self.pe / 'amd64/en-us/winpe.wim'
        oc = self.pe / 'amd64/WinPE_OCs'
        self.packages = [cab for name in COMPONENTS
                         for cab in (oc / f'{name}.cab', oc / f'en-us/{name}_en-us.cab')]

    def requirements(self):
        common = [
            ('ADK deployment environment', self.environment),
            ('x64 Oscdimg', self.oscdimg),
            ('MakeWinPEMedia', self.media),
        ]
        if self.winre:
            return common + [
                ('Windows DISM', self.dism),
                *[(f'ADK boot file {name}', self.boot_media / name)
                  for name in ('Boot/BCD', 'Boot/boot.sdi', 'bootmgr', 'bootmgr.efi',
                               'EFI/Microsoft/Boot/BCD')],
                *[(f'ADK boot sector {name}', self.oscdimg.parent / name)
                  for name in ('etfsboot.com', 'efisys.bin')],
            ]
        return common + [
            ('x64 DISM', self.dism),
            ('CopyPE', self.copy),
            ('x64 WinPE boot image', self.wim),
            *((path.name, path) for path in self.packages),
        ]


def adk_root():
    import winreg

    relative = 'Assessment and Deployment Kit'
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r'SOFTWARE\Microsoft\Windows Kits\Installed Roots',
                            0, winreg.KEY_READ | winreg.KEY_WOW64_32KEY) as key:
            kits, _ = winreg.QueryValueEx(key, 'KitsRoot10')
            root = Path(kits) / relative
            if root.is_dir():
                return root
    except OSError:
        pass
    return Path(os.environ.get('ProgramFiles(x86)', os.environ['ProgramFiles'])) / 'Windows Kits/10' / relative


def installed_versions():
    import winreg

    found = {'ADK': set(), 'WinPE add-on': set()}
    uninstall = r'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall'
    for view in (winreg.KEY_WOW64_32KEY, winreg.KEY_WOW64_64KEY):
        for name, version in registered_products(winreg, uninstall, view):
            if not isinstance(name, str) or 'assessment and deployment kit' not in name.casefold():
                continue
            label = 'WinPE add-on' if 'preinstallation environment' in name.casefold() else 'ADK'
            found[label].add(str(version))
    return found


def registered_products(winreg, path, view):
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, path, 0, winreg.KEY_READ | view) as root:
            for index in range(winreg.QueryInfoKey(root)[0]):
                try:
                    with winreg.OpenKey(root, winreg.EnumKey(root, index)) as entry:
                        yield (winreg.QueryValueEx(entry, 'DisplayName')[0],
                               winreg.QueryValueEx(entry, 'DisplayVersion')[0])
                except OSError:
                    continue
    except OSError:
        return


def remove_readonly(operation, path, error):
    if not isinstance(error[1], PermissionError):
        raise error[1]
    os.chmod(path, stat.S_IWRITE)
    operation(path)


def read_release_file(root, name):
    # Resolve each file so junctions and symlinks cannot redirect the read.
    source = (root / name).resolve(strict=True)
    if not source.is_relative_to(root.resolve()):
        raise ValueError(f'Release file escapes its folder: {name}')
    return source.read_bytes()


@contextmanager
def open_release(path):
    if path.is_dir() and (path / 'PE/payload.json').is_file():
        yield lambda name: read_release_file(path, name)
        return
    if path.is_dir():
        archives = list(path.glob('Waymark-Suite-*.zip'))
        if len(archives) != 1:
            raise ValueError('Choose the portable ZIP or a release folder with one Waymark-Suite ZIP.')
        path = archives[0]
    if path.suffix.casefold() != '.zip':
        raise ValueError('Choose the Waymark portable ZIP or its release folder.')
    with ZipFile(path) as archive:
        names = archive.namelist()
        if len(set(names)) != len(names):
            raise ValueError('Portable ZIP contains duplicate member names.')
        if 'PE/payload.json' in names:
            yield archive.read
            return
        match = re.fullmatch(r'Waymark-Suite-([0-9]+(?:\.[0-9]+){2,3})\.zip', path.name, re.IGNORECASE)
        if not match or 'Waymark.exe' not in names:
            raise ValueError('Choose the Waymark-Suite ZIP with its original release filename.')
    builder = Path(__file__).resolve().parent
    if not (builder / 'payload.json').is_file():
        raise ValueError('Extract the matching Waymark PE Builder ZIP and run its builder.')
    def read(name):
        return read_release_file(builder, name.removeprefix('PE/'))

    version, _ = payload_manifest(read)
    if version != match[1]:
        raise ValueError(f'PE Builder version {version} does not match the portable ZIP version {match[1]}.')
    yield read


def payload_manifest(read):
    try:
        manifest = json.loads(read('PE/payload.json'))
        version, files = manifest['version'], manifest['files']
    except (KeyError, TypeError, FileNotFoundError) as error:
        raise ValueError('This release is missing the Waymark PE payload manifest.') from error
    if not isinstance(version, str) or not re.fullmatch(r'[0-9]+(?:\.[0-9]+){2,3}', version):
        raise ValueError('Invalid Waymark PE release version.')
    if not isinstance(files, dict) or files.keys() - set(REQUIRED + OPTIONAL + PAWNIO_FILES + (WAYSENSE,)):
        raise ValueError('Unexpected file in the Waymark PE payload manifest.')
    if missing := set(REQUIRED) - files.keys():
        raise ValueError(f'Missing required PE payload files: {", ".join(sorted(missing))}')
    return version, files


def verify_payload(read):
    version, files = payload_manifest(read)
    return version, {name: read_payload(read, name, digest)
                     for name, digest in files.items() if name not in PAWNIO_FILES}


def read_pawnio(read, installer):
    _, manifest = payload_manifest(read)
    files = {}
    for name, expected in PAWNIO_PINS.items():
        member = PAWNIO_FOLDER + name
        if name == 'PawnIO_setup.exe' and installer is not None:
            data = installer.read_bytes()
        elif member in manifest:
            data = read_payload(read, member, manifest[member])
        elif installer is not None and (installer.parent / name).is_file():
            data = (installer.parent / name).read_bytes()
        else:
            raise ValueError(f'The release is missing PawnIO ({name}). Use a release with its PE PawnIO companions.')
        if hashlib.sha256(data).hexdigest() != expected:
            raise ValueError(f'PawnIO file does not match the pinned release: {name}')
        files[member] = data
    return files


def read_payload(read, name, digest):
    try:
        data = read('PE/payload/' + name)
    except (KeyError, FileNotFoundError) as error:
        raise ValueError(f'Missing PE payload file: {name}') from error
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f'SHA-256 mismatch in PE payload: {name}')
    return data


def system_tool(name):
    # Sysnative reaches the native executable when Python is running under WOW64.
    directory = 'Sysnative' if os.environ.get('PROCESSOR_ARCHITEW6432') else 'System32'
    return Path(os.environ['SystemRoot']) / directory / name


def find_winre():
    try:
        report = subprocess.check_output([str(system_tool('reagentc.exe')), '/info'],
                                         stderr=subprocess.STDOUT, text=True, errors='replace')
    except subprocess.CalledProcessError as error:
        raise ValueError(f'reagentc /info exited {error.returncode}. Supply --winre <path> '
                         'to a readable WinRE.wim, or discover it from an elevated prompt.') from error
    location = re.search(r'\\\\\?\\GLOBALROOT\\device\\harddisk\d+\\partition\d+\\[^\r\n]+',
                         report, re.I)
    if not location:
        raise ValueError('reagentc /info did not report a recovery image location. Supply --winre <path>.')
    return Path(location.group(0).strip()) / 'Winre.wim'


def wim_info(path):
    """Read index 1 metadata with Windows Imaging API, without mounting the file."""
    api = ctypes.WinDLL('wimgapi', use_last_error=True)
    api.WIMCreateFile.argtypes = [wintypes.LPCWSTR, *([wintypes.DWORD] * 4),
                                 ctypes.POINTER(wintypes.DWORD)]
    api.WIMCreateFile.restype = wintypes.HANDLE
    api.WIMGetImageInformation.argtypes = [wintypes.HANDLE, ctypes.POINTER(ctypes.c_void_p),
                                          ctypes.POINTER(wintypes.DWORD)]
    api.WIMCloseHandle.argtypes = [wintypes.HANDLE]
    free = ctypes.WinDLL('kernel32').LocalFree
    free.argtypes = [ctypes.c_void_p]
    free.restype = ctypes.c_void_p
    handle = api.WIMCreateFile(str(path), 0x80000000, 3, 0, 0, None)  # Read, open existing.
    if handle in (None, ctypes.c_void_p(-1).value):
        raise ValueError(f'{path} is not a readable WIM (Windows error {ctypes.get_last_error()}).')
    data, size = ctypes.c_void_p(), wintypes.DWORD()
    try:
        if not api.WIMGetImageInformation(handle, ctypes.byref(data), ctypes.byref(size)):
            raise ValueError(f'{path} is not a readable WIM (Windows error {ctypes.get_last_error()}).')
        metadata = ElementTree.fromstring(ctypes.string_at(data, size.value).decode('utf-16-le').rstrip('\0'))
        image = metadata.find("./IMAGE[@INDEX='1']/WINDOWS")
        if image is None:
            raise ValueError(f'{path} has no Windows image at index 1.')
        return image
    except (ElementTree.ParseError, UnicodeError) as error:
        raise ValueError(f'{path} is not a readable WIM: invalid metadata.') from error
    finally:
        if data:
            free(data)
        api.WIMCloseHandle(handle)


def describe_winre(path, adk):
    image = wim_info(path)
    if image.findtext('ARCH') != '9':
        raise ValueError(f'WinRE must be x64 (amd64): {path}')
    if image.findtext('INSTALLATIONTYPE', 'WindowsPE').casefold() != 'windowspe':
        raise ValueError(f'Choose a recovery WIM. Index 1 is a full Windows installation: {path}')
    build_number = image.findtext('VERSION/BUILD')
    print(f'WinRE: {path} (x64, build {build_number or "unknown"})')
    kit_build = boot_file_build(adk.boot_media / 'bootmgr.efi')
    if not kit_build or not build_number:
        print('Warning: WinRE/ADK build comparison unavailable. Use matching Windows build families.')
    elif kit_build != build_number:
        print(f'Warning: WinRE build {build_number} differs from ADK boot media build {kit_build}.')
    else:
        print(f'WinRE and ADK build families match ({build_number}).')


def boot_file_build(path):
    version = ctypes.WinDLL('version')
    size = version.GetFileVersionInfoSizeW(str(path), None)
    if not size:
        return None
    buffer = ctypes.create_string_buffer(size)
    info, length = ctypes.c_void_p(), wintypes.UINT()
    if (version.GetFileVersionInfoW(str(path), 0, size, buffer)
            and version.VerQueryValueW(buffer, '\\', ctypes.byref(info), ctypes.byref(length))
            and length.value >= 16):
        # VS_FIXEDFILEINFO stores the build in the upper word of dwFileVersionLS.
        fields = ctypes.cast(info, ctypes.POINTER(wintypes.DWORD))
        return str(fields[3] >> 16)
    return None


def verify_driver_signature(path):
    class SignerInfo(ctypes.Structure):
        _fields_ = [('size', wintypes.DWORD), ('catalog', wintypes.WCHAR * 260),
                    ('signer', wintypes.WCHAR * 260), ('version', wintypes.WCHAR * 260)]

    class AlternatePlatform(ctypes.Structure):
        _fields_ = [('size', wintypes.DWORD), ('platform', wintypes.DWORD), ('major', wintypes.DWORD),
                    ('minor', wintypes.DWORD), ('architecture', wintypes.WORD), ('flags', wintypes.WORD),
                    ('first_major', wintypes.DWORD), ('first_minor', wintypes.DWORD)]

    platform = AlternatePlatform(ctypes.sizeof(AlternatePlatform), 2, 10, 0, 9)
    signer = SignerInfo(ctypes.sizeof(SignerInfo))
    verify = ctypes.WinDLL('setupapi').SetupVerifyInfFileW
    verify.argtypes = [wintypes.LPCWSTR, ctypes.POINTER(AlternatePlatform), ctypes.POINTER(SignerInfo)]
    verify.restype = wintypes.BOOL
    return bool(verify(str(path), ctypes.byref(platform), ctypes.byref(signer)))


def driver_supports_x64(path):
    raw = path.read_bytes()
    text = raw.decode('utf-16' if raw.startswith((b'\xff\xfe', b'\xfe\xff')) else 'utf-8-sig',
                      errors='replace')
    section = ''
    architectures = set()
    generic = False
    arch = re.compile(r'\bnt(amd64|x86|arm64|arm|ia64)(?=[.,"\s]|$)', re.I)
    for line in re.sub(r'\\\r?\n', '', text).splitlines():
        line = line.split(';', 1)[0].strip().casefold().strip('"')
        if line.startswith('['):
            section = line.strip('[]').strip()
            if section.startswith('defaultinstall') and not re.search(r'\.(services|hw|coinstallers)\b', section):
                found = arch.findall(section)
                architectures.update(found)
                generic |= not found
        elif section == 'manufacturer' and '=' in line:
            value = line.split('=', 1)[1]
            found = arch.findall(value)
            architectures.update(found)
            generic |= ',' not in value or bool(re.search(r',\s*"?nt(?=[.,"]|$)', value))
    if not architectures and not generic:
        # Extension and component packages may only declare their platform in a catalog decoration.
        architectures.update(re.findall(r'(?m)^\s*catalogfile\.nt(amd64|x86|arm64|arm|ia64)\s*=',
                                        text.casefold()))
    return not architectures or generic or 'amd64' in architectures


def driver_sources(values):
    seen = set()
    for value in values:
        if value.casefold() == 'waymark':
            local = os.environ.get('LOCALAPPDATA')
            folders = (sorted(Path(local).glob('Waymark/*/Drivers/Network/X64')) if local else [])
            if not folders:
                raise ValueError('No WayNet x64 package folders found in the local Waymark runtime. '
                                 'Import a package in WayNet or pass its folder to --drivers.')
        else:
            folders = [Path(value)]
        for folder in folders:
            path = folder.resolve()
            if not path.is_dir():
                raise ValueError(f'Driver folder does not exist or is not a directory: {path}')
            if path not in seen:
                seen.add(path)
                yield path


def catalog_sources(release):
    """Find completed Catalog packages beside the launcher and in Local AppData."""
    roots = []
    owner = os.environ.get('WAYMARK_OWNER_EXE')
    if owner and Path(owner).is_absolute():
        roots.append(Path(owner).parent / 'Waymark-Data')
    if release:
        source = Path(release).resolve()
        roots.append((source if source.is_dir() else source.parent) / 'Waymark-Data')
    local = os.environ.get('LOCALAPPDATA')
    if local and Path(local).is_absolute():
        roots.append(Path(local) / 'Waymark')
    seen = set()
    for data in roots:
        folder = data / 'Drivers/Network/X64'
        if any(is_reparse_point(p) for p in (data, data / 'Drivers', folder.parent, folder) if p.exists()):
            continue
        for package in sorted(folder.glob('Catalog-*')):
            record = package / 'PROVENANCE.json'
            if is_reparse_point(package) or not record.is_file() or is_reparse_point(record):
                continue
            try:
                if record.stat().st_size > 1024 * 1024 or json.loads(record.read_bytes()).get('origin') != 'catalog':
                    continue
            except (OSError, ValueError, AttributeError):
                continue
            path = package.resolve()
            if path not in seen:
                seen.add(path)
                yield str(path)


def inspect_drivers(values, *, automatic=()):
    folders = dict.fromkeys(driver_sources(values), True)
    for folder in automatic:
        folders.setdefault(Path(folder), False)
    inputs = []
    for folder, required in folders.items():
        infs, recurse = driver_infs(folder)
        accepted = []
        for inf in infs:
            reason = None
            if not inf.is_file() or is_reparse_point(inf):
                reason = 'not a regular INF file'
            elif not driver_supports_x64(inf):
                reason = 'no x64 target'
            elif not verify_driver_signature(inf):
                reason = 'unsigned or catalog signature could not be verified'
            if reason:
                print(f'  Skip {inf.relative_to(folder)} ({reason})')
            else:
                print(f'  Add {inf.relative_to(folder)}')
                accepted.append(inf)
        print(f'Driver folder: {folder} ({len(accepted)} of {len(infs)} INFs eligible for x64)')
        if not accepted:
            if required:
                if not infs:
                    raise ValueError(f'Driver folder has no INF packages: {folder}')
                raise ValueError(f'Driver folder has no eligible x64 drivers: {folder}')
            continue
        # Point DISM at individual INFs for a mixed folder so /Recurse cannot add skipped packages.
        inputs.extend([folder] if recurse and len(accepted) == len(infs) else accepted)
    return inputs


def is_reparse_point(path):
    return bool(path.lstat().st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT)


def driver_infs(folder):
    def walk_error(error):
        raise error

    infs = []
    recurse = True
    for directory, dirs, files in os.walk(folder, onerror=walk_error):
        parent = Path(directory)
        for name in dirs[:]:
            if is_reparse_point(parent / name):
                dirs.remove(name)
                recurse = False
                print(f'  Skip {(parent / name).relative_to(folder)} (linked directory)')
        infs.extend(parent / name for name in files if name.casefold().endswith('.inf'))
    return sorted(infs), recurse


def is_admin():
    return bool(ctypes.windll.shell32.IsUserAnAdmin())


def output_volume(path):
    while not path.exists():
        parent = path.parent
        if parent == path:
            raise ValueError(f'Output drive is unavailable: {path}. Reconnect it or choose another output folder.')
        path = parent
    if not path.is_dir():
        raise ValueError('The output folder is inside a file.')
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    volume, filesystem = ctypes.create_unicode_buffer(32768), ctypes.create_unicode_buffer(32)
    if not kernel.GetVolumePathNameW(str(path), volume, len(volume)):
        raise ctypes.WinError(ctypes.get_last_error())
    if kernel.GetDriveTypeW(volume) not in (2, 3):
        raise ValueError('Choose a local NTFS output folder for the ISO and the WIM mount.')
    if not kernel.GetVolumeInformationW(volume, None, 0, None, None, None, filesystem, len(filesystem)):
        raise ctypes.WinError(ctypes.get_last_error())
    return filesystem.value, shutil.disk_usage(path).free


def local_appdata():
    path = ctypes.create_unicode_buffer(260)
    if ctypes.windll.shell32.SHGetFolderPathW(None, 0x001c, None, 0, path) != 0:
        raise OSError('Windows could not locate Local AppData for the build logs.')
    local = Path(path.value)
    if ctypes.windll.kernel32.GetDriveTypeW(local.anchor) not in (3, 6):  # fixed disk or RAM disk
        raise OSError('The PE Builder log folder must be on a local disk.')
    return local


def build_log_folder():
    folder = local_appdata()
    for component in ('Waymark', 'Logs', 'PEBuilder'):
        folder /= component
        folder.mkdir(exist_ok=True)
        if folder.lstat().st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT:
            raise OSError('The local PE Builder log folder is redirected.')
    return Path(tempfile.mkdtemp(prefix='build-', dir=folder))


def run_step(step, location, adk, bootex, log, package=None):
    work = location / 'WinPE'
    mount = work / 'mount'
    scratch = location / 'scratch'
    cmd = Path(os.environ['SystemRoot']) / 'System32/cmd.exe'
    env = os.environ.copy()
    args = {
        'winre-media': ['/Export-Image', f'/SourceImageFile:{package}', '/SourceIndex:1',
                        f'/DestinationImageFile:{work / "media/sources/boot.wim"}', '/Bootable', '/CheckIntegrity'],
        'mount': ['/Mount-Image', f'/ImageFile:{work / "media/sources/boot.wim"}', '/Index:1',
                  f'/MountDir:{mount}'],
        'package': [f'/Image:{mount}', '/Add-Package', f'/PackagePath:{package}'],
        'packages': [f'/Image:{mount}', '/Get-Packages'],
        'driver': [f'/Image:{mount}', '/Add-Driver', f'/Driver:{package}'],
        'commit': ['/Unmount-Image', f'/MountDir:{mount}', '/Commit'],
        'discard': ['/Unmount-Image', f'/MountDir:{mount}', '/Discard'],
        'mounted': ['/Get-MountedImageInfo'],
    }
    if step == 'driver' and package.is_dir():
        args[step].append('/Recurse')
    if step in args:
        command = [str(adk.dism), '/English', f'/ScratchDir:{scratch}',
                   f'/LogPath:{Path(log.name).with_name("DISM.log")}', *args[step]]
        executable = None
        display = subprocess.list2cmdline(command)
    else:
        script, arguments = ((adk.copy, 'amd64 "%WAYMARK_PE_WORK%"') if step == 'copy' else
                             (adk.media, '/ISO "%WAYMARK_PE_WORK%" "%WAYMARK_PE_ISO%"'
                              + (' /bootex' if bootex else '')))
        env.update(WAYMARK_PE_ENV=str(adk.environment), WAYMARK_PE_SCRIPT=str(script),
                   WAYMARK_PE_WORK=str(work), WAYMARK_PE_ISO=str(location / 'Waymark.iso'),
                   WAYMARK_PE_KIT=str(adk.pe))
        command = (f'"{cmd}" /d /v:off /s /c "call "%WAYMARK_PE_ENV%" && '
                   f'set "WinPERoot=%WAYMARK_PE_KIT%" && "%WAYMARK_PE_SCRIPT%" {arguments}"')
        executable = str(cmd)
        display = f'{script.name} ' + arguments.replace('%WAYMARK_PE_WORK%', str(work)).replace(
            '%WAYMARK_PE_ISO%', str(location / 'Waymark.iso'))
    print(f'{step}: {display}', file=log, flush=True)
    result = subprocess.run(command, executable=executable, env=env, cwd=location,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, errors='replace')
    print(result.stdout, file=log, flush=True)
    if result.returncode and not (step in ('package', 'driver') and result.returncode == 3010):
        raise subprocess.CalledProcessError(result.returncode, display)
    return result.stdout


def discard_mount(location, adk, bootex, log):
    mount = location / 'WinPE/mount'
    for delay in (0, 1, 3):
        time.sleep(delay)
        try:
            run_step('discard', location, adk, bootex, log)
            return
        except (OSError, subprocess.SubprocessError):
            pass
    # A failed Mount-Image can leave no registration to discard. Confirm before deleting.
    try:
        output = run_step('mounted', location, adk, bootex, log)
        paths = re.findall(r'^\s*Mount Dir\s*:\s*(.+)$', output, re.M | re.I)
        if all(Path(path.strip()).resolve() != mount.resolve() for path in paths) and (
            paths or 'no mounted images found' in output.lower()
        ):
            return
    except (OSError, subprocess.SubprocessError):
        pass
    raise RuntimeError(f'DISM could not clear the mount. Work kept at {location}. Run in an elevated prompt:\n'
                       f'"{adk.dism}" /Unmount-Image /MountDir:"{mount}" /Discard')


def stage_winre_media(location, adk, bootex, log, winre):
    work = location / 'WinPE'
    source = location / 'Winre.wim'
    shutil.copyfile(winre, source)
    shutil.copytree(adk.boot_media, work / 'media', ignore=shutil.ignore_patterns('boot.wim'))
    (work / 'media/sources').mkdir(exist_ok=True)
    (work / 'mount').mkdir()
    fwfiles = work / 'fwfiles'
    fwfiles.mkdir()
    boot_files = [adk.oscdimg.parent / 'etfsboot.com', *adk.oscdimg.parent.glob('efisys*.bin')]
    for path in boot_files:
        shutil.copyfile(path, fwfiles / path.name)
    run_step('winre-media', location, adk, bootex, log, source)


def write_startup(mount, pawnio, wlan):
    startup = STARTUP
    if pawnio or wlan:
        script = ['@echo off', 'setlocal']
        if wlan:
            script.append(r'"%SYSTEMROOT%\System32\net.exe" start WlanSvc >"%SYSTEMDRIVE%\Waymark\wlan-start.log" 2>&1')
        if pawnio:
            script.extend([
                r'"%~dp0Apps\Legacy\X64\PawnIO\PawnIO_setup.exe" -install -silent >"%~dp0pawnio-start.log" 2>&1',
                r'echo PawnIO setup exit code %ERRORLEVEL%>>"%~dp0pawnio-start.log"',
            ])
        script.append('exit /b 0')
        (mount / 'Waymark/prepare-pe.cmd').write_bytes(('\r\n'.join(script) + '\r\n').encode('ascii'))
        startup = startup.replace(
            '%SYSTEMDRIVE%\\Waymark\\Waymark-PE-x64.exe',
            '%SYSTEMROOT%\\System32\\cmd.exe, /d /c %SYSTEMDRIVE%\\Waymark\\prepare-pe.cmd\r\n'
            '%SYSTEMDRIVE%\\Waymark\\Waymark-PE-x64.exe', 1)
    (mount / 'Windows/System32/winpeshl.ini').write_bytes(startup.encode('ascii'))


def build(adk, output, version, files, bootex, *, drivers=(), pawnio=None, winre=None):
    output.mkdir(parents=True, exist_ok=True)
    target = output / f'Waymark-PE-{version}-x64.iso'
    if target.exists():
        raise FileExistsError(f'Choose another output folder. The ISO already exists: {target}')
    log_folder = build_log_folder()
    log_path = log_folder / 'build.log'
    location = Path(tempfile.mkdtemp(prefix='.waymark-pe-', dir=output))
    mounted = False
    completed = False
    try:
        with log_path.open('x', encoding='utf-8') as log:
            print(f'Log: {log_path}')
            (location / 'scratch').mkdir()
            try:
                if winre is None:
                    run_step('copy', location, adk, bootex, log)
                else:
                    print(f'Copying WinRE source: {winre}', file=log, flush=True)
                    stage_winre_media(location, adk, bootex, log, winre)
                mounted = True  # DISM can register the mount before reporting an error.
                run_step('mount', location, adk, bootex, log)
                mount = location / 'WinPE/mount'
                wlan = False
                if winre is None:
                    for package in adk.packages:
                        run_step('package', location, adk, bootex, log, package)
                else:
                    run_step('packages', location, adk, bootex, log)
                    missing = [name for name in WLAN_FILES if not (mount / 'Windows/System32' / name).is_file()]
                    wlan = not missing
                    print(f'WinRE WLAN startup enabled.' if wlan else
                          f'WinRE WLAN unavailable. Missing from WinPE-WiFi-Package or its dependencies: '
                          f'{", ".join(missing)}.', file=log, flush=True)
                for driver in drivers:
                    run_step('driver', location, adk, bootex, log, driver)
                for name, data in (files | (pawnio or {})).items():
                    path = mount / 'Waymark' / name
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_bytes(data)
                write_startup(mount, pawnio, wlan)
                run_step('commit', location, adk, bootex, log)
                mounted = False
                run_step('iso', location, adk, bootex, log)
                iso = location / 'Waymark.iso'
                with iso.open('rb') as stream:
                    digest = hashlib.file_digest(stream, 'sha256').hexdigest()
                iso.rename(target)
                completed = True
                summary = f'{target}\nSHA-256: {digest}'
                print(summary, file=log)
                print(summary)
            except (Exception, KeyboardInterrupt) as error:
                print(f'Build stopped: {error}', file=log, flush=True)
                raise
            finally:
                if mounted:
                    # Finish recovery even if the technician presses Ctrl+C again.
                    previous = signal.signal(signal.SIGINT, signal.SIG_IGN)
                    try:
                        discard_mount(location, adk, bootex, log)
                        mounted = False
                    finally:
                        signal.signal(signal.SIGINT, previous)
                if not completed and (log_folder / 'DISM.log').is_file():
                    with (log_folder / 'DISM.log').open('rb') as dism_log:
                        dism_log.seek(max(0, dism_log.seek(0, os.SEEK_END) - 8192))
                        print(dism_log.read().decode(errors='replace'), file=log)
    finally:
        if not mounted:
            shutil.rmtree(location, onerror=remove_readonly)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('release', nargs='?', help='Waymark release folder or portable ZIP')
    parser.add_argument('output', nargs='?', help='Local NTFS folder for the ISO')
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--check', action='store_true', help='Check prerequisites without building')
    modes.add_argument('--dry-run', action='store_true', help='Print the build steps without changing files')
    parser.add_argument('--adk-root', type=Path, help='Override the Assessment and Deployment Kit folder')
    parser.add_argument('--bootex', action='store_true', help='Use Windows UEFI CA 2023 Secure Boot files')
    parser.add_argument('--drivers', action='append', default=[], metavar='FOLDER',
                        help='Add signed x64 driver packages. Repeat for multiple folders, or use waymark.')
    parser.add_argument('--pawnio', nargs='?', const='', metavar='INSTALLER',
                        help='Enable PawnIO CPU sensors in WDIAG and WaySense with the release files and optional pinned installer.')
    parser.add_argument('--base', choices=('winpe', 'winre'), default='winpe',
                        help='Select the ADK WinPE image (default) or a local WinRE image.')
    parser.add_argument('--winre', type=Path, metavar='WIM',
                        help='Use this local WinRE.wim with --base winre instead of reagentc discovery.')
    args = parser.parse_args(argv)
    if os.name != 'nt':
        parser.exit(1, 'Build Waymark PE on a Windows PC.\n')
    preview = args.check or args.dry_run
    try:
        if not preview and not args.release and not args.output:
            builder = Path(__file__).resolve().parent
            default = next((folder for folder in (builder, builder.parent)
                            if (folder / 'PE/payload.json').is_file()
                            or len(list(folder.glob('Waymark-Suite-*.zip'))) == 1), None)
            if default is not None:
                print(f'Press Enter to use the release folder {default}.')
            release = input('Waymark release folder or portable ZIP: ').strip().strip('"')
            if not release and default is not None:
                release = str(default)
            output = input('Local output folder for the ISO: ').strip().strip('"')
            if not output:
                raise ValueError('Choose an output folder to build the ISO.')
            args.release, args.output = release, output
        if not preview and not (args.release and args.output):
            raise ValueError('Supply both the release folder or ZIP and the ISO output folder.')
        root = (args.adk_root or adk_root()).resolve()
        output = Path(args.output or '.').resolve()
        if any(char in str(path) for char in '%!^' for path in (root, output)):
            raise ValueError('Choose ADK and output paths without %, ! or ^ for the ADK batch tools.')
        use_winre = args.base == 'winre'
        if args.winre is not None and not use_winre:
            raise ValueError('--winre requires --base winre.')
        adk = Adk(root, use_winre)
        admin = is_admin()
        print(f'Administrator: {"yes" if admin else "no"}')
        if not admin:
            print('For a real build, open Command Prompt with Run as administrator and run this builder.')
        print(f'ADK folder: {root}')
        for label, versions in installed_versions().items():
            print(f'{label} registered version: {", ".join(sorted(versions)) or "not detected"}')
        missing = []
        for label, path in adk.requirements():
            found = path.is_file()
            print(f'{"Found" if found else "Missing"} {label}')
            if not found:
                missing.append(label)
        if args.bootex and adk.media.is_file() and '/bootex' not in adk.media.read_text(errors='replace').lower():
            print('MakeWinPEMedia lacks /bootex. Install a newer ADK and matching WinPE add-on.')
            missing.append('/bootex')
        if missing:
            print(f'Install Windows ADK {ADK_VERSION} Deployment Tools with the latest patch '
                  f'and the matching Windows PE add-on.\n{ADK_PAGE}')
        filesystem, free = output_volume(output)
        print(f'Output: {output} ({filesystem}, {free / (1 << 30):.1f} GiB free, 8 GiB required)')
        if filesystem != 'NTFS' or free < MIN_FREE:
            print('Choose a local NTFS output folder with at least 8 GiB free.')
            missing.append('output space or filesystem')
        driver_inputs = inspect_drivers(args.drivers, automatic=catalog_sources(args.release))
        winre = None
        if use_winre:
            winre = args.winre.absolute() if args.winre else find_winre()
            describe_winre(winre, adk)
        if args.dry_run:
            print('Dry run only. No servicing commands will run and no output files will be written.')
            if use_winre:
                print('  Copy WinRE to <work> -> DISM /Export-Image /Bootable (index 1) -> DISM /Mount-Image')
                print('  Log the WinRE packages and enable WLAN startup if the image supplies the WLAN stack.')
            else:
                print('  CopyPE amd64 <work> -> DISM /Mount-Image (boot.wim index 1)')
                for package in adk.packages:
                    print(f'  DISM /Add-Package {package.name}')
            for path in driver_inputs:
                recurse = ' /Recurse' if path.is_dir() else ''
                print(f'  DISM /Image:<mount> /Add-Driver /Driver:"{path}"{recurse}')
            if args.pawnio is not None:
                print('  Stage PawnIO with WDIAG and run the unmodified setup after wpeinit at boot.')
            print('  Copy Waymark payload and winpeshl.ini -> DISM /Unmount-Image /Commit')
            print('  MakeWinPEMedia /ISO <work> <temporary-iso>' + (' /bootex' if args.bootex else ''))
            print('  Publish ISO with SHA-256. Discard an outstanding mount on failure.')
        if not args.release:
            if args.pawnio is not None:
                raise ValueError('Supply a release folder or portable ZIP to check its PawnIO files.')
            print('Release payload: supply a release folder or portable ZIP to check its files.')
            return int(bool(missing))
        with open_release(Path(args.release).resolve()) as read:
            version, files = verify_payload(read)
            pawnio = None
            if args.pawnio is not None:
                installer = Path(args.pawnio).resolve() if args.pawnio else None
                pawnio = read_pawnio(read, installer)
                print(f'PawnIO: {len(pawnio)} pinned files verified by SHA-256. '
                      'Setup runs only in the booted PE session.')
        print(f'Release payload: {version}, {len(files)} files verified by SHA-256')
        print(f'ISO name: Waymark-PE-{version}-x64.iso')
        if missing or (not preview and not admin):
            return 1
        if not preview:
            build(adk, output, version, files, args.bootex, drivers=driver_inputs,
                  pawnio=pawnio, winre=winre)
        return 0
    except (OSError, ValueError, RuntimeError, BadZipFile, subprocess.SubprocessError, EOFError) as error:
        print(f'Waymark PE: {error}', file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print('Waymark PE build cancelled.', file=sys.stderr)
        return 130


if __name__ == '__main__':
    sys.exit(main())
