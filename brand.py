"""Attach the version details, a Windows manifest and a multi-resolution application icon."""
from ctypes import WinDLL, c_void_p, c_wchar_p, c_int, c_uint, c_ushort, WinError
from struct import pack, unpack_from
from pathlib import Path
import math
import re
import sys
VERSION = re.search(r'version: "(\d+\.\d+\.\d+)"', Path(__file__).with_name("package.blood").read_text("utf-8"))[1]
if '--as' in sys.argv: # For the made-up releases of update_test.py.
    at=sys.argv.index('--as')
    VERSION=sys.argv[at+1]
    del sys.argv[at:at+2]
kernel = WinDLL("kernel32", use_last_error=True)
begin = kernel.BeginUpdateResourceW
begin.argtypes = [c_wchar_p, c_int]
begin.restype = c_void_p
add = kernel.UpdateResourceW
add.argtypes = [c_void_p, c_void_p, c_void_p, c_ushort, c_void_p, c_uint]
end = kernel.EndUpdateResourceW
end.argtypes = [c_void_p, c_int]
manifest = """<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
<assemblyIdentity name="Luma.Index" type="win32" version="VERSION.0" processorArchitecture="amd64"/>
<dependency><dependentAssembly><assemblyIdentity type="win32" name="Microsoft.Windows.Common-Controls" version="6.0.0.0" processorArchitecture="*" publicKeyToken="6595b64144ccf1df" language="*"/></dependentAssembly></dependency>
<trustInfo xmlns="urn:schemas-microsoft-com:asm.v3"><security><requestedPrivileges><requestedExecutionLevel level="asInvoker" uiAccess="false"/></requestedPrivileges></security></trustInfo>
<application xmlns="urn:schemas-microsoft-com:asm.v3"><windowsSettings>
<dpiAware xmlns="http://schemas.microsoft.com/SMI/2005/WindowsSettings">true/pm</dpiAware>
<dpiAwareness xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">PerMonitorV2, PerMonitor</dpiAwareness>
<longPathAware xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">true</longPathAware>
</windowsSettings></application>
</assembly>""".replace("VERSION", VERSION).encode()
def details(name):
    """The Details tab of the file properties. Blocks nest, and each starts on a multiple of four bytes."""
    def pad(b): return b+bytes(-len(b)%4)
    def block(key,value=b'',text=0,children=()):
        head=pad(bytes(6)+(key+'\0').encode('utf-16le'))
        body=head+(pad(value) if children else value)
        for c in children: body=pad(body)+c
        size=len(value)//2 if text else len(value)
        return pack('<HHH',len(body),size,text)+body[6:]
    a,b,c=map(int,VERSION.split('.'))
    fixed=pack('<13I',0xfeef04bd,0x10000,a<<16|b,c<<16,a<<16|b,c<<16,0x3f,0,0x40004,1,0,0,0)
    words={'CompanyName':'HenkDz','FileDescription':'Luma','FileVersion':VERSION,'InternalName':'Luma',
           'LegalCopyright':'Copyright (c) 2026 HenkDz. MIT License.','OriginalFilename':name,'ProductName':'Luma','ProductVersion':VERSION}
    table=block('040904b0',text=1,children=[block(k,(v+'\0').encode('utf-16le'),1) for k,v in words.items()])
    return block('VS_VERSION_INFO',fixed,children=[block('StringFileInfo',text=1,children=[table]),
        block('VarFileInfo',text=1,children=[block('Translation',pack('<HH',0x409,1200))])])
def icon(n):
    def pixel(x,y):
        if math.hypot(max(0,abs(x-32)-16),max(0,abs(y-32)-16))>14:
            return 0
        dx=x-32;dy=y-32
        r=math.hypot(dx,dy)
        a=math.atan2(dy,dx)
        k=round(a*6/math.pi)
        span=25 if k%3==0 else 19
        if r<4 or (r<span and abs(math.sin(a-k*math.pi/6)*r)<3*(1-r/span)):
            return 0xffffc282 if dy<0 else 0xffff8199
        return 0xff1c192f
    raw=b''.join(pack('<I',pixel((x+.5)*64/n,(y+.5)*64/n)) for y in reversed(range(n)) for x in range(n))
    return pack('<IiiHHIIiiII',40,n,n*2,1,32,0,len(raw),0,0,0,0)+raw+bytes((n+31)//32*4*n)
def stamp(path):
    handle=begin(str(path),0)
    if not handle: raise WinError()
    def resource(t,i,data):
        if not add(handle,t,i,0x409,data,len(data)):raise WinError()
    try:
        sizes=[16,24,32,48,64,128,256]
        group=pack('<HHH',0,1,len(sizes))
        for i,n in enumerate(sizes,1):
            data=icon(n)
            resource(3,i,data)
            group+=pack('<BBBBHHIH',n%256,n%256,0,0,1,32,len(data),i)
        resource(14,1,group)
        resource(24,1,manifest)
        resource(16,1,details('Luma.exe'))
    except BaseException:
        end(handle,1)
        raise
    if not end(handle,0):raise WinError()
def harden(path):
    """Load every DLL from System32 only, so a file planted next to a portable EXE is never picked up."""
    data=bytearray(path.read_bytes())
    pe=unpack_from('<I',data,60)[0]
    sections,optional=unpack_from('<H',data,pe+6)[0],unpack_from('<H',data,pe+20)[0]
    if unpack_from('<H',data,pe+24)[0]!=0x20b:raise ValueError('not a 64-bit EXE')
    rva=unpack_from('<I',data,pe+24+112+10*8)[0]
    for i in range(sections):
        size,start,raw,at=unpack_from('<IIII',data,pe+24+optional+40*i+8)
        if rva and start<=rva<start+max(size,raw):
            config=at+rva-start
            if unpack_from('<I',data,config)[0]<80:break
            data[config+78:config+80]=pack('<H',0x800) # DependentLoadFlags: LOAD_LIBRARY_SEARCH_SYSTEM32
            path.write_bytes(data)
            return
    raise ValueError('no load configuration')
for arg in sys.argv[1:]:
    stamp(Path(arg))
    harden(Path(arg))

