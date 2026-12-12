#requires -Version 7.4
[CmdletBinding()]
param(
    [string]$ZigPath = $env:DSR_ZIG_PATH,
    [switch]$RunChecks,
    [switch]$SessionWatchOnly,
    [switch]$DebugBuild,
    [switch]$DebugRun
)

$ErrorActionPreference = 'Stop'
if (!$IsWindows -or ![Environment]::Is64BitProcess) {
    throw 'Build-Native requires 64-bit PowerShell on Windows.'
}
$debug = $DebugBuild -or $DebugRun
if ($debug -and $SessionWatchOnly) {
    throw 'Use -SessionWatchOnly separately from -DebugBuild or -DebugRun.'
}

$root = Split-Path $PSScriptRoot -Parent
$source = Join-Path $root 'src/DarkSoulsRemasteredTrainer.Native'
$output = Join-Path $root 'artifacts/native'
$objects = Join-Path $output $(if ($debug) { 'debug/obj' } else { 'obj' })
$release = Join-Path $output $(if ($debug) { 'debug/win-x64' } else { 'win-x64' })
$ZigPath = & (Join-Path $root 'dev-tools/Resolve-Zig.ps1') -ZigPath $ZigPath

function Invoke-Zig([string[]]$Arguments, [string]$Step) {
    & $ZigPath @Arguments
    if ($LASTEXITCODE -ne 0) { throw "Native build failed during $Step." }
}

function Get-NativeImports([string]$Path, [switch]$ReadOnlyConsole) {
    Add-Type -AssemblyName System.Reflection.Metadata
    $file = [IO.File]::OpenRead($Path)
    $reader = [Reflection.PortableExecutable.PEReader]::new($file)
    try {
        $headers = $reader.PEHeaders
        $expectedSubsystem = if ($ReadOnlyConsole) { 'WindowsCui' } else { 'WindowsGui' }
        if ($headers.CoffHeader.Machine -ne 'Amd64' -or $headers.PEHeader.Subsystem -ne $expectedSubsystem -or $headers.CorHeader) {
            throw "Expected a native x64 $expectedSubsystem executable."
        }
        $mitigations = $headers.PEHeader.DllCharacteristics
        foreach ($flag in 'DynamicBase', 'NxCompatible', 'HighEntropyVirtualAddressSpace') {
            if (($mitigations -band [Reflection.PortableExecutable.DllCharacteristics]$flag) -eq 0) {
                throw "The native executable is missing the $flag flag."
            }
        }
        $debugRecords = $reader.ReadDebugDirectory().Where({ $_.Type -in 'CodeView', 'EmbeddedPortablePdb' })
        if ($debug -and !$debugRecords.Count) {
            throw 'The debug executable is missing its debug record.'
        }
        if (!$debug -and $debugRecords.Count) {
            throw 'The distribution executable contains debug records.'
        }
        if ($headers.PEHeader.DelayImportTableDirectory.RelativeVirtualAddress) {
            throw 'The executable has unexpected delay-loaded dependencies.'
        }
        $imports = $reader.GetSectionData($headers.PEHeader.ImportTableDirectory.RelativeVirtualAddress).GetReader()
        $hasReadMemory = $false
        while ($imports.RemainingBytes -ge 20) {
            $lookup = $imports.ReadUInt32()
            $timestamp = $imports.ReadUInt32()
            $forwarder = $imports.ReadUInt32()
            $nameRva = $imports.ReadInt32()
            $iat = $imports.ReadUInt32()
            if (($lookup -bor $timestamp -bor $forwarder -bor $nameRva -bor $iat) -eq 0) {
                if ($ReadOnlyConsole -and !$hasReadMemory) { throw 'The recorder must use the process read API.' }
                return
            }
            $nameReader = $reader.GetSectionData($nameRva).GetReader()
            $nameBytes = [Collections.Generic.List[byte]]::new()
            while ($nameReader.RemainingBytes -gt 0 -and ($character = $nameReader.ReadByte()) -ne 0) {
                $nameBytes.Add($character)
            }
            $name = [Text.Encoding]::ASCII.GetString($nameBytes.ToArray())
            if ($name -notmatch '^(?i:(api-ms-win-[a-z0-9-]+|kernel32|ntdll|advapi32|bcrypt|user32|gdi32|comctl32|dwmapi|shell32|ole32|msvcrt|ucrtbase)\.dll)$') {
                throw "Unexpected runtime dependency $name."
            }
            if ($ReadOnlyConsole) {
                $thunkRva = if ($lookup) { $lookup } else { $iat }
                $thunks = $reader.GetSectionData([int]$thunkRva).GetReader()
                while (($entry = $thunks.ReadUInt64()) -ne 0) {
                    if ($entry -gt [int]::MaxValue) { throw 'The recorder has an unverified ordinal import.' }
                    $symbolReader = $reader.GetSectionData([int]$entry + 2).GetReader()
                    $symbolBytes = [Collections.Generic.List[byte]]::new()
                    while ($symbolReader.RemainingBytes -gt 0 -and ($character = $symbolReader.ReadByte()) -ne 0) {
                        $symbolBytes.Add($character)
                    }
                    $symbol = [Text.Encoding]::ASCII.GetString($symbolBytes.ToArray())
                    if ($symbol -match '^(WriteProcessMemory|NtWriteVirtualMemory|VirtualAllocEx|VirtualProtectEx|VirtualFreeEx|CreateRemoteThread(Ex)?|QueueUserAPC|SetThreadContext|SuspendThread|DebugActiveProcess|SendInput|keybd_event|mouse_event)$') {
                        throw "The read-only recorder imports $symbol."
                    }
                    if ($symbol -eq 'ReadProcessMemory') { $hasReadMemory = $true }
                }
            }
            $name
        }
        throw 'The native import table did not end with a terminator.'
    } finally {
        $reader.Dispose()
    }
}

