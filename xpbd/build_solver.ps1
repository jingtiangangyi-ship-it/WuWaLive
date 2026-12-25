param(
    [string]$LiveSourceDir = (Join-Path (Split-Path $PSScriptRoot -Parent) 'source'),
    [string]$OutputPath = (Join-Path $PSScriptRoot 'build\xpbd_solver.exe')
)
$ErrorActionPreference = 'Stop'
$liveSrc = (Resolve-Path -LiteralPath $LiveSourceDir).Path
$OutputPath = [IO.Path]::GetFullPath($OutputPath)
$out = Split-Path -Parent $OutputPath
$null = New-Item -ItemType Directory -Path $out -Force
$camSrc = 'D:\WuWaCamera-Action08-20261113\source'
. "$camSrc\toolchain.ps1"

$options = @('/nologo','/std:c++latest','/EHsc','/W4','/WX','/O2','/fp:fast','/arch:AVX2','/MT','/utf-8',
    ('/I'+$vc+'\include'), ('/I'+$liveSrc),
    ('/I'+$camSrc+'\dependencies\include'), ('/external:I'+$camSrc+'\vendor\reshade\include'), '/external:W0')
foreach ($part in @('ucrt','shared','um','winrt')) { $options += ('/I'+$kit+'\Include\'+$sdk+'\'+$part) }
$links = @('/link', ('/LIBPATH:'+$vc+'\lib\x64'), ('/LIBPATH:'+$kit+'\Lib\'+$sdk+'\ucrt\x64'), ('/LIBPATH:'+$kit+'\Lib\'+$sdk+'\um\x64'),
    'kernel32.lib','user32.lib')

& "$vc\bin\Hostx64\x64\cl.exe" @options (Join-Path $PSScriptRoot 'cpp\xpbd_solver.cpp') `
    (Join-Path $PSScriptRoot 'cpp\native_clip_io.cpp') ('/Fo'+$out+'\') ('/Fe'+$OutputPath) @links
if ($LASTEXITCODE) { throw 'MSVC build failed' }
$sha = (Get-FileHash -LiteralPath $OutputPath -Algorithm SHA256).Hash.ToLowerInvariant()
"XPBD_SOLVER_BUILD_OK $sha $((Get-Item -LiteralPath $OutputPath).Length)"
