# Releasing Waymark

Waymark uses plain versions (0.9.0, 0.9.1, 0.10.0), with a fourth part only for a point release (0.9.3.1, file version 0,9,3,1). There are no build dates in the apps, file names or folders.
Build a release only when the user asks for one.

## 1. Set the version (example: 0.9.1)
- `resources/build_version.hpp`: `WAYMARK_VERSION_TEXT`, `WAYMARK_VERSION_ASCII` ("0.9.1") and `WAYMARK_FILE_VERSION` (0,9,1,0).
- `resources/version.rc2`: `FILEVERSION` and `PRODUCTVERSION` (0,9,1,0), and the two strings "0.9.1". Setup and the uninstaller read these.
- `resources/root.manifest` and `WaymarkFiles/resources/waymark.manifest` (and `waymark.test.manifest`): `version="0.9.1.0"`.
- `release-notes/0.9.1.txt`: what changed, in plain text for a technician. It ships as `CHANGES.txt`.

`check-version.py` stops the release if any of these disagree.

## 2. Build and verify
```
powershell -ExecutionPolicy Bypass -File tools\release\release.ps1 -Version 0.9.1 -Previous 0.9.0 -Edition Public
```
`-Previous` identifies the last release. A fresh checkout needs the versioned
release notes and both of these local inputs before running the command:

- `build/NativeUnifiedArchiveWorkspace-<Previous>` with its `Runtime` directory
  and `payload-manifest.json`. Staging verifies all retained files against the
  previous manifest and accounts for replacements, additions and retirements.
- `build/NativeUnifiedArchivePacked-<Previous>` with its network cabinet folder
  (`group-2`, or `group-3` for 0.9.7). Packing reuses its cabinet if the
  inputs still match.

### Clean public build (no previous release)

Leave out `-Previous` (public edition only):
```
python tools\release\public_seed.py verify
powershell -ExecutionPolicy Bypass -File tools\release\release.ps1 -Version 0.9.8 -Edition Public
```
The public seed holds the few downloaded inputs that source cannot make:
the pinned 7-Zip DLLs (x64, x86) and the PawnIO setup and modules.
Download `Waymark-Public-Seed-<n>.zip` from the GitHub release that carries it
into `build/`. `public-seed-manifest.json` pins the zip's SHA-256 and every
file in it. Staging checks the zip again, unpacks it to `build/PublicSeed-<n>`,
starts from the guide text in `resources/runtime`, and checks the runtime
against the exact expected file list. Packing builds every cabinet fresh.
Toolchain: Visual Studio 2022 with Windows SDK 10.0.22621 or later. Builds are
unsigned. The staged file list and contents are repeatable. The program bytes
can differ between machines (timestamps, toolchain updates).

The old-name scan needs the maintainer's private term list
(`tools/private/legacy_terms.json`, not in the public source). Without it, a
clean public build skips that scan and says so. The maintainer's machine has
the list, so the scan always runs there.

Only the maintainer makes or changes a seed:
`python tools\release\public_seed.py make <new number>` builds the zip from the
pinned inputs and rewrites the manifest. A published seed never changes; a
new pin gets a new number.

The previous runtime must be eligible for the chosen release. The staging
gate rejects any retained prohibited wording. For release staging, provide the pinned 7-Zip DLLs under
`build/ReviewInputs/ArchiveEngine-26.06/runtime/<architecture>/`. The promoted
WayFile source tree provides the SDK headers and notices.

