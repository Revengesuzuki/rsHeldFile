# For each language: open a file the usual way, then delete it, rename it, rename another file onto it, or rename its folder, all while it is open.
$ErrorActionPreference = 'Continue'
$b = "$env:RUNNER_TEMP\share"; mkdir $b | Out-Null; cd $b
# the opener prints "open" and waits for a line; so what is measured is the way it opened the file
@'
import sys
how, p = sys.argv[1:3]
if how == 'r': f = open(p)
elif how == 'w': f = open(p, 'w')
elif how == 'mmap':
    import mmap; f = open(p, 'r+b'); m = mmap.mmap(f.fileno(), 0); f.close()
elif how == 'sqlite':
    import sqlite3; f = sqlite3.connect(p); f.execute('create table t(x)'); f.commit()
elif how == 'log':
    import logging; f = logging.FileHandler(p); f.emit(logging.makeLogRecord({'msg': 'x'}))
print('open', flush=True); sys.stdin.readline()
'@ | Set-Content o.py
@'
const fs = require('fs'); const [how, p] = process.argv.slice(2);
const d = how === 'stream' ? fs.createWriteStream(p) : fs.openSync(p, how);
const go = () => { console.log('open'); process.stdin.once('data', () => process.exit()); };
if (how === 'stream') d.on('open', go); else go();
'@ | Set-Content o.js
@'
package main
import ("bufio"; "fmt"; "os"; "syscall")
var keep any
func main() {
	how, p := os.Args[1], os.Args[2]
	var err error
	switch how {
	case "Open": keep, err = os.Open(p)
	case "Create": keep, err = os.Create(p)
	case "OpenFile-append": keep, err = os.OpenFile(p, os.O_APPEND|os.O_WRONLY, 0)
	case "CreateTemp": var f *os.File; f, err = os.CreateTemp(p, "x"); keep = f; if err == nil { fmt.Println(f.Name()) }
	case "syscall.Open": keep, err = syscall.Open(p, syscall.O_RDONLY, 0)
	}
	if err != nil { fmt.Println(err); return }
	fmt.Println("open"); bufio.NewReader(os.Stdin).ReadString('\n')
}
'@ | Set-Content o.go
@'
use std::{env, fs, io};
fn main() {
    let a: Vec<String> = env::args().collect();
    let _f = match a[1].as_str() { "open" => fs::File::open(&a[2]), "create" => fs::File::create(&a[2]), _ => fs::OpenOptions::new().append(true).open(&a[2]) }.unwrap();
    println!("open"); let mut s = String::new(); io::stdin().read_line(&mut s).unwrap();
}
'@ | Set-Content o.rs
@'
#include <cstdio>
#include <cstring>
#include <fstream>
int main(int, char** a) {
    std::ofstream s; FILE* f = nullptr;
    if (!strcmp(a[1], "ofstream")) s.open(a[2]); else f = fopen(a[2], a[1]);
    if (!f && !s.is_open()) return 1;
    puts("open"); fflush(stdout); getchar();
}
'@ | Set-Content o.cpp
@'
import java.io.*; import java.nio.file.*;
public class O { static Object keep;
  public static void main(String[] a) throws Exception {
    Path p = Path.of(a[1]);
    switch (a[0]) {
      case "FileInputStream" -> keep = new FileInputStream(a[1]);
      case "FileOutputStream" -> keep = new FileOutputStream(a[1]);
      case "RandomAccessFile" -> keep = new RandomAccessFile(a[1], "rw");
      case "Files.newInputStream" -> keep = Files.newInputStream(p);
      case "Files.newOutputStream" -> keep = Files.newOutputStream(p);
    }
    System.out.println("open"); System.in.read(); } }
