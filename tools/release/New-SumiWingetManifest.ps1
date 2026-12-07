# Sumi-specific code. See LICENSE-SUMI.md.
# Generates a draft manifest set from a Sumi MSI. Does not publish or install.
#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Msi,
    [Parameter(Mandatory)][string]$OutputRoot
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$path = (Resolve-Path -LiteralPath $Msi).Path
if ([IO.Path]::GetExtension($path) -cne '.msi') {
    throw 'Expected the versioned Sumi ARM64 MSI.'
}

$properties = @{}
$installer = New-Object -ComObject WindowsInstaller.Installer
try {
    $db = $installer.OpenDatabase($path, 0)
    try {
        $summary = $db.SummaryInformation(0)
        try {
            if ($summary.Property(7) -cne 'Arm64;1041') {
                throw 'Only the Japanese ARM64 package is supported.'
            }
        } finally { [void][Runtime.InteropServices.Marshal]::ReleaseComObject($summary) }

        $view = $db.OpenView('SELECT `Property`, `Value` FROM `Property`')
        try {
            $null = $view.Execute()
            while ($null -ne ($row = $view.Fetch())) {
                try { $properties[$row.StringData(1)] = [string]$row.StringData(2) }
                finally { [void][Runtime.InteropServices.Marshal]::ReleaseComObject($row) }
            }
        } finally {
            $null = $view.Close()
            [void][Runtime.InteropServices.Marshal]::ReleaseComObject($view)
        }
    } finally { [void][Runtime.InteropServices.Marshal]::ReleaseComObject($db) }
} finally { [void][Runtime.InteropServices.Marshal]::ReleaseComObject($installer) }

$version = $properties['ProductVersion']
if ($version -cnotmatch '^(0|[1-9][0-9]{0,2})\.(0|[1-9][0-9]{0,2})\.(0|[1-9][0-9]{0,4})$' -or
    [int]$Matches[1] -gt 255 -or [int]$Matches[2] -gt 255 -or
    [int]$Matches[3] -gt 65535 -or [version]$version -lt [version]'1.0.3') {
    throw 'The MSI does not use a supported Sumi product version.'
}
$name = $properties['ProductName']
$publisher = $properties['Manufacturer']
$productCode = [guid]::ParseExact($properties['ProductCode'], 'B').ToString('B').ToUpperInvariant()
$upgradeCode = [guid]::ParseExact($properties['UpgradeCode'], 'B').ToString('B').ToUpperInvariant()
$file = [IO.Path]::GetFileName($path)
if ($name -cne 'Sumi IME Preview' -or $publisher -cne 'Sumi' -or
    $properties['ALLUSERS'] -ne '1' -or $properties['REBOOT'] -ne 'ReallySuppress' -or
    $upgradeCode -cne '{93CA149E-64B6-4896-8CDF-A8B5E9EF469A}' -or
    $file -cne "Sumi-IME-Preview-$version-arm64.msi") {
    throw 'The MSI identity, filename or install scope does not match the Sumi release layout.'
}

$id = 'O-kagami.Sumi'
$repo = 'https://github.com/O-kagami/sumi'
$schemaVersion = '1.28.0'
$schema = "https://aka.ms/winget-manifest"
$hash = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash
$destination = Join-Path ([IO.Path]::GetFullPath($OutputRoot)) "manifests/o/O-kagami/Sumi/$version"
if (Test-Path -LiteralPath $destination) {
    throw "The output directory already exists. Use a fresh -OutputRoot."
}
$null = [IO.Directory]::CreateDirectory($destination)
$versionYaml = @"
# yaml-language-server: `$schema=$schema.version.$schemaVersion.schema.json
PackageIdentifier: $id
PackageVersion: $version
DefaultLocale: ja-JP
ManifestType: version
ManifestVersion: $schemaVersion
"@
$installerYaml = @"
# yaml-language-server: `$schema=$schema.installer.$schemaVersion.schema.json
PackageIdentifier: $id
PackageVersion: $version
InstallerLocale: ja-JP
InstallerType: wix
Scope: machine
MinimumOSVersion: 10.0.22000.0
ElevationRequirement: elevationRequired
UpgradeBehavior: install
InstallerSwitches:
  Silent: /qn /norestart
  SilentWithProgress: /passive /norestart
Installers:
- Architecture: arm64
  InstallerUrl: $repo/releases/download/v$version/$file
  InstallerSha256: $hash
  ProductCode: '$productCode'
  AppsAndFeaturesEntries:
  - ProductCode: '$productCode'
    UpgradeCode: '$upgradeCode'
ManifestType: installer
ManifestVersion: $schemaVersion
"@
$localeYaml = @"
# yaml-language-server: `$schema=$schema.defaultLocale.$schemaVersion.schema.json
PackageIdentifier: $id
PackageVersion: $version
PackageLocale: ja-JP
Publisher: $publisher
PublisherUrl: $repo
PrivacyUrl: $repo/blob/v$version/PRIVACY.md
PackageName: $name
PackageUrl: $repo/releases/tag/v$version
License: BSD-3-Clause (Sumi source); third-party components have separate terms
LicenseUrl: $repo/blob/v$version/LICENSE-SUMI.md
ShortDescription: Windows 11 ARM64 向けの日本語入力システム。端末内でライブ変換を行います。
Description: ARM64 ネイティブアプリ向けのプレビューです。この MSI は x64 または x86 アプリへの入力をサポートしません。
Moniker: sumi
Tags:
- ime
- japanese
ReleaseNotesUrl: $repo/releases/tag/v$version
ManifestType: defaultLocale
ManifestVersion: $schemaVersion
"@
foreach ($entry in @(@('', $versionYaml), @('.installer', $installerYaml), @('.locale.ja-JP', $localeYaml))) {
    [IO.File]::WriteAllText((Join-Path $destination "$id$($entry[0]).yaml"), $entry[1] + "`n")
}
Write-Output $destination