foreach ($directory in $objects, $release) { [IO.Directory]::CreateDirectory($directory) | Out-Null }
$oldGlobalCache = $env:ZIG_GLOBAL_CACHE_DIR
$oldLocalCache = $env:ZIG_LOCAL_CACHE_DIR
try {
    $env:ZIG_GLOBAL_CACHE_DIR = Join-Path $output 'zig-global-cache'
    $env:ZIG_LOCAL_CACHE_DIR = Join-Path $output 'zig-cache'
    $target = @('-target', 'x86_64-windows-gnu')
    # Zig 0.15.2's Windows LTO builds can terminate during C++ exception handling.
    $buildFlags = if ($debug) { @('-O0', '-g', '-gcodeview') } else { @('-Oz', '-g0', '-DNDEBUG') }
    $compileFlags = $target + $buildFlags + @('-Wall', '-Wextra', '-DUNICODE', '-D_UNICODE',
        '-DWIN32_LEAN_AND_MEAN', '-DNOMINMAX', '-D_WIN32_WINNT=0x0a00', '-ffunction-sections', '-fdata-sections',
        '-I', $source)
    if (!$debug) { $compileFlags += @("-ffile-prefix-map=$root=.", "-fmacro-prefix-map=$root=.") }
    $linkMode = if ($debug) { @('-g', '-gcodeview') } else { @('-Oz', '-g0', '-s') }
    $linkFlags = $target + $linkMode + @('-static', '-Wl,--dynamicbase,--nxcompat,--high-entropy-va,--gc-sections')
    if ($SessionWatchOnly) {
        $watchFolder = Join-Path $output 'session-watch'
        [IO.Directory]::CreateDirectory($watchFolder) | Out-Null
        $watchCore = Join-Path $objects 'SessionWatch.GameSession.o'
        $watchMain = Join-Path $objects 'SessionWatch.o'
        Invoke-Zig (@('c++', '-std=c++20') + $compileFlags + @('-c', (Join-Path $source 'GameSession.cpp'), '-o', $watchCore)) 'session recorder core'
        Invoke-Zig (@('c++', '-std=c++20') + $compileFlags + @('-c', (Join-Path $PSScriptRoot 'DsrSessionWatch/SessionWatch.cpp'), '-o', $watchMain)) 'session recorder'
        $watchExe = Join-Path $watchFolder 'DsrSessionWatch.exe'
        Invoke-Zig (@('c++') + $linkFlags + @('-municode', '-Wl,--subsystem,console', $watchCore, $watchMain,
            '-ladvapi32', '-lbcrypt', '-o', $watchExe)) 'session recorder link'
        $imports = @(Get-NativeImports $watchExe -ReadOnlyConsole)
        if ($RunChecks) {
            & $watchExe --self-test
            if ($LASTEXITCODE -ne 0) { throw 'Read-only session recorder checks failed.' }
        }
        [pscustomobject]@{ Executable = $watchExe; Bytes = (Get-Item -LiteralPath $watchExe).Length; Imports = $imports -join ', ' }
        return
    }
    $libraries = @('-lcomctl32', '-lgdi32', '-luser32', '-ldwmapi', '-ladvapi32', '-lbcrypt')
    $common = @()
    $window = $null
    foreach ($file in Get-ChildItem -LiteralPath $source -File -Filter '*.cpp' | Sort-Object Name) {
        $obj = Join-Path $objects ($file.BaseName + '.o')
        Invoke-Zig (@('c++', '-std=c++20') + $compileFlags + @('-c', $file.FullName, '-o', $obj)) $file.Name
        if ($file.Name -eq 'TrainerWindow.cpp') { $window = $obj }
        else { $common += $obj }
    }
    foreach ($file in Get-ChildItem -LiteralPath $source -File -Filter '*.S' | Sort-Object Name) {
        $obj = Join-Path $objects ($file.BaseName + '.o')
        Invoke-Zig (@('cc') + $target + @('-c', $file.FullName, '-o', $obj)) $file.Name
        $common += $obj
    }
    if (!$window) { throw 'TrainerWindow.cpp is missing.' }
    $puff = Join-Path $objects 'puff.o'
    Invoke-Zig (@('cc', '-std=c11') + $compileFlags + @('-c', (Join-Path $source 'vendor/puff.c'), '-o', $puff)) 'puff.c'
    $common += $puff
    $resource = Join-Path $objects 'Trainer.res'
    Invoke-Zig @('rc', '/c', '65001', '/:auto-includes', 'gnu', '/i', $source, '/fo', $resource,
        (Join-Path $source 'Trainer.rc')) 'Trainer.rc'
    $exe = Join-Path $release 'DarkSoulsRemasteredTrainer.exe'
    Invoke-Zig (@('c++') + $linkFlags + @('-municode', '-Wl,--subsystem,windows', $window, $resource) +
        $common + $libraries + @('-lshell32', '-o', $exe)) 'trainer link'

    $imports = @(Get-NativeImports $exe)
    if ($debug -and !(Test-Path -LiteralPath ([IO.Path]::ChangeExtension($exe, '.pdb')) -PathType Leaf)) {
        throw 'The debug build did not generate a PDB.'
    }
    $zigRoot = Split-Path $ZigPath -Parent
    $licenseSources = [ordered]@{
        'puff (zlib)' = Join-Path $source 'vendor/puff.h'
        'Zig' = Join-Path $zigRoot 'LICENSE'
        'LLVM libc++' = Join-Path $zigRoot 'lib/libcxx/LICENSE.TXT'
        'LLVM libc++abi' = Join-Path $zigRoot 'lib/libcxxabi/LICENSE.TXT'
        'LLVM libunwind' = Join-Path $zigRoot 'lib/libunwind/LICENSE.TXT'
        'MinGW-w64' = Join-Path $zigRoot 'lib/libc/mingw/COPYING'
        'musl notices referenced by Zig compiler_rt math sources' = Join-Path $zigRoot 'lib/libc/musl/COPYRIGHT'
    }
    $notices = foreach ($library in $licenseSources.GetEnumerator()) {
        "===== $($library.Key) ====="
        [IO.File]::ReadAllText($library.Value)
        ''
    }
    $notices | Set-Content -LiteralPath (Join-Path $release 'THIRD-PARTY-NOTICES.txt') -Encoding utf8

    if ($RunChecks) {
        $testObjects = @()
        foreach ($file in Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'DsrNativeChecks') -File -Filter '*.cpp' | Sort-Object Name) {
            $obj = Join-Path $objects ($file.BaseName + '.test.o')
            Invoke-Zig (@('c++', '-std=c++20') + $compileFlags + @('-c', $file.FullName, '-o', $obj)) $file.Name
            $testObjects += $obj
        }
        $checksFolder = if ($debug) { Join-Path $output 'debug' } else { $output }
        $checks = Join-Path $checksFolder 'DsrNativeChecks.exe'
        Invoke-Zig (@('c++') + $linkFlags + $testObjects + $common + $libraries + @('-o', $checks)) 'check link'
        & $checks
        if ($LASTEXITCODE -ne 0) { throw 'Native checks failed.' }
    }
    if ($DebugRun) {
        Start-Process -FilePath $exe -WorkingDirectory $root -WindowStyle Normal -PassThru |
            Select-Object -Property Id, ProcessName
    }
    [pscustomobject]@{ Executable = $exe; Bytes = (Get-Item -LiteralPath $exe).Length; Imports = $imports -join ', ' }
} finally {
    $env:ZIG_GLOBAL_CACHE_DIR = $oldGlobalCache
    $env:ZIG_LOCAL_CACHE_DIR = $oldLocalCache
}
