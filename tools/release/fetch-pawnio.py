"""Fetch the pinned upstream PawnIO installer and signed modules for local staging."""
from hashlib import file_digest
from pathlib import Path
from tempfile import TemporaryDirectory
from urllib.request import urlretrieve
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[2]
BASE = 'https://github.com/namazso/'
SETUP = 'PawnIO.Setup/releases/download/2.2.0/PawnIO_setup.exe'
MODULES = 'PawnIO.Modules/releases/download/0.2.12/release_0_2_12.zip'
DIGESTS = {
    'PawnIO_setup.exe': '1f519a22e47187f70a1379a48ca604981c4fcf694f4e65b734aaa74a9fba3032',
    'release_0_2_12.zip': '09698897ce19b92f1043a2e322cfcf0b1fe823e0b576971b178a65244fb0af9d',
    'IntelMSR.bin': '30a5a302283de1e080dfee99e686eca91d7e53e911095cb91a320fb961f1ce12',
    'AMDFamily17.bin': 'dae74615761b78bdf064dfb3e136252ddcc6fc727d88f14738d0e5800d427a91',
    'LpcIO.bin': 'b3896a1cab0d808fca31fe2ebcae045d59dac690da87b17c858bb8da357eb45e',
    'SmbusI801.bin': 'a0f7d066e7efda28c0e754c1f52dbd8dc280d388ba8575b514a80cb67490530c',
    'SmbusPIIX4.bin': '91f9b4b1c39e3d399ce48477a89d8f6bd3e58a2241064a4daec3a1513dff56e5',
}


def verify(path):
    with path.open('rb') as stream:
        if file_digest(stream, 'sha256').hexdigest() != DIGESTS[path.name]:
            raise ValueError(f'Digest mismatch: {path.name}')


def main():
    build = ROOT / 'build'
    build.mkdir(exist_ok=True)
    output = build / 'PawnIO'
    if output.exists():
        raise FileExistsError(output)
    with TemporaryDirectory(dir=build) as temporary:
        scratch = Path(temporary)
        ready = scratch / 'verified'
        ready.mkdir()
        setup = ready / 'PawnIO_setup.exe'
        modules = scratch / 'release_0_2_12.zip'
        for url, path in ((SETUP, setup), (MODULES, modules)):
            urlretrieve(BASE + url, path)
            verify(path)
        with ZipFile(modules) as archive:
            for name in ('IntelMSR.bin', 'AMDFamily17.bin', 'LpcIO.bin', 'SmbusI801.bin', 'SmbusPIIX4.bin'):
                member, = (entry for entry in archive.namelist() if Path(entry).name == name)
                path = ready / name
                path.write_bytes(archive.read(member))
                verify(path)
        ready.rename(output)
    print(output)


if __name__ == '__main__':
    main()
