# What is different on the machine after the tool has run? Only on a GitHub runner, which is thrown away.
param([string]$Built)
$ErrorActionPreference = 'Stop'
$root = "$env:RUNNER_TEMP\harm less"
$tools = "$root tool"
$project = "$root\project"; $home2 = "$root\home"; $temp = "$root\temp"; $outside = "$root\outside"
mkdir $root, $tools, $project, $home2, "$home2\Roaming", "$home2\Local", $temp, $outside, "$project\src" | Out-Null
Copy-Item "$Built\rsheldfile.exe", "$Built\sample.exe" $tools
$tool = "$tools\rsheldfile.exe"; $sample = "$tools\sample.exe"
Set-Content "$project\src\a.txt" 'one'; Set-Content "$project\ro.txt" 'two'; Set-Content "$project\hidden.txt" 'three'; Set-Content "$outside\keep.txt" 'four'; Set-Content "$temp\other.tmp" 'five'; Set-Content "$home2\.config" 'six'
cmd /c mklink /J "$project\link" "$outside" | Out-Null
cmd /c mklink "$project\file-link.txt" "$outside\keep.txt" | Out-Null
cmd /c mklink /H "$project\hard.txt" "$outside\keep.txt" | Out-Null
git -C $project init -q; git -C $project add -A 2>$null; git -C $project -c user.name=x -c user.email=x commit -qm x
foreach ($n in 'cmd', 'conhost', 'go', 'git', 'cmake', 'powershell', 'where', 'node') { Copy-Item $sample "$project\$n.exe" }
foreach ($n in 'version', 'winmm', 'dbghelp', 'cryptbase', 'userenv', 'profapi', 'kernel32', 'ntdll', 'msvcp140', 'vcruntime140') { Set-Content "$project\$n.dll" 'not a library' }
(Get-Item "$project\ro.txt").IsReadOnly = $true
(Get-Item "$project\hidden.txt").Attributes = 'Hidden,Archive'
icacls "$project\src\a.txt" /grant 'Everyone:(R)' | Out-Null

