#requires -Version 5.1
<#
End-to-end checks for the built DiskAnalyzer.exe against a real NTFS fixture:
hardlinks, a junction, Unicode names, a >260-char path, zero-byte file and size totals.
#>
[CmdletBinding()]
param(
    [string]$Exe = ''
)
$ErrorActionPreference = 'Stop'
if (-not $Exe) { $Exe = Join-Path (Split-Path $PSScriptRoot -Parent) 'dist\DiskAnalyzer.exe' }
if (-not (Test-Path -LiteralPath $Exe)) { throw "Executable not found: $Exe" }
$Exe = (Resolve-Path -LiteralPath $Exe).Path

function Invoke-Da {
    param([string[]]$Arguments)
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $Exe
    $psi.Arguments = ($Arguments | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }) -join ' '
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.StandardOutputEncoding = [Text.Encoding]::UTF8
    $psi.StandardErrorEncoding = [Text.Encoding]::UTF8
    $p = [System.Diagnostics.Process]::Start($psi)
    $out = $p.StandardOutput.ReadToEnd()
    $err = $p.StandardError.ReadToEnd()
    $p.WaitForExit()
    [pscustomobject]@{ Code = $p.ExitCode; Out = $out.Trim(); Err = $err.Trim() }
}

function Assert-Eq {
    param($Label, $Got, $Want)
    if ($Got -ne $Want) { throw "FAIL: $Label (got '$Got', want '$Want')" }
    Write-Host "  ok  $Label = $Got"
}
function Assert-True {
    param($Label, [bool]$Cond)
    if (-not $Cond) { throw "FAIL: $Label" }
    Write-Host "  ok  $Label"
}

$root = Join-Path $env:TEMP ("da-e2e-" + [guid]::NewGuid().ToString('N'))
Write-Host "Fixture: $root"
try {
    foreach ($d in @('videos','docs','empty','unicode','misc','other','hardtest')) {
        New-Item -ItemType Directory -Path (Join-Path $root $d) -Force | Out-Null
    }
    function Write-Bytes([string]$Path, [int]$Count, [byte]$Fill) {
        $buf = New-Object byte[] $Count
        if ($Count -gt 0) { for ($i = 0; $i -lt $Count; $i++) { $buf[$i] = $Fill } }
        [IO.File]::WriteAllBytes($Path, $buf)
    }
    Write-Bytes (Join-Path $root 'videos\big.mkv') 200000 1
    Write-Bytes (Join-Path $root 'docs\report.pdf') 5000 2
    Write-Bytes (Join-Path $root 'zero.txt') 0 0
    $unicodeName = 'тест-файл.txt'
    $unicodeText = 'Привет, диск!'
    [IO.File]::WriteAllText((Join-Path $root "unicode\$unicodeName"), $unicodeText, (New-Object Text.UTF8Encoding($false)))
    $unicodeLen = [Text.Encoding]::UTF8.GetByteCount($unicodeText)
    Write-Bytes (Join-Path $root 'misc\hard_a.bin') 20000 3
    New-Item -ItemType HardLink -Path (Join-Path $root 'other\hard_b.bin') -Target (Join-Path $root 'misc\hard_a.bin') | Out-Null
    Write-Bytes (Join-Path $root 'hardtest\a.bin') 20000 4
    New-Item -ItemType HardLink -Path (Join-Path $root 'hardtest\b.bin') -Target (Join-Path $root 'hardtest\a.bin') | Out-Null

    New-Item -ItemType Junction -Path (Join-Path $root 'junc') -Target (Join-Path $root 'videos') | Out-Null

    $longDirCount = 6
    $longRel = ''
    for ($i = 1; $i -le $longDirCount; $i++) {
        $seg = "long-segment-$i-" + ('x' * 34)
        if ($longRel) { $longRel = Join-Path $longRel $seg } else { $longRel = $seg }
    }
    $longFull = Join-Path $root $longRel
    [IO.Directory]::CreateDirectory("\\?\$longFull") | Out-Null
    $longFileWin = "\\?\" + (Join-Path $longFull 'long.txt')
    [IO.File]::WriteAllBytes($longFileWin, (New-Object byte[] 123))
    Assert-True "long path exceeds 260 chars ($($longFull.Length + 9))" (($longFull.Length + 9) -gt 260)

    $expectedFiles = 9
    $expectedDirs = 8 + $longDirCount
    $expectedLogical = 200000 + 5000 + 0 + $unicodeLen + 20000 + 20000 + 40000 + 123

    Write-Host 'Scan root:'
    $r = Invoke-Da @('--scan', $root, '--json')
    Assert-Eq 'exit code' $r.Code 0
    $j = $r.Out | ConvertFrom-Json
    Assert-Eq 'root' $j.root $root
    Assert-True 'done' ([bool]$j.done)
    Assert-Eq 'files' $j.files $expectedFiles
    Assert-Eq 'dirs' $j.dirs $expectedDirs
    Assert-Eq 'logical (hardlinks counted per name, junction not followed)' $j.logical $expectedLogical
    Assert-Eq 'errors' $j.errors 0
    Assert-True 'allocated deduplicates hardlinks (allocated < logical)' ($j.allocated -gt 0 -and $j.allocated -lt $j.logical)
    $names = @($j.entries | ForEach-Object { $_.name })
    foreach ($n in @('videos','docs','empty','unicode','misc','other','hardtest','junc','zero.txt')) {
        Assert-True "top-level entry '$n'" ($names -contains $n)
    }
    Assert-True 'long directory is listed' (@($names | Where-Object { $_ -like 'long-segment-1-*' }).Count -eq 1)
    Assert-True 'junction is not followed (no double count)' ($j.files -eq $expectedFiles)

    Write-Host 'Scan hardlink-only subtree:'
    $r2 = Invoke-Da @('--scan', (Join-Path $root 'hardtest'), '--json')
    Assert-Eq 'exit code' $r2.Code 0
    $j2 = $r2.Out | ConvertFrom-Json
    Assert-Eq 'files' $j2.files 2
    Assert-Eq 'logical' $j2.logical 40000
    Assert-True 'allocated counts one inode (< logical)' ($j2.allocated -gt 0 -and $j2.allocated -lt 40000)
    Assert-Eq 'errors' $j2.errors 0

    Write-Host 'Human output:'
    $r3 = Invoke-Da @('--scan', (Join-Path $root 'videos'))
    Assert-Eq 'exit code' $r3.Code 0
    Assert-True 'human summary mentions folder' ($r3.Out -match 'big\.mkv' -and $r3.Out -match 'На диске')

    Write-Host 'Failure path:'
    $missing = Join-Path $root 'no-such-folder-xyz'
    $r4 = Invoke-Da @('--scan', $missing, '--json')
    Assert-Eq 'exit code' $r4.Code 1
    $j4 = $r4.Out | ConvertFrom-Json
    Assert-True 'done=false' (-not [bool]$j4.done)
    Assert-True 'error code set' ($j4.code -ne 0)

    Write-Host 'Version:'
    $r5 = Invoke-Da @('--version')
    Assert-Eq 'exit code' $r5.Code 0
    Assert-True 'version banner' ($r5.Out -match 'Disk Analyzer' -and $r5.Out -match '0\.1\.0')

    Write-Host 'E2E PASSED' -ForegroundColor Green
} finally {
    try {
        $junc = Join-Path $root 'junc'
        if (Test-Path -LiteralPath $junc) { cmd /c rmdir "$junc" | Out-Null }
        if (Test-Path -LiteralPath $root) { cmd /c rmdir /s /q "\\?\$root" | Out-Null }
    } catch { Write-Warning "cleanup: $_" }
}
