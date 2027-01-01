#!/bin/bash
# Runs the real program on Linux. linux_tests.sh <rsheldfile>. Needs python3, and tries go and node if they are there.
tool=$(realpath "$1"); work=$(mktemp -d); cd "$work" || exit 2
bad=0
expect() {   # name, exit code, pattern that has to be there, pattern that must not
    local code=$last
    if [ "$code" != "$2" ] || ! grep -qE "$3" out.txt || { [ -n "$4" ] && grep -qE "$4" out.txt; }; then echo "FAILED: $1 (exit $code)"; cat out.txt; bad=1; else echo "ok: $1"; fi
}
open() { "$tool" open "$@" >out.txt 2>&1 </dev/null; last=$?; }

cat >a.py <<'P'
import os, subprocess, tempfile, sqlite3
f = open('left', 'w'); os.unlink('left'); f.close()
f = open('moved', 'w'); os.rename('moved', 'moved2'); f.close()
f = open('moved2'); open('new', 'w').close(); os.replace('new', 'moved2'); f.close()
os.mkdir('dir'); f = open('dir/in', 'w'); os.rename('dir', 'dir2'); f.close()
f = open('by-rm', 'w'); subprocess.run(['rm', 'by-rm']); f.close()
P
cat >good.py <<'P'
import os, tempfile, sqlite3, multiprocessing
open('x', 'w').close(); os.rename('x', 'y'); os.unlink('y')
with tempfile.TemporaryDirectory() as d:
    c = sqlite3.connect(d + '/a.db'); c.execute('pragma journal_mode=wal'); c.execute('create table t(x)'); c.commit(); c.close()
with tempfile.NamedTemporaryFile() as f: f.write(b'x')
q = multiprocessing.Queue(); q.put(1); q.get()
P
open -- python3 a.py
expect "five calls on open files" 1 'STILL IN USE \(5\)' 'depends on'
for p in '/left$' '/moved$' '/moved2$' '/dir/in$' '/by-rm$' 'error 32 on Windows' 'error 5 on Windows' 'call by .*/rm \(c\)'; do last=1; expect "  $p" 1 "$p"; done
[ -e left ] || [ ! -e moved2 ] || [ ! -e dir2/in ] || [ -e by-rm ] && { echo "FAILED: a call did not go through"; bad=1; }
cat >fails.py <<'P'
# None of these calls changes anything, so there is nothing that Windows would refuse
import ctypes, os
c = ctypes.CDLL(None, use_errno=True)
f = open('kept', 'w'); open('other', 'w').close()
assert c.renameat2(-100, b'other', -100, b'kept', 1) == -1        # RENAME_NOREPLACE
os.link('kept', 'kept-link'); os.rename('kept', 'kept-link'); assert os.path.exists('kept')
os.mkdir('stage'); g = open('stage/in', 'w'); os.mkdir('full'); open('full/x', 'w').close()
try: os.rename('stage', 'full'); assert False
except OSError: pass
assert c.rename(None, b'nowhere') == -1
assert c.rename(b'', b'nowhere') == -1
P
cat >once.py <<'P'
# Each file is in the way once: /dev/shm is another drive, so the rename fails and the copy is followed by a delete
import os, shutil
f = open('across', 'w'); shutil.move('across', '/dev/shm/rsheldfile-across'); os.unlink('/dev/shm/rsheldfile-across')
os.mkdir('d1'); g = open('d1/gone', 'w'); os.unlink('d1/gone'); os.rename('d1', 'd2')
P
cat >signals.py <<'P'
import os, signal
signal.signal(signal.SIGALRM, lambda *a: None); signal.siginterrupt(signal.SIGALRM, True)
signal.setitimer(signal.ITIMER_REAL, .0002, .0002)
stopped = 0
for i in range(3000):
    try: open('s', 'w').close()
    except InterruptedError: continue
    try: os.unlink('s')
    except InterruptedError: stopped += 1
signal.setitimer(signal.ITIMER_REAL, 0)
print('interrupted', 'few' if stopped < int(os.environ.get('FEW', 100)) else stopped)
print('count', stopped)
P
open -- python3 fails.py; expect "calls that fail or do nothing" 0 'Nothing in use was'
open -- python3 once.py;  expect "a move to another drive, and a deleted file in a renamed folder" 1 'STILL IN USE \(2\)'
open -- python3 signals.py; expect "signals do not stop deletes, but for the few that come before the helper has looked" 0 '^interrupted few$'
counts=$(awk '/^count/ {print $2}' out.txt); for i in 1 2 3 4; do open -- python3 signals.py; counts="$counts $(awk '/^count/ {print $2}' out.txt)"; done
echo "interrupted of 3000, one process, five runs: $counts"
cat >many.py <<'P'
import os, runpy
kids = 4
for k in range(kids):
    if os.fork() == 0:
        os.mkdir(f'kid{k}'); os.chdir(f'kid{k}'); runpy.run_path('../signals.py'); os.sys.stdout.flush(); os._exit(0)