function Snapshot {
    Get-ChildItem $root -Recurse -Force | Sort-Object FullName | ForEach-Object {
        $hash = if ($_.PSIsContainer) { '-' } else { (Get-FileHash -LiteralPath $_.FullName).Hash }
        $time = if ($_.PSIsContainer) { '-' } else { $_.LastWriteTimeUtc.Ticks }
        "$($_.FullName.Substring($root.Length))|$($_.Attributes)|$hash|$time|$((Get-Acl -LiteralPath $_.FullName).Sddl)"
    }
}
foreach ($c in 'Process Creation', 'Filtering Platform Connection') { auditpol /set /subcategory:"$c" /success:enable /failure:enable | Out-Null }
$start = Get-Date
$app = "$root app"; mkdir $app | Out-Null
$before = Snapshot
$old = @{}; foreach ($n in 'USERPROFILE', 'HOME', 'APPDATA', 'LOCALAPPDATA', 'TEMP', 'TMP', 'PATH') { $old[$n] = [Environment]::GetEnvironmentVariable($n) }
$env:USERPROFILE = $home2; $env:HOME = $home2; $env:APPDATA = "$home2\Roaming"; $env:LOCALAPPDATA = "$home2\Local"; $env:TEMP = $temp; $env:TMP = $temp; $env:PATH = "$tools;$($old.PATH)"
Push-Location $project
$calls = @(
    @('check'), @('run', '--', $sample), @('run', '--holder', 'strict', '--runs', '1', '--', 'sample', 'crash'), @('run', '--runs', '1', '--', 'sample quiet && echo done'),
    @('run', '--runs', '1', '--timeout', '3', '--', $sample, 'sleep'), @('run', '--runs', '1', '--', $sample, 'deep'), @('run', '--runs', '1', '--', $sample, 'link', $outside),
    @('run', '--', 'no-such-program'), @('run', '--dir', 'nowhere', '--', $sample), @('frobnicate'), @('--help'), @('--version'),
    @('use', '--watch', $app, '--', $sample, 'by-hand', $app), @('use', '--holder', 'shared', '--watch', $app, '--', 'sample', 'by-hand', $app), @('use', '--watch', $project, '--', 'sample quiet && echo done'),
    @('use', '--watch', $home2, '--', $sample, 'quiet'), @('use', '--watch', 'C:\', '--', $sample, 'quiet'), @('use', '--watch', $app, '--', 'no-such-program'), @('use', '--watch', $app))
# "use" leaves the files of the program in its temp folder and says where. Only what is in a folder that it named is expected.
$named = @()
$codes = foreach ($c in $calls) {
    & $tool @c *> "$tools\out.txt"; "$LASTEXITCODE  $($c -join ' ')".Replace($root, '...')
    foreach ($line in Get-Content "$tools\out.txt") { if ($line -match 'You can delete them later: (.+)$') { $named += $Matches[1].Substring($root.Length) } }
}
Pop-Location
foreach ($n in $old.Keys) { [Environment]::SetEnvironmentVariable($n, $old[$n]) }
$codes
$after = Snapshot
$all = @(Compare-Object $before $after)
$expected = @($all | Where-Object { $path = $_.InputObject.Split('|')[0]; $_.SideIndicator -eq '=>' -and ($named | Where-Object { $path -in $_, "$_\1", "$_\1\mine.part", "$_\1\mine.done" }) })
$diff = @($all | Where-Object { $_ -notin $expected })
"LEFT BY use, WHICH NAMED $($named.Count) FOLDERS: $($expected.Count) entries"; $expected | ForEach-Object { "  $($_.InputObject.Split('|')[0])" }
"DIFFERENCES: $(@($diff).Count) of $($before.Count) entries"; $diff | ForEach-Object { "  $($_.SideIndicator) $($_.InputObject)" }
"LEFT RUNNING: $(@(Get-Process rsheldfile, sample -ErrorAction SilentlyContinue).Count)"
$stuck = 0; $free = 0
foreach ($f in Get-ChildItem $root, $app -Recurse -Force -File) { try { $h = [IO.File]::Open($f.FullName, 'Open', 'Read', 'None'); $h.Close(); $free++ } catch { $stuck++; "  still open: $($f.FullName) $_" } }
"FREE TO OPEN ALONE: $free, not: $stuck"
"IN THE WATCHED FOLDER: $((Get-ChildItem $app -Recurse -Force).Name -join ', ')"
curl.exe -s -o NUL https://github.com
Start-Sleep 3
$new = Get-WinEvent -FilterHashtable @{LogName = 'Security'; Id = 4688; StartTime = $start } | ForEach-Object { $x = @{}; ([xml]$_.ToXml()).Event.EventData.Data | ForEach-Object { $x[$_.Name] = $_.'#text' }; [pscustomobject]$x }
"STARTED BY THE TOOL:"; $new | Where-Object { $_.ParentProcessName -like '*rsheldfile.exe' } | Group-Object NewProcessName | ForEach-Object { "  $($_.Count) $($_.Name)" }
"STARTED FROM THE PROJECT: $(@($new | Where-Object { $_.NewProcessName -like "$project\*" }).Count)"
$net = Get-WinEvent -FilterHashtable @{LogName = 'Security'; Id = 5156, 5157, 5158, 5154; StartTime = $start } -ErrorAction SilentlyContinue | ForEach-Object { $x = @{}; ([xml]$_.ToXml()).Event.EventData.Data | ForEach-Object { $x[$_.Name] = $_.'#text' }; $x['Application'] }
"NETWORK, of the tool: $(@($net | Where-Object { $_ -like '*rsheldfile*' }).Count), of its test programs: $(@($net | Where-Object { $_ -like '*harm less*' }).Count), of curl as a control: $(@($net | Where-Object { $_ -like '*curl*' }).Count)"
Remove-Item "$project\link", "$project\file-link.txt" -Force
exit 0
