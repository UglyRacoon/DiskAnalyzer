#requires -Version 5.1
<#
Synthetic benchmark for DiskAnalyzer.exe: creates a tree with N files in M directories
and prints scan wall time, files/sec and totals. Default: 100 000 files, 500 directories.
#>
[CmdletBinding()]
param(
    [string]$Exe = '',
    [int]$Files = 100000,
    [int]$Dirs = 500,
    [switch]$Keep
)
$ErrorActionPreference = 'Stop'
if (-not $Exe) { $Exe = Join-Path (Split-Path $PSScriptRoot -Parent) 'dist\DiskAnalyzer.exe' }
if (-not (Test-Path -LiteralPath $Exe)) { throw "Executable not found: $Exe" }
$Exe = (Resolve-Path -LiteralPath $Exe).Path

$root = Join-Path $env:TEMP ("da-bench-" + [guid]::NewGuid().ToString('N'))
Write-Host "Creating $Files files in $Dirs directories under $root ..."
$swCreate = [System.Diagnostics.Stopwatch]::StartNew()
[void][IO.Directory]::CreateDirectory($root)
$dirPaths = New-Object string[] $Dirs
for ($d = 0; $d -lt $Dirs; $d++) {
    $p = Join-Path $root ("dir-" + $d.ToString('0000'))
    [void][IO.Directory]::CreateDirectory($p)
    $dirPaths[$d] = $p
}
$payload10 = New-Object byte[] 1024
$payload1 = New-Object byte[] 128
$empty = New-Object byte[] 0
for ($i = 0; $i -lt $Files; $i++) {
    $d = $i % $Dirs
    $name = "f-" + $i.ToString('000000') + ".dat"
    $full = Join-Path $dirPaths[$d] $name
    if (($i % 10) -eq 0) { [IO.File]::WriteAllBytes($full, $payload10) }
    elseif (($i % 3) -eq 0) { [IO.File]::WriteAllBytes($full, $payload1) }
    else { [IO.File]::WriteAllBytes($full, $empty) }
}
$swCreate.Stop()
Write-Host ("Fixture created in {0:N1} s" -f $swCreate.Elapsed.TotalSeconds)

$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = $Exe
$psi.Arguments = '--scan "' + $root + '" --json'
$psi.UseShellExecute = $false
$psi.RedirectStandardOutput = $true
$psi.RedirectStandardError = $true
$psi.StandardOutputEncoding = [Text.Encoding]::UTF8
$psi.StandardErrorEncoding = [Text.Encoding]::UTF8

$sw = [System.Diagnostics.Stopwatch]::StartNew()
$p = [System.Diagnostics.Process]::Start($psi)
$out = $p.StandardOutput.ReadToEnd()
$err = $p.StandardError.ReadToEnd()
$p.WaitForExit()
$sw.Stop()
$ms = $sw.Elapsed.TotalMilliseconds
if ($p.ExitCode -ne 0) { throw "scan failed: exit $($p.ExitCode) $err" }
$j = $out | ConvertFrom-Json
$fps = if ($ms -gt 0) { [math]::Round($j.files / ($ms / 1000.0)) } else { 0 }
Write-Host ("Scan: {0} files, {1} dirs, logical {2} B, allocated {3} B, errors {4}" -f $j.files, $j.dirs, $j.logical, $j.allocated, $j.errors)
Write-Host ("Wall time: {0:N0} ms ({1:N2} s), throughput: {2:N0} files/s" -f $ms, ($ms / 1000.0), $fps)
if ($j.files -lt $Files) { throw "unexpected file count: $($j.files) < $Files" }

if (-not $Keep) {
    try { cmd /c rmdir /s /q "$root" | Out-Null } catch { Write-Warning "cleanup: $_" }
} else {
    Write-Host "Kept fixture at $root"
}

$report = [pscustomobject]@{
    files = $j.files; dirs = $j.dirs; logical = $j.logical; allocated = $j.allocated; errors = $j.errors
    wall_ms = [math]::Round($ms, 1); files_per_sec = $fps; create_seconds = [math]::Round($swCreate.Elapsed.TotalSeconds, 1)
}
$report | ConvertTo-Json -Compress
