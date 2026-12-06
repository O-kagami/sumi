# Sumi-specific code. See LICENSE-SUMI.md.
# Read-only on the installed package and all Windows trust stores.
#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$AuditTool,
    [string]$PackageName,
    [string]$Publisher,
    [string]$ExternalDirectory,
    [string]$SignTool
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if ([bool]$PackageName -ne [bool]$Publisher) { throw 'Specify the exact PackageName and Publisher together.' }
if (-not $PackageName) {
    $expected = [xml][IO.File]::ReadAllText((Join-Path $PSScriptRoot '..\src\win32\installer\Sumi.AppxManifest.xml'))
    $PackageName = $expected.Package.Identity.Name
    $Publisher = $expected.Package.Identity.Publisher
}
$native = Join-Path $env:windir 'System32\WindowsPowerShell\v1.0\powershell.exe'
$package = & $native -NoProfile -NonInteractive -File (Join-Path $PSScriptRoot 'Get-SumiInstalledMsix.ps1') `
    -Name $PackageName -Publisher $Publisher
if ($LASTEXITCODE -ne 0) { throw 'No verified Store-signed package was found; no test was run.' }
$p = $package | ConvertFrom-Json
"Package=$($p.FullName); Architecture=$($p.Architecture); Version=$($p.Version); SignatureKind=Store"
$audit = (Resolve-Path -LiteralPath $AuditTool).Path
$ok = $true
& $audit --tree $p.Catalog $p.InstalledLocation
if ($LASTEXITCODE -ne 0) { $ok = $false }
if ($ExternalDirectory) {
    & $audit --tree $p.Catalog (Resolve-Path -LiteralPath $ExternalDirectory).Path --require-windows-trust
    if ($LASTEXITCODE -ne 0) { $ok = $false }
}
if ($SignTool) {
    $sign = (Resolve-Path -LiteralPath $SignTool).Path
    & $sign verify /pa /v $p.Catalog
    if ($LASTEXITCODE -ne 0) { $ok = $false }
    $tips = @('sumi_tip32.dll', 'sumi_tip64.dll')
    if ($p.Architecture -eq 'arm64') { $tips += 'sumi_tip64arm.dll', 'sumi_tip64x.dll' }
    foreach ($tip in $tips) {
        $path = Join-Path $p.InstalledLocation $tip
        & $sign verify /pa /c $p.Catalog $path
        if ($LASTEXITCODE -ne 0) { $ok = $false }
        if ($ExternalDirectory) {
            $copy = Join-Path $ExternalDirectory $tip
            & $sign verify /pa $copy
            "$tip embedded/file verification: $LASTEXITCODE"
            & $sign verify /a /pa $copy
            if ($LASTEXITCODE -ne 0) { $ok = $false }
        }
    }
}
if (-not $ok) { throw 'Catalog verification or normal trust failed; this is not evidence of IME acceptance.' }
