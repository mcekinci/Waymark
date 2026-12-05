"""Map the ordinary portable files to the verified cabinet input inventory."""
import json
from release_env import packed, stage, work


def members():
    rows = json.loads((packed / 'payload-manifest.json').read_text(encoding='utf-8'))
    files = {row['path']: stage / 'Runtime' / row['path'] for row in rows}
    required = {'Apps/Legacy/X64/WaymarkHome.exe', 'Apps/Legacy/X86/WaymarkHome.exe'}
    if not required <= files.keys() or any(name.casefold() == 'waymark.exe' for name in files):
        raise ValueError('Invalid plain portable runtime layout')
    return {'Waymark.exe': work / 'Plain-Waymark.exe', **files}
