"""Tests the updater from end to end with made-up releases from a server on this PC. Run after build.ps1.

LumaBench.exe is copied and stamped as version 1.0.0 (installed) and 1.1.0 (released). These copies check every address as
the published program does, but their last step leads to 127.0.0.1. All windows open on a desktop of their own that nobody
sees. Everything happens in one new folder under out, which is removed at the end. Names after the command run only those cases."""
import ctypes, hashlib, json, os, shutil, ssl, subprocess, sys, tempfile, threading, time, uuid
from concurrent.futures import ThreadPoolExecutor
from ctypes import wintypes as w
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
here = Path(__file__).resolve().parent
k = ctypes.WinDLL('kernel32', use_last_error=True)
no_journal = bool(os.environ.get('LUMA_TEST_NO_JOURNAL'))

def own_desktop():
    """Runs this script again on a new desktop. What it starts stays there."""
    import msvcrt
    class SI(ctypes.Structure): _fields_ = [('cb', w.DWORD), ('r', w.LPWSTR), ('desktop', w.LPWSTR), ('t', w.LPWSTR), ('x', w.DWORD * 7), ('flags', w.DWORD), ('show', w.WORD), ('n', w.WORD), ('p', w.LPVOID), ('std', w.HANDLE * 3)]
    class PI(ctypes.Structure): _fields_ = [('p', w.HANDLE), ('t', w.HANDLE), ('a', w.DWORD), ('b', w.DWORD)]
    u = ctypes.WinDLL('user32')
    u.CreateDesktopW.restype = w.HANDLE
    name = f'LumaTest{os.getpid()}'
    assert u.CreateDesktopW(name, None, None, 0, 0x10000000, None)
    si, pi = SI(), PI()
    si.cb, si.desktop, si.flags = ctypes.sizeof(si), name, 0x100
    for i, f in enumerate((sys.stdin, sys.stdout, sys.stderr)):
        try:
            si.std[i] = msvcrt.get_osfhandle(f.fileno())
            os.set_handle_inheritable(si.std[i], True)
        except (OSError, ValueError, AttributeError): pass
    line = subprocess.list2cmdline([sys.executable, '-u', __file__, '--here', *sys.argv[1:]])
    if not k.CreateProcessW(None, ctypes.create_unicode_buffer(line), None, None, True, 0, None, None, ctypes.byref(si), ctypes.byref(pi)):
        raise ctypes.WinError(ctypes.get_last_error())
    k.WaitForSingleObject(pi.p, 0xffffffff)
    code = w.DWORD()
    k.GetExitCodeProcess(pi.p, ctypes.byref(code))
    sys.exit(code.value)
if __name__ == '__main__' and '--here' not in sys.argv: own_desktop()

OFFLINE, TIMEOUT, UNSAFE, LIMIT, SERVER, NORELEASE, ANSWER, FILES, CANCELLED, SPACE, FOLDER, CUT, SUM, VERIFY, START, TWO, SETTINGS = range(1, 18)
LOOK, UPDATE, CANCEL, SKIP, WATCH, CLOSE, NO, IDLE, REFUSE = range(1, 10)
only = [a for a in sys.argv[1:] if not a.startswith('--')]
bed = here / 'out' / f'update-test-{uuid.uuid4().hex[:8]}'
bed.mkdir(parents=True)
sha = lambda b: hashlib.sha256(b).hexdigest()

def stamped(name, version):
    path = bed / name
    data = bytearray((here / 'LumaBench.exe').read_bytes())
    data[int.from_bytes(data[60:64], 'little') + 24 + 68] = 2 # A window program.
    path.write_bytes(data)
    subprocess.run([sys.executable, here / 'brand.py', '--as', version, path], check=True)
    return path.read_bytes()
old, new, odd = stamped('old.exe', '1.0.0'), stamped('new.exe', '1.1.0'), stamped('odd.exe', '1.1.1')
stranger = new.replace('ProductName\0\0Luma\0'.encode('utf-16le'), 'ProductName\0\0Lumo\0'.encode('utf-16le'))
assert stranger != new

