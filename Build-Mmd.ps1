[CmdletBinding()]
param([string]$BuildDirectory, [string]$Profiles)
$ErrorActionPreference = 'Stop'
if (!$BuildDirectory) { $BuildDirectory = Join-Path $PSScriptRoot 'build-live' }
$build = (Resolve-Path $BuildDirectory).Path
$dst = "$build\mmd"
$poser = "$PSScriptRoot\third_party\WuWa-Poser"
$game = "$poser\runtime\game_integration"
$native = "$poser\runtime\owned_mmd\native"
$deps = "$PSScriptRoot\source\dependencies"
. "$PSScriptRoot\source\toolchain.ps1"
New-Item -ItemType Directory -Path $dst -Force | Out-Null
$flags = @('/nologo','/std:c++latest','/EHsc','/O2','/MT','/utf-8','/D_CRT_SECURE_NO_WARNINGS',"/I$vc\include","/I$PSScriptRoot\source","/I$deps\include","/I$game")
foreach ($part in 'ucrt','shared','um','winrt') { $flags += "/I$kit\Include\$sdk\$part" }
$link = @('/link',"/LIBPATH:$vc\lib\x64","/LIBPATH:$kit\Lib\$sdk\ucrt\x64","/LIBPATH:$kit\Lib\$sdk\um\x64",'user32.lib','bcrypt.lib','psapi.lib')
function Build-Component([string]$name, [string]$file, [string[]]$options, [string[]]$libs) {
    if ($name.EndsWith('.dll')) { $options += '/LD' }
    & "$vc\bin\Hostx64\x64\cl.exe" @flags @options $file "/Fo$dst\$name.obj" "/Fe$dst\$name" @link @libs
    if ($LASTEXITCODE) { throw "Compilation failed for $name" }
}
Build-Component 'mmd_body_compile.exe' "$PSScriptRoot\body\tools\mmd_body_compile.cpp" @('/std:c++17')
Build-Component 'native_graph_discovery.dll' "$game\native_graph_discovery.cpp" @('/std:c++17')
Build-Component 'native_identity_bootstrap.dll' "$game\native_identity_bootstrap.cpp" @('/std:c++17')
Build-Component 'observer_installer.exe' "$game\observer_installer.cpp"
Build-Component 'scene_playback_installer.exe' "$native\session_installer.cpp" @('/Zc:char8_t-')
Build-Component 'scene_playback_observer.dll' "$native\session_observer.cpp" @('/Zc:char8_t-') @("$build\out\WuWaLive.lib",'/DELAYLOAD:WuWaLive.addon64','delayimp.lib')
$libs = @('/STACK:4194304',"$deps\lib\safetyhook.lib","$deps\lib\Zydis.lib","$deps\lib\Zycore.lib")
Build-Component 'skin.exe' "$PSScriptRoot\skin\skin.cpp" @() $libs
$res = @()
if ($Profiles) {
    foreach ($entry in 'drape/profiles','layers/profiles','physics/surfaces') {
        $folder = Split-Path $entry
        $resource = "$dst\$folder.res"
        & "$kit\bin\$sdk\x64\rc.exe" /nologo "/I$Profiles\$folder" "/fo$resource" "$PSScriptRoot\worker\$entry.rc"
        if ($LASTEXITCODE) { throw "Missing $entry data" }
        $res += $resource
    }
} else { Write-Warning 'Worker compiled without embedded cloth profiles.' }
Build-Component 'worker.exe' "$PSScriptRoot\worker\worker.cpp" (@('/DFAST','/DWLSF_EMBED') + $res) $libs
$csc = [IO.Path]::GetFullPath("$vc\..\..\..\..\MSBuild\Current\Bin\Roslyn\csc.exe")
$net = (Get-ChildItem "$env:ProgramFiles\dotnet\shared\Microsoft.NETCore.App\10.*" -Directory | Sort-Object {[version]$_.Name} -Descending | Select-Object -First 1).FullName
if (!$net) { throw '.NET 10 required' }
$refs = Get-ChildItem $net -Filter '*.dll' | Where-Object { $_.Name -match '^(System\.|mscorlib|netstandard|Microsoft.CSharp)' -and $_.Name -notmatch 'Native|clrgc|clretwrc' } | ForEach-Object { "/r:$($_.FullName)" }
$files = (Get-ChildItem "$poser\Services" -Filter '*.cs').FullName
$compat = "$poser\runtime\generated\GameCompat.generated.cs"
& $csc /noconfig /nologo /target:exe /langversion:preview /nostdlib+ /nullable:enable /optimize+ "/out:$dst\StudioSession.dll" @refs "$poser\GlobalUsings.cs" $compat @files "$PSScriptRoot\session39\StudioSession.cs"
if ($LASTEXITCODE) { throw 'StudioSession compilation failed' }
'{"runtimeOptions":{"tfm":"net10.0","framework":{"name":"Microsoft.NETCore.App","version":"10.0.0"}}}' | Set-Content "$dst\StudioSession.runtimeconfig.json" -Encoding ASCII
& $csc /noconfig /nologo /target:library /nostdlib+ /optimize+ "/out:$dst\WwPoser.ScenePlayback.ManagedBridge.dll" "/reference:$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\mscorlib.dll" "$PSScriptRoot\session39\StudioBridge.cs" $compat
if ($LASTEXITCODE) { throw 'StudioBridge compilation failed' }
