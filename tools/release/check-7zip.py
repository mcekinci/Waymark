"""Check the bundled archive engine against the release checklist's offline pin."""
import json
from pathlib import Path
import re
import sys


def version(value):
    if not isinstance(value, str) or not re.fullmatch(r"[0-9]+\.[0-9]+", value):
        raise ValueError("Expected a numeric 7-Zip version")
    return tuple(map(int, value.split(".")))


def main():
    root = Path(__file__).resolve().parents[2]
    manifest = json.loads((root / "tools/archive_engine_manifest.json").read_text(encoding="utf-8"))
    bundled = manifest["version"]
    latest = manifest["latest_known_version"]
    installed = version(bundled)
    sdk = root / "WaymarkFiles/third_party" / f"7zip-{bundled}"
    engine = (root / "WaymarkFiles/src/archive_engine.cpp").read_text(encoding="utf-8")
    if not (sdk / "readme.txt").is_file() or f'../third_party/{sdk.name}/' not in engine:
        sys.exit(f"7-Zip SDK used by WayFile does not match the {bundled} DLL manifest.")
    if installed < version(latest):
        sys.exit(f"Bundled 7-Zip {bundled} is older than the latest known release {latest}. Refresh the archive engine pins before release.")
    print(f"Bundled 7-Zip {bundled} meets the latest known release {latest}.")


if __name__ == "__main__":
    main()