STORE = 'https://release-assets.githubusercontent.com'
class Release:
    """One made-up release and what is wrong with it."""
    def __init__(self, version='1.1.0', program=new, digest=None, sums=None, edit=None, raw=None, status=200, headers=None, moves=None, api_moves=None, sends=None, slow=0, stall=False, chunked=False, tls=False):
        self.__dict__.update(locals())
        self.seen = []
        self.sums = sums or sha(program) + '  Luma.exe\n'
        asset = lambda name, size, digest: {'name': name, 'state': 'uploaded', 'size': size, 'digest': 'sha256:' + digest, 'browser_download_url': 'https://evil.example/' + name}
        self.answer = {'url': 'https://evil.example/', 'tag_name': 'v' + version, 'draft': False, 'prerelease': False, 'name': 'Luma', 'assets': [
            asset('LICENSES.txt', 5, sha(b'x')), asset('Luma.exe', len(program), digest or sha(program)), asset('Luma.exe.sha256', len(self.sums), sha(self.sums.encode()))],
            'body': '## New\n- Something **made up**.'}
        if edit: edit(self.answer)
        release = self
        class Handler(BaseHTTPRequestHandler):
            protocol_version = 'HTTP/1.1'
            def log_message(self, *a): pass
            def do_GET(self):
                try: self.reply()
                except OSError: pass # The other side went away, as it should in some cases.
            def reply(self):
                host = self.headers['X-Test-Host']
                release.seen.append((host, self.path, {n.lower(): v for n, v in self.headers.items()}))
                if host == 'api.github.com':
                    if release.api_moves: return self.move(release.api_moves)
                    if release.stall: time.sleep(8)
                    body = release.raw if release.raw is not None else json.dumps(release.answer).encode()
                    return self.send(release.status, body, release.headers or {})
                if host == 'github.com': return self.move(release.moves or STORE + self.path + '?sig=a%2Fb&x=' + 'y' * 900)
                if release.moves and 'loop' in release.moves: return self.move(release.moves)
                if self.path.split('?')[0].endswith('.sha256'): return self.send(200, release.sums.encode(), {})
                self.send(200, release.program, {}, release.sends)
            def move(self, to):
                self.send(302, b'', {'Location': to})
            def send(self, status, body, headers, part=None):
                self.send_response(status)
                for n, v in headers.items(): self.send_header(n, v)
                if release.chunked: self.send_header('Connection', 'close')
                else: self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                body = body if part is None else body[:part]
                step = 16384 if release.slow else 1 << 20
                for i in range(0, len(body), step):
                    self.wfile.write(body[i:i + step])
                    if release.slow: time.sleep(release.slow)
                if part is not None or release.chunked: self.close_connection = True
        self.server = ThreadingHTTPServer(('127.0.0.1', 0), Handler)
        self.server.daemon_threads = True
        self.server.handle_error = lambda *a: None
        self.port = self.server.server_address[1]
        if tls:
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.load_cert_chain(*untrusted())
            self.server.socket = context.wrap_socket(self.server.socket, server_side=True)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
def untrusted():
    """A certificate that nobody trusts, made for this run and thrown away with the folder."""
    pem, key = bed / 'cert.pem', bed / 'key.pem'
    script = f"""$k=[Security.Cryptography.RSA]::Create(2048)
$r=[Security.Cryptography.X509Certificates.CertificateRequest]::new('CN=127.0.0.1',$k,[Security.Cryptography.HashAlgorithmName]::SHA256,[Security.Cryptography.RSASignaturePadding]::Pkcs1)
$c=$r.CreateSelfSigned([DateTimeOffset]::Now.AddDays(-1),[DateTimeOffset]::Now.AddDays(1))
Set-Content '{pem}' $c.ExportCertificatePem(); Set-Content '{key}' $k.ExportPkcs8PrivateKeyPem()"""
    subprocess.run(['pwsh', '-NoProfile', '-Command', script], check=True)
    return pem, key

