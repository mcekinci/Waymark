"""Verify and stage the pinned portable archive engine for WayFile."""
from pathlib import Path
import hashlib
import json
import shutil

HERE = Path(__file__).resolve().parents[1]
MANIFEST = json.loads((Path(__file__).with_name('archive_engine_manifest.json')).read_text())


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def stage(runtime, inputs=None, headers=None, architectures=('X64', 'X86')):
    runtime = Path(runtime)
    inputs = Path(inputs) if inputs is not None else HERE/'build/ReviewInputs/ArchiveEngine-26.06/runtime'
    headers = Path(headers) if headers is not None else HERE/'WaymarkFiles/third_party/7zip-26.06'
    # Verify every input before changing the candidate, including distribution notices.
    sources = []
    for name, expected in {**MANIFEST['sdk_headers'], **MANIFEST['notices']}.items():
        if digest(headers/name) != expected:
            raise ValueError(f'Archive SDK/notice hash differs: {name}')
    for arch in architectures:
        expected = MANIFEST['runtime'][arch]
        source = inputs/arch/'7z.dll'
        if source.stat().st_size != expected['bytes'] or digest(source) != expected['sha256']:
            raise ValueError(f'Archive engine hash differs: {arch}')
        sources.append((arch, source))
    evidence = []
    for arch, source in sources:
        target = runtime/'Apps/Files'/arch/'Archive'
        target.mkdir(parents=True, exist_ok=True)
        for name, original in [('7z.dll', source), *[(n, headers/n) for n in MANIFEST['notices']]]:
            destination = target/name
            shutil.copy2(original, destination)
            expected = MANIFEST['runtime'][arch]['sha256'] if name == '7z.dll' else MANIFEST['notices'][name]
            if digest(destination) != expected:
                raise ValueError(f'Archive dependency copy differs: {destination}')
        (target/'SOURCE.txt').write_text(
            f'7-Zip {MANIFEST["version"]}\n'+MANIFEST['official_download_page']+'\n'
            +MANIFEST['artifacts']['source']['url']+'\n'
            +'Source SHA256: '+MANIFEST['artifacts']['source']['sha256']+'\n'
            +'See License.txt for LGPL, BSD and unRAR terms.\n', encoding='utf-8')
        evidence.append({'architecture': arch, 'path': destination.parent.relative_to(runtime).as_posix(),
                         'engine_sha256': MANIFEST['runtime'][arch]['sha256'], 'version': MANIFEST['version'],
                         'binary_source': MANIFEST['artifacts'][arch.lower()]['url']})
    return evidence
