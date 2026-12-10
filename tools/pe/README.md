# Build Waymark PE

PE builder: separate download. `Waymark-PE-Builder-<version>.zip`
contains the builder and matching x64 Waymark programs. The builder uses
Windows files already on the technician's PC to write a bootable ISO or
USB stick on that PC.

## One-click builder (WaymarkPEBuilder.exe)

Verify the ZIP against the published SHA-256, extract it and keep its
files together. Run `WaymarkPEBuilder.exe` and accept the one
administrator prompt. It runs on Windows 10 22H2 and Windows 11, x64
only, and needs no Python and no ADK.

- **Start from:** this PC's Windows Recovery image, your own Windows 10
  or 11 x64 media (a USB stick, a mounted ISO or its folder), or an
  installed Windows ADK. The boot files come from the same source.
- **Save to:** an ISO file, or a USB stick. For a stick, Waymark lists
  USB disks of 4 GB or more only, never the Windows disk or a disk that
  holds the builder, the media or the work folder. You confirm the exact
  disk, and Waymark checks it again right before erasing it. The stick
  gets one FAT32 partition of up to 32 GB that boots on UEFI and BIOS.
- **Add:** network drivers from WayNet Catalog packs found on this PC,
  and PawnIO CPU temperatures when the release includes them.

The build needs 8 GB free on the drive that holds `%LOCALAPPDATA%`. While
it runs it works in a hidden `Waymark-PE-work` folder at the root of that
drive, open to administrators only (DISM cannot open an image under
`AppData`). The folder is removed when the build ends, and leftovers from
an interrupted build are cleared the next time the builder runs. Logs stay
under `%LOCALAPPDATA%\Waymark\Logs\PEBuilder`. The ISO is checked after
writing and its SHA-256 is shown; every file on a stick is read back and
compared. Waymark never ships Windows files: the image is built from your
own Windows for your own use. Do not share or redistribute it.

## ADK builder (kept for this version)

The Python and ADK builder below stays in the ZIP for one version.

## Prerequisites

- An x64 Windows PC with Python 3.11 or later available through `py` or
  `python`.
