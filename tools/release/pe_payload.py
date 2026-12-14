"""The Waymark PE file list: the runtime files the PE Builder (inside Waymark) puts into the image.

The lists are read from src/pe_builder_core.hpp, so release staging and the builder cannot disagree.
Staging writes them, with each file's SHA-256, to Apps/Support/X64/WaymarkPE-payload.json.
"""
import hashlib
import json
import re
from pathlib import Path

CORE = Path(__file__).resolve().parents[2] / 'src/pe_builder_core.hpp'
HUB = 'Apps/Support/X64/WaymarkPE.exe'
BUILDER = 'Apps/Support/X64/WaymarkPEBuilder.exe'
MANIFEST = 'Apps/Support/X64/WaymarkPE-payload.json'


def _names(function):
    text = CORE.read_text(encoding='utf-8')
    body = re.search(function + r'\(\)\{static const std::vector<std::wstring> v\{(.*?)\};return v;\}', text, re.S)
    if not body:
        raise ValueError(f'{function} not found in {CORE}')
    return re.findall(r'L"([^"]+)"', body.group(1))


def required():
    return _names('requiredFiles')


def optional():
    return _names('optionalFiles')


def pawnio():
    text = CORE.read_text(encoding='utf-8')
    pins = dict(re.findall(r'\{L"(Apps/Legacy/X64/PawnIO/[^"]+)","([0-9a-f]{64})"\}', text))
    if not pins:
        raise ValueError(f'PawnIO pins not found in {CORE}')
    return pins


def source(name):
    """The PE starts the hub under two names; both are the one hub program in the runtime."""
    return HUB if name in ('WaymarkPE.exe', 'Waymark-PE-x64.exe') else name


def write(runtime, version):
    """Hash the PE files in a staged runtime and write the builder's file list; returns its runtime path."""
    def sha(name):
        return hashlib.sha256((runtime / source(name)).read_bytes()).hexdigest()
    missing = [name for name in required() if not (runtime / source(name)).is_file()]
    if missing:
        raise ValueError(f'The runtime lacks required PE files: {missing}')
    files = {name: sha(name) for name in required()}
    files.update({name: sha(name) for name in optional() if (runtime / name).is_file()})
    pins = pawnio()
    present = [name for name in pins if (runtime / name).is_file()]
    if present:
        if len(present) != len(pins):
            raise ValueError(f'Incomplete PawnIO files: {sorted(set(pins) - set(present))}')
        for name, pin in pins.items():
            if sha(name) != pin:
                raise ValueError(f'PawnIO file differs from its pin: {name}')
            files[name] = pin
    (runtime / MANIFEST).write_text(json.dumps({'version': version, 'files': files}, indent=2) + '\n', encoding='utf-8')
    return MANIFEST