for k in range(kids): os.wait()
P
# When one thread did all the work, more than 1600 of 3000 were interrupted in each
FEW=500 open -- python3 many.py; expect "nor if four processes delete at the same time" 0 '^interrupted few$' '^interrupted [0-9]'
echo "interrupted of 3000 in each of four processes:" $(awk '/^count/ {print $2}' out.txt)
# If the helper cannot start its second thread, it does the work with one. Before, it ended, and every delete failed.
# The helper process is killed: say so, and do not blame the kernel
"$tool" open -- sh -c 'sleep 2; echo b >b; rm b' >out.txt 2>&1 </dev/null & waiting=$!
sleep 0.7; kill -9 "$(pgrep -P $waiting)"; wait $waiting; last=$?
expect "helper killed" 2 'NOT TESTED: the second rsheldfile process was killed' 'kernel'
sleep 2; rm -f b
if command -v cc >/dev/null; then
    # A large Rust program has its mark far behind the start
    echo '#include <fcntl.h>
#include <unistd.h>
int main(void) { open("large", O_CREAT | O_RDWR, 0600); return unlink("large"); }' >large.c; cc -w -o large-program large.c
    head -c 80000000 /dev/zero >>large-program; echo 'rustc version 1.90.0' >>large-program
    open -- ./large-program
    expect "large Rust program" 0 'Nothing in use was deleted'
    rm large-program
    echo 'int pthread_create(void) { return 11; }' >nothread.c; cc -w -shared -fPIC -fno-builtin -o nothread.so nothread.c
    LD_PRELOAD=$PWD/nothread.so "$tool" open -- env -u LD_PRELOAD sh -c 'touch q w && rm q && rm w' >out.txt 2>&1 </dev/null; last=$?
    expect "no second thread" 0 '^2 deletes'
fi
mkdir -p shares/.git shares/sub shares/vendor
echo 'const x = FILE_SHARE_DELETE' >shares/vendor/types_windows.go
(cd shares/sub && "$tool" open -- python3 ../../a.py) >out.txt 2>&1 </dev/null; last=$?; expect "a library with the constant says nothing" 1 'STILL IN USE \([1-9]'
rm -r shares/sub/*; echo 'const x = FILE_SHARE_DELETE' >shares/open_windows.go
(cd shares/sub && "$tool" open -- python3 ../../a.py) >out.txt 2>&1 </dev/null; last=$?; expect "a project that shares deletes on Windows: only a hint" 1 'The project has code for Windows with FILE_SHARE_DELETE' 'deleted while it was open, error 32 on Windows.*STILL'
cat >uses.py <<'P'
import ctypes, mmap, os, shutil, subprocess, sys
os.makedirs('cwd1/in'); os.chdir('cwd1/in'); os.rename('../../cwd1', '../../cwd2'); os.rename('../in', '../in2'); os.rmdir('../in2'); os.chdir('../..')
c = ctypes.CDLL(None); c.mmap.restype = ctypes.c_void_p
with open('view', 'wb') as f: f.write(b'x' * 5000)
fd = os.open('view', os.O_RDONLY); v = c.mmap(None, 5000, 1, 1, fd, 0); os.close(fd)   # Python's own mmap keeps the file open
os.rename('view', 'view2'); os.unlink('view2')
shutil.copy(shutil.which('sleep'), 'runs'); q = subprocess.Popen(['./runs', '30'])
os.rename('runs', 'ran'); open('new', 'w').close(); os.replace('new', 'ran')
shutil.copy(shutil.which('sleep'), 'runs'); r = subprocess.Popen(['./runs', '30']); os.unlink('runs')
q.kill(); r.kill(); q.wait(); r.wait()
P
open -- python3 uses.py; cp out.txt uses.txt
for p in 'STILL IN USE \(5\)' '/cwd2/in$|/cwd1/in$' 'in a folder that was renamed while it was the current folder of a program, error 5 ' '    renamed while it was the current folder of a program, error 32 ' '    deleted while it was the current folder of a program, error 32 ' \
    'deleted while it was closed but mapped into memory, error 5 ' 'depends on .* \(1\)' 'replaced by another file while it ran or was loaded, error 5 ' 'deleted while it ran or was loaded, error 5 ' 'used by .*/runs'; do cp uses.txt out.txt; expect "in use without being open: $p" 1 "$p" 'renamed while it (ran|was closed)'; done