- Windows ADK **10.1.26100.9457** with **Deployment Tools** and its latest
  patch, plus the matching **Windows PE add-on**. Use the Microsoft
  installers and keep the two kit versions matched.
  [ADK and WinPE downloads](https://learn.microsoft.com/en-us/windows-hardware/get-started/adk-install)
- A local NTFS output folder with at least 8 GiB free for the ISO and temporary
  files. Keep the folder available until cleanup is complete.
- An administrator Command Prompt for an actual build. The builder stops
  and prints instructions if the prompt lacks elevation.

## Build the ISO

Verify both ZIPs against the published SHA-256 and extract the PE Builder
ZIP. From an administrator Command Prompt in that extracted folder, run
`build-waymark-pe.cmd`. Select the matching portable ZIP with its original
filename or a release folder containing that ZIP, then enter the output
folder. If the builder detects a release folder nearby, it offers it as
the default. Keep the builder and its payload together.

Use the portable ZIP whose version matches this PE Builder (shown below as
`<version>`); the builder refuses a ZIP from another version.

```cmd
build-waymark-pe.cmd "C:\Downloads\Waymark-Suite-<version>.zip" "D:\Recovery Media"
build-waymark-pe.cmd "C:\Waymark" "D:\Recovery Media" --check
build-waymark-pe.cmd "C:\Waymark" "D:\Recovery Media" --dry-run --bootex
```

`--check` reports the kit files, elevation, disk space and payload hash
status. `--dry-run` also prints the build steps. Both run without elevation.
Use `--adk-root` if the ADK is installed outside the detected location.
For a PC that trusts the Windows UEFI CA 2023 boot manager, build with
`--bootex`. The default uses the ADK's Windows UEFI 2011 CA boot files.
Choose for the target firmware's trust and revocation state.
[Microsoft Secure Boot media instructions](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/winpe-create-usb-bootable-drive?view=windows-11)

The ISO is named `Waymark-PE-<version>-x64.iso`. The build and DISM logs stay
under `%LOCALAPPDATA%\Waymark\Logs\PEBuilder`. The build log records the ISO SHA-256. The builder refuses to replace
an existing ISO. If Windows refuses to discard a failed WIM mount, the
builder preserves that working folder and prints the exact DISM recovery
command.

## Optional drivers, CPU temperatures and WinRE

`--drivers <folder>` accepts an extracted driver pack. Repeat the flag for
each folder. Keep the INF, its signed catalog, and the complete driver files
together. The builder reports the eligible x64 INF count for each folder
and lists other architectures and unsigned or unverifiable packages as
skipped. Preflight fails if an explicitly selected folder has no eligible
drivers. DISM enforces driver signing when it services the image.

`--drivers waymark` uses the packages WayNet imported into the current
user's portable runtime under
`%LOCALAPPDATA%\Waymark\Runtime-*\Drivers\Network\X64`.

The PE Builder automatically checks for completed WayNet Catalog packages in
these locations:

- `Waymark-Data\Drivers\Network\X64` inside the selected release folder or
  beside the selected portable ZIP.
- `%LOCALAPPDATA%\Waymark\Drivers\Network\X64`.
- `Waymark-Data\Drivers\Network\X64` beside the launcher when
  `WAYMARK_OWNER_EXE` supplies its absolute path.

If the portable copy is on a separate USB drive, run this command from an
administrator Command Prompt. Add `--check` to verify the inputs before building.

```cmd
build-waymark-pe.cmd "C:\Downloads\Waymark-Suite-<version>.zip" "C:\Recovery Media" --drivers "E:\Waymark-Data\Drivers\Network\X64"
```

`--pawnio` opts into CPU temperature monitoring for supported x64 Intel
and AMD processors. The builder verifies the pinned, unmodified PawnIO
installer, signed modules and notices from the release. An older release
may lack those files. You can also pass
`--pawnio "D:\Tools\PawnIO_setup.exe"` to use your own copy of the pinned
2.2.0 installer. For a release without the companions, keep the same
pinned modules and both licence files beside that installer.
After `wpeinit`, the installer creates and loads the signed driver in
the temporary PE session before the hub opens. See
`X:\Waymark\pawnio-start.log` for the setup result. WDIAG continues
its driver-free checks if CPU temperature is unavailable.
[PawnIO licensing and setup](https://github.com/namazso/PawnIO.Modules/wiki/Using-PawnIO-Modules#licensing-considerations)

`--base winre` uses your x64 Windows Recovery image. The builder can
discover the registered path with `reagentc /info` from an administrator
prompt, or you can pass `--winre <path>` to a readable WinRE.wim from your
own Windows media. It copies the source into the build workspace, makes a
bootable index 1 with Windows DISM and uses the ADK only for boot files and
media creation. It warns when the WinRE build and ADK boot manager build
differ. The build log records the image's package inventory.

```cmd
build-waymark-pe.cmd "C:\Waymark" "D:\Recovery Media" --check --drivers waymark --pawnio
build-waymark-pe.cmd "C:\Waymark" "D:\Recovery Media" --dry-run --base winre --winre "D:\Images\WinRE.wim" --drivers "D:\Packs\Wi-Fi"
```

Microsoft lists EnhancedStorage, Rejuv, Scripting, SecureStartup, Setup,
SRT, WDS Tools, WMI, StorageWMI and HTA in the base WinRE inventory. WinRE
also uses `WinPE-WiFi-Package` for built-in recovery networking. The
package is available in WinRE images that include it and is unavailable
as a standalone ADK optional component. If the source lacks the package
or its WLAN service and networking components, use wired networking.
An adapter driver alone cannot supply the WLAN stack.
[WinRE base inventory](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/windows-recovery-environment--windows-re--technical-reference?view=windows-11) · [Optional components](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/winpe-add-packages--optional-components-reference?view=windows-11)

On a WinRE image that supplies the WLAN stack, the builder starts WLAN
AutoConfig after `wpeinit`. Use `--drivers` for the matching signed x64
adapter driver. WayNet can also load a driver for the current session.
The hub replaces the recovery shell, so join from Command Prompt with
your own Wi-Fi profile. Check `X:\Waymark\wlan-start.log` and try these
commands on a supported WinRE build with a test access point.

```cmd
netsh wlan show interfaces
netsh wlan add profile filename="E:\WiFi-test.xml"
netsh wlan connect name="Test Wi-Fi"
netsh wlan show interfaces
```

Keep the profile on your own media. The builder does not embed Wi-Fi
credentials. Connectivity depends on the WinRE build, adapter and
authentication configuration.
[Microsoft WinRE networking](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/windows-recovery-environment--windows-re--technical-reference?view=windows-11) · [Netsh WLAN commands](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/netsh-wlan)

## Inside the ISO

On x64, WaySense shows the CPU load, memory, power status, and available drive
and battery readings in PE. When the image was built with `--pawnio` and PawnIO
started successfully, WaySense also shows the supported CPU sensors.
WaySense uses a reduced set of Windows sources in PE.

WinPE initializes plug and play and networking, then opens Waymark Recovery
Hub. Closing the hub opens a Command Prompt. Run
`X:\Waymark\Waymark-PE-x64.exe` to reopen it. Save reports and images to a
persistent destination because X: is temporary.

- **WayFile** uses its own file manager. Explorer integration and live VSS
  features may be unavailable.
- **WayBSOD** reads offline crash dumps. Additional event context depends
  on the Event Log components and the offline target.
- **WDIAG** checks CPU, memory and storage. For supported CPU temperatures,
  build with `--pawnio`.
- **WayNet** can load a matching signed x64 driver with Drvload. Bring a
  technician-prepared driver pack for adapters outside the inbox set.
  Use wired networking on the default ADK base.
- **WayDisk** targets offline disks in PE. Live-volume VSS snapshots and
  the tool's availability on basic WinPE need validation.
- **Windows Recovery** operations depend on the offline Windows version and
  the native utilities present in WinPE. Validate offline SFC, DISM and
  boot repair on disposable targets.

Both bases start the Waymark hub. The default ADK base uses the standard
ADK fonts and adds WinPE-WMI and WinPE-SecureStartup for BitLocker support.

## Maintainer checks

`build-hub.cmd <work-folder> <output-exe>` compiles the x64 hub. Use an
existing work folder and a full output path. `repack-pe.py` preserves the
boot WIM of an existing compatible ISO. The local ADK builder creates a
fresh WIM from the installed add-on.

```cmd
python tools\pe\boot-test.py "D:\Recovery Media\Waymark-PE-0.9.7.5-x64.iso" build\PE-Boot bios 900 hold
```

The boot harness uses a diskless, offline QEMU guest. Pass `uefi` for its
UEFI mode. With `hold`, append `key <keys>`, `shot <label>` or `quit` to
the output folder's `commands.txt`.
