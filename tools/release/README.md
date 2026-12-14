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

Leave out `-Previous` (public edition only). The build needs the public seed:
the few third-party files that source cannot make, which are the 7-Zip DLLs
(x64, x86) and the PawnIO setup and modules. The seed is not published; make it
once from the pinned upstream downloads:

1. Download the official 7-Zip 26.06 installers `7z2606-x64.exe` and `7z2606.exe`
   (links and SHA-256 in `tools/archive_engine_manifest.json`, `artifacts`).
   Check both hashes, then extract `7z.dll` from each, for example with
   7-Zip: `7z e 7z2606-x64.exe 7z.dll -obuild\ReviewInputs\ArchiveEngine-26.06\runtime\X64`
   and `7z e 7z2606.exe 7z.dll -obuild\ReviewInputs\ArchiveEngine-26.06\runtime\X86`.
2. Run `python tools\release\fetch-pawnio.py`. It downloads the pinned PawnIO
   setup and modules into `build\PawnIO` and checks their hashes.
3. Run `python tools\release\public_seed.py make 2`. It refuses any file whose
   SHA-256 differs from its pin, writes `build\Waymark-Public-Seed-2.zip`, and
   records the zip in `public-seed-manifest.json`.

Then build:
```
python tools\release\public_seed.py verify
powershell -ExecutionPolicy Bypass -File tools\release\release.ps1 -Version <version> -Edition Public
```
Staging checks the seed zip again and unpacks it to `build/PublicSeed-<n>`. It
starts from the guide text in `resources/runtime` and checks the runtime
against the exact expected file list. Packing builds every cabinet fresh.
Toolchain: Visual Studio 2022 with Windows SDK 10.0.22621 or later. Builds are
unsigned. The staged file list and contents are repeatable. The program bytes
can differ between machines (timestamps, toolchain updates).

The old-name scan needs the maintainer's private term list
(`tools/private/legacy_terms.json`, not in the public source). Without it, a
clean public build skips that scan and says so. The maintainer's machine has
the list, so the scan always runs there.

The maintainer keeps their seed on their own PC. A changed pin (a new 7-Zip or
PawnIO version) gets a new seed number: `public_seed.py make <new number>`.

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
unshipped `Tests` folder. The PE Builder ships inside the runtime (Home > Waymark PE).
The checksum file covers every shipped download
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

The PE Builder (`Apps/Support/X64/WaymarkPEBuilder.exe`) and the PE hub
(`Apps/Support/X64/WaymarkPE.exe`) ship inside the runtime and are opened from
Home > Waymark PE; see [tools/pe/README.md](../pe/README.md). `release.ps1` builds
both before staging. Staging writes `Apps/Support/X64/WaymarkPE-payload.json`
with the version and SHA-256 of every runtime file the Builder copies into
the image, including the pinned PawnIO files. Hashes of catalog-bearing
executables exclude their reserved catalog slots. Staging pins the
manifest's SHA-256 in the Builder before sealing the runtime. The lists come from `src/pe_builder_core.hpp` through
`tools/release/pe_payload.py`, so the builder and the release cannot disagree.
Windows files and driver packs stay on the technician's PC.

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
