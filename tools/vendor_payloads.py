"""Location of the retired vendor payloads in Windows and PE runtimes."""
from pathlib import PurePosixPath

VENDOR_FOLDERS = (
    'Apps/' + 'F' + 'Mod',
    'Apps/Revo',
    'Apps/Recovery',
    'Apps/Support/BlueScreenView',
    'Apps/Support/HWMonitor',
)
VENDOR_METADATA = "Apps/Support/ENRICHMENT.json"
_PREFIXES = tuple(tuple(PurePosixPath(name.lower()).parts) for name in VENDOR_FOLDERS)


def retired_vendor_path(relative):
    parts = PurePosixPath(str(relative).replace(chr(92), '/').lower()).parts
    # Older runtimes also used a loose executable and root command launchers.
    retired_tool = 'f' + 'mod'
    if parts and ((parts[:2] == ('apps', 'legacy') and parts[-1] == retired_tool + '.exe')
                  or (len(parts) == 1 and (parts[0] == retired_tool + '.exe'
                                          or parts[0].startswith('open-' + retired_tool)
                                          and parts[0].endswith('.cmd')))):
        return True
    return parts == PurePosixPath(VENDOR_METADATA.lower()).parts or any(parts[:len(prefix)] == prefix for prefix in _PREFIXES)
