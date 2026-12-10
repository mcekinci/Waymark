# Waymark Offline Windows Recovery

This independently written native module selects an offline Windows installation and invokes documented Windows servicing tools. It contains no Lazesoft code or runtime and does not claim equivalent functionality.

## Actions

- Verify protected Windows files: SFC `/verifyonly` against the selected offline installation.
- Check or scan the component store: DISM `/CheckHealth` or `/ScanHealth` against that installation. These are diagnostics, not repair requests; the tools may write diagnostic logs.
- Repair protected Windows files: separately confirmed SFC `/scannow` against the selected installation.
- Repair component store: separately confirmed DISM `/RestoreHealth`, using an explicitly selected repair-source Windows directory and `/LimitAccess`. The tool does not silently download a source. DISM receives `/NoRestart`.

Choose the Windows directory itself, such as `D:\Windows` or the `Windows` folder within a mounted image. The folder must contain `System32\config\SYSTEM` and `System32\ntoskrnl.exe`. Network/device paths, mapped network drives, junctions and symbolic links in the target or required files are rejected. The currently running Windows installation is rejected by resolved directory identity. This is an offline module; use another installation or a suitable WinPE environment.

Each action validates the target, previews the exact native executable and quoted arguments, and asks for confirmation. Repair confirmations explicitly identify that they write to the offline installation. Validation repeats after confirmation. No command shell is used. Tool output, a UTF-8 operation report and native SFC/DISM log are placed under the current environment's temporary `WaymarkRecovery` directory. The report records the process exit code; inspect output and verify the result rather than equating process exit with a successful repair. The interface waits for a running servicing process and does not forcibly terminate it or reboot.

## Initial coverage and limitations

- Native x64 and x86 executables are built. A process running under WOW64 or ARM64 emulation is rejected; a native ARM64 worker is not included.
- Native system-directory SFC/DISM must exist in the environment. WinPE may require appropriate optional components and storage drivers. A matching architecture does not prove every required servicing feature is present.
- **SFC boot-directory scope:** the parent of the selected Windows folder is used for `/offbootdir`. Layouts that require a different offline boot directory are not supported by the initial SFC actions. The exact command and limitation are shown before confirmation.
- The DISM source selector accepts an accessible Windows directory, including a mounted compatible repair image. Direct WIM/ESD files and index selection are not implemented. Version, architecture, edition and language compatibility remain the technician's responsibility; existence of kernel/hive files is not a compatibility certification.
- No BCDBoot/BCD, EFI-partition, MBR, partition-table, registry-replacement, account, driver-removal, update-removal or permission-reset operation is implemented.
- No deleted-file recovery, raw-disk image/clone, Lazesoft image-container support or universal boot-repair engine is provided by this module.

## Verification and build

Run `build-windows-recovery.cmd X64` and `X86` using the configured Visual Studio Build Tools. Binaries and mock tests are written under `build/Recovery/<arch>`. The executable uses a static runtime and requests administrator access.

`tests/windows_recovery_tests.cpp` runs the shared real command builder with a mock filesystem. It covers invalid/injected/UNC/device paths, missing Windows files, reparse paths, network mappings, running-Windows identity rejection, missing native tools, separate verify/repair actions, repair-source requirements, quoted trailing separators, explicit logging and no-restart arguments. Both builds passed 37 scenarios (74 total). These tests launch no SFC or DISM process.

Actual offline servicing and repair outcomes remain to be validated using disposable VM fixtures. No host/client Windows servicing, boot operation or disk write was performed to test this module. This initial delivery supplies an owned tool front end and tested command construction, not certification of every underlying Windows servicing scenario.

Primary references:

- [Microsoft SFC syntax](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/sfc)
- [Microsoft DISM image repair](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/repair-a-windows-image?view=windows-11)
- [Microsoft WinPE capabilities](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/winpe-intro?view=windows-11)
