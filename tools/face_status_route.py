"""Import-free, position-independent FACE status handler; never dispatches a job."""
import struct

TITLE = 'Waymark WDIAG - unavailable'
TEXT = ('WDIAG diagnostics are not ready in this build.\n\n'
        'The original profile and PC-Doctor diagnostic path is still being restored and validated. '
        'CPU/RAM execution, licensing and driver compatibility, and matching results to the selected profile have not been certified.\n\n'
        'No diagnostic profile, malware scan, repair or restart was started.\n\n'
        'WDIAG remains unavailable until that validation is complete.')
FLAGS = 0x2040  # MB_OK | MB_ICONINFORMATION | MB_TASKMODAL

def payload(is64, rva, api):
    code=bytearray();fixes=[];branches=[]
    def emit(data):code.extend(data)
    def relative(op,target):
        emit(op);at=len(code);emit(b'\0'*4);fixes.append((at,target,True))
    def offset(op,target):
        emit(op);at=len(code);emit(b'\0'*4);fixes.append((at,target,False))
    def stop_if_null():
        emit(b'\x0f\x84');branches.append(len(code));emit(b'\0'*4)
    if is64:
        emit(b'\x48\x83\xec\x28')
        relative(b'\x48\x8d\x0d','user')
        relative(b'\xff\x15',api['GetModuleHandleW'])
        emit(b'\x48\x85\xc0');stop_if_null()
        emit(b'\x48\x89\xc1')
        relative(b'\x48\x8d\x15','proc')
        relative(b'\xff\x15',api['GetProcAddress'])
        emit(b'\x48\x85\xc0');stop_if_null()
        emit(b'\x31\xc9')
        relative(b'\x48\x8d\x15','text')
        relative(b'\x4c\x8d\x05','title')
        emit(b'\x41\xb9'+struct.pack('<I',FLAGS)+b'\xff\xd0')
        finish=len(code);emit(b'\x48\x83\xc4\x28\xc3')
    else:
        emit(b'\x53\xe8\0\0\0\0\x5b\x81\xeb'+struct.pack('<I',rva+6))
        offset(b'\x8d\x83','user');emit(b'\x50')
        offset(b'\xff\x93',api['GetModuleHandleW'])
        emit(b'\x85\xc0');stop_if_null()
        offset(b'\x8d\x8b','proc');emit(b'\x51\x50')
        offset(b'\xff\x93',api['GetProcAddress'])
        emit(b'\x85\xc0');stop_if_null()
        emit(b'\x68'+struct.pack('<I',FLAGS))
        offset(b'\x8d\x93','title');emit(b'\x52')
        offset(b'\x8d\x93','text');emit(b'\x52\x6a\0\xff\xd0')
        finish=len(code);emit(b'\x5b\xc3')
    function_size=len(code)
    while len(code)%4:emit(b'\0')
    positions={}
    for name,data in [('user','user32.dll'.encode('utf-16le')+b'\0\0'),('proc',b'MessageBoxW\0'),('title',TITLE.encode('utf-16le')+b'\0\0'),('text',TEXT.encode('utf-16le')+b'\0\0')]:
        while len(code)%2:emit(b'\0')
        positions[name]=rva+len(code);emit(data)
    for at,target,rel in fixes:
        destination=positions[target] if isinstance(target,str) else target
        struct.pack_into('<i' if rel else '<I',code,at,destination-(rva+at+4) if rel else destination)
    for at in branches:struct.pack_into('<i',code,at,finish-at-4)
    while len(code)%4:emit(b'\0')
    unwind_rva=rva+len(code)
    if is64:emit(b'\x01\x04\x01\x00\x04\x42\x00\x00')
    return bytes(code),function_size,unwind_rva
