- Safer disk writes and boot repairs
- New Portable Plain download
- Redesigned WayNet driver pack page
- Reports hide user profile paths

**Public beta.** Waymark is a portable Windows diagnostics, maintenance and recovery toolkit for field and bench technicians. Try it on a test PC first, and keep a backup before you capture, restore or clone a disk, or repair boot files. Please report problems and ideas in [Issues](https://github.com/mcekinci/Waymark/issues); report security problems privately (see [SECURITY.md](https://github.com/mcekinci/Waymark/blob/main/SECURITY.md)).

### Downloads

| File | Best for |
|---|---|
| `Waymark-Suite-0.9.7.7.zip` | **Recommended for a USB stick.** Portable: one `Waymark.exe` that unpacks its tools to `%LOCALAPPDATA%\Waymark` on the PC you are working on. |
| `Waymark-Setup-0.9.7.7.exe` | **Recommended for the technician's own computer.** Installs Waymark like any Windows program. |
| `Waymark-Portable-Plain-0.9.7.7.zip` | Portable Plain: the same programs as ordinary files; unpacks nothing. Extract the entire ZIP and start `Waymark.exe`. Choose it if your antivirus blocks the self-unpacking `Waymark.exe`. |
| `Waymark-File-Manager-0.9.7.7.zip` | WayFile on its own. |
| `Waymark-PE-Builder-0.9.7.7.zip` | Builds a Waymark PE boot image (needs your own Windows ADK and WinPE). |

The programs are not code-signed yet, so Windows SmartScreen may warn on first start, and some cloud storage scanners flag the downloads. Check each file against `SHA256SUMS.txt`.

### What's new in 0.9.7.7

- Setup checks where its uninstall worker starts. Home verifies cached tools before requesting administrator access, and WayRemove keeps the reviewed uninstaller file open until it starts. Exported reports redact user profile paths.
- WayDisk rechecks the destination before writing and verifies saved image data before an in-place restore or Grow. An interrupted write reports the destination as incomplete. Windows Recovery checks the selected disk before conversion and verifies boot backups before Undo. WayFix Undo leaves a setting alone if it changed after the repair.
- WayDisk has one layout. Capture warns when the chosen save folder is on the source disk. The four compression choices show estimated size and time, and Test speed updates those estimates.
- WayNet has a redesigned adapter view and a Driver pack page with versions, verification status and matches for this PC. Downloads show progress, speed and time remaining. Cancelling keeps verified packages for the next update.
- New Portable Plain download (see above).
- Home keeps the last completed update result if you close it mid-check and can retry an interrupted check. WayDisk and WayNet carry forward missing settings from older portable copies and report save failures.
- Release checks verify the selected edition, the packaged files and their hashes. Upload requires a Defender scan of those exact files.

Free and open source (MIT); third-party components under their own licences, see THIRD-PARTY-NOTICES.txt.


