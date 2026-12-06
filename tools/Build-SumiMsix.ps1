# Sumi-specific code. See LICENSE-SUMI.md.
# Creates unsigned packages from existing Release builds. Never installs or signs.
#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Version,
    [Parameter(Mandatory)][string]$BazelFilesArm64,
    [Parameter(Mandatory)][string]$BazelFilesX64,
    [Parameter(Mandatory)][string]$CrtRoot,
    [Parameter(Mandatory)][string]$MakeAppx,
    [string]$PackageName,
    [string]$Publisher,
    [string]$PublisherDisplayName,
    [switch]$ElevationLab
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if ($Version -cnotmatch '^[1-9][0-9]{0,4}\.(0|[1-9][0-9]{0,4})\.(0|[1-9][0-9]{0,4})$' -or
    @($Version.Split('.') | Where-Object { [int]$_ -gt 65535 }).Count) {
    throw 'Use the three-part Sumi release version, e.g. 1.0.21.'
}
if ([bool]$PackageName -ne [bool]$Publisher) {
    throw 'Override the package Name and Publisher together, or use the existing Sumi identity.'
}
if ($ElevationLab -and ($PackageName -or $Publisher -or $PublisherDisplayName)) {
    throw 'The elevation lab uses a fixed non-production identity.'
}

$make = (Resolve-Path -LiteralPath $MakeAppx).Path
$makePri = (Resolve-Path -LiteralPath (Join-Path (Split-Path -Parent $make) 'MakePri.exe')).Path
$crt = (Resolve-Path -LiteralPath $CrtRoot).Path
$repo = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $repo 'dist'
$variant = if ($ElevationLab) { 'msix-elevation-lab' } else { 'msix-build' }
if ($ElevationLab) { $dist = Join-Path $dist "msix-elevation-lab\$Version" }
$work = Join-Path $repo "out\sumi-ime-settings\$variant-$Version"
$architectures = @('arm64', 'x64')
$names = @('sumi-arm64.msix', 'sumi-x64.msix', 'sumi.msixbundle')
foreach ($name in $names) {
    if (Test-Path -LiteralPath (Join-Path $dist $name)) { throw "Archive or remove dist\$name first." }
}
if (Test-Path -LiteralPath $work) { throw "Archive or remove the previous staging directory: $work" }

function Invoke-MakeAppx([string[]]$Arguments) {
    & $make @Arguments /no
    if ($LASTEXITCODE -ne 0) { throw "MakeAppx $($Arguments[0]) failed ($LASTEXITCODE)." }
}

function Assert-Machine([string]$Path, [int]$Expected) {
    $reader = [IO.BinaryReader]::new([IO.File]::OpenRead($Path))
    try {
        if ($reader.ReadUInt16() -ne 0x5A4D) { throw "Not a PE image: $Path" }
        $reader.BaseStream.Position = 0x3C
        $reader.BaseStream.Position = $reader.ReadUInt32()
        if ($reader.ReadUInt32() -ne 0x4550 -or $reader.ReadUInt16() -ne $Expected) {
            throw ('Wrong PE machine in {0}; expected 0x{1:X4}.' -f $Path, $Expected)
        }
    } finally { $reader.Dispose() }
}

function Assert-SameFile([string]$Expected, [string]$Actual) {
    if ((Get-FileHash -LiteralPath $Expected).Hash -cne (Get-FileHash -LiteralPath $Actual).Hash) {
        throw "Packaged file differs: $Actual"
    }
}

function Assert-TipIdentity([string]$Path) {
    $lab = [guid]'06310d09-f921-4c0b-bd01-90e520ef91e0'
    $regular = [guid]'7a4a9b95-ff6b-4e40-bbf8-777c5035f8d0'
    $expected = if ($ElevationLab) { $lab } else { $regular }
    $other = if ($ElevationLab) { $regular } else { $lab }
    # Check the actual build without executing a foreign-architecture binary.
    $bits = [Convert]::ToHexString([IO.File]::ReadAllBytes($Path))
    if (-not $bits.Contains([Convert]::ToHexString($expected.ToByteArray())) -or
        $bits.Contains([Convert]::ToHexString($other.ToByteArray()))) {
        throw "Unexpected Sumi product identity in $Path."
    }
}

