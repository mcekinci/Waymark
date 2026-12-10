"""Refuse a release whose source version, Setup version or release notes do not match the requested version."""
import re
import sys
from release_env import suite, version, notes, previous_stage, previous_packed

match = re.fullmatch(r'(\d+)\.(\d+)\.(\d+)(?:\.([1-9]\d*))?', version)
if not match:
    raise ValueError(f'invalid release version: {version}')
numbers = ','.join(match.groups('0'))
full = numbers.replace(',', '.')
resources = suite / 'resources'
header = (resources / 'build_version.hpp').read_text(encoding='utf-8')
rc2 = (resources / 'version.rc2').read_text(encoding='utf-8')
problems = []
for label, found in (
    ('build_version.hpp WAYMARK_VERSION_TEXT', f'#define WAYMARK_VERSION_TEXT L"{version}"' in header),
    ('build_version.hpp WAYMARK_VERSION_ASCII', f'#define WAYMARK_VERSION_ASCII "{version}"' in header),
    ('build_version.hpp WAYMARK_FILE_VERSION', f'#define WAYMARK_FILE_VERSION {numbers}' in header),
    ('version.rc2 FILEVERSION', f'FILEVERSION {numbers}' in rc2),
    ('version.rc2 PRODUCTVERSION', f'PRODUCTVERSION {numbers}' in rc2),
    ('version.rc2 FileVersion', f'"FileVersion", "{version}"' in rc2),
    ('version.rc2 ProductVersion', f'"ProductVersion", "{version}"' in rc2),
    ('root.manifest', f'version="{full}"' in (resources / 'root.manifest').read_text(encoding='utf-8')),
    ('WayFile manifest', f'version="{full}"' in (suite / 'WaymarkFiles/resources/waymark.manifest').read_text(encoding='utf-8')),
    (f'release notes {notes.name}', notes.is_file() and notes.read_text(encoding='utf-8').strip() != ''),
) + ((
    (f'previous workspace {previous_stage.name}/Runtime and payload-manifest.json',
     (previous_stage / 'Runtime').is_dir() and (previous_stage / 'payload-manifest.json').is_file()),
    (f'previous packed {previous_packed.name} network cabinet folder',
     any((previous_packed / name).is_dir() for name in ('group-2', 'group-3'))),
    ('local release vocabulary tools/private/legacy_terms.json',
     (suite / 'tools/private/legacy_terms.json').is_file()),
) if previous_stage else ()):
    if not found:
        problems.append(label)
if problems:
    sys.exit(f'Version {version} is not ready: ' + '; '.join(problems))
print(f'Version {version} matches the source, Setup resources, manifests and release notes.')
