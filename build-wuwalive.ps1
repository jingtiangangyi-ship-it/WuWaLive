param(
    [string]$OutputDirectory,
    [string]$WuWaCameraRepo = $PSScriptRoot,
    [string]$ImGuiRoot = (Join-Path $PSScriptRoot 'third_party\imgui'),
    [string]$VcRoot
)
$ErrorActionPreference = 'Stop'

$liveRoot = $PSScriptRoot
$src = Join-Path $liveRoot 'source'
$camSrc = Join-Path $WuWaCameraRepo 'source'
. "$camSrc\toolchain.ps1" -VcRoot $VcRoot

$out = Join-Path $liveRoot 'build'
if ($OutputDirectory) {
    $out = [IO.Path]::GetFullPath($OutputDirectory)
    if (Test-Path -LiteralPath $out) { throw "Preserve previous WuWaLive build: $out" }
}
if (!(Test-Path -LiteralPath $out)) {
    $null = New-Item -ItemType Directory -Path $out
}

foreach ($req in @('WuWaLiveCatalog.txt', 'WuWaLiveRoleMap.txt', 'WuWaLiveHost.bin', 'WuWaLiveSourceMeshes.txt', 'WuWaLiveAvatars.png', 'WuWaLiveAvatars.hpp')) {
    $p = Join-Path $src $req
    if (!(Test-Path -LiteralPath $p)) { throw "Missing required embedded asset: $p" }
}

$rcOut = Join-Path $out 'WuWaLive.res'
& "$kit\bin\$sdk\x64\rc.exe" /nologo ('/I' + $src) ('/fo' + $rcOut) (Join-Path $src 'WuWaLive.rc') *> (Join-Path $out 'rc.log')
if ($LASTEXITCODE -ne 0) { Get-Content -LiteralPath (Join-Path $out 'rc.log'); throw 'WuWaLive resource compilation failed.' }

$args = @(
    '/nologo', '/std:c++latest', '/EHsc', '/W4', '/WX', '/O2', '/GL', '/GR-', '/Gw', '/Gy', '/MT', '/utf-8',
    ('/I' + $vc + '\include'),
    ('/I' + $src),
    ('/I' + $camSrc + '\dependencies\include'),
    ('/external:I' + $camSrc + '\overlay-sdk'),
    ('/external:I' + $camSrc + '\vendor\reshade\include'),
    '/external:W0'
)
foreach ($p in @('ucrt', 'shared', 'um', 'winrt')) { $args += ('/I' + $kit + '\Include\' + $sdk + '\' + $p) }

$links = @(
    '/link', '/LTCG',
    # Keep the F11 test entry callable by address after link-time optimization.
    '/INCLUDE:?configure@wuwa_live_f11@@YAXPEAUHINSTANCE__@@PEB_WP6AXPEBD@Z@Z',
    ('/LIBPATH:' + $vc + '\lib\x64'),
    ('/LIBPATH:' + $kit + '\Lib\' + $sdk + '\ucrt\x64'),
    ('/LIBPATH:' + $kit + '\Lib\' + $sdk + '\um\x64'),
    '/OPT:REF', '/OPT:ICF', '/DYNAMICBASE', '/NXCOMPAT', ('/MAP:' + (Join-Path $out 'WuWaLive.map')),
    'kernel32.lib', 'user32.lib', 'bcrypt.lib', 'ole32.lib', 'windowscodecs.lib',
    (Join-Path $camSrc 'dependencies\lib\safetyhook.lib'),
    (Join-Path $camSrc 'dependencies\lib\Zydis.lib'),
    (Join-Path $camSrc 'dependencies\lib\Zycore.lib')
)

$addonPath = Join-Path $out 'WuWaLive.addon64'
$rendererDirectory = Join-Path $out 'embedded-renderer'
& (Join-Path $liveRoot 'tools\Build-WuWaLiveEmbeddedRenderer.ps1') -OutputDirectory $rendererDirectory -WuWaCameraRepo $WuWaCameraRepo -ImGuiRoot $ImGuiRoot -VcRoot $VcRoot | Out-Null
$links += @('comctl32.lib', 'imm32.lib', 'gdi32.lib')
& "$vc\bin\Hostx64\x64\cl.exe" @args /LD (Join-Path $src 'WuWaLiveAddon.cpp') (Join-Path $src 'WuWaLiveF11Canvas.cpp') $rcOut (Join-Path $rendererDirectory 'WuWaLiveEmbeddedRenderer.lib') ('/Fo' + $out + '\') ('/Fe' + $addonPath) @links *> (Join-Path $out 'build.log')
if ($LASTEXITCODE -ne 0) {
    Get-Content -LiteralPath (Join-Path $out 'build.log') -Tail 40
    throw 'WuWaLive add-on build failed.'
}

& "$vc\bin\Hostx64\x64\dumpbin.exe" /exports $addonPath *> (Join-Path $out 'exports.txt')
& "$vc\bin\Hostx64\x64\dumpbin.exe" /imports $addonPath *> (Join-Path $out 'imports.txt')

$sha = (Get-FileHash -LiteralPath $addonPath).Hash.ToLowerInvariant()
$size = (Get-Item -LiteralPath $addonPath).Length
[ordered]@{
    version = '1.0-4.0-universal'
    addon_sha256 = $sha
    addon_bytes = $size
    host_bin_sha256 = (Get-FileHash -LiteralPath (Join-Path $src 'WuWaLiveHost.bin')).Hash.ToLowerInvariant()
    catalog_sha256 = (Get-FileHash -LiteralPath (Join-Path $src 'WuWaLiveCatalog.txt')).Hash.ToLowerInvariant()
    role_map_sha256 = (Get-FileHash -LiteralPath (Join-Path $src 'WuWaLiveRoleMap.txt')).Hash.ToLowerInvariant()
    source_meshes_sha256 = (Get-FileHash -LiteralPath (Join-Path $src 'WuWaLiveSourceMeshes.txt')).Hash.ToLowerInvariant()
    avatar_png_sha256 = (Get-FileHash -LiteralPath (Join-Path $src 'WuWaLiveAvatars.png')).Hash.ToLowerInvariant()
    avatar_map_sha256 = (Get-FileHash -LiteralPath (Join-Path $src 'WuWaLiveAvatars.hpp')).Hash.ToLowerInvariant()
} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $out 'build-config.json') -Encoding UTF8

"WUWALIVE_BUILD_OK $sha $size"