'@ | Set-Content O.java
"f = ARGV[0] == 'r' ? File.open(ARGV[1]) : File.open(ARGV[1], 'w'); puts 'open'; `$stdout.flush; `$stdin.gets" | Set-Content o.rb
go build -o go.exe o.go; rustc -O -o rust.exe o.rs
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && cl /nologo /EHsc /std:c++20 /Fe:c.exe o.cpp >nul"
$jdk = (Get-ChildItem env:JAVA_HOME_* | Where-Object Name -match '21|17' | Select-Object -Last 1).Value; & "$jdk\bin\javac" O.java
# the four operations, by a small program of its own: with POSIX semantics as in Python, Go and Node now, and without
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class W {
  [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool DeleteFileW(string p);
  [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool MoveFileExW(string a, string b, int f);
  public static int Delete(string p) { return DeleteFileW(p) ? 0 : Marshal.GetLastWin32Error(); }
  public static int Move(string a, string b) { return MoveFileExW(a, b, 1) ? 0 : Marshal.GetLastWin32Error(); }
}
'@
$n = 0
function Try-Open($name, $exe, $list) {
    $row = foreach ($op in 'delete', 'rename it', 'onto it', 'its folder') {
        $script:n++; $d = "$b\d$n"; mkdir $d | Out-Null; $f = "$d\f.txt"; [IO.File]::WriteAllText($f, 'some text')
        if ($name -like '*sqlite*') { Remove-Item $f }
        $i = New-Object Diagnostics.ProcessStartInfo $exe; foreach ($x in $list) { $i.ArgumentList.Add($(if ($x -eq 'F') { $f } else { $x })) }
        $i.RedirectStandardInput = $true; $i.RedirectStandardOutput = $true; $i.UseShellExecute = $false
        $p = [Diagnostics.Process]::Start($i); $l = $p.StandardOutput.ReadLine()
        if ($l -ne 'open') { "no ($l)" } else {
            switch ($op) {
                'delete' { [W]::Delete($f) }
                'rename it' { [W]::Move($f, "$d\g.txt") }
                'onto it' { [IO.File]::WriteAllText("$d\h.txt", 'x'); [W]::Move("$d\h.txt", $f) }
                'its folder' { [W]::Move($d, "$d-new") }
            }
        }
        $p.StandardInput.WriteLine(''); $p.WaitForExit(5000) | Out-Null
    }
    "SHARE | $name | $($row -join ' | ')"
}
"SHARE | opened with | delete | rename it | another onto it | its folder"
$py = (Get-Command python).Source; $node = (Get-Command node).Source
foreach ($h in 'r', 'w', 'mmap', 'sqlite', 'log') { Try-Open "Python $h" $py @("$b\o.py", $h, 'F') }
foreach ($h in 'r', 'w', 'stream') { Try-Open "Node $h" $node @("$b\o.js", $h, 'F') }
foreach ($h in 'Open', 'Create', 'OpenFile-append', 'syscall.Open') { Try-Open "Go $h" "$b\go.exe" @($h, 'F') }
foreach ($h in 'open', 'create', 'append') { Try-Open "Rust $h" "$b\rust.exe" @($h, 'F') }
foreach ($h in 'r', 'w', 'ofstream') { Try-Open "C++ $h" "$b\c.exe" @($h, 'F') }
foreach ($h in 'FileInputStream', 'FileOutputStream', 'RandomAccessFile', 'Files.newInputStream', 'Files.newOutputStream') { Try-Open "Java $h" "$jdk\bin\java.exe" @('-cp', $b, 'O', $h, 'F') }
$rb = (Get-Command ruby -ErrorAction SilentlyContinue).Source; if ($rb) { foreach ($h in 'r', 'w') { Try-Open "Ruby $h" $rb @("$b\o.rb", $h, 'F') } }
"SHARE | versions | $(python --version) | node $(node --version) | $(go version) | $(rustc --version)"
# and each language's own calls, in one process, on a file that it has open itself
@'
import os
open('a','w').close(); f=open('a')
for n, c in (('os.remove', lambda: os.remove('a')), ('os.replace onto', lambda: (open('b','w').close(), os.replace('b','a')))):
    try: c(); print('SHARE | own | Python', n, '| works')
    except OSError as e: print('SHARE | own | Python', n, '|', e.winerror)
'@ | Set-Content own.py
mkdir own | Out-Null; cd own; python ..\own.py
@'
const fs = require('fs'); fs.writeFileSync('c', 'x'); fs.writeFileSync('d', 'x'); const h = fs.openSync('c');
for (const [n, c] of [['renameSync onto', () => fs.renameSync('d', 'c')], ['unlinkSync', () => fs.unlinkSync('c')], ['made again', () => fs.writeFileSync('c', 'y')]])
  try { c(); console.log('SHARE | own | Node', n, '| works'); } catch (e) { console.log('SHARE | own | Node', n, '|', e.code); }
'@ | Set-Content ..\own.js
node ..\own.js
@'
use std::fs;
fn main() { fs::write("e", "x").unwrap(); fs::write("f", "x").unwrap(); let _h = fs::File::open("e").unwrap();
  println!("SHARE | own | Rust fs::rename onto | {:?}", fs::rename("f", "e").map_err(|e| e.raw_os_error()));
  println!("SHARE | own | Rust fs::remove_file | {:?}", fs::remove_file("e").map_err(|e| e.raw_os_error()));
  println!("SHARE | own | Rust made again | {:?}", fs::write("e", "y").map_err(|e| e.raw_os_error())); }
'@ | Set-Content ..\own.rs
rustc -o ..\own.exe ..\own.rs; ..\own.exe
exit 0