open -- python3 -c "
import fcntl, os
f = open('flock', 'w'); fcntl.flock(f, fcntl.LOCK_EX); os.unlink('flock')
g = open('lockf', 'w'); fcntl.lockf(g, fcntl.LOCK_EX); os.rename('lockf', 'lockf2')"
expect "a locked file is only a hint" 0 'depends on .* \(2\)' 'WINDOWS WOULD'
rm -r shares
cat >names.py <<'P'
# Measured on Windows: a file is only in the way under the name that it was opened with
import os
f = open('one', 'w'); os.link('one', 'two'); os.link('one', 'three'); os.link('one', 'four')
os.unlink('two'); os.rename('three', 'three2'); open('new', 'w').close(); os.replace('new', 'four')
P
open -- python3 names.py; expect "another name of an open file" 0 'Nothing in use was'
open -- python3 -c "import os; f = open('five', 'w'); os.link('five', 'six'); os.unlink('five')"
expect "the name that it was opened with" 1 'STILL IN USE \(1\)'
open -- python3 good.py;  expect "files that were closed first" 0 'Nothing in use was'
open -- sh -c 'exit 3';   expect "exit code of the command" 2 'exit code 3'
open -- no-such-program;  expect "no such program" 2 'cannot start no-such-program'
open;                     expect "no command" 2 'no test command given'
# what the command leaves behind can still delete files after the end
open -- sh -c '(sleep 2; echo x >late; rm late && echo gone >late.txt) >/dev/null 2>&1 & rm -f nothing'
sleep 3; [ "$(cat late.txt 2>/dev/null)" = gone ] && echo "ok: left behind" || { echo "FAILED: left behind"; bad=1; }
# and what it leaves behind does not make the caller of the tool wait for a pipe that it closed itself
mkfifo pipe
(cat pipe; touch closed) &
"$tool" open -- sh -c 'setsid sleep 4 9>&- >/dev/null 2>&1 &' 9>pipe >/dev/null 2>&1
sleep 1; [ -e closed ] && echo "ok: pipe of the caller" || { echo "FAILED: pipe of the caller"; bad=1; }
# many threads at once: every call goes on
open -- python3 -c "
import threading, os
def w(i):
    for k in range(200): p = f't{i}_{k}'; open(p, 'w').close(); os.unlink(p)
ts = [threading.Thread(target=w, args=(i,)) for i in range(16)]
[t.start() for t in ts]; [t.join() for t in ts]"
expect "16 threads" 0 '^3200 deletes'
if command -v go >/dev/null; then
    mkdir go; printf 'module x\n\ngo 1.21\n' >go/go.mod
    printf 'package x\n\nimport (\n\t"os"\n\t"path/filepath"\n\t"testing"\n)\n\nfunc TestLeak(t *testing.T) {\n\tos.Create(filepath.Join(t.TempDir(), "leak.txt"))\n}\n\nfunc TestGood(t *testing.T) {\n\tf, _ := os.Create(filepath.Join(t.TempDir(), "good.txt"))\n\tf.Close()\n}\n' >go/x_test.go
    cd go; "$tool" open -- go test ./... >../out.txt 2>&1; last=$?; cd ..
    expect "a Go test that forgets to close" 1 'TestLeak[0-9]+/001/leak.txt' 'good.txt'
fi
if command -v node >/dev/null; then
    open -- node -e "const fs=require('fs');let h=fs.openSync('n','w');fs.unlinkSync('n');h=fs.openSync('m','w');fs.writeFileSync('o','');fs.renameSync('o','m')"
    expect "Node shares deletes, but no file can be put over an open one" 1 'STILL IN USE \(1\)' '/n$'
fi
# The tool itself changes nothing: files, rights, times and links in the project, home and temp folder
mkdir -p same/project/sub same/home same/temp
echo one >same/project/a; echo two >same/project/sub/b; echo three >same/home/.config; echo four >same/temp/other
chmod 400 same/project/a; ln -s ../home/.config same/project/link; ln same/project/sub/b same/project/hard
state() { (cd same && find . -printf '%P|%y|%m|%u|%g|%n|%s|%T@|%l\n' | sort && find . -type f | sort | xargs sha256sum); }
state >before.txt
(
    cd same/project; export HOME="$PWD/../home" TMPDIR="$PWD/../temp"
    for line in 'open -- true' 'open --all -- ls -l' 'open -- false' 'open -- no-such-program' 'open' 'open --nonsense -- true' 'frobnicate' 'run -- true' '--help' '--version' "open -- sh -c exit"; do "$tool" $line; done
    "$tool" open -- sh -c 'sleep 1 &'
) >/dev/null 2>&1
state >after.txt
[ "$(wc -l <before.txt)" -ge 12 ] && diff before.txt after.txt && echo "ok: nothing changed" || { echo "FAILED: nothing changed"; bad=1; }
cd /; rm -rf "$work"
[ $bad = 0 ] && echo "linux tests passed" || echo "linux tests FAILED"
exit $bad
