from pathlib import Path
import hashlib,json,re,struct,sys,shutil
root=Path(__file__).resolve().parent
sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
def sources():
    files={root/n for n in ['environment_worker_main.cpp','process_environment.cpp','process_snapshot.cpp']};files.add(root.parent/'integration/profile_expansion.cpp');pending=list(files)
    while pending:
        p=pending.pop()
        for name in re.findall(r'^\s*#include\s+"([^"]+)"',p.read_text(encoding='utf-8-sig'),re.M):
            item=(p.parent/name).resolve();assert item.is_file(),(p,name)
            if item not in files:files.add(item);pending.append(item)
    rows={str(p.relative_to(root.parents[2])):sha(p) for p in sorted(files)}
    return hashlib.sha256(json.dumps(rows,sort_keys=True).encode()).hexdigest()
def binary(arch):return root/f'build-{arch}'/f'WaymarkProcessEnv-{"x64" if arch=="amd64" else "x86"}.exe'
def machine(p):
    b=p.read_bytes();at=struct.unpack_from('<I',b,60)[0];assert b[:2]==b'MZ' and b[at:at+4]==b'PE\0\0';return struct.unpack_from('<H',b,at+4)[0]
build_mode=sys.argv[1]
if build_mode in ['prepare','finish']:
    arch=sys.argv[2];assert arch in ['amd64','x86'];folder=root/f'build-{arch}';folder.mkdir(exist_ok=True);record=folder/'environment-worker-build.json';digest=sources()
    if build_mode=='prepare':record.write_text(json.dumps({'preparedSource':digest})+'\n')
    else:
        assert json.loads(record.read_text())['preparedSource']==digest,'Worker source changed during compilation'
        p=binary(arch);assert machine(p)==(0x8664 if arch=='amd64' else 0x14c);record.write_text(json.dumps({'source':digest,'sha256':sha(p),'bytes':p.stat().st_size},indent=2)+'\n')
elif build_mode=='generate':
    digest=sources();rows=[];files=[]
    for arch in ['amd64','x86']:
        record=json.loads((root/f'build-{arch}/environment-worker-build.json').read_text());p=binary(arch);assert record['source']==digest and record['sha256']==sha(p),'Build both current workers before the apps';assert machine(p)==(0x8664 if arch=='amd64' else 0x14c);files.append(p);name='x64' if arch=='amd64' else 'x86';rows.append('inline constexpr std::array<std::uint8_t,32> '+name+'{'+','.join(str(b) for b in bytes.fromhex(record['sha256']))+'};')
    content='#pragma once\n#include <array>\n#include <cstdint>\nnamespace environment_workers {\n'+'\n'.join(rows)+'\n}\n';header=root/'environment_workers_generated.hpp'
    if header.read_text()!=content:header.write_text(content)
    for folder in [root/'build-amd64',root/'build-x86',root.parent/'environment-layout-spike/build-amd64',root.parent/'environment-layout-spike/build-x86',root.parent/'integration/build-amd64',root.parent/'integration/build-x86',root.parent/'integration/build-profile-amd64',root.parent/'integration/build-profile-x86']:
        folder.mkdir(exist_ok=True)
        for p in files:
            target=folder/p.name
            if p.resolve()!=target.resolve():shutil.copyfile(p,target)
            assert sha(target)==sha(p)
    print('PASS both source-bound environment workers pinned and staged')
else:raise ValueError(build_mode)
