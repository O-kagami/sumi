# Sumi-specific code. See LICENSE-SUMI.md.
# Smoke tests for the unpacked contents MakeAppx produced. No system changes.
#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Version,
    [Parameter(Mandatory)][ValidateSet('arm64', 'x64')][string]$Architecture,
    [Parameter(Mandatory)][string]$BazelFiles,
    [switch]$ElevationLab
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$variant = if ($ElevationLab) { 'msix-elevation-lab' } else { 'msix-build' }
$stage = (Resolve-Path -LiteralPath (Join-Path $repo "out\sumi-ime-settings\$variant-$Version\unpacked-$Architecture")).Path
$hostArch = [Runtime.InteropServices.RuntimeInformation]::OSArchitecture.ToString().ToLowerInvariant()
if ($Architecture -eq 'arm64' -and $hostArch -ne 'arm64') {
    throw 'Run the ARM64 loader smoke on Windows on ARM.'
}
$outputs = @(Get-Content -LiteralPath $BazelFiles)
function Find-Smoke([string]$Arch) {
    $paths = @($outputs | Where-Object { $_ -clike "*/win32/tip/tip_client_smoke_${Arch}.exe" })
    if ($paths.Count -ne 1) { throw "Expected a unique $Arch TIP smoke executable." }
    if ([IO.Path]::IsPathFullyQualified($paths[0])) { return $paths[0] }
    return Join-Path (Join-Path $repo 'src') $paths[0]
}

$nativeTip = if ($Architecture -eq 'arm64') { 'sumi_tip64x.dll' } else { 'sumi_tip64.dll' }
$hosts = if ($Architecture -eq 'arm64') { @('arm64', 'x64', 'x86') } else { @('x64', 'x86') }
foreach ($tipHost in $hosts) {
    $tip = if ($tipHost -eq 'x86') { 'sumi_tip32.dll' } else { $nativeTip }
    $output = @(& (Find-Smoke $tipHost) (Join-Path $stage $tip))
    if ($LASTEXITCODE -ne 0) { throw "$Architecture package failed to load its TIP in the $tipHost host." }
    $output | Write-Output
    $loaded = @($output | Where-Object { $_ -clike 'expected_implementation=*:LOADED:path=*' })
    if ($loaded.Count -ne 1 -or
        (Split-Path -Parent ($loaded[0] -csplit ':LOADED:path=', 2)[1]) -ine $stage) {
        throw "$tipHost loaded a TIP from outside the unpacked $Architecture package."
    }
}

$app = Start-Process -FilePath (Join-Path $stage 'SumiSettings.exe') -ArgumentList '--check-window' -PassThru
if (-not $app.WaitForExit(60000)) {
    if (-not $app.HasExited) { $app.Kill() }
    throw 'Settings --check-window timed out.'
}
if ($app.ExitCode -ne 0) { throw "Settings --check-window failed ($($app.ExitCode))." }
Write-Output "Unpacked $Architecture package's TIP loaders and WinUI --check-window passed ($hostArch OS)."
