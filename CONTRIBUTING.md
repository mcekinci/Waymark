# Contributing to Waymark

Thanks for helping. Waymark is a toolkit for field and bench technicians, so
reports from real repair work are the most useful.

## Reporting a problem

Open an [issue](https://github.com/mcekinci/Waymark/issues/new/choose) and pick
**Bug report** or **Feature idea**. For security problems, follow
[SECURITY.md](SECURITY.md) instead.

Leave out personal data such as user names, serial numbers and Wi-Fi names. Do
not attach crash dumps or disk images to a public issue; describe them, and a
private way to share them can be arranged.

## Pull requests

- Keep each pull request to one change, and explain what it fixes.
- Build both x64 and x86 as described in the README under "Build from source".
- Run the tests for the tool you changed.
- Waymark is native Win32 C++ with no runtime to install. Do not add .NET, Python
  or other runtime dependencies to programs a technician runs.
- New windows use the shared `native_ui` and `ui_theme` code, not stock controls.
- Any change that writes to disks, partitions, boot files or drivers must show
  the exact target and ask before writing.

By submitting a pull request, you agree that your contribution is licensed
under the MIT License in [LICENSE](LICENSE).
