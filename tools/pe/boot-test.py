"""Boot a Waymark PE ISO in a diskless, offline QEMU guest and capture the screen. No administrator rights are needed.

Usage: python tools/pe/boot-test.py <iso> <out-folder> bios|uefi [seconds] [keys...]
Keys are QMP key names separated by '+', for example tab, spc, ret, alt+f4. Each one is sent after the boot wait,
with a screen capture after it. "hold" keeps the guest running for commands in <out>/commands.txt (see below).
The ISO is attached read-only; the guest has no network and no writable disks.
"""
import json
import os
import socket
import subprocess
import sys
import time
from pathlib import Path
from PIL import Image

here = Path(__file__).resolve().parent
qemu_dir = Path(os.environ.get('WAYMARK_QEMU_DIR') or here.parents[1] / 'build/Codex-Locked-NTFS-Guest/qemu')
iso, out, firmware = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), sys.argv[3]
seconds = int(sys.argv[4]) if len(sys.argv) > 4 else 150
keys = sys.argv[5:]
out.mkdir(parents=True, exist_ok=True)
port = 4567 if firmware == 'bios' else 4568

args = [str(qemu_dir / 'qemu-system-x86_64.exe'), '-L', str(qemu_dir / 'share'),
        '-machine', 'pc', '-accel', 'whpx', '-smp', '2', '-m', '4096',
        '-nic', 'none', '-display', 'none', '-vga', 'std', '-usb', '-device', 'usb-tablet',
        '-drive', f'file={iso},media=cdrom,if=ide,readonly=on',
        '-boot', 'd', '-qmp', f'tcp:127.0.0.1:{port},server=on,wait=off']
if firmware == 'uefi':
    args += ['-drive', f'if=pflash,format=raw,readonly=on,file={qemu_dir / "share/edk2-x86_64-code.fd"}']
log = (out / f'{firmware}-qemu.log').open('w')
guest = subprocess.Popen(args, stdout=log, stderr=subprocess.STDOUT)

def connect():
    for _ in range(50):
        try:
            return socket.create_connection(('127.0.0.1', port), timeout=5)
        except OSError:
            time.sleep(0.2)
    raise RuntimeError('QMP did not start')

sock = connect()
reader = sock.makefile('r')
reader.readline()

def qmp(command, **arguments):
    sock.sendall((json.dumps({'execute': command, 'arguments': arguments}) + '\n').encode())
    while True:
        reply = json.loads(reader.readline())
        if 'return' in reply or 'error' in reply:
            return reply

qmp('qmp_capabilities')
shot = 0

def capture(label):
    global shot
    shot += 1
    ppm = out / f'{firmware}-{shot:02d}-{label}.ppm'
    qmp('screendump', filename=str(ppm))
    time.sleep(1)
    Image.open(ppm).save(ppm.with_suffix('.png'))
    ppm.unlink()
    print('captured', ppm.with_suffix('.png').name, flush=True)

try:
    start = time.time()
    while time.time() - start < seconds:
        time.sleep(60)
        if guest.poll() is not None:
            raise RuntimeError(f'guest exited early ({guest.returncode})')
        capture(f'boot-{int(time.time() - start)}s')
    for key in (k for k in keys if k != 'hold'):
        qmp('send-key', keys=[{'type': 'qcode', 'data': k} for k in key.split('+')])
        time.sleep(8)
        capture(f'after-{key.replace("+", "-")}')
    # With "hold" as the only key, keep the guest running and take lines from <out>/commands.txt:
    # "key <keys>", "shot <label>" or "quit". Lines already handled are skipped.
    if keys == ['hold']:
        commands, done = out / 'commands.txt', 0
        commands.touch()
        while guest.poll() is None:
            lines = commands.read_text().splitlines()
            for line in lines[done:]:
                verb, _, rest = line.partition(' ')
                if verb == 'key':
                    qmp('send-key', keys=[{'type': 'qcode', 'data': k} for k in rest.split('+')])
                elif verb == 'shot':
                    capture(rest or 'shot')
                elif verb == 'quit':
                    raise SystemExit
            done = len(lines)
            time.sleep(1)
finally:
    try:
        qmp('quit')
    except OSError:
        pass
    guest.wait(timeout=30)
    print('guest closed', flush=True)
