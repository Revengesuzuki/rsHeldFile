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
expect "five calls on open files" 1 'STILL OPEN \(5\)' 'depends on'
for p in '/left$' '/moved$' '/moved2$' '/dir/in$' '/by-rm$' 'error 32 on Windows' 'error 5 on Windows' 'call by .*/rm \(c\)'; do last=1; expect "  $p" 1 "$p"; done
[ -e left ] || [ ! -e moved2 ] || [ ! -e dir2/in ] || [ -e by-rm ] && { echo "FAILED: a call did not go through"; bad=1; }
open -- python3 good.py;  expect "files that were closed first" 0 'No open file was'
open -- sh -c 'exit 3';   expect "exit code of the command" 2 'exit code 3'
open -- no-such-program;  expect "no such program" 2 'cannot start no-such-program'
open;                     expect "no command" 2 'no test command given'
# what the command leaves behind can still delete files after the end
open -- sh -c '(sleep 2; echo x >late; rm late && echo gone >late.txt) >/dev/null 2>&1 & rm -f nothing'
sleep 3; [ "$(cat late.txt 2>/dev/null)" = gone ] && echo "ok: left behind" || { echo "FAILED: left behind"; bad=1; }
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
    expect "Node shares deletes, but no file can be put over an open one" 1 'STILL OPEN \(1\)' '/n$'
fi
cd /; rm -rf "$work"
[ $bad = 0 ] && echo "linux tests passed" || echo "linux tests FAILED"
exit $bad