class Home:
    """A folder with an installed Luma, its settings, a neighbour that must stay and a small tree to scan."""
    def __init__(self, case, release, exe='Luma.exe', choice=None, save='save=0\r\n', folder='app'):
        self.release, self.root = release, bed / case
        self.app, self.data, self.tree = self.root / folder, self.root / 'data', self.root / 'tree 文件'
        for d in (self.data, self.tree / 'inner'): d.mkdir(parents=True)
        os.makedirs(long(self.app))
        (self.tree / 'inner' / 'photo.jpg').write_bytes(b'x' * 5000)
        self.exe = self.app / exe
        for name, data in ((exe, old), ('Luma-update-notes.txt', b'mine'), ('Luma-update-00112233445566zz.exe', b'mine too')):
            with open(long(self.app / name), 'wb') as f: f.write(data)
        self.names = self.files()
        if save: (self.data / 'settings.txt').write_bytes(save.encode())
        if choice is not None: (self.data / 'update.txt').write_bytes(choice.encode())
    def files(self): return sorted(os.listdir(long(self.app)))
    def start(self, act, *more, **rig):
        rig = {'port': self.release.port, 'hidden': 1, 'quick': 1, 'act': act, **rig}
        args = ['--data', str(self.data), '--rig', ','.join(f'{a}={b}' for a, b in rig.items()), *map(str, more)]
        return subprocess.Popen([self.exe.name, *args], executable=long(self.exe) if len(str(self.exe)) > 250 else str(self.exe), cwd=self.root)
    def run(self, act, *more, **rig):
        p = self.start(act, *more, **rig)
        try: self.code = p.wait(30)
        except subprocess.TimeoutExpired:
            p.kill()
            raise AssertionError('did not end: ' + self.log())
        return self
    def log(self):
        try: return (self.data / 'rig.log').read_text('utf-8')
        except FileNotFoundError: return ''
    def wait(self, words, seconds=25):
        end = time.time() + seconds
        while words not in self.log():
            assert time.time() < end, f'never said {words!r}: {self.log()!r}'
            time.sleep(.05)
        time.sleep(.1)
        return self
    def read(self): # The updater holds the file for a moment while it swaps, and so does a program that just ended.
        for i in range(100):
            try:
                with open(long(self.exe), 'rb') as f: return f.read()
            except PermissionError: time.sleep(.05)
        raise AssertionError('Luma.exe stays locked')
    def now(self):
        """Which version Luma.exe is. It must always be one of the two, whole."""
        data = self.read()
        assert data in (old, self.release.program), 'Luma.exe is neither the old nor the new version'
        return 'old' if data == old else 'new'
    def clean(self):
        for i in range(60):
            if self.files() == self.names and not (self.data / 'update-file.txt').exists(): return
            time.sleep(.05)
        raise AssertionError(f'left behind: {self.files()} {os.listdir(self.data)}')
def long(p): return '\\\\?\\' + str(p)

cases = {}
def case(f):
    cases[f.__name__] = f
    return f
def looks(name, want, **how):
    def f():
        r = Release(**how)
        h = Home(name, r).run(LOOK, timeout=3 if how.get('stall') else 0)
        assert h.log() == want, h.log()
        assert len(r.seen) == 1 and not (h.data / 'update.txt').exists()
        assert h.now() == 'old'; h.clean()
    cases[name] = f
def fails(name, why, asked=None, rig={}, act=UPDATE, **how):
    def f():
        r = Release(**how)
        h = Home(name, r).run(act, **rig)
        assert h.log().endswith(f'failed {why}\n') and 'offer' in h.log(), h.log()
        assert h.now() == 'old'; h.clean()
        if asked: assert len(r.seen) == asked, r.seen
    cases[name] = f
def put(path, value):
    def f(a):
        for p in path[:-1]: a = a[p]
        a[path[-1]] = value
    return f
