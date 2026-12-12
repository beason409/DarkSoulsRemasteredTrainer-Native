#Requires -Version 7.4
[CmdletBinding()]
param([string]$ZigPath = $env:DSR_ZIG_PATH)

$ErrorActionPreference = 'Stop'
$pin = Import-PowerShellDataFile -LiteralPath (Join-Path $PSScriptRoot 'Zig.psd1')
if (!$ZigPath) {
    $project = Split-Path -Parent $PSScriptRoot
    $localZig = Join-Path $project "artifacts/toolchain/$($pin.Package)/zig.exe"
    if (Test-Path -LiteralPath $localZig -PathType Leaf) {
        $ZigPath = $localZig
    } else {
        $command = Get-Command zig.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($command) { $ZigPath = $command.Source }
    }
}
if (!$ZigPath -or !(Test-Path -LiteralPath $ZigPath -PathType Leaf)) {
    throw "Zig $($pin.Version) not found. Run ./dev-tools/Install-Zig.ps1 or set -ZigPath."
}
$resolved = (Resolve-Path -LiteralPath $ZigPath).ProviderPath
$version = & $resolved version
if ($LASTEXITCODE -ne 0 -or $version -ne $pin.Version) {
    throw "Expected Zig $($pin.Version). Check -ZigPath, DSR_ZIG_PATH and PATH."
}
$resolved
