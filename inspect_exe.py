"""Checks a finished Luma.exe: version details, hardening, DLLs that every Windows 10 has, and no trace of the PC that built it."""
import ctypes, os, re, struct, sys
from pathlib import Path
path = Path(sys.argv[1]).resolve()
here = Path(__file__).parent
want = re.search(r'version: "(\d+\.\d+\.\d+)"', (here / 'package.blood').read_text('utf-8'))[1]
data = path.read_bytes()
bad = []
# Part of Windows itself. Anything else, such as VCRUNTIME140.dll, would have to be installed first.
SYSTEM = {'user32', 'shell32', 'comctl32', 'gdi32', 'ole32', 'shlwapi', 'dwrite', 'dwmapi', 'oleacc', 'oleaut32', 'advapi32', 'cabinet', 'kernel32', 'bcrypt', 'version'}
SYSTEM.add('winsqlite3')
u16 = lambda o: struct.unpack_from('<H', data, o)[0]
u32 = lambda o: struct.unpack_from('<I', data, o)[0]
pe = u32(60)
top = pe + 24
sections = [struct.unpack_from('<IIII', data, top + u16(pe + 20) + 40 * i + 8) for i in range(u16(pe + 6))]
def at(rva):
    return next(raw + rva - start for size, start, stored, raw in sections if start <= rva < start + max(size, stored))
def text(o):
    return data[o:data.index(b'\0', o)].decode('ascii')
dlls = []
row = at(u32(top + 112 + 8))
while u32(row + 12):
    dlls.append(text(at(u32(row + 12))))
    row += 20
for dll in dlls:
    name = dll.lower().removesuffix('.dll')
    if name not in SYSTEM and not name.startswith(('api-ms-win-crt-', 'api-ms-win-core-')):
        bad.append(f'needs {dll}, which is not part of Windows')
if u32(top + 112 + 13 * 8): bad.append('has delayed DLL imports that this check does not read')
if u16(top + 68) != 2: bad.append('is not a window program')
if u16(at(u32(top + 112 + 10 * 8)) + 78) != 0x800: bad.append('may load DLLs from its own folder')
# File properties, read the way Explorer reads them.
api = ctypes.WinDLL('version')
size = api.GetFileVersionInfoSizeW(str(path), None)
info = ctypes.create_string_buffer(max(size, 1))
def detail(name):
    p, n = ctypes.c_void_p(), ctypes.c_uint()
    ok = size and api.GetFileVersionInfoW(str(path), 0, size, info) and api.VerQueryValueW(info, f'\\StringFileInfo\\040904b0\\{name}', ctypes.byref(p), ctypes.byref(n))
    return ctypes.wstring_at(p.value) if ok and n.value else None
for name, value in {'ProductName': 'Luma', 'CompanyName': 'HenkDz', 'FileVersion': want, 'ProductVersion': want, 'OriginalFilename': path.name}.items():
    if detail(name) != value: bad.append(f'{name} is {detail(name)!r}, not {value!r}')
# Paths, the account and mail addresses of whoever built it, as bytes and as UTF-16 at either offset.
plain = [data.decode('latin1'), data.decode('utf-16le', 'replace'), data[1:].decode('utf-16le', 'replace')]
secrets = {str(here.resolve()), str(here.resolve()).replace('\\', '/'), str(Path.home()), str(Path.home()).replace('\\', '/'), os.environ.get('USERNAME', ''), os.environ.get('COMPUTERNAME', '')}
for s in plain:
    for word in secrets:
        if len(word) > 3 and word.lower() in s.lower(): bad.append('holds a path or name of this PC')
    if re.search(r'(?i)[a-z]:[\\/]users[\\/]+\w', s): bad.append('holds a user folder path')
    if re.search(r'(?i)\b[\w.+-]{2,}@[\w-]{2,}\.(com|org|net|io|dev)\b', s): bad.append('holds a mail address')
    if re.search(r'(?i)\w\.pdb\b', s): bad.append('names a debug file')
# The test options of the updater must not be in here, and it must know no addresses but GitHub's. The test program next to it
# shows that this search finds them when they are there.
MARKS = ['--rig', '--answers', '--find-check', '--refresh-check', 'X-Test-Host', '127.0.0.1', 'LumaRig']
both = plain[0] + plain[1] + plain[2]
for mark in MARKS:
    if mark in both: bad.append(f'has the test option {mark}')
if len(sys.argv) > 2:
    other = Path(sys.argv[2]).read_bytes()
    text_ = other.decode('latin1') + other.decode('utf-16le', 'replace') + other[1:].decode('utf-16le', 'replace')
    for mark in MARKS:
        if mark not in text_: bad.append(f'cannot be checked: {sys.argv[2]} should have {mark}')
hosts = set(re.findall(r'(?i)https?://[^\s"\'<>\0/]*', both)) - {'https://'}
if hosts != {'https://api.github.com', 'https://github.com', 'http://schemas.microsoft.com'}: bad.append(f'knows the addresses {sorted(hosts)}')
if bad:
    sys.exit('\n'.join(f'{path.name} {b}' for b in dict.fromkeys(bad)))
print(f'OK {path.name} {want}, {len(data):,} bytes, needs only Windows: {", ".join(sorted(d for d in dlls if not d.startswith("api-ms")))} and the Universal CRT')