offer = f'offer 1.1.0 {len(new)}\n'
looks('newer', offer)
looks('same', 'current\n', version='1.0.0')
looks('older', 'current\n', version='0.99.99')
looks('draft', f'failed {NORELEASE}\n', edit=put(['draft'], True))
looks('prerelease', f'failed {NORELEASE}\n', edit=put(['prerelease'], True))
looks('odd_version', f'failed {ANSWER}\n', edit=put(['tag_name'], 'v1.1.0-rc1'))
looks('malformed', f'failed {ANSWER}\n', raw=b'{"tag_name":"v1.1.0"')
looks('web_page', f'failed {ANSWER}\n', raw=b'<html>Please sign in to the network</html>')
looks('oversized', f'failed {ANSWER}\n', raw=b' ' * (2 << 20))
looks('oversized_unsaid', f'failed {ANSWER}\n', raw=b' ' * (2 << 20), chunked=True)
looks('missing_file', f'failed {FILES}\n', edit=lambda a: a['assets'].pop(2))
looks('misnamed_file', f'failed {FILES}\n', edit=put(['assets', 1, 'name'], 'Luma-1.1.0.exe'))
looks('answer_moves', f'failed {UNSAFE}\n', api_moves='https://api.github.com/repositories/1/releases/latest')
looks('no_release', f'failed {NORELEASE}\n', status=404)
looks('rate_limit', f'failed {LIMIT}\n', status=403, headers={'X-RateLimit-Remaining': '0'})
looks('too_many', f'failed {LIMIT}\n', status=429)
looks('server_error', f'failed {SERVER}\n', status=503)
looks('timeout', f'failed {TIMEOUT}\n', stall=True)
fails('wrong_checksum', SUM, asked=3, sums='0' * 64 + '  Luma.exe\n')
fails('wrong_digest', SUM, asked=3, digest='1' * 64)
fails('checksum_for_other_name', SUM, asked=3, sums=sha(new) + '  Other.exe\n')
fails('changed_file', SUM, sums=sha(new) + '  Luma.exe\n', digest=sha(new), program=new[:-1] + b'!')
fails('longer_file', SUM, program=new + b'more', edit=put(['assets', 1, 'size'], len(new)))
fails('truncated', CUT, sends=400000)
fails('truncated_unsaid', CUT, sends=400000, chunked=True)
fails('other_host', UNSAFE, asked=2, moves='https://evil.example/Luma.exe')
fails('http_downgrade', UNSAFE, asked=2, moves='http://release-assets.githubusercontent.com/Luma.exe')
fails('redirect_loop', UNSAFE, asked=5, moves=STORE + '/loop')
fails('wrong_version', VERIFY, program=odd)
fails('other_product', VERIFY, program=stranger)
fails('not_a_program', VERIFY, program=b'MZ' + b'\0' * 300000)
fails('full_disk', SPACE, rig={'full': 1})
fails('cancel', CANCELLED, act=CANCEL, slow=.03)
fails('new_one_crashes', START, rig={'stop': 10})
fails('new_one_hangs', START, rig={'stop': 20, 'timeout': 4})

@case
def two_digits():
    """0.10.0 is newer than 0.9.1, although it comes first in the alphabet, and not the other way round."""
    for i, (mine, theirs) in enumerate((('0.9.1', '0.10.0'), ('0.10.0', '0.9.1'))):
        h = Home(f'two_digits_{i}', Release(version=theirs))
        h.exe.write_bytes(stamped(f'digits-{i}.exe', mine))
        h.run(LOOK)
        assert h.log() == ('current\n' if i else f'offer 0.10.0 {len(new)}\n'), h.log()
@case
def offline():
    r = Release()
    r.server.shutdown(); r.server.server_close()
    h = Home('offline', r).run(LOOK)
    assert h.log() == f'failed {OFFLINE}\n', h.log()
@case
def untrusted_certificate():
    r = Release(tls=True)
    h = Home('untrusted_certificate', r).run(LOOK, tls=1)
    assert h.log() == f'failed {UNSAFE}\n' and not r.seen, h.log()
@case
def no_write_access():
    h = Home('no_write_access', Release())
    me = f"{os.environ['USERDOMAIN']}\\{os.environ['USERNAME']}"
    subprocess.run(['icacls', h.app, '/deny', f'{me}:(WD,AD,DC)'], check=True, capture_output=True)
    subprocess.run(['icacls', h.exe, '/deny', f'{me}:(DE)'], check=True, capture_output=True)
    try: h.run(UPDATE)
    finally:
        subprocess.run(['icacls', h.exe, '/reset'], check=True, capture_output=True)
        subprocess.run(['icacls', h.app, '/reset'], check=True, capture_output=True)
    assert h.log().endswith(f'failed {FOLDER}\n') and len(h.release.seen) == 1, h.log()
    assert h.now() == 'old'; h.clean()
@case
def closing():
    h = Home('closing', Release(slow=.03)).run(CLOSE)
    ms = int(h.log().split('closed in ')[1].split()[0])
    assert ms < 1500 and h.now() == 'old', ms
    h.clean()
