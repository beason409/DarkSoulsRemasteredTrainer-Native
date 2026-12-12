#Requires -Version 7.4
[CmdletBinding()]
param([string]$InkscapePath = 'inkscape.com')

$ErrorActionPreference = 'Stop'
$inkscape = (Get-Command $InkscapePath -CommandType Application | Select-Object -First 1).Source
$project = Split-Path -Parent $PSScriptRoot
$source = Join-Path $project 'src/DarkSoulsRemasteredTrainer.Native/Assets/App.svg'
$output = [IO.Directory]::CreateDirectory((Join-Path $project 'artifacts/icon')).FullName
$sizes = 16, 24, 32, 48, 64, 128, 256
$images = foreach ($size in $sizes) {
    $path = Join-Path $output "App-$size.png"
    & $inkscape $source --export-area-page --export-png-color-mode=RGBA_8 "--export-width=$size" "--export-height=$size" "--export-filename=$path"
    if ($LASTEXITCODE -ne 0) { throw "Inkscape failed at $size pixels." }
    $png = [IO.File]::ReadAllBytes($path)
    if ($png.Length -lt 33 -or [BitConverter]::ToString($png, 0, 8) -ne '89-50-4E-47-0D-0A-1A-0A' -or
        [Net.IPAddress]::NetworkToHostOrder([BitConverter]::ToInt32($png, 16)) -ne $size -or
        [Net.IPAddress]::NetworkToHostOrder([BitConverter]::ToInt32($png, 20)) -ne $size -or
        $png[24] -ne 8 -or $png[25] -ne 6) { throw "Unexpected PNG format at $size pixels." }
    # Copy only the critical chunks of the RGBA image, omitting text and editor metadata.
    $image = [IO.MemoryStream]::new()
    try {
        $image.Write($png, 0, 8)
        $ended = $false
        for ($i = 8; $i + 12 -le $png.Length; $i += $length + 12) {
            $length = [Net.IPAddress]::NetworkToHostOrder([BitConverter]::ToInt32($png, $i))
            if ($length -lt 0 -or $length -gt $png.Length - $i - 12) { throw 'Invalid PNG chunk.' }
            $type = [Text.Encoding]::ASCII.GetString($png, $i + 4, 4)
            if ($type -cin 'IHDR', 'IDAT', 'IEND') { $image.Write($png, $i, $length + 12) }
            if ($type -ceq 'IEND') { $ended = $true; break }
        }
        if (!$ended) { throw 'Incomplete PNG.' }
        [pscustomobject]@{ Size = $size; Bytes = $image.ToArray() }
    } finally { $image.Dispose() }
}

$stream = [IO.MemoryStream]::new()
$writer = [IO.BinaryWriter]::new($stream)
try {
    $writer.Write([uint16]0)
    $writer.Write([uint16]1)
    $writer.Write([uint16]$images.Count)
    $offset = 6 + 16 * $images.Count
    foreach ($image in $images) {
        $side = [byte]($image.Size % 256)
        $writer.Write($side)
        $writer.Write($side)
        $writer.Write([uint16]0)
        $writer.Write([uint16]1)
        $writer.Write([uint16]32)
        $writer.Write([uint32]$image.Bytes.Length)
        $writer.Write([uint32]$offset)
        $offset += $image.Bytes.Length
    }
    foreach ($image in $images) { $writer.Write([byte[]]$image.Bytes) }
    $writer.Flush()
    [IO.File]::WriteAllBytes((Join-Path $output 'App.ico'), $stream.ToArray())
} finally { $writer.Dispose() }
Write-Host 'Preview written to artifacts/icon/App.ico.'
