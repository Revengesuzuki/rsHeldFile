# Every command of the README, with the packed program on a machine that has nothing else of this project.
param([string]$Package)
$env:PATH = "$Package;$env:PATH"
$work = "$env:RUNNER_TEMP\readme"; mkdir $work | Out-Null; cd $work
$script:bad = 0
function Expect($name, $code, $text) {
    $exit = $LASTEXITCODE; $all = $out -join "`n"
    $ok = $exit -eq $code -and $all -match $text
    "$(if ($ok) { 'ok    ' } else { 'NOT OK' })  exit $exit  $name"
    if (-not $ok) { $script:bad++; $all }
}
$out = rsheldfile --version; Expect '--version' 0 '^rsheldfile \d'
$out = rsheldfile --help; Expect '--help' 0 'rsheldfile use --watch'
$out = rsheldfile check; Expect 'check' 0 'Holding files works on'
# Go
mkdir go, go\cmd, go\app | Out-Null
"module example.com/store`n`ngo 1.21" | Set-Content go\go.mod
"package store`n`nimport `"os`"`n`nfunc Save(p string) error {`n`tif err := os.WriteFile(p+`".tmp`", []byte(`"x`"), 0o644); err != nil {`n`t`treturn err`n`t}`n`treturn os.Rename(p+`".tmp`", p)`n}" | Set-Content go\store.go
"package store`n`nimport (`n`t`"path/filepath`"`n`t`"testing`"`n)`n`nfunc TestSave(t *testing.T) {`n`tif err := Save(filepath.Join(t.TempDir(), `"data.db`")); err != nil {`n`t`tt.Fatal(err)`n`t}`n}" | Set-Content go\store_test.go
cd go
$out = rsheldfile run -- go test -v ./...; Expect 'run -- go test -v ./...' 1 'example\.com/store TestSave\n    rename failed with error 32, strict holder\n    held file  %TEMP%'
$out = rsheldfile run -- go test -json ./...; Expect 'go test -json' 1 'TestSave'
$out = rsheldfile run --hold 500 -- go test -v ./...; Expect '--hold 500' 1 '500 ms'
$out = rsheldfile run --skip '*.tmp' -- go test -v ./...; Expect '--skip' 2 'left out|NOT TESTED'
cd ..
$out = rsheldfile run -- 'cd go && go test -v'; Expect 'cd app && go test' 1 'TestSave'
$out = rsheldfile run --dir go -- go test -v; Expect '--dir' 1 'TestSave'
# Python
mkdir py | Out-Null; cd py
"import os`ndef save(p):`n    with open(p + '.tmp', 'w') as f: f.write('x')`n    os.replace(p + '.tmp', p)" | Set-Content store.py
"import store`ndef test_save(tmp_path):`n    store.save(str(tmp_path / 'data.db'))" | Set-Content test_store.py
"import unittest, tempfile, os, store`nclass Case(unittest.TestCase):`n    def test_save(self):`n        store.save(os.path.join(tempfile.mkdtemp(), 'data.db'))" | Set-Content test_unit.py
python -m pip install --quiet pytest 2>&1 | Out-Null
$out = rsheldfile run -- pytest -rA test_store.py; Expect 'pytest -rA' 1 'test_save'
$out = rsheldfile run -- pytest -v test_store.py; Expect 'pytest -v' 1 'test_save'
$out = rsheldfile run -- python -m unittest -v test_unit; Expect 'python -m unittest -v' 1 'test_save'
$out = rsheldfile run --junit results.xml -- pytest test_store.py --junitxml=results.xml; Expect '--junit results.xml' 1 'test_save'
cd ..
# Node
mkdir js | Out-Null; cd js
'{ "private": true }' | Set-Content package.json
"const fs = require('fs');`nexports.save = p => { fs.writeFileSync(p + '.tmp', 'x'); fs.renameSync(p + '.tmp', p); };" | Set-Content store.js
$body = "const fs = require('fs'), os = require('os'), path = require('path'), { save } = require('./store.js');`n"
($body + "require('node:test')('saves', () => save(path.join(fs.mkdtempSync(path.join(os.tmpdir(), 'n-')), 'data.db')));") | Set-Content node.test.js
($body + "it('saves', () => save(path.join(fs.mkdtempSync(path.join(os.tmpdir(), 'm-')), 'data.db')));") | Set-Content mocha.js
($body + "test('saves', () => save(path.join(fs.mkdtempSync(path.join(os.tmpdir(), 'j-')), 'data.db')));") | Set-Content jest.spec.js
"import { test } from 'vitest'`nimport fs from 'node:fs'`nimport os from 'node:os'`nimport path from 'node:path'`nimport { save } from './store.js'`ntest('saves', () => save(path.join(fs.mkdtempSync(path.join(os.tmpdir(), 'v-')), 'data.db')))" | Set-Content vi.check.mjs
"export default { test: { include: ['*.check.mjs'] } }" | Set-Content vitest.config.mjs
npm install --silent --no-audit --no-fund --legacy-peer-deps mocha jest jest-junit vitest@4 vite 2>&1 | Out-Null
$env:PATH = "$PWD\node_modules\.bin;$env:PATH"
$out = rsheldfile run -- node --test --test-reporter=tap node.test.js; Expect 'node --test --test-reporter=tap' 1 'saves'
$out = rsheldfile run -- mocha --reporter tap mocha.js; Expect 'mocha --reporter tap' 1 'saves'
$out = rsheldfile run --junit junit.xml -- jest --reporters=jest-junit; Expect 'jest --reporters=jest-junit' 1 'saves'
$out = rsheldfile run --junit results.xml -- vitest run --reporter=junit --outputFile=results.xml; Expect 'vitest run --reporter=junit' 1 'saves'
cd ..
# Rust
mkdir rs, rs\src | Out-Null; cd rs
"[package]`nname = `"store`"`nversion = `"0.1.0`"`nedition = `"2021`"" | Set-Content Cargo.toml
"use std::{fs, io, path::Path};`npub fn save(p: &Path) -> io::Result<()> {`n    let t = p.with_extension(`"tmp`");`n    fs::write(&t, `"x`")?;`n    fs::rename(&t, p)`n}`n#[cfg(test)]`nmod tests {`n    #[test]`n    fn saves() {`n        let d = std::env::temp_dir().join(`"store-test`");`n        std::fs::create_dir_all(&d).unwrap();`n        super::save(&d.join(`"data.db`")).unwrap();`n    }`n}" | Set-Content src\lib.rs
$out = rsheldfile run -- cargo test; Expect 'cargo test' 1 'saves'
cd ..
# a program in the project folder, and one by hand
$sample = "$Package\..\sample\sample.exe"
Copy-Item $sample gradlew.exe
$out = rsheldfile run -- gradlew 2>&1; Expect 'a name that is only in the project folder' 2 'write \.\\gradlew'
$out = rsheldfile run -- .\gradlew; Expect '.\gradlew' 1 'rename without retry'
mkdir "C:\Program Files\MyEditor", "$env:APPDATA\MyEditor" | Out-Null
Copy-Item $sample "C:\Program Files\MyEditor\editor.exe"
$out = rsheldfile use --watch "$env:APPDATA\MyEditor" -- "C:\Program Files\MyEditor\editor.exe"; Expect 'use, from PowerShell' 1 'STOPPED BY A HELD FILE AND NOT DONE LATER'
'rsheldfile use --watch "%APPDATA%\MyEditor" -- "C:\Program Files\MyEditor\editor.exe"' | Set-Content use.cmd
$out = cmd /c use.cmd; Expect 'use, from cmd' 1 'STOPPED BY A HELD FILE AND NOT DONE LATER'
$out = rsheldfile use --watch "$env:APPDATA\MyEditor" -- "C:\Program Files\MyEditor\editor.exe" by-hand "$env:APPDATA\MyEditor"; Expect 'use with arguments' 1 'once\.json\.tmp'
$out = rsheldfile use --holder shared --hold 300 --skip '*.log' --all --dir . --watch "$env:APPDATA\MyEditor" -- "C:\Program Files\MyEditor\editor.exe"; Expect 'use with all options' 1 'shared holder, files held for 300 ms'
"NOT OK: $script:bad"
exit [int]($script:bad -gt 0)
