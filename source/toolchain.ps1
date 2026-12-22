param([string]$VcRoot,[string]$SdkRoot,[string]$SdkVersion)
$ErrorActionPreference='Stop'
if(!$VcRoot){
    $vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if(!$vs){throw 'Install the Visual C++ x64 build tools.'}
    $VcRoot=(Get-ChildItem -LiteralPath (Join-Path $vs 'VC\Tools\MSVC') -Directory | Sort-Object {[version]$_.Name} -Descending | Select-Object -First 1).FullName
}
if(!$SdkRoot){$SdkRoot=Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10'}
if(!$SdkVersion){$SdkVersion=(Get-ChildItem -LiteralPath "$SdkRoot\Include" -Directory | Where-Object {Test-Path -LiteralPath "$($_.FullName)\um\Windows.h"} | Sort-Object {[version]$_.Name} -Descending | Select-Object -First 1).Name}
$vc=$VcRoot;$kit=$SdkRoot;$sdk=$SdkVersion
if(!(Test-Path -LiteralPath "$vc\bin\Hostx64\x64\cl.exe") -or !(Test-Path -LiteralPath "$kit\Lib\$sdk\um\x64\kernel32.lib")){throw 'Incomplete x64 compiler or Windows SDK.'}
