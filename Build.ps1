[CmdletBinding()]
param([string]$Assets, [string]$OutputDirectory)
$ErrorActionPreference = 'Stop'
if (!$OutputDirectory) { $OutputDirectory = Join-Path $PSScriptRoot 'build-live' }
$out = [IO.Path]::GetFullPath($OutputDirectory)
if (Test-Path $out) { throw 'Use a new output directory.' }
New-Item -ItemType Directory $out | Out-Null
foreach ($path in 'tools','source','session39','third_party','build-wuwalive.ps1') {
    Copy-Item "$PSScriptRoot\$path" $out -Recurse
}
if ($Assets) {
    foreach ($file in 'WuWaLiveAvatars.png','WuWaLiveOral.bin','WuWaLiveOral.hpp','WuWaLiveTongueMesh.hpp') {
        Copy-Item "$Assets\source\$file" "$out\source"
    }
    Copy-Item "$Assets\layout" $out -Recurse
} else {
    Write-Warning 'Source-only build without avatar art, oral profiles or 3D preview layouts.'
    Add-Type -AssemblyName System.Drawing
    $atlas = New-Object Drawing.Bitmap 1024,1024
    $atlas.Save("$out\source\WuWaLiveAvatars.png",[Drawing.Imaging.ImageFormat]::Png)
    $atlas.Dispose()
    [IO.File]::WriteAllBytes("$out\source\WuWaLiveOral.bin",[byte[]]@())
    $rc = "$out\source\WuWaLive.rc"
    $entries = Get-Content $rc | Where-Object { $_ -notmatch 'layout/' }
    Set-Content $rc $entries -Encoding ASCII
}
& "$out\tools\Build-WuWaLiveHost.ps1"
& "$out\build-wuwalive.ps1" -OutputDirectory "$out\out"
