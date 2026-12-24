#requires -Version 5.1
<#
.SYNOPSIS
    Builds Disk Analyzer (Blood 0.0.22) into dist\DiskAnalyzer.exe.
.EXAMPLE
    .\build.ps1
    .\build.ps1 -SkipTests
    .\build.ps1 -Dev -Out dist\DiskAnalyzer-dev.exe
#>
[CmdletBinding()]
param(
    [switch]$SkipTests,
    [switch]$Dev,
    [string]$Out = ''
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$expectedVersion = '0.0.22'

function Find-Blood {
    $candidates = @()
    if ($env:BLOOD_EXE) { $candidates += $env:BLOOD_EXE }
    $cmd = Get-Command blood.exe -ErrorAction SilentlyContinue
    if ($cmd) { $candidates += $cmd.Source }
    if ($env:LOCALAPPDATA) { $candidates += (Join-Path $env:LOCALAPPDATA 'Programs\Blood\bin\blood.exe') }
    if ($env:USERPROFILE) { $candidates += (Join-Path $env:USERPROFILE '\.blood\bin\blood.exe') }
    $candidates = $candidates | Where-Object { $_ } | Select-Object -Unique
    foreach ($c in $candidates) {
        if (Test-Path -LiteralPath $c) { return $c }
    }
    return $null
}

function Find-LLVM {
    $dirs = @()
    if ($env:LLVM_HOME) { $dirs += (Join-Path $env:LLVM_HOME 'bin'); $dirs += $env:LLVM_HOME }
    $clang = Get-Command clang.exe -ErrorAction SilentlyContinue
    if ($clang) { $dirs += (Split-Path $clang.Source -Parent) }
    if ($env:LOCALAPPDATA) {
        $dirs += (Join-Path $env:LOCALAPPDATA 'Programs\LLVM\LLVM\bin')
        $dirs += (Join-Path $env:LOCALAPPDATA 'Programs\LLVM\bin')
    }
    if ($env:ProgramFiles) { $dirs += (Join-Path $env:ProgramFiles 'LLVM\bin') }
    $pf86 = [Environment]::GetEnvironmentVariable('ProgramFiles(x86)')
    if ($pf86) { $dirs += (Join-Path $pf86 'LLVM\bin') }
    foreach ($d in ($dirs | Where-Object { $_ } | Select-Object -Unique)) {
        if ((Test-Path -LiteralPath (Join-Path $d 'clang.exe')) -and (Test-Path -LiteralPath (Join-Path $d 'lld-link.exe'))) {
            return $d
        }
    }
    return $null
}

Write-Host '== Disk Analyzer build ==' -ForegroundColor Cyan
$blood = Find-Blood
if (-not $blood) {
    throw "blood.exe не найден. Установите Blood $expectedVersion или задайте переменную BLOOD_EXE с полным путём к blood.exe."
}
$versionText = (& $blood --version 2>&1 | Out-String).Trim()
Write-Host "Blood: $blood"
Write-Host "       $versionText"
if ($versionText -notmatch [regex]::Escape($expectedVersion)) {
    Write-Warning "Проект проверен на Blood $expectedVersion, установлена другая версия: $versionText"
}

$llvm = Find-LLVM
if (-not $llvm) {
    throw 'LLVM (clang.exe + lld-link.exe) не найден. Установите LLVM или добавьте его bin в PATH.'
}
$env:PATH = "$(Split-Path $blood -Parent);$llvm;$env:PATH"
if (-not $env:BLOOD_CC) { $env:BLOOD_CC = (Join-Path $llvm 'clang.exe') }
Write-Host "LLVM:  $llvm"

if (-not $Out) { $Out = if ($Dev) { 'dist\DiskAnalyzer-dev.exe' } else { 'dist\DiskAnalyzer.exe' } }
if (-not [IO.Path]::IsPathRooted($Out)) { $Out = Join-Path $root $Out }
$outDir = Split-Path $Out -Parent
if (-not (Test-Path -LiteralPath $outDir)) { New-Item -ItemType Directory -Path $outDir -Force | Out-Null }

$procName = [IO.Path]::GetFileNameWithoutExtension($Out)
$running = @(Get-Process -Name $procName -ErrorAction SilentlyContinue)
if ($running.Count -gt 0) {
    $pids = ($running | ForEach-Object { $_.Id }) -join ', '
    throw "Файл $Out занят запущенным процессом $procName (PID: $pids). Закройте приложение и повторите сборку."
}

Push-Location $root
try {
    Write-Host '[1/5] blood check' -ForegroundColor Cyan
    & $blood check
    if ($LASTEXITCODE -ne 0) { throw "blood check завершился с кодом $LASTEXITCODE" }

    if (-not $SkipTests) {
        Write-Host '[2/5] blood test' -ForegroundColor Cyan
        & $blood test
        if ($LASTEXITCODE -ne 0) { throw "blood test завершился с кодом $LASTEXITCODE" }
    } else {
        Write-Host '[2/5] blood test пропущен (-SkipTests)' -ForegroundColor Yellow
    }

    Write-Host '[3/5] blood build' -ForegroundColor Cyan
    $buildArgs = @('build', 'diskanalyzer.main')
    if ($Dev) { $buildArgs += '--dev' } else { $buildArgs += '--release' }
    $buildArgs += @('-o', $Out)
    & $blood @buildArgs
    if ($LASTEXITCODE -ne 0) { throw "blood build завершился с кодом $LASTEXITCODE" }
    if (-not (Test-Path -LiteralPath $Out)) { throw "Сборка не создала файл $Out" }

    if (-not $SkipTests) {
        Write-Host '[4/5] scripts\\e2e.ps1' -ForegroundColor Cyan
        & (Join-Path $root 'scripts\\e2e.ps1') -Exe $Out
        if ($LASTEXITCODE -ne 0) { throw "E2E завершился с кодом $LASTEXITCODE" }
    } else {
        Write-Host '[4/5] E2E пропущен (-SkipTests)' -ForegroundColor Yellow
    }

    $file = Get-Item -LiteralPath $Out
    $hash = (Get-FileHash -LiteralPath $Out -Algorithm SHA256).Hash
    Write-Host '[5/5] Готово' -ForegroundColor Green
    Write-Host "  Файл:   $($file.FullName)"
    Write-Host "  Размер: $([math]::Round($file.Length / 1KB, 1)) КБ"
    Write-Host "  SHA256: $hash"
    Write-Host "  Проверка: & '$($file.FullName)' --version"
} finally {
    Pop-Location
}