function Set-ElevationLabManifest([xml]$Manifest) {
    $package = $Manifest.Package
    $package.Identity.SetAttribute('Name', 'Sumi.MsixElevationLab')
    $package.Identity.SetAttribute('Publisher', 'CN=Sumi MSIX Elevation Lab')
    $package.Properties.DisplayName = 'Sumi MSIX 昇格実験'
    $package.Properties.Description = 'ローカル検証用。Microsoft Store 配布用ではありません。'
    $settings = $package.Applications.Application
    $settings.SelectSingleNode("*[local-name()='VisualElements']").SetAttribute('DisplayName', 'Sumi 設定（昇格実験）')
    $application = $settings.CloneNode($true)
    $application.SetAttribute('Id', 'ElevationProbe')
    $application.SetAttribute('Executable', 'sumi_ime_registration.exe')
    $visual = $application.SelectSingleNode("*[local-name()='VisualElements']")
    $visual.SetAttribute('DisplayName', 'Sumi MSIX 昇格テスト')
    $visual.SetAttribute('Description', 'IME の登録権限を読み取りだけで確認します。')
    [void]$package.Applications.AppendChild($application)
    $ns = 'http://schemas.microsoft.com/appx/manifest/foundation/windows10/restrictedcapabilities'
    $cap = $Manifest.CreateElement('rescap', 'Capability', $ns)
    $cap.SetAttribute('Name', 'allowElevation')
    [void]$package.Capabilities.AppendChild($cap)
}

$packages = Join-Path $work 'packages'
[IO.Directory]::CreateDirectory($packages) | Out-Null
$template = Join-Path $repo 'src\win32\installer\Sumi.AppxManifest.xml'
$priConfig = Join-Path $work 'priconfig.xml'
& $makePri createconfig /cf $priConfig /dq ja-JP
if ($LASTEXITCODE -ne 0) { throw 'MakePri createconfig failed.' }
$config = [xml][IO.File]::ReadAllText($priConfig)
# Keep all resources in the main packages so either .msix can be used offline.
[void]$config.resources.RemoveChild($config.resources.packaging)
$config.Save($priConfig)

