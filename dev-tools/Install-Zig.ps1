#Requires -Version 7.4
[CmdletBinding()]
param([string]$ArchivePath)

$ErrorActionPreference = 'Stop'
if (!$IsWindows -or ![Environment]::Is64BitProcess) { throw 'Use 64-bit PowerShell on Windows.' }
$pin = Import-PowerShellDataFile -LiteralPath (Join-Path $PSScriptRoot 'Zig.psd1')
$project = Split-Path -Parent $PSScriptRoot
$root = [IO.Directory]::CreateDirectory((Join-Path $project 'artifacts/toolchain')).FullName
if ((Get-Item -LiteralPath $root).Attributes -band [IO.FileAttributes]::ReparsePoint) {
    throw 'The project toolchain directory must not be a link.'
}
$destination = Join-Path $root $pin.Package
$resolver = Join-Path $PSScriptRoot 'Resolve-Zig.ps1'
if (Test-Path -LiteralPath $destination) {
    $null = & $resolver -ZigPath (Join-Path $destination 'zig.exe')
    Write-Host "Project-local Zig $($pin.Version) is already installed."
    return
}

$stageName = 'install-' + [Guid]::NewGuid().ToString('N')
$stage = [IO.Directory]::CreateDirectory((Join-Path $root $stageName)).FullName
try {
    $zip = Join-Path $stage 'zig.zip'
    if ($ArchivePath) {
        Copy-Item -LiteralPath $ArchivePath -Destination $zip
    } else {
        Write-Host "Downloading Zig $($pin.Version) for Windows x64 from ziglang.org..."
        $ProgressPreference = 'SilentlyContinue'
        Invoke-WebRequest -Uri $pin.Url -OutFile $zip -UseBasicParsing
    }
    if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ne $pin.SHA256) {
        throw 'Zig archive SHA-256 mismatch. Nothing was installed.'
    }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::ExtractToDirectory($zip, $stage)
    $candidate = Join-Path $stage $pin.Package
    $null = & $resolver -ZigPath (Join-Path $candidate 'zig.exe')
    [IO.Directory]::Move($candidate, $destination)
    Write-Host "Installed Zig $($pin.Version) under artifacts/toolchain. System PATH was not changed."
} finally {
    $directory = Get-Item -LiteralPath $stage -ErrorAction SilentlyContinue
    $resolvedStage = (Resolve-Path -LiteralPath $stage -ErrorAction SilentlyContinue).ProviderPath
    if ($directory -and $directory.Parent.FullName -eq $root -and $resolvedStage -eq (Join-Path $root $stageName) -and
        !($directory.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        Remove-Item -LiteralPath $directory.FullName -Recurse -Force
    }
}