@case
def skipping():
    r = Release()
    h = Home('skipping', r, choice='check=1\r\nlast=0\r\n').run(SKIP)
    assert 'skipped 1.1.0 state=0' in h.log(), h.log()
    # Skipping keeps the choice. A day later the same version stays quiet, a newer one does not.
    text = (h.data / 'update.txt').read_text()
    assert 'check=1' in text and 'skip=1.1.0' in text, text
    (h.data / 'update.txt').write_bytes(b'check=1\r\nskip=1.1.0\r\n')
    n = len(r.seen)
    h.run(WATCH)
    assert h.log().endswith('watched state=0 library=1 question=0\n') and len(r.seen) == n + 1, h.log()
    (h.data / 'update.txt').write_bytes(b'check=1\r\nskip=1.0.5\r\n')
    h.run(WATCH)
    assert 'watched state=3' in h.log(), h.log()
def quiet(name, choice, asked, words, before=None, **more):
    def f():
        r = Release()
        h = Home(name, r, choice=choice, **more)
        if before: before(h)
        h.run(WATCH, h.tree)
        assert h.log().endswith(words + '\n') and len(r.seen) == asked, (h.log(), r.seen)
        return h
    cases[name] = f
    return f
quiet('answer_no', 'check=0\r\n', 0, 'watched state=0 library=0 question=0')
quiet('not_answered', None, 0, 'watched state=0 library=0 question=1')
quiet('saved_scans_first', None, 0, 'watched state=0 library=0 question=0', save=None)
quiet('damaged_choice', 'check=1', 0, 'watched state=0 library=0 question=0')
quiet('choice_not_writable', 'check=1\r\n', 0, 'watched state=0 library=0 question=0', before=lambda h: os.chmod(h.data / 'update.txt', 0o444))
once = quiet('answer_yes', 'check=1\r\n', 1, 'watched state=3 library=1 question=0')
@case
def answer_yes():
    h = once()
    h.run(WATCH) # Again within a day.
    assert len(h.release.seen) == 1 and h.log().endswith('state=0 library=0 question=0\n'), h.log()

def updates(h, root='-', view=0, rig={}, save=0, extra=''):
    h.run(UPDATE, *([root] if root != '-' else []), **rig).wait('homeless=')
    assert h.log() == offer + extra + f'new 1.1.0 view={view} root={root} homeless=0 keep={save}\n', h.log()
    assert h.now() == 'new'; h.clean()
    expected = [('api.github.com', '/repos/HenkDz/luma/releases/latest')] + [(host, f'/HenkDz/luma/releases/download/v1.1.0/{f}') for f in ('Luma.exe.sha256', 'Luma.exe') for host in ('github.com', 'release-assets.githubusercontent.com')]
    assert [(a, b.split('?')[0]) for a, b, c in h.release.seen] == expected, h.release.seen
    for host, path, headers in h.release.seen: # Nothing that tells one PC from another.
        want = {'connection': 'Keep-Alive', 'user-agent': 'Luma', 'host': f'127.0.0.1:{h.release.port}', 'x-test-host': host, 'accept': 'application/vnd.github+json' if 'api' in host else 'application/octet-stream'}
        if 'api' in host: want['x-github-api-version'] = '2022-11-28'
        assert headers == want, headers
@case
def update():
    h = Home('update', Release())
    updates(h)
    h.run(IDLE)
    assert 'watched' in h.log()
@case
def update_lock_busy():
    """Luma takes the update lock for a moment of its own after a start. An update asked for right then waits for it."""
    h = Home('update_lock_busy', Release())
    k.CreateMutexW.restype = w.HANDLE
    lock = w.HANDLE(k.CreateMutexW(None, True, f'Local\\Luma-update-{h.release.port}'))
    p = h.start(UPDATE)
    try:
        h.wait('offer 1.1.0')
        time.sleep(.4)
    finally:
        k.ReleaseMutex(lock); k.CloseHandle(lock)
    h.wait('homeless=0')
    assert h.now() == 'new' and p.wait(30) == 0
@case
def update_with_folder():
    h = Home('update_with_folder', Release()); updates(h, h.tree)
@case
def update_in_list():
    h = Home('update_in_list', Release())
    h.run(UPDATE, '--list', h.tree).wait('homeless=0')
    assert f'view=2 root={h.tree} ' in h.log() and h.now() == 'new', h.log()