Add-Type -AssemblyName System.Drawing
$logo = [Drawing.Image]::FromFile((Join-Path $repo 'src\data\images\win\sumi\app.png'))
try {
    foreach ($arch in $architectures) {
        $isArm = $arch -eq 'arm64'
        $list = if ($isArm) { $BazelFilesArm64 } else { $BazelFilesX64 }
        $stage = Join-Path $work "layout-$arch"
        & (Join-Path $PSScriptRoot 'sumi_ime_preview.ps1') -Action Stage -ForMsix -Architecture $arch `
            -BazelFiles $list -StageDirectory $stage -CrtDirectory (Join-Path $crt "$arch\Microsoft.VC143.CRT")

        $native = if ($isArm) { 0xAA64 } else { 0x8664 }
        foreach ($name in @('SumiSettings.exe', 'Microsoft.UI.Xaml.dll', 'sumi_settings_backend.dll',
                            'sumi_server.exe', 'sumi_renderer.exe', 'sumi_ime_registration.exe',
                            'SumiMsixCatalog.exe', 'msvcp140.dll', 'vcruntime140.dll')) {
            Assert-Machine (Join-Path $stage $name) $native
        }
        Assert-Machine (Join-Path $stage 'sumi_tip32.dll') 0x014C
        Assert-Machine (Join-Path $stage 'sumi_tip64.dll') 0x8664
        if ($isArm) {
            Assert-Machine (Join-Path $stage 'sumi_tip64arm.dll') 0xAA64
            # Arm64X has an ARM64 PE header; the loader smoke also checks its x64 view.
            Assert-Machine (Join-Path $stage 'sumi_tip64x.dll') 0xAA64
        }
        $identityFiles = @('sumi_tip32.dll', 'sumi_tip64.dll', 'sumi_settings_backend.dll',
                           'sumi_server.exe', 'sumi_renderer.exe', 'sumi_ime_registration.exe')
        if ($isArm) { $identityFiles += 'sumi_tip64arm.dll' }
        foreach ($name in $identityFiles) { Assert-TipIdentity (Join-Path $stage $name) }

        $assets = Join-Path $stage 'MsixAssets'
        [IO.Directory]::CreateDirectory($assets) | Out-Null
        foreach ($asset in @(@('StoreLogo', 50), @('Square44x44Logo', 44), @('Square150x150Logo', 150))) {
            $image = [Drawing.Bitmap]::new($logo, $asset[1], $asset[1])
            try { $image.Save((Join-Path $assets ($asset[0] + '.png')), [Drawing.Imaging.ImageFormat]::Png) }
            finally { $image.Dispose() }
        }

        $manifest = [xml][IO.File]::ReadAllText($template)
        $identity = $manifest.Package.Identity
        $identity.SetAttribute('ProcessorArchitecture', $arch)
        $identity.SetAttribute('Version', "$Version.0")
        if ($PackageName) {
            $identity.SetAttribute('Name', $PackageName)
            $identity.SetAttribute('Publisher', $Publisher)
        }
        if ($PublisherDisplayName) {
            $manifest.Package.Properties.PublisherDisplayName = $PublisherDisplayName
        }
        if ($ElevationLab) { Set-ElevationLabManifest $manifest }
        $manifest.Save((Join-Path $stage 'AppxManifest.xml'))

        # Windows loads the package's resources.pri under its Identity Name.
        # Re-index the WinUI build's compiled PRI without indexing the XBFs
        # again. Preserve SumiSettings.pri for unpackaged test/IME launches.
        $priInput = Join-Path $work "pri-$arch"
        [IO.Directory]::CreateDirectory($priInput) | Out-Null
        [IO.File]::Copy((Join-Path $stage 'SumiSettings.pri'), (Join-Path $priInput 'SumiSettings.pri'), $false)
        & $makePri new /pr $priInput /cf $priConfig /in ($identity.GetAttribute('Name')) /of (Join-Path $stage 'resources.pri')
        if ($LASTEXITCODE -ne 0) { throw "MakePri re-indexing failed: $arch." }

        $package = Join-Path $packages "sumi-$arch.msix"
        $unpacked = Join-Path $work "unpacked-$arch"
        Invoke-MakeAppx @('pack', '/d', $stage, '/p', $package)
        Invoke-MakeAppx @('unpack', '/p', $package, '/d', $unpacked)
        $expected = @(Get-ChildItem -LiteralPath $stage -Recurse -File)
        $actual = @(Get-ChildItem -LiteralPath $unpacked -Recurse -File | Where-Object {
            $_.FullName -notin @((Join-Path $unpacked 'AppxBlockMap.xml'), (Join-Path $unpacked '[Content_Types].xml'))
        })
        if ($expected.Count -ne $actual.Count) { throw "MSIX payload file count differs: $arch." }
        foreach ($file in $expected) {
            Assert-SameFile $file.FullName (Join-Path $unpacked $file.FullName.Substring($stage.Length + 1))
        }
        Write-Output "${arch}: verified $($expected.Count) MSIX files"
    }
} finally { $logo.Dispose() }

$bundle = Join-Path $work 'sumi.msixbundle'
$unbundled = Join-Path $work 'unbundled'
Invoke-MakeAppx @('bundle', '/d', $packages, '/p', $bundle, '/bv', "$Version.0")
Invoke-MakeAppx @('unbundle', '/p', $bundle, '/d', $unbundled)
$members = @(Get-ChildItem -LiteralPath $unbundled -Recurse -File -Filter '*.msix')
if ($members.Count -ne $architectures.Count) { throw 'Unexpected application package count in the bundle.' }
foreach ($arch in $architectures) {
    $member = @($members | Where-Object Name -ceq "sumi-$arch.msix")
    if ($member.Count -ne 1) { throw "Missing unique $arch package in the bundle." }
    Assert-SameFile (Join-Path $packages "sumi-$arch.msix") $member[0].FullName
}

[IO.Directory]::CreateDirectory($dist) | Out-Null
foreach ($name in $names) {
    $source = if ($name -eq 'sumi.msixbundle') { $bundle } else { Join-Path $packages $name }
    $output = Join-Path $dist $name
    [IO.File]::Move($source, $output)
    Write-Output "$output SHA-256: $((Get-FileHash -LiteralPath $output).Hash)"
}