Before release, check the [official 7-Zip download page](https://www.7-zip.org/download.html)
and refresh the `latest_known_version` entry in `tools/archive_engine_manifest.json`.
Run `python tools/release/check-7zip.py` offline. The release entry point runs
the same gate and stops if the bundled SDK and DLL manifest disagree or
the bundled version is older than the pin.
The release refuses to overwrite `build/Release-<Version>`, `build/Waymark-Release-<Version>`, `build/NativeUnifiedArchiveWorkspace-<Version>` or `build/NativeUnifiedArchivePacked-<Version>`. After a failed run, delete those four folders before trying again.

Steps, all on both X64 and X86 where it applies: native build, native suites, Home UI test, WayFile build, version check of every rebuilt program, WayFile self-tests, stage, pack, Setup, Setup verification, packed extraction checks, assembly, and download layout verification. It ends with `RELEASE BUILD PASS: <version>`.

`build/Waymark-Release-<Version>` then holds `Waymark-Setup-<v>.exe`, `Waymark-Suite-<v>.zip`,
`Waymark-File-Manager-<v>.zip`, `Waymark-Portable-Plain-<v>.zip`, `CHANGES.txt`, `SHA256SUMS.txt` and the
unshipped `Tests` folder. Public builds also include
`Waymark-PE-Builder-<v>.zip`. The checksum file covers every shipped download
and `CHANGES.txt`. Plain Portable includes the complete unpacked runtime.
Extract the whole ZIP and keep `Waymark.exe` next to `Apps` and `Drivers`.
Restore files by extracting the ZIP again.

Downloads are assembled under `build/Release-<Version>/Downloads`. After
verification, the exact file hashes are recorded in `BUILD-RESULT.json`
under `build/Release-<Version>`, and the Downloads folder is moved into
place. Scan and upload require that receipt. Upload also requires a
matching `SCAN-RESULT.json` from the Defender scan.

## 3. Public source and release staging

Run `python tools/release/make-public-tree.py` from the maintainer workspace
to generate the local allow-listed repository and run its source checks.
The output is always `build/public-repo`. The generator requires a fresh
destination.

Set `WAYMARK_PUBLIC_RELEASE=1` in the maintainer workspace to select the
public build identity and the public Windows driver policy in the root README.
Pass the same explicit `-Edition Public` or `-Edition Private` to `release.ps1`,
`scan-release.ps1` and `upload.ps1`. Private requires the local publisher
input. Run `python tools/release/fetch-pawnio.py` to obtain the pinned
PawnIO inputs before public staging. No driver downloads are needed with the
empty approval list.

Staging from a previous release requires the maintainer's local vocabulary file at
`tools/private/legacy_terms.json` (a clean public build skips that scan without it, see above). Supply it separately when validating a
release from the export. The scanner rejects requests when this required
input is missing. To scan an input runtime directly, run
`python tools/release/legacy-scan.py <runtime>`. Add `--public` for the public
policy. Private runtime exceptions for unchanged third-party files are
pinned by exact path, term and SHA-256. For direct private runtime scans, use
`WAYMARK_SCAN_POLICY` to point the scanner at the approved local policy file.

## 4. Waymark PE media

PE builder: separate download. `Waymark-PE-Builder-<version>.zip` contains
the one-click `WaymarkPEBuilder.exe` (no ADK or Python needed, see
[tools/pe/README.md](../pe/README.md)), the script builder described below, the versioned and hashed x64 payload from the staged runtime,
and the public hub as `WaymarkPE.exe` and `Waymark-PE-x64.exe` inside
`payload/`. The ZIP root includes the licence, third-party notices and
README files. The public privacy and legacy scans cover every staged
member, and assembly verifies the checksums of the archived members.
The builder uses the technician's local Microsoft WinPE installation.

The public PE payload manifest also records the existing pinned PawnIO
installer, signed modules and notices from the staged x64 WDIAG runtime.
The local builder uses those files when the technician selects
`--pawnio`. The builder accepts local signed x64 packages through
`--drivers` and a local recovery image through `--base winre`.
These build-time inputs stay on the technician's PC.

Technicians install Python 3.11 or later, Windows ADK **10.1.26100.9457**
with Deployment Tools and the latest patch, and the matching Windows PE
add-on. From an administrator Command Prompt, run
`build-waymark-pe.cmd` from the extracted PE Builder ZIP. Select the
matching portable ZIP or its release folder and choose a local NTFS output
folder with at least 8 GiB free.
[Technician instructions](../pe/README.md) ? [Microsoft ADK and WinPE downloads](https://learn.microsoft.com/en-us/windows-hardware/get-started/adk-install)

`tools/pe/build-hub.cmd <work-folder> <output-exe>` builds the x64 hub. The
first argument is an existing directory for the intermediate object and
resource files. The second is the full executable path in an existing
output directory.

`python tools/pe/repack-pe.py <version> <base.iso>` requires
`build/NativeUnifiedArchiveWorkspace-<version>/Runtime` and an x64 base ISO
with a `Programs/Waymark` payload, `sources/boot.wim`,
`boot/etfsboot.com` (BIOS) and `efi/microsoft/boot/efisys.bin` (UEFI).
Install 7-Zip or set `WAYMARK_7ZIP` to the full path to `7z.exe`. The script
checks PATH and the standard 7-Zip installation directory when the variable
is unset. Install the ADK's Oscdimg on PATH or set `WAYMARK_OSCDIMG` to its
full path. The repacker preserves the boot WIM and rebuilds the ISO boot
catalog from the BIOS and UEFI boot files.
