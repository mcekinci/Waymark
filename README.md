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

| Download | Best for |
|---|---|
| **Portable**: `Waymark-Suite-<version>.zip` | **Recommended for a USB stick.** One `Waymark.exe` that unpacks its tools to `%LOCALAPPDATA%\Waymark` on the PC you are working on. |
| **Setup**: `Waymark-Setup-<version>.exe` | **Recommended for the technician's own computer.** Installs Waymark like any Windows program, with Start menu shortcuts and an uninstaller. |
| **Portable Plain**: `Waymark-Portable-Plain-<version>.zip` | The same programs as ordinary files; unpacks nothing. Extract the entire ZIP and start `Waymark.exe` from that folder. Choose it if your antivirus blocks the self-unpacking `Waymark.exe`. |
| **File Manager**: `Waymark-File-Manager-<version>.zip` | WayFile on its own. |
| **PE Builder**: `Waymark-PE-Builder-<version>.zip` | Builds a bootable Waymark PE image (see [Waymark PE](#waymark-pe)). |

Check each download against `SHA256SUMS.txt` in the release. The programs are not
code-signed yet, so Windows SmartScreen may warn on first start, and some cloud
storage scanners flag the downloads.

## Updates

Waymark Home checks for releases when it starts online, up to once every 24 hours.
It sends an anonymous request to GitHub's API with the Waymark version in the request
header, and no cookies, identifiers or machine data. Waymark never downloads or
installs an update by itself: **Open release page** opens GitHub in your browser.

To turn off automatic checks, open **Preferences** and switch off **Check for updates
automatically**. To check by hand, use the update button next to **Find a tool**.
Checks are off in Waymark PE.

## Network drivers

Public releases ship no bundled drivers. WayNet uses the drivers already in Windows
and driver packs you build or add yourself:

- **Build offline driver pack** downloads signed drivers directly from the Microsoft
  Update Catalog. Home can offer this on first start. **Update driver pack** reuses
  unchanged packages.
- For a single adapter, WayNet can show exact matches in the Catalog and download the
  one you choose.
- **Add drivers...** imports an extracted package folder. A scan validates the
  signature and matches the hardware; installing is a separate confirmation.

Portable copies save packs in the Waymark-Data folder next to `Waymark.exe` when it is
writable. Setup installs and read-only media use the local Waymark driver folder.

## Waymark PE

The separate PE Builder download makes a bootable Waymark PE ISO or USB stick with
the matching x64 Waymark tools. Run `WaymarkPEBuilder.exe` on Windows 10 22H2 or
Windows 11 x64: it builds the image from this PC's own Windows Recovery image or
your own Windows media, with no Python and no ADK. Waymark never ships Windows
files; the image is for your own use and must not be shared or redistributed.

The older builder, which needs Python 3.11 or later and Microsoft's
[Windows ADK and WinPE add-on](https://learn.microsoft.com/en-us/windows-hardware/get-started/adk-install),
stays in the download for this version.

The PE Builder automatically checks for completed WayNet Catalog packages in
these locations:

- `Waymark-Data\Drivers\Network\X64` inside the selected release folder or
  beside the selected portable ZIP.
- `%LOCALAPPDATA%\Waymark\Drivers\Network\X64`.
- `Waymark-Data\Drivers\Network\X64` beside the launcher when
  `WAYMARK_OWNER_EXE` supplies its absolute path.

With the older builder, if the portable copy is on a separate USB drive, run this
command from an administrator Command Prompt. Add `--check` to verify the inputs
before building.

```cmd
build-waymark-pe.cmd "C:\Downloads\Waymark-Suite-<version>.zip" "C:\Recovery Media" --drivers "E:\Waymark-Data\Drivers\Network\X64"
```

See the [PE Builder instructions](tools/pe/README.md) for the steps, driver packs,
PawnIO temperatures, building from your own Windows Recovery image and Secure Boot.

## Feedback and contributing

Bug reports, ideas and pull requests are welcome. Share ideas and questions in
[Discussions](https://github.com/mcekinci/Waymark/discussions). For a bug, open an
[issue](https://github.com/mcekinci/Waymark/issues) with the Waymark version, the
Windows version, what you did and what happened. Leave out personal data such as
user names, serial numbers and Wi-Fi names. For a security problem, especially one
involving administrator access or disk writes, see [SECURITY.md](SECURITY.md) and
report it privately instead of in a public issue.

See [CONTRIBUTING.md](CONTRIBUTING.md) before opening a pull request.

## Build from source

Use Visual Studio 2022 (Build Tools or any edition) with the Desktop development with
C++ workload and a Windows SDK, plus Python 3.11 or later for the test and release
scripts. The build scripts find Visual Studio through `vswhere`, so any install folder
works. From this directory in Command Prompt:

```cmd
.\build-review-native.cmd X64 "%CD%\build\Review"
.\build-review-native.cmd X86 "%CD%\build\Review"
python tools/release/safe-suites.py X64 --review build/Review
python tools/release/safe-suites.py X86 --review build/Review
tools\release\build-files.cmd X64 "%CD%\build\Review\WayFile\X64"
tools\release\build-startup.cmd X64 "%CD%\build\Review\WayStart\X64"
```

The review build does not need vendor binaries. WayMon source lives in
`Apps/startup-process/process-ui`. Build both workers first, because each UI checks
both workers, then build and test each UI:

```cmd
cd Apps\startup-process\process-ui
run.cmd amd64 worker
run.cmd x86 worker
run.cmd amd64
run.cmd x86
```

See [release staging](tools/release/README.md) for optional inputs.

### Public driver policy (maintainers)

Set `WAYMARK_PUBLIC_RELEASE=1` when staging a public release. To approve a driver
package after confirming its redistribution terms, add its exact folder and a
filename-to-SHA-256 mapping for every approved file to `APPROVED_PACKAGES` in
`tools/release/public_drivers.py`. Verify those hashes against the actual package and
match them in the staging provenance.

The catalog script lists packages and verifies and extracts a CAB downloaded from the
Catalog:

```cmd
python tools/prepare_network_driver_catalog.py --list
python tools/prepare_network_driver_catalog.py --cab path\to\driver.cab --output build\driver-pack
```

## License

Free and open source (MIT); third-party components under their own licences, see
THIRD-PARTY-NOTICES.txt. Copyright (c) 2026 [mcekinci](https://github.com/mcekinci).
See [LICENSE](LICENSE) and [NOTICE](NOTICE).