@case
def update_with_saved_scan():
    h = Home('update_with_saved_scan', Release(), save='save=1\r\n'); updates(h, h.tree, save=1)
    assert list((h.data / 'Scans').glob('*.luma')) and (h.data / 'settings.txt').read_text() == 'save=1\n'
@case
def update_in_changes(): # With two saved scans, so that there is a history to reopen.
    h = Home('update_in_changes', Release(), save='save=1\r\n')
    h.run(WATCH, h.tree); (h.data / 'rig.log').unlink()
    updates(h, h.tree, save=1, view=3, rig={'view': 3}, extra='bars 2\n')
@case
def renamed():
    updates(Home('renamed', Release(), exe='Диск 文件 é & %TEMP% (2).exe'))
@case
def long_path():
    updates(Home('long_path', Release(), folder='\\'.join(['long 文件 ' + 'x' * 60] * 5)))
@case
def read_only():
    h = Home('read_only', Release())
    os.chmod(h.exe, 0o444)
    updates(h)
    assert not os.access(h.exe, os.W_OK)
    os.chmod(h.exe, 0o666)
@case
def second_window():
    h = Home('second_window', Release())
    other = h.start(NO)
    time.sleep(1)
    p = h.start(UPDATE)
    h.wait('waits for the other Luma window')
    time.sleep(.5)
    assert h.now() == 'old' and p.poll() is None
    other.kill(); other.wait()
    h.wait('homeless=0'); p.wait(10)
    assert h.now() == 'new'; h.clean()
@case
def blocked_at_the_end():
    """Something holds Luma.exe just when the new version wants its place. It runs on, and moves in later."""
    h = Home('blocked_at_the_end', Release())
    k.CreateFileW.restype = w.HANDLE
    hold = k.CreateFileW(str(h.exe), 0x80000000, 1, None, 3, 0, None) # Read, and only reading allowed to others.
    p = h.start(UPDATE)
    try: h.wait('homeless=1')
    finally: k.CloseHandle(w.HANDLE(hold))
    for i in range(100):
        if h.now() == 'new': break
        time.sleep(.1)
    assert h.now() == 'new'; h.clean()
    subprocess.run(['taskkill', '/f', '/pid', str(find(h.exe))], check=True, capture_output=True)
