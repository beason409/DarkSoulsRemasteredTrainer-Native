#Requires -Version 7.4
[CmdletBinding()]
param([string]$ZigPath = $env:DSR_ZIG_PATH)

$ErrorActionPreference = 'Stop'
if (!$IsWindows -or ![Environment]::Is64BitProcess) {
    throw 'Use 64-bit PowerShell on Windows.'
}

$project = Split-Path -Parent $PSScriptRoot
$zig = & (Join-Path $PSScriptRoot 'Resolve-Zig.ps1') -ZigPath $ZigPath
$pin = Import-PowerShellDataFile -LiteralPath (Join-Path $PSScriptRoot 'Zig.psd1')
$source = Join-Path $project 'src/DarkSoulsRemasteredTrainer.Native'
$zigRoot = Split-Path -Parent $zig
Write-Host "PowerShell $($PSVersionTable.PSVersion) | Zig $($pin.Version) | x86_64-windows-gnu"
Write-Host "Compiler: $zig"
foreach ($path in 'TrainerWindow.cpp', 'Trainer.rc', 'Trainer.manifest', 'Assets/App.ico', 'vendor/puff.c', 'vendor/puff.h') {
    if (!(Test-Path -LiteralPath (Join-Path $source $path) -PathType Leaf)) { throw "Missing source file: $path" }
}
foreach ($path in 'LICENSE', 'lib/libc/include/any-windows-any/windows.h', 'lib/libcxx/include/vector',
                  'lib/libcxx/LICENSE.TXT', 'lib/libcxxabi/LICENSE.TXT', 'lib/libunwind/LICENSE.TXT',
                  'lib/libc/mingw/COPYING', 'lib/libc/musl/COPYRIGHT') {
    if (!(Test-Path -LiteralPath (Join-Path $zigRoot $path) -PathType Leaf)) {
        throw "Incomplete Zig installation: $path"
    }
}
Write-Host 'Build prerequisites found. Run ./tools/Build-Native.ps1 -DebugBuild -RunChecks.'
