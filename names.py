# What does Windows do with one of two names of a program that runs, or of a file that is open? Prints the error codes.
import ctypes, os, shutil, subprocess, tempfile, time
top = tempfile.mkdtemp(); os.chdir(top)
def tried(f, *a):
    try: f(*a); return 'works'
    except OSError as e: return str(e.winerror)
def posix_delete(p):   # what Go, Python 3.12 and Rust try first
    k = ctypes.windll.kernel32; k.CreateFileW.restype = ctypes.c_void_p
    h = k.CreateFileW(p, 0x10000, 7, None, 3, 0x200000, None)
    if h in (None, ctypes.c_void_p(-1).value): raise ctypes.WinError(k.GetLastError())
    flags = ctypes.c_ulong(0x13)   # delete, POSIX semantics, ignore the read-only attribute
    ok = k.SetFileInformationByHandle(ctypes.c_void_p(h), 21, ctypes.byref(flags), 4); e = k.GetLastError()
    k.CloseHandle(ctypes.c_void_p(h))
    if not ok: raise ctypes.WinError(e)
def case(kind, which, names):
    out = []
    for call in ('delete', 'posix delete', 'rename', 'replace'):
        d = tempfile.mkdtemp(dir=top); a = os.path.join(d, 'a.exe'); b = os.path.join(d, 'b.exe')
        shutil.copy(r'C:\Windows\System32\ping.exe', a)
        if names == 2: os.link(a, b)
        if kind == 'runs': q = subprocess.Popen([a, '-n', '30', '127.0.0.1'], stdout=subprocess.DEVNULL); time.sleep(.5)
        else: f = open(a, 'rb')
        p = a if which == 'used' else b; new = os.path.join(d, 'new'); open(new, 'w').close()
        out.append(call + ' ' + (tried(os.remove, p) if call == 'delete' else tried(posix_delete, p) if call == 'posix delete' else tried(os.rename, p, p + '2') if call == 'rename' else tried(os.replace, new, p)))
        if kind == 'runs': q.kill(); q.wait()
        else: f.close()
    print(f'{kind}, {names} name(s), the {which} one:'.ljust(40), ' | '.join(out), flush=True)
for kind in ('runs', 'open'):
    case(kind, 'used', 1); case(kind, 'used', 2); case(kind, 'other', 2)
