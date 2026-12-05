# Security policy

Waymark runs with administrator rights and can write to disks, boot files and
drivers. Please report security problems privately so they can be fixed before
they are public.

## How to report

Use **Report a vulnerability** on the repository's
[Security](https://github.com/mcekinci/Waymark/security) tab. Do not open a public
issue for a security problem.

Include:

- the Waymark version and edition (Setup, Portable, Portable Plain or PE);
- the Windows version and whether it is x64 or x86;
- the steps to reproduce it and what an attacker could gain.

Leave out personal data such as user names, serial numbers and Wi-Fi names.

## Supported versions

Waymark is in public beta. Only the latest release gets security fixes.

## Scope

Examples of what counts:

- a way for a standard user to gain administrator rights through a Waymark tool;
- a disk, partition or boot write that targets a different disk than the one shown;
- a downloaded driver or update used without its signature or hash check;
- Waymark storing personal data it says it does not keep.
