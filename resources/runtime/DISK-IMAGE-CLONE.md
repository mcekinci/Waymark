# Disk Image & Clone: initial version

This is an independent Waymark implementation using documented Windows file,
storage-query and BCrypt SHA-256 APIs. It contains no Lazesoft code or image
format implementation.

Implemented:

- Copy an ordinary raw image file into a **new** image file, byte for byte.
- Read back the complete destination and compare its SHA-256 to the bytes read
  from the source before publishing the final filename.
- Capture an already offline physical disk to a new image on an independently
  identified local volume on another physical disk. The disk is opened with
  `GENERIC_READ` only. Its offline state is checked before, during and after
  capture, and capacity is checked before/after. This module never takes a disk
  offline or locks/dismounts a live Windows volume.
- Background copying, progress and cancellation after the current synchronous
  I/O returns. Partial files are removed on failure/cancellation where Windows
  permits deletion; a cleanup failure reports the remaining partial filename.
- Refuse existing destinations, raw-device/volume destinations, alternate data
  streams, reserved DOS device names and source reparse-point files. The final
  rename never requests replacement if another program creates the target.
- Stop on read errors or unexpected short reads. No bad sectors are fabricated
  or silently skipped. Successful short writes are completed; failed writes
  abort. Destination free-space checks are advisory and write errors remain
  authoritative if free space changes during copying.

Scope and limitations:

- **Physical disk writing is absent**, including disk-to-disk cloning or image
  restoration. “Clone” currently means an identical image-file copy.
- This is an initial imaging function, not a complete disk-backup product.
  It does not resize partitions, interpret filesystems, make a live snapshot,
  convert image formats, compress/encrypt images or understand Lazesoft formats.
- Sparse input holes are read and expanded as ordinary zero-filled bytes in the
  destination. Sufficient space for the entire logical image size is required.
- Raw encrypted data stays encrypted; successful copying does not imply a
  decryptable or bootable result. Metadata, alternate streams, file ACLs and
  sparse-file allocation are not cloned by this raw-data operation.
- Offline disk capture is implemented but **not yet validated on a disposable
  physical/virtual disk**. No physical source was opened during fixture tests.
  File-copy correctness tests do not establish raw-device compatibility.
- The source handle denies ordinary concurrent writers. This is not a VSS
  snapshot or a guarantee against unusual pre-existing writable mappings or
  another program changing storage state. Offline capture rechecks state but
  cannot establish protection against arbitrary kernel/administrator changes.
- A stalled storage read may delay cancellation until the Windows I/O returns.
  This is not a specialized imager for failing hardware.
- A matching hash verifies copied bytes; it does not verify disk health,
  filesystem consistency, recoverability, authenticity or bootability.
- Large capacities use 64-bit offsets/lengths. Tests use small disposable files;
  multi-terabyte capture, power-loss durability and interruption/restart resume
  are not verified or supported as resumable operations.

Validation:

`build-disk-image-clone.cmd X64` and `X86` build statically linked native modules
and run the fixture tests. Each architecture has 24 cases covering normal and
zero-size images, SHA-256 known answers, no overwrite, direct/hard-link aliases,
short/failed reads, partial/zero/failed writes, capacity failures, cancellation,
corrupted read-back, target-publication races, missing/directory sources and
device/alternate-stream/reserved-name rejection. Fixtures are isolated under
`build/ImageEngineTests-*`. They never issue a physical-disk write or open a
physical source. The hard-link test requires an unrestricted normal workspace
token; the sandbox blocked its creation, so the same fixture tests were run
outside that sandbox.

Documented Windows references:

- [CreateFile physical disks and volumes](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilew)
- [IOCTL_DISK_GET_DISK_ATTRIBUTES](https://learn.microsoft.com/en-us/windows/win32/api/winioctl/ni-winioctl-ioctl_disk_get_disk_attributes)
- [GET_DISK_ATTRIBUTES / offline flag](https://learn.microsoft.com/en-us/windows/win32/api/winioctl/ns-winioctl-get_disk_attributes)
- [FSCTL_LOCK_VOLUME restrictions](https://learn.microsoft.com/en-us/windows/win32/api/winioctl/ni-winioctl-fsctl_lock_volume)
- [IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS](https://learn.microsoft.com/en-us/windows/win32/api/winioctl/ni-winioctl-ioctl_volume_get_volume_disk_extents)
