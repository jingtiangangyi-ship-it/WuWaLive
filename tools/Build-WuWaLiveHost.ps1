[CmdletBinding()]
param([string]$OutputDirectory)

$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath((Split-Path $PSScriptRoot -Parent))
if (!$OutputDirectory) { $OutputDirectory = Join-Path $root 'build-host' }
$rootPrefix = $root.TrimEnd('\') + '\'
$framework = 'C:\Windows\Microsoft.NET\Framework64\v4.0.30319'
$compiler = Join-Path $framework 'csc.exe'
$mscorlib = Join-Path $framework 'mscorlib.dll'

function Assert-WorkspacePath([string]$Path) {
    $absolute = [IO.Path]::GetFullPath($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path))
    if (!$absolute.Equals($root, [StringComparison]::OrdinalIgnoreCase) -and
        !$absolute.StartsWith($rootPrefix, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Build path must be inside $root"
    }
    $cursor = $absolute
    while ($true) {
        $entry = Get-Item -LiteralPath $cursor -Force -ErrorAction SilentlyContinue
        if ($entry -and ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Build path passes through a reparse point: $cursor"
        }
        if ($cursor.Equals($root, [StringComparison]::OrdinalIgnoreCase)) { break }
        $cursor = [IO.Path]::GetDirectoryName($cursor)
    }
    return $absolute
}

$output = Assert-WorkspacePath $OutputDirectory
$dll = Assert-WorkspacePath (Join-Path $output 'WuWaLive.Host.dll')
$bin = Assert-WorkspacePath (Join-Path $root 'source\WuWaLiveHost.bin')
$source = Join-Path $root 'source\WuWaLiveHost.cs'
$probeSource = Join-Path $root 'source\WuWaLiveBoneProbes.cs'
$poseSource = Join-Path $root 'source\WuWaLivePoseStudio.cs'
$compatSource = Assert-WorkspacePath (Join-Path $output 'StudioCompat.g.cs')
$compatLine = Select-String -LiteralPath "$root\third_party\WuWa-Poser\runtime\generated\GameCompat.generated.cs" -SimpleMatch 'internal const string CompatibilityId ='
if (@($compatLine).Count -ne 1) { throw 'Missing Studio compatibility ID' }
$studioSource = Join-Path $root 'source\WuWaLiveStudio.cs'
$cinemaSource = Join-Path $root 'source\WuWaLiveCinema.cs'
$crossSource = Join-Path $root 'source\WuWaLiveCrossAnim.cs'
$physicsSource = Join-Path $root 'source\WuWaLiveCrossPhysics.cs'
$effectsSource = Join-Path $root 'source\WuWaLiveCrossEffects.cs'
$gripSource = Join-Path $root 'source\WuWaLivePropGrip.cs'
$gripProfiles = Join-Path $root 'source\WuWaLivePropContactProfiles.tsv'
$instrumentSource = Join-Path $root 'source\WuWaLiveInstrumentAnchors.cs'
$oralData = Join-Path $root 'source\WuWaLiveOral.bin'
$oralSource = Join-Path $root 'source\WuWaLiveOral.cs'
$mouthAnchors = Join-Path $root 'source\WuWaLiveMouthAnchors.tsv'
[void][IO.Directory]::CreateDirectory($output)
$restrictedSource = Assert-WorkspacePath (Join-Path $output 'RestrictedIdles.g.cs')
$trialPairs = foreach ($line in [IO.File]::ReadLines((Join-Path $root 'source\WuWaLiveCatalog.txt'))) {
    $cols = $line.Split("`t")
    if ($cols[0] -cne 'DAILY' -or $cols[3] -notmatch '^\d{4}$') { continue }
    if ($cols[8] -cnotmatch '^/Game/[a-zA-Z0-9_/.]+$') { throw "Invalid daily skeleton: $line" }
    [pscustomobject]@{ Skeleton = $cols[8].ToLowerInvariant(); Role = $cols[3] }
}
$trialCases = foreach ($group in ($trialPairs | Group-Object Skeleton)) {
    $matchesRole = ($group.Group.Role | Sort-Object -Unique | ForEach-Object { "role == $_" }) -join ' || '
    '            case "' + $group.Name + '": return (' + $matchesRole + ') ? role : runtime;'
}
$restricted = @(
    foreach ($line in [IO.File]::ReadLines((Join-Path $root 'source\WuWaLiveCatalog.txt'))) {
        $cols = $line.Split("`t")
        if ($cols.Length -lt 11 -or $cols[9] -cne 'K') { continue }
        if ($cols[0] -cne 'DAILY' -or $cols[10] -cne 'IDLE' -or $cols[3] -notmatch '^\d+$' -or
            $cols[7] -cnotmatch '^/Game/[A-Za-z0-9_/]+/CommonAnim/(Stand1_Action0[1-3])\.\1$') {
            throw "Unexpected restricted idle: $line"
        }
        '            case "' + $cols[7].ToLowerInvariant() + '": return role == ' + $cols[3] + ';'
    }
)
if ($restricted.Count -ne 34) { throw "Expected 34 official restricted idles, found $($restricted.Count)" }
$idleRows = [IO.File]::ReadLines((Join-Path $root 'source\WuWaLiveCatalog.txt')) | ForEach-Object {
    $cols = $_.Split("`t")
    if ($cols.Length -ge 11 -and $cols[0] -ceq 'DAILY' -and $cols[10] -ceq 'IDLE' -and
        $cols[9] -ceq 'M' -and $cols[3] -match '^\d+$' -and $cols[7] -match '^/Game/[a-zA-Z0-9_/.]+$') {
        [pscustomobject]@{ Role = $cols[3]; Path = $cols[7].ToLowerInvariant(); AssetPath = $cols[7] }
    }
}
$originalIdles = foreach ($group in ($idleRows | Group-Object -Property Path)) {
    '            case "' + $group.Name + '": return ' +
        (($group.Group.Role | Sort-Object -Unique | ForEach-Object { "role == $_" }) -join ' || ') + ';'
}
$idleAssetPaths = foreach ($group in ($idleRows | Group-Object -Property Role)) {
    '            case ' + $group.Name + ': return new string[] { ' +
        (($group.Group.AssetPath | Sort-Object -Unique | ForEach-Object { '"' + $_ + '"' }) -join ', ') + ' };'
}
[IO.File]::WriteAllLines($restrictedSource, [string[]](@(
    'namespace WuWaLive {'
    '    internal static class TrialRoles {'
    '        internal static int Resolve(int runtime, string skeleton) {'
    '            if (runtime % 10000 / 1000 != 7 || skeleton == null) return runtime;'
    '            int role = runtime / 10000;'
    '            switch (skeleton.ToLowerInvariant()) {'
) + $trialCases + @(
    '            default: return runtime;'
    '            }'
    '        }'
    '    }'
    '    internal static class RestrictedIdles {'
    '        internal static bool Contains(string path, int role) {'
    '            if (path == null) return false;'
    '            switch (path.ToLowerInvariant()) {'
) + $restricted + @(
    '            default: return false;'
    '            }'
    '        }'
    '    }'
    '    internal static class OriginalIdleMontages {'
    '        internal static bool Contains(string path, int role) {'
    '            if (path == null) return false;'
    '            switch (path.ToLowerInvariant()) {'
) + $originalIdles + @(
    '            default: return false;'
    '            }'
    '        }'
    '    }'
    '    internal static class OriginalIdleAssets {'
    '        internal static string[] Paths(int role) {'
    '            switch (role) {'
) + $idleAssetPaths + @(
    '            default: return new string[0];'
    '            }'
    '        }'
    '    }'
    '}'
)))

$oldTemp, $oldTmp = $env:TEMP, $env:TMP
try {
    $env:TEMP = $env:TMP = $output
    [IO.File]::WriteAllText($compatSource, "namespace WwPoser.Compat { internal static class GameCompat { $($compatLine.Line) } }")
    & $compiler /nologo /noconfig /nostdlib "/reference:$mscorlib" /target:library /optimize+ /warnaserror+ "/out:$dll" "/resource:$gripProfiles,WuWaLive.PropContactProfiles" "/resource:$mouthAnchors,WuWaLive.MouthAnchors" "/resource:$oralData,WuWaLive.Oral" "$root\session39\StudioBridge.cs" $compatSource "$root\source\StudioGraphs.g.cs" $oralSource $source $probeSource $poseSource $cinemaSource $studioSource $crossSource $physicsSource $effectsSource $gripSource $instrumentSource $restrictedSource
    if ($LASTEXITCODE -ne 0) { throw "csc.exe failed with exit code $LASTEXITCODE" }
}
finally {
    $env:TEMP, $env:TMP = $oldTemp, $oldTmp
}

if ($PSVersionTable.PSEdition -eq 'Core') {
    $stream = [IO.File]::OpenRead($dll)
    try {
        $pe = [System.Reflection.PortableExecutable.PEReader]::new($stream)
        try {
            $metadata = [System.Reflection.Metadata.PEReaderExtensions]::GetMetadataReader($pe)
            $references = @($metadata.AssemblyReferences | ForEach-Object {
                $metadata.GetString($metadata.GetAssemblyReference($_).Name)
            })
        }
        finally { $pe.Dispose() }
    }
    finally { $stream.Dispose() }
}
else {
    $assembly = [Reflection.Assembly]::ReflectionOnlyLoad([IO.File]::ReadAllBytes($dll))
    $references = @($assembly.GetReferencedAssemblies() | ForEach-Object { $_.Name })
}
if ($references.Count -ne 1 -or $references[0] -cne 'mscorlib') {
    throw "Unexpected AssemblyRefs: $($references -join ', ')"
}
Copy-Item -LiteralPath $dll -Destination $bin -Force
$hash = (Get-FileHash -LiteralPath $bin -Algorithm SHA256).Hash
if ($hash -cne (Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash) {
    throw 'WuWaLiveHost.bin differs from the verified DLL'
}
Write-Output "PASS build $dll"
Write-Output 'PASS AssemblyRefs [mscorlib]'
Write-Output "PASS WuWaLiveHost.bin SHA-256 $hash"