def find(exe, same=lambda path, exe: path == exe):
    k.OpenProcess.restype = w.HANDLE
    pids, used = (w.DWORD * 4096)(), w.DWORD()
    ctypes.WinDLL('psapi').EnumProcesses(pids, ctypes.sizeof(pids), ctypes.byref(used))
    for pid in pids[:used.value // 4]:
        p = k.OpenProcess(0x1000, False, pid)
        if p:
            s, n = ctypes.create_unicode_buffer(2000), w.DWORD(2000)
            ok = k.QueryFullProcessImageNameW(w.HANDLE(p), 0, s, ctypes.byref(n))
            k.CloseHandle(w.HANDLE(p))
            if ok and same(s.value.lower(), str(exe).lower()): return pid
def ended(folder):
    """Waits until nothing that started in this folder runs any more, so what is there now stays."""
    for i in range(300):
        if not find(folder, lambda path, folder: path.startswith(folder + '\\')): return
        time.sleep(.1)
    raise AssertionError('something still runs')
def stops(n, want):
    """The power goes at step n. Luma.exe must work, and its next start tidies up."""
    def f():
        h = Home(f'stop_{n}', Release()).run(UPDATE, stop=n)
        ended(h.app) # The other of the two may go on alone.
        assert h.now() == want, h.now()
        assert ('homeless=0' in h.log()) == (n == 7), h.log()
        h.run(IDLE)
        assert 'watched' in h.log() and h.now() == want, h.log()
        h.clean()
    cases[f'stop_{n}'] = f
# 6: the old version dies before the new one has looked at who started it. The new one then does not take over.
# 7: it dies right after that. The new one is checked, and finishes the update alone.
for n in (1, 2, 3, 4, 5, 6, 11, 12): stops(n, 'old')
for n in (7, 13): stops(n, 'new')
@case
def published():
    """The real Luma.exe knows none of the options above and makes no connection when the answer is no."""
    r = Release()
    h = Home('published', r, choice='check=0\r\n')
    location = [] if no_journal else [str(h.tree)]
    p = subprocess.Popen([here / 'Luma.exe', '--data', str(h.data), '--rig', f'port={r.port},quick=1,act=1', *location])
    try:
        time.sleep(4)
        assert p.poll() is None and not r.seen and not (h.data / 'rig.log').exists()
        mods, used = (w.HMODULE * 1024)(), w.DWORD()
        psapi = ctypes.WinDLL('psapi')
        handle = k.OpenProcess(0x410, False, p.pid)
        assert psapi.EnumProcessModulesEx(w.HANDLE(handle), mods, ctypes.sizeof(mods), ctypes.byref(used), 3)
        names = []
        for m in mods[:used.value // 8]:
            s = ctypes.create_unicode_buffer(600)
            psapi.GetModuleBaseNameW(w.HANDLE(handle), w.HMODULE(m), s, 600)
            names.append(s.value.lower())
        assert 'user32.dll' in names and not {'winhttp.dll', 'wininet.dll'} & set(names), names
        tcp = subprocess.run(['netstat', '-ano'], capture_output=True, text=True).stdout
        assert not [l for l in tcp.splitlines() if l.split()[-1:] == [str(p.pid)]]
    finally: p.kill()
@case
def refused():
    r = Release()
    h = Home('refused', r)
    h.run(REFUSE, h.tree)
    assert h.log() == 'refused choice=0 library=0\n' + offer and len(r.seen) == 1, h.log()
    h.run(WATCH, h.tree) # It is not asked again.
    assert h.log().endswith('watched state=0 library=0 question=0\n') and len(r.seen) == 1, h.log()
@case
def packaged():
    """The files that a release will hold, installed by the updater. Here the new version is the real program."""
    dist = here / 'dist'
    use = dist if (dist / 'Luma.exe').exists() and '--dist' in sys.argv else here
    program = (use / 'Luma.exe').read_bytes()
    sums = (dist / 'Luma.exe.sha256').read_bytes().decode() if use == dist else None
    version = __import__('re').search(r'version: "([\d.]+)"', (here / 'package.blood').read_text('utf-8'))[1]
    r = Release(version=version, program=program, sums=sums)
    h = Home('packaged', r)
    installed = stamped('packaged-old.exe', '0.0.1')
    h.exe.write_bytes(installed)
    # The release executable ignores test flags. A blank start never queries a volume journal.
    location = [] if no_journal else [h.tree]
    p = h.start(UPDATE, *location, plain=1)
    assert p.wait(30) == 0
    for i in range(100):
        if h.read() == program: break
        time.sleep(.1)
    pid = find(h.exe)
    try: assert pid and h.read() == program, h.log()
    finally:
        if pid: subprocess.run(['taskkill', '/f', '/pid', str(pid)], check=True, capture_output=True)
    h.clean()
@case
def answers():
    d = bed / 'answers'; d.mkdir()
    r = subprocess.run([here / 'LumaBench.exe', '--answers', d], capture_output=True, text=True, timeout=60)
    assert r.returncode == 0, r.stdout[-600:]
    return r.stdout.strip()

def one(name):
    t = time.time()
    try: note = cases[name]() if name in ('answers',) else (cases[name](), '')[1]
    except Exception as e: return name, f'{type(e).__name__}: {e}'[:900], time.time() - t, ''
    return name, None, time.time() - t, note
def main():
    sys.stdout.reconfigure(errors='backslashreplace')
    todo = only or list(cases)
    t, bad = time.time(), 0
    k.OpenProcess.restype = w.HANDLE
    with ThreadPoolExecutor(8) as pool:
        for name, wrong, took, note in pool.map(one, todo):
            if wrong: print(f'FAILED {name}: {wrong}')
            if note: print(note)
            if took > 12: print(f'{name} took {took:.0f} s')
            bad += wrong is not None
    for i in range(40):
        try: shutil.rmtree(long(bed), onexc=lambda f, p, e: (os.chmod(p, 0o666), f(p)))
        except OSError: time.sleep(.25)
        else: break
    else: print(f'could not remove {bed.name}')
    if bad: sys.exit(f'{bad} of {len(todo)} updater tests failed')
    print(f'OK {len(todo)} updater tests in {time.time() - t:.0f} s: answers, addresses, damaged files, interruptions, the choice, and full updates')
if __name__ == '__main__': main()
