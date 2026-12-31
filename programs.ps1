# Programs that save files, under "use". Prints sums only: what a single program does with a held file is not published here.
param([string]$Built)
$tool = "$Built\rsheldfile.exe"; $base = "$env:RUNNER_TEMP\programs"; mkdir $base | Out-Null
$sum = @{}
function Add-To($key, $n = 1) { $sum[$key] = $n + $sum[$key] }
# The journal of the drive is a second witness for the renames that the report calls done.
$drive = (Split-Path $base -Qualifier)
fsutil usn createjournal m=268435456 a=33554432 $drive | Out-Null
function Next-Usn { if ((fsutil usn queryjournal $drive | Out-String) -match 'Next Usn\s*:\s*(0x[0-9a-f]+)') { $Matches[1] } }
function Get-Usn($from) { fsutil usn readjournal $drive startusn=$from csv | Where-Object { $_ -match '^(Usn,|\d)' } | ConvertFrom-Csv }
function Get-Id($folder) { if ((fsutil file queryfileid $folder 2>$null | Out-String) -match '0x([0-9a-f]+)') { $Matches[1].TrimStart('0') } }
function Judge($out, $code) {
    Add-To "runs"; Add-To "exit code $code"
    if ($out -match '(\d+) files? held in \d+ s, (\d+) missed, (\d+) let through') { Add-To 'held' ([int]$Matches[1]); Add-To 'missed' ([int]$Matches[2]); Add-To 'let through' ([int]$Matches[3]) } else { Add-To 'no table' }
    if ($out -match 'did not tell about calls to (\d+)') { Add-To 'not told' ([int]$Matches[1]) }
    if ($out -match 'held files? \(error ([\d, ]+)\)') { Add-To "why not: $($Matches[1])" }
    if ($out -match 'dropped file notices') { Add-To 'dropped notices' }
    $part = ''; $path = ''
    foreach ($line in $out -split "`r?`n") {
        if ($line -cmatch '^STOPPED BY') { $part = 'never' }
        elseif ($line -cmatch '^Stopped by') { $part = 'unclear' }
        elseif ($line -cmatch '^Stopped at') { $part = 'later' }
        elseif ($line -match '^  (\S.*)$') { $path = $Matches[1] }
        elseif ($part -and $line -match '^    a call to  (.*)$') {
            $there = if ($path -like '%TEMP%*') { 'in temp' } elseif (Test-Path -LiteralPath $path) { 'there' } else { 'gone' }
            Add-To "$part | $($Matches[1]) | $there"
            if ($there -ne 'in temp') { $script:look += , @($part, $Matches[1], $path, $there) }
        }
        elseif ($part -and $line -match '^    later ') { Add-To "$part | $($line.Trim() -replace '[\d.]+ s', 'n s')" }
    }
}
function Try-It($name, $watch, $dir, $command, $setup) {
    mkdir $watch -Force | Out-Null; mkdir $dir -Force | Out-Null
    if ($setup) { & $setup }
    foreach ($holder in 'strict', 'shared') {
        $from = Next-Usn; $script:look = @()
        $out = & $tool use --all --holder $holder --watch $watch --dir $dir '--' @command 2>&1 | Out-String
        Judge $out $LASTEXITCODE
        if ($look.Count) {
            $byName = Get-Usn $from | Group-Object 'File name' -AsHashTable -AsString
            foreach ($l in $look) {
                $id = Get-Id (Split-Path $l[2])
                if (-not $id) { Add-To "journal | $($l[0]) | $($l[1]) | folder gone"; continue }
                $all = @($byName[(Split-Path $l[2] -Leaf)] | Where-Object { $_ -and $_.'Parent file ID' -match "0*$id$" })
                $old = @($all | Where-Object { $_.Reason -match 'Rename: old name' })
                $say = if ($old) { 'renamed' } elseif ($all | Where-Object { $_.Reason -match 'File delete' }) { 'deleted' } else { 'neither' }
                if ($old -and $l[3] -eq 'there') {
                    $last = [long]$old[-1].Usn
                    $again = @($all | Where-Object { [long]$_.Usn -gt $last })
                    $say += if ($again | Where-Object { $_.Reason -match 'File create' }) { ', then made anew' } elseif ($again | Where-Object { $_.Reason -match 'Rename: new name' }) { ', then another file got the name' } else { ', and there without a reason' }
                }
                Add-To "journal | $($l[0]) | $($l[1]) | $($l[3]) | $say"
            }
        }
        Get-ChildItem $watch -Force | Remove-Item -Recurse -Force -ErrorAction SilentlyContinue
        mkdir $dir -Force | Out-Null
        if ($setup) { & $setup }
    }
}
$b = "$base\npm"; $env:npm_config_cache = "$b\cache"
Try-It 'npm install' $b "$b\app" @('npm', 'install', 'express') { mkdir "$b\app" -Force | Out-Null; '{ "private": true }' | Set-Content "$b\app\package.json" }
Try-It 'npm config' $b "$b\app" @('npm', 'config', 'set', 'fund=false', '--location=project') { mkdir "$b\app" -Force | Out-Null; '{ "private": true }' | Set-Content "$b\app\package.json" }
$b = "$base\pip"; $env:PIP_CACHE_DIR = "$b\cache"
Try-It 'pip install' $b "$b\x" @('python', '-m', 'pip', 'install', '--target', "$b\lib", 'requests')
$b = "$base\cargo"; $env:CARGO_HOME = "$b\home"
Try-It 'cargo add and build' $b "$b\app" @('cargo add itoa && cargo build') { mkdir "$b\app\src" -Force | Out-Null; "[package]`nname = `"app`"`nversion = `"0.1.0`"`nedition = `"2021`"" | Set-Content "$b\app\Cargo.toml"; 'fn main() {}' | Set-Content "$b\app\src\main.rs" }
$b = "$base\go"; $env:GOMODCACHE = "$b\mod"; $env:GOCACHE = "$b\cache"; $env:GOFLAGS = '-modcacherw'
Try-It 'go get and build' $b "$b\app" @('go get golang.org/x/text && go build .') { mkdir "$b\app" -Force | Out-Null; "module a`n`ngo 1.21" | Set-Content "$b\app\go.mod"; "package main`nfunc main() {}" | Set-Content "$b\app\main.go" }
$b = "$base\cmake"
Try-It 'cmake' $b "$b\app" @('cmake', '-S', '.', '-B', 'build') { mkdir "$b\app" -Force | Out-Null; "cmake_minimum_required(VERSION 3.20)`nproject(a CXX)`nadd_executable(a a.cpp)" | Set-Content "$b\app\CMakeLists.txt"; 'int main() {}' | Set-Content "$b\app\a.cpp" }
$b = "$base\edge"; $edge = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
Try-It 'browser of Windows, 20 s' $b "$b\x" @('powershell', '-NoProfile', '-Command', "`$p = Start-Process '$edge' '--user-data-dir=$b\profile --no-first-run about:blank' -PassThru; Start-Sleep 15; `$p.CloseMainWindow(); Start-Sleep 5; taskkill /im msedge.exe | Out-Null; Start-Sleep 3; taskkill /f /im msedge.exe | Out-Null")
$b = "$base\pad"
Try-It 'window that is closed after 6 s' $b "$b\x" @('powershell', '-NoProfile', '-Command', "`$p = Start-Process notepad '$b\note.txt' -PassThru; Start-Sleep 4; Add-Type -AssemblyName System.Windows.Forms; [Windows.Forms.SendKeys]::SendWait('hello^s'); Start-Sleep 2; `$p.CloseMainWindow()") { mkdir $b -Force | Out-Null; 'x' | Set-Content "$b\note.txt" }
$b = "$base\zip"
Try-It 'archive' $b "$b\x" @('powershell', '-NoProfile', '-Command', "Set-Content a.txt 1; Compress-Archive a.txt a.zip; Set-Content b.txt 2; Compress-Archive b.txt a.zip -Update")
$sum.GetEnumerator() | Sort-Object Name | ForEach-Object { "$($_.Value.ToString().PadLeft(7))  $($_.Name)" }
exit 0
