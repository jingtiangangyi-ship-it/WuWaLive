[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$OutputDirectory,
    [string]$WuWaCameraRepo = (Split-Path $PSScriptRoot -Parent),
    [string]$ImGuiRoot = (Join-Path (Split-Path $PSScriptRoot -Parent) 'third_party\imgui'),
    [string]$VcRoot
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$src = Join-Path $root 'source'
$cameraSource = Join-Path (Resolve-Path -LiteralPath $WuWaCameraRepo).Path 'source'
$imgui = (Resolve-Path -LiteralPath $ImGuiRoot).Path
$out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
. (Join-Path $cameraSource 'toolchain.ps1') -VcRoot $VcRoot

$imguiSources = @('imgui.cpp', 'imgui_draw.cpp', 'imgui_widgets.cpp', 'imgui_tables.cpp')
$imguiHeaders = @('imgui.h', 'imgui_internal.h', 'imconfig.h', 'imstb_rectpack.h', 'imstb_textedit.h', 'imstb_truetype.h')
$panelSources = @('WuWaLiveEmbeddedRenderer.cpp', 'WuWaLivePanel.hpp', 'WuWaLiveUiTheme.hpp', 'WuWaLiveFaceEditor.hpp', 'WuWaLiveFaceQuick.hpp')
$version = Select-String -LiteralPath (Join-Path $imgui 'imgui.h') -Pattern '^#define\s+IMGUI_VERSION_NUM\s+19210\s*$'
if (!$version) { throw "Expected Dear ImGui 1.92.1 in $imgui" }

$externalFiles = ($imguiSources + $imguiHeaders) | ForEach-Object { Join-Path $imgui $_ }
$panelFiles = $panelSources | ForEach-Object { Join-Path $src $_ }
$inputs = ($externalFiles + $panelFiles) | ForEach-Object { [IO.File]::ReadAllText($_) }
$tokens = [Collections.Generic.SortedSet[string]]::new([StringComparer]::Ordinal)
$localMacros = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
foreach ($inputText in $inputs) {
    foreach ($match in [regex]::Matches($inputText, '\b(?:Im[A-Z][A-Za-z0-9_]*|GImGui)\b')) {
        [void]$tokens.Add($match.Value)
    }
    foreach ($match in [regex]::Matches($inputText, '(?m)^\s*#\s*define\s+(Im[A-Z][A-Za-z0-9_]*)\b')) {
        [void]$localMacros.Add($match.Groups[1].Value)
    }
}

$library = Join-Path $out 'WuWaLiveEmbeddedRenderer.lib'
if (Test-Path -LiteralPath $library) { throw "Preserve previous WuWaLive renderer build: $library" }
[void][IO.Directory]::CreateDirectory($out)
$config = Join-Path $out 'WuWaLiveEmbeddedImGuiConfig.h'
$forcedIncludes = @(
    '#pragma once',
    '#define IMGUI_DISABLE_WIN32_DEFAULT_CLIPBOARD_FUNCTIONS',
    '#define IMGUI_DISABLE_WIN32_DEFAULT_IME_FUNCTIONS',
    '#define IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS',
    'struct WuWaLiveEmbedded_ImGuiContext;',
    'struct WuWaLiveEmbedded_ImDrawCmd;',
    'struct WuWaLiveEmbedded_ImDrawList;',
    'extern thread_local WuWaLiveEmbedded_ImGuiContext* WuWaLiveEmbedded_GImGui;',
    'using WuWaLiveEmbedded_ImTextureID = unsigned long long;',
    'using WuWaLiveEmbedded_ImDrawIdx = unsigned short;',
    'using WuWaLiveEmbedded_ImDrawCallback = void(*)(const WuWaLiveEmbedded_ImDrawList*, const WuWaLiveEmbedded_ImDrawCmd*);'
)
foreach ($token in $tokens) {
    # File-local preprocessor macros and ImQsort's static inline helper have no external symbols.
    if (!$localMacros.Contains($token) -and $token -cne 'ImQsort') {
        $forcedIncludes += "#define $token WuWaLiveEmbedded_$token"
    }
}
[IO.File]::WriteAllLines($config, $forcedIncludes, [Text.Encoding]::ASCII)

$bin = Join-Path $vc 'bin\Hostx64\x64'
$flags = @(
    '/nologo', '/c', '/std:c++latest', '/EHsc', '/O2', '/GR-', '/Gw', '/Gy', '/MT', '/utf-8',
    '/DWIN32_LEAN_AND_MEAN', '/DNOMINMAX', ('/FI' + $config),
    ('/I' + $vc + '\include'), ('/I' + $imgui), ('/I' + $src),
    ('/I' + $cameraSource + '\dependencies\include'),
    ('/external:I' + $cameraSource + '\vendor\reshade\include'), '/external:W0'
)
foreach ($part in @('ucrt', 'shared', 'um', 'winrt')) { $flags += "/I$kit\Include\$sdk\$part" }

$objects = @()
foreach ($file in (($imguiSources | ForEach-Object { Join-Path $imgui $_ }) + (Join-Path $src 'WuWaLiveEmbeddedRenderer.cpp'))) {
    $name = [IO.Path]::GetFileNameWithoutExtension($file)
    $object = Join-Path $out ($name + '.obj')
    $log = Join-Path $out ($name + '.log')
    $warnings = @(if ($name -ceq 'WuWaLiveEmbeddedRenderer') { '/W4', '/WX' } else { '/W3' })
    & (Join-Path $bin 'cl.exe') @flags @warnings ('/Fo' + $object) $file *> $log
    if ($LASTEXITCODE -ne 0) {
        Get-Content -LiteralPath $log -Tail 60
        throw "Private ImGui compilation failed in $file"
    }
    $objects += $object
}

$log = Join-Path $out 'lib.log'
& (Join-Path $bin 'lib.exe') /nologo ('/OUT:' + $library) @objects *> $log
if ($LASTEXITCODE -ne 0) {
    Get-Content -LiteralPath $log -Tail 60
    throw 'Private ImGui static library creation failed.'
}
Set-Content -LiteralPath (Join-Path $out 'objects.txt') -Value $objects -Encoding UTF8
$library
