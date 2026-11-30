#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidatePattern('^ron-v[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z]+([.-][0-9A-Za-z]+)*)?$')][string]$Tag,
    [Parameter(Mandatory)][ValidatePattern('^[0-9a-f]{40}$')][string]$Revision,
    [string]$SdkDll = 'build/EOSSDK-Win64-Shipping.dll',
    [string]$CompanionExe = 'build-companion/RoN_LAN_Companion.exe',
    [string]$OutputDir = 'build/ron-release'
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$sourceRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$utf8 = [Text.UTF8Encoding]::new($false)
$head = (& git -C $sourceRoot rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or $head -cne $Revision) { throw 'Revision must be the checked-out commit.' }
$dirty = @(& git -C $sourceRoot status --porcelain --untracked-files=normal)
if ($LASTEXITCODE -ne 0 -or $dirty.Count -ne 0) { throw 'Package from a clean source checkout.' }

function Get-Sha256([string]$Path) {
    (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}
function Write-Sums([string]$Base, [string[]]$Names, [string]$Destination) {
    $lines = @($Names | Sort-Object | ForEach-Object {
        '{0}  {1}' -f (Get-Sha256 (Join-Path $Base $_)), $_.Replace('\', '/')
    })
    [IO.File]::WriteAllText($Destination, ($lines -join "`n") + "`n", $utf8)
}
function Get-PeFile([string]$Name) {
    $full = [IO.Path]::GetFullPath($Name, $sourceRoot)
    $stream = [IO.File]::OpenRead($full)
    try {
        if ($stream.ReadByte() -ne 0x4d -or $stream.ReadByte() -ne 0x5a) {
            throw "Not a Windows PE binary: $Name"
        }
    } finally { $stream.Dispose() }
    $full
}

$sdk = Get-PeFile $SdkDll
$companion = Get-PeFile $CompanionExe
$goldbergDir = Join-Path $sourceRoot 'third_party/goldberg'
$dependency = Get-Content -LiteralPath (Join-Path $goldbergDir 'dependency.json') -Raw | ConvertFrom-Json
if ($dependency.files.Count -ne 2) { throw 'Expected the pinned Goldberg binary and source ZIP.' }
foreach ($entry in $dependency.files) {
    if ($entry.name -notin @('steam_api64.dll', 'source.zip')) { throw 'Unexpected Goldberg dependency file.' }
    if ((Get-Sha256 (Join-Path $goldbergDir $entry.name)) -cne $entry.sha256) {
        throw "Goldberg SHA256 mismatch: $($entry.name)"
    }
}
$goldberg = Get-PeFile (Join-Path $goldbergDir 'steam_api64.dll')
$out = [IO.Path]::GetFullPath($OutputDir, $sourceRoot)
if ((Test-Path -LiteralPath $out) -and @(Get-ChildItem -LiteralPath $out -Force).Count -ne 0) {
    throw 'Output directory must be empty; existing release assets are never overwritten.'
}
[IO.Directory]::CreateDirectory($out) | Out-Null
$stage = Join-Path $sourceRoot ('build/ron-package-' + [Guid]::NewGuid().ToString('N'))
foreach ($directory in @($stage, (Join-Path $stage 'payload'), (Join-Path $stage 'licenses'), (Join-Path $stage 'sources'))) {
    [IO.Directory]::CreateDirectory($directory) | Out-Null
}
Copy-Item -LiteralPath $sdk -Destination (Join-Path $stage 'payload/EOSSDK-Win64-Shipping.dll')
Copy-Item -LiteralPath $companion -Destination (Join-Path $stage 'RoN_LAN_Companion.exe')
Copy-Item -LiteralPath $goldberg -Destination (Join-Path $stage 'payload/steam_api64.dll')
foreach ($name in @('README.md', 'README.zh-CN.md', 'GAME_COMPATIBILITY.md', 'VOICE_DIAGNOSTICS.md', 'LICENSE', 'FORK_NOTES.md', 'THIRD_PARTY_NOTICES.md')) {
    Copy-Item -LiteralPath (Join-Path $sourceRoot $name) -Destination (Join-Path $stage $name)
}
$licenseFiles = @{
    'monocypher-LICENCE.md' = 'third_party/monocypher/LICENCE.md'
    'opus-COPYING.txt' = 'third_party/opus/COPYING'
    'doctest-LICENSE.txt' = 'tests/third_party/LICENSE.txt'
    'goldberg-LICENSE.txt' = 'third_party/goldberg/LICENSE'
    'goldberg-README.md' = 'third_party/goldberg/README.md'
    'goldberg-dependency.json' = 'third_party/goldberg/dependency.json'
}
foreach ($name in $licenseFiles.Keys) {
    Copy-Item -LiteralPath (Join-Path $sourceRoot $licenseFiles[$name]) -Destination (Join-Path $stage "licenses/$name")
}
$audio = [IO.File]::ReadAllText((Join-Path $sourceRoot 'third_party/miniaudio/miniaudio.h'))
$licenseStart = $audio.LastIndexOf('This software is available as a choice of the following licenses.', [StringComparison]::Ordinal)
$licenseEnd = $audio.LastIndexOf('*/', [StringComparison]::Ordinal)
if ($licenseStart -lt 0 -or $licenseEnd -le $licenseStart) { throw 'Cannot locate the complete miniaudio license.' }
[IO.File]::WriteAllText((Join-Path $stage 'licenses/miniaudio-LICENSE.txt'), $audio.Substring($licenseStart, $licenseEnd - $licenseStart).Trim() + "`n", $utf8)
Copy-Item -LiteralPath (Join-Path $goldbergDir 'source.zip') -Destination (Join-Path $stage 'sources/goldberg-source.zip')
$binaries = @('RoN_LAN_Companion.exe', 'payload/EOSSDK-Win64-Shipping.dll', 'payload/steam_api64.dll')
$binaryRecords = @($binaries | ForEach-Object {
    $file = Join-Path $stage $_
    [ordered]@{ name = $_; bytes = (Get-Item -LiteralPath $file).Length; sha256 = Get-Sha256 $file }
})
$manifest = [ordered]@{
    schema_version = 1
    tag = $Tag
    commit = $Revision
    platform = 'windows-x64'
    game_branch = 'default public'
    game_branch_display_date = '2026-10-14'
    binaries = $binaryRecords
    goldberg_source_commit = $dependency.source_commit
}
$manifestPath = Join-Path $out 'release-manifest.json'
[IO.File]::WriteAllText($manifestPath, ($manifest | ConvertTo-Json -Depth 6) + "`n", $utf8)
Copy-Item -LiteralPath $manifestPath -Destination (Join-Path $stage 'release-manifest.json')
$packageFiles = @(Get-ChildItem -LiteralPath $stage -Recurse -File | ForEach-Object { [IO.Path]::GetRelativePath($stage, $_.FullName).Replace('\', '/') })
Write-Sums $stage $packageFiles (Join-Path $stage 'SHA256SUMS.txt')
$binaryName = "ReadyOrNot-LAN-$Tag-windows-x64.zip"
$sourceName = "ReadyOrNot-LAN-$Tag-source.zip"
[IO.Compression.ZipFile]::CreateFromDirectory($stage, (Join-Path $out $binaryName), [IO.Compression.CompressionLevel]::Optimal, $false)
& git -C $sourceRoot archive --format=zip "--prefix=ReadyOrNot-LAN-$Tag-source/" "--output=$(Join-Path $out $sourceName)" $Revision
if ($LASTEXITCODE -ne 0) { throw 'Failed to archive corresponding source.' }
Write-Sums $out @($binaryName, $sourceName, 'release-manifest.json') (Join-Path $out 'SHA256SUMS.txt')
$archive = [IO.Compression.ZipFile]::OpenRead((Join-Path $out $binaryName))
try {
    foreach ($required in @($binaries) + @('GAME_COMPATIBILITY.md', 'sources/goldberg-source.zip', 'SHA256SUMS.txt')) {
        if ($null -eq $archive.GetEntry($required)) { throw "Missing ZIP entry: $required" }
    }
} finally { $archive.Dispose() }
Get-ChildItem -LiteralPath $out -File | Select-Object Name, Length
