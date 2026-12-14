# Build Waymark PE

The PE Builder ships inside Waymark (since 0.9.8.5): open **Home > Waymark PE**.
It uses Windows files already on the technician's PC to write a bootable ISO
or USB stick on that PC. It runs on Windows 10 22H2 and Windows 11, x64 only,
and needs no Python and no ADK. It uses the administrator rights Waymark
already has; started on its own, it explains this and stops.

- **Start from:** this PC's Windows Recovery image, your own Windows 10
  or 11 x64 media (a USB stick, a mounted ISO or its folder), or an
  installed Windows ADK. The boot files come from the same source.
- **Make:** an ISO file, or a USB stick. For a stick, Waymark lists
  USB disks of 4 GB or more only, never the Windows disk or a disk that
  holds Waymark, the media or the work folder. You confirm the exact
  disk, and Waymark checks it again right before erasing it. The stick
  gets one active FAT32 partition of up to 32 GB on an MBR disk. It
  supports UEFI (including Secure Boot) and legacy BIOS.
- **Add to the image:** network drivers and, when this Waymark includes
  them, PawnIO CPU temperatures.

The files copied into the image are listed with their SHA-256 in
`Apps\Support\X64\WaymarkPE-payload.json`; the builder checks each one
before it uses it.

## Network drivers

The builder finds completed WayNet Catalog packs in
`Waymark-Data\Drivers\Network\X64` next to a portable Waymark and in
`%LOCALAPPDATA%\Waymark\Drivers\Network\X64`. **Choose folder...** uses a
folder of your own instead, for example a pack on another USB stick; the
builder remembers it until it is removed. Only signed x64 network drivers
(the INF, its signed catalog and its files kept together) are added; DISM
enforces driver signing when it services the image.

On a Windows Recovery image that includes the Wi-Fi stack
(`WinPE-WiFi-Package`), the image starts WLAN AutoConfig after `wpeinit`;
see `X:\Waymark\wlan-start.log`. Join from Command Prompt with your own
Wi-Fi profile (`netsh wlan add profile`, `netsh wlan connect`); the builder
never stores Wi-Fi credentials. The ADK base has no Wi-Fi stack, so use
wired networking there.

## CPU temperatures

The builder verifies the pinned PawnIO installer, its signed modules and
notices from this Waymark. After `wpeinit`, the installer loads the signed
driver for the PE session before the hub opens; see
`X:\Waymark\pawnio-start.log`. WDIAG continues its driver-free checks if
CPU temperature is unavailable.
[PawnIO licensing and setup](https://github.com/namazso/PawnIO.Modules/wiki/Using-PawnIO-Modules#licensing-considerations)

## Work folder and logs

The build needs 8 GB free on the drive that holds `%LOCALAPPDATA%`. While
it runs it works in a hidden `Waymark-PE-work` folder at the root of that
drive, open to administrators only (DISM cannot open an image under
`AppData`). The folder is removed when the build ends, and leftovers from
an interrupted build are cleared the next time the builder runs. Logs stay
under `%LOCALAPPDATA%\Waymark\Logs\PEBuilder`. The ISO is checked after
writing and its SHA-256 is shown; every file on a stick is read back and
compared. Waymark never ships Windows files: the image is built from your
own Windows for your own use. Do not share or redistribute it.

## Inside the ISO

On x64, WaySense shows the CPU load, memory, power status, and available drive
and battery readings in PE. When the image was built with CPU temperatures and PawnIO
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
  turn on CPU temperatures in the PE Builder.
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
boot WIM of an existing compatible ISO. `build-pe-builder.cmd` compiles
the builder. `release.ps1` builds both before staging. Staging writes
`WaymarkPE-payload.json`, hashes catalog-bearing executables with their
reserved catalog slots excluded, and pins the manifest's SHA-256 in the
Builder before sealing the runtime.

```cmd
python tools\pe\boot-test.py "D:\Recovery Media\Waymark-PE-0.9.7.5-x64.iso" build\PE-Boot bios 900 hold
```

The boot harness uses a diskless, offline QEMU guest. Pass `uefi` for its
UEFI mode. With `hold`, append `key <keys>`, `shot <label>` or `quit` to
the output folder's `commands.txt`.
