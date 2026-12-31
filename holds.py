# Which calls does Windows refuse for a file that is mapped but closed, for a program that runs, and for a folder
# that is the current one of a program? Prints the error codes.
import ctypes, mmap, os, shutil, subprocess, sys, tempfile, time
top = tempfile.mkdtemp(); os.chdir(top)
def tried(f, *a):
    try: f(*a); return 'works'
    except OSError as e: return str(e.winerror)
def row(name, make):
    out = []
    for call in ('delete', 'rename', 'replace', 'folder'):
        d = os.path.join(top, name.replace(' ', '-') + call); os.mkdir(d)
        p, end = make(d)
        other = os.path.join(d, 'other'); open(other, 'w').close()
        out.append(call + ' ' + (tried(os.remove, p) if call == 'delete' else tried(os.rename, p, p + '2') if call == 'rename' else tried(os.replace, other, p) if call == 'replace' else tried(os.rename, d, d + '2')))
        end()
    print(f'{name:34}', ' | '.join(out), flush=True)
def nothing(d):
    p = os.path.join(d, 'f'); open(p, 'wb').write(b'x' * 9000); return p, lambda: None
def opened(d):
    p, _ = nothing(d); f = open(p, 'rb'); return p, f.close
def mapped(access, size=0):
    def make(d):
        p, _ = nothing(d); f = open(p, 'r+b'); m = mmap.mmap(f.fileno(), size, access=access); f.close(); return p, m.close
    return make
def raw(writes, share=7):   # without the second handle that Python's mmap keeps
    def make(d):
        p, _ = nothing(d); k = ctypes.windll.kernel32
        for f in (k.CreateFileW, k.CreateFileMappingW, k.MapViewOfFile): f.restype = ctypes.c_void_p
        h = k.CreateFileW(p, 0xC0000000 if writes else 0x80000000, share, None, 3, 0, None)
        m = k.CreateFileMappingW(ctypes.c_void_p(h), None, 4 if writes else 2, 0, 0, None)
        v = k.MapViewOfFile(ctypes.c_void_p(m), 2 if writes else 4, 0, 0, ctypes.c_size_t(0))
        k.CloseHandle(ctypes.c_void_p(m)); k.CloseHandle(ctypes.c_void_p(h)); assert v
        ctypes.string_at(v, 1)
        return p, lambda: k.UnmapViewOfFile(ctypes.c_void_p(v))
    return make
def running(d):
    p = os.path.join(d, 'f.exe'); shutil.copy(r'C:\Windows\System32\timeout.exe', p); shutil.copy(r'C:\Windows\System32\ping.exe', p)
    q = subprocess.Popen([p, '-n', '30', '127.0.0.1'], stdout=subprocess.DEVNULL); time.sleep(.5); return p, lambda: (q.kill(), q.wait())
def library(d):
    p = os.path.join(d, 'f.dll'); shutil.copy(r'C:\Windows\System32\version.dll', p); h = ctypes.WinDLL(p)
    def end(): ctypes.windll.kernel32.FreeLibrary(ctypes.c_void_p(h._handle))
    return p, end
row('nothing', nothing); row('open', opened); row('mapped to read, closed', mapped(mmap.ACCESS_READ)); row('mapped to write, closed', mapped(mmap.ACCESS_WRITE)); row('view only, read', raw(False)); row('view only, write', raw(True)); row('running program', running); row('loaded library', library)
for who in ('itself', 'a child'):
    out = []
    for call in ('rmdir', 'rename', 'rename the folder above'):
        up = os.path.join(top, 'cwd-' + who.replace(' ', '') + call.replace(' ', '')); d = os.path.join(up, 'in'); os.makedirs(d); q = None
        if who == 'itself': os.chdir(d)
        else: q = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(30)'], cwd=d); time.sleep(.5)
        out.append(call + ' ' + (tried(os.rmdir, d) if call == 'rmdir' else tried(os.rename, d, d + '2') if call == 'rename' else tried(os.rename, up, up + '2')))
        os.chdir(top)
        if q: q.kill(); q.wait()
    print(f'{"current folder of " + who:34}', ' | '.join(out), flush=True)
