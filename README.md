# Waymark Suite

![Waymark: Windows diagnostics, repair and disk recovery for technicians](docs/images/waymark-banner.png)

Waymark Home brings together Windows diagnostics, maintenance and recovery tools for x64 and x86. Open Waymark.exe from the complete portable package, or start Waymark after installing it with Setup.

- **WayFile** copies and compares files in two panes.
- **WayDisk** captures, verifies and restores disk images, clones disks, and reports drive health.
- **Windows Recovery** inspects offline Windows installations and offers reviewed repairs.
- **WayNet** (formerly Network Rescue) scans adapters and matches Windows drivers and technician-built packs. A scan installs nothing.
- **WDIAG**, **WaySense**, **WayBSOD**, **WayLate** and **WayMon** cover hardware diagnostics, live sensors, crash dumps, latency and running processes.
- **WayStart**, **WayClean**, **WayRemove**, **WayFix** and **WayPrivacy** cover startup, temporary files, uninstall review, Windows repairs and privacy settings.

> **Public beta.** Waymark is in active development (0.9.x). Try it on a test PC
> first, and keep a backup before you capture, restore or clone a disk or repair
> boot files. Please report problems and ideas in
> [Issues](https://github.com/mcekinci/Waymark/issues).

Use **Preferences** to repair portable files or remove the unpacked copy from this PC. Use Setup or the installed uninstaller for the installed edition.

## Downloads

Get the files from the [latest release](https://github.com/mcekinci/Waymark/releases/latest).

- **Setup**: `Waymark-Setup-<version>.exe` installs Waymark like any Windows program.
- **Portable**: `Waymark-Suite-<version>.zip` holds one `Waymark.exe` that unpacks its
  tools to `%LOCALAPPDATA%\Waymark` on the PC when it starts.
- **Portable Plain**: `Waymark-Portable-Plain-<version>.zip` holds the same programs as
  ordinary files and unpacks nothing. Extract the entire ZIP and start `Waymark.exe`
  from that folder. Choose it if your antivirus blocks the self-unpacking
  `Waymark.exe`. Some cloud storage scanners still flag both portable downloads
  and Setup until the programs are code-signed.
- **File Manager**: `Waymark-File-Manager-<version>.zip` (WayFile on its own).
- **PE Builder**: `Waymark-PE-Builder-<version>.zip`, a separate download.

Check each download against `SHA256SUMS.txt` in the release folder. The programs are
not code-signed yet, so Windows SmartScreen may warn on first start.

## Updates

Waymark Home checks for releases when it starts online, up to once every
24 hours. It sends an anonymous request to GitHub's API with the Waymark
version in the request header. Waymark sends no cookies, identifiers, or machine data.

To turn off automatic checks, open **Preferences** and switch off
**Check for updates automatically**. To check manually, use the update button
next to **Find a tool**.
**Open release page** opens GitHub in your browser.
Waymark never downloads or installs an update automatically. Checks are disabled
in Waymark PE and WinPE.

## Build on Windows

Use Visual Studio 2022 Build Tools with the Desktop development with C++
workload and a Windows SDK, plus Python 3.11 or later. From this directory in
Command Prompt:

```cmd
.\build-review-native.cmd X64 "%CD%\build\Review"
.\build-review-native.cmd X86 "%CD%\build\Review"
python tools/release/safe-suites.py X64 --review build/Review
python tools/release/safe-suites.py X86 --review build/Review
tools\release\build-files.cmd X64 "%CD%\build\Review\WayFile\X64"
tools\release\build-startup.cmd X64 "%CD%\build\Review\WayStart\X64"
```

The review build does not need vendor binaries. WayMon source lives in
`Apps/startup-process/process-ui`. Build both worker architectures with
`run.cmd amd64 worker` and `run.cmd x86 worker` there before building either UI.
See [release staging](tools/release/README.md) for optional inputs.

## Drivers and Waymark PE

The source tree contains driver manifests only. Public releases ship no
bundled drivers. WayNet uses Windows drivers and technician-built packs.
Set `WAYMARK_PUBLIC_RELEASE=1` when staging a public release. To approve a
package after confirming the applicable redistribution terms, add its
exact folder and a filename-to-SHA-256 mapping for every approved file to
`APPROVED_PACKAGES` in `tools/release/public_drivers.py`. Verify those hashes
against the actual package and match them in the staging provenance.

Choose **Build offline driver pack** in WayNet to download signed drivers
directly from the Microsoft Update Catalog. Waymark Home can offer the same
download on first start. Use **Update driver pack** to reuse unchanged packages.
For a single adapter, WayNet can show exact matches in the Catalog inventory
and download the candidate you choose. Review the result before installing.

Maintainers can use the Python catalog script to list packages and verify and
extract a CAB downloaded from the Catalog:

```cmd
python tools/prepare_network_driver_catalog.py --list
python tools/prepare_network_driver_catalog.py --cab path\to\driver.cab --output build\driver-pack
```

Portable runs save to the launcher's Waymark-Data folder when writable. Setup installs and read-only portable media use the local Waymark driver folder. The PE builder automatically checks these folders for complete x64 Catalog packages.


In WayNet choose **Add drivers...** and select the extracted package folder.
Scan devices to validate the package signature and match the detected hardware.
Installation is a separate confirmation.

The separate PE Builder download contains the local builder and matching
x64 Waymark payload. The builder uses Microsoft WinPE files installed by
the technician.

On an x64 Windows PC, install Python 3.11 or later, Windows ADK
**10.1.26100.9457** with **Deployment Tools** and the latest patch, and the
matching **Windows PE add-on**. Choose a local NTFS output folder with at
least 8 GiB free. Extract the PE Builder ZIP, open Command Prompt with
**Run as administrator**, then run the builder. When prompted, select the
matching portable ZIP or its release folder and enter the output path. [Microsoft ADK and WinPE downloads](https://learn.microsoft.com/en-us/windows-hardware/get-started/adk-install)

```cmd
"C:\Waymark PE Builder\build-waymark-pe.cmd"
```

Run with `--check` or `--dry-run` to preview the build without elevation.
Use repeatable `--drivers <folder>` for your signed x64 driver packs or
`--drivers waymark` for packages already imported into the WayNet portable
runtime. `--pawnio` enables supported CPU temperatures in WDIAG using the
release's optional PawnIO files. `--base winre` uses a copy of your own
Windows Recovery image, discovered through Windows or supplied with
`--winre <path>`. Wi-Fi in that mode depends on the image's WLAN
components and the matching adapter driver.

The script writes `Waymark-PE-<version>-x64.iso`, prints its SHA-256 and
keeps detailed logs under `%LOCALAPPDATA%\Waymark\Logs\PEBuilder`. See the [PE builder instructions](tools/pe/README.md)
for command-line input, the Secure Boot option and recovery features that
depend on the target hardware or offline Windows installation.

## Feedback and contributing

Bug reports, ideas and pull requests are welcome. Share ideas and questions in
[Discussions](https://github.com/mcekinci/Waymark/discussions). For a bug, open an
[issue](https://github.com/mcekinci/Waymark/issues) with the Waymark version, the
Windows version, what you did and what happened. Leave out personal data such as
user names, serial numbers and Wi-Fi names. For a security problem, especially one
involving administrator access or disk writes, see [SECURITY.md](SECURITY.md) and
report it privately instead of in a public issue.

## Authors

- mcekinci (https://github.com/mcekinci)

Copyright (c) 2026 mcekinci (https://github.com/mcekinci)

See [LICENSE](LICENSE) and [NOTICE](NOTICE).
