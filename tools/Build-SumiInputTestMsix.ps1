# Sumi-specific code. See LICENSE-SUMI.md.
# Creates an unsigned ARM64 MSIX and a development layout; installs neither.
#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Version,
    [Parameter(Mandatory)][string]$BazelFiles,
    [Parameter(Mandatory)][string]$CrtDirectory,
    [Parameter(Mandatory)][string]$MakeAppx
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if ($Version -cnotmatch '^[1-9][0-9]{0,4}\.(0|[1-9][0-9]{0,4})\.(0|[1-9][0-9]{0,4})$' -or
    @($Version.Split('.') | Where-Object { [int]$_ -gt 65535 }).Count) {
    throw 'Use a three-part MSIX version, e.g. 1.0.21.'
}

$make = (Resolve-Path -LiteralPath $MakeAppx).Path
$repo = Split-Path -Parent $PSScriptRoot
$output = Join-Path $repo "out\sumi-ime-settings\msix-surface-test-$Version"
$name = 'Sumi.MsixSurfaceInputTest'
$publisher = 'CN=Sumi MSIX Surface Input Test'
$unsignedPublisher = "$publisher, OID.2.25.311729368913984317654407730594956997722=1"
$packageName = "Sumi-MSIX-Input-Test-$Version-arm64.msix"
$package = Join-Path $output $packageName
$layout = Join-Path $output 'dev-layout'
$work = Join-Path $output 'verification'
foreach ($path in $package, $layout, $work) {
    if (Test-Path -LiteralPath $path) { throw "Refusing to overwrite $path" }
}

# Stage the same app-local runtime, fonts and notices as the normal trial.
$stage = Join-Path $work 'payload'
& (Join-Path $PSScriptRoot 'sumi_ime_preview.ps1') -Action Stage `
    -BazelFiles $BazelFiles -CrtDirectory $CrtDirectory -StageDirectory $stage

# Verify the isolated test identity before packaging. Reject MSI builds even
# though the filenames are the same. Stage already probes this build's TIP.
$registrar = Join-Path $stage 'sumi_ime_registration.exe'
$tip = @(& $registrar --input-tip)
$testClsid = [guid]'06310d09-f921-4c0b-bd01-90e520ef91e0'
$testProfile = [guid]'b99c54e5-16d1-4e6a-a4b3-d83b095cb60b'
if ($LASTEXITCODE -ne 0 -or $tip.Count -ne 1 -or
    $tip[0] -ine "0411:$($testClsid.ToString('B'))$($testProfile.ToString('B'))") {
    throw 'Build the native binaries with --config=sumi_msix_input_test.'
}
[IO.File]::Move($registrar, (Join-Path $work 'sumi_ime_registration.exe'))

# Create the three manifest assets from the existing Sumi logo.
Add-Type -AssemblyName System.Drawing
$assets = Join-Path $stage 'MsixAssets'
[IO.Directory]::CreateDirectory($assets) | Out-Null
$logo = [Drawing.Image]::FromFile((Join-Path $repo 'src\data\images\win\sumi\app.png'))
try {
    foreach ($asset in @(@('StoreLogo', 50), @('Square44x44Logo', 44), @('Square150x150Logo', 150))) {
        $image = [Drawing.Bitmap]::new($logo, $asset[1], $asset[1])
        try { $image.Save((Join-Path $assets ($asset[0] + '.png')), [Drawing.Imaging.ImageFormat]::Png) }
        finally { $image.Dispose() }
    }
} finally { $logo.Dispose() }

$manifest = Join-Path $stage 'AppxManifest.xml'
$clsid = $testClsid.ToString('D')
# Share only the test profile so the packaged settings app and an external
# TSF host can see the same opt-in and log. Do not alter registry virtualization.
@"
<?xml version="1.0" encoding="utf-8"?>
<Package xmlns="http://schemas.microsoft.com/appx/manifest/foundation/windows10"
         xmlns:uap="http://schemas.microsoft.com/appx/manifest/uap/windows10"
         xmlns:com4="http://schemas.microsoft.com/appx/manifest/com/windows10/4"
         xmlns:rescap="http://schemas.microsoft.com/appx/manifest/foundation/windows10/restrictedcapabilities"
         xmlns:virtualization="http://schemas.microsoft.com/appx/manifest/virtualization/windows10"
         IgnorableNamespaces="uap com4 rescap virtualization">
  <Identity Name="$name" Publisher="$unsignedPublisher" Version="$Version.0" ProcessorArchitecture="arm64" />
  <Properties>
    <DisplayName>Sumi 設定（MSIX 診断試験版）</DisplayName>
    <PublisherDisplayName>Sumi Local Testing</PublisherDisplayName>
    <Description>Surface ARM64 local diagnostics. Not for distribution.</Description>
    <Logo>MsixAssets\StoreLogo.png</Logo>
    <virtualization:FileSystemWriteVirtualization>
      <virtualization:ExcludedDirectories>
        <virtualization:ExcludedDirectory>`$(KnownFolder:LocalAppDataLow)\SumiMsixInputTest</virtualization:ExcludedDirectory>
      </virtualization:ExcludedDirectories>
    </virtualization:FileSystemWriteVirtualization>
  </Properties>
  <Dependencies>
    <TargetDeviceFamily Name="Windows.Desktop" MinVersion="10.0.22000.0" MaxVersionTested="10.0.26100.0" />
  </Dependencies>
  <Resources>
    <Resource Language="ja-jp" />
  </Resources>
  <Applications>
    <Application Id="Settings" Executable="SumiSettings.exe" EntryPoint="Windows.FullTrustApplication">
      <uap:VisualElements DisplayName="Sumi 設定（MSIX 診断試験版）" Description="Surface ARM64 local diagnostics"
                          Square150x150Logo="MsixAssets\Square150x150Logo.png" Square44x44Logo="MsixAssets\Square44x44Logo.png"
                          BackgroundColor="transparent" />
      <Extensions>
        <com4:Extension Category="windows.comServer">
          <com4:ComServer>
            <com4:InProcessServer Path="sumi_tip64arm.dll">
              <com4:Class Id="$clsid" ThreadingModel="STA" />
            </com4:InProcessServer>
          </com4:ComServer>
        </com4:Extension>
      </Extensions>
    </Application>
  </Applications>
  <Capabilities>
    <rescap:Capability Name="runFullTrust" />
    <rescap:Capability Name="unvirtualizedResources" />
  </Capabilities>
</Package>
"@ | Set-Content -LiteralPath $manifest -Encoding UTF8

$pending = Join-Path $work $packageName
$unpacked = Join-Path $work 'unpacked'
& $make pack /d $stage /p $pending /np /no
if ($LASTEXITCODE -ne 0) { throw 'MakeAppx pack failed.' }
& $make unpack /p $pending /d $unpacked /no
if ($LASTEXITCODE -ne 0) { throw 'MakeAppx unpack failed.' }
$expected = @(Get-ChildItem -LiteralPath $stage -Recurse -File)
$actual = @(Get-ChildItem -LiteralPath $unpacked -Recurse -File | Where-Object {
    $_.FullName -notin @((Join-Path $unpacked 'AppxBlockMap.xml'),
                         (Join-Path $unpacked '[Content_Types].xml'))
})
if ($expected.Count -ne $actual.Count) { throw 'MSIX payload file count differs.' }
foreach ($file in $expected) {
    $target = Join-Path $unpacked $file.FullName.Substring($stage.Length + 1)
    if ((Get-FileHash -LiteralPath $file.FullName).Hash -ne
        (Get-FileHash -LiteralPath $target).Hash) {
        throw "MSIX payload differs: $target"
    }
}

# Loose development layout for Add-AppxPackage -Register.
# Change only the package name and publisher; keep the TIP and all payloads.
# The unsigned package and this layout have the same TSF class: use only one.
$dev = [xml][IO.File]::ReadAllText($manifest)
$dev.Package.Identity.SetAttribute('Name', "$name.DevLayout")
$dev.Package.Identity.SetAttribute('Publisher', $publisher)
$dev.Save($manifest)
[IO.Directory]::Move($stage, $layout)
[IO.File]::Move($pending, $package)
Write-Output "Verified $($expected.Count) MSIX files; nothing installed."
Write-Output "MSIX: $package"
Write-Output "SHA-256: $((Get-FileHash -LiteralPath $package).Hash)"
Write-Output "Development manifest: $(Join-Path $layout 'AppxManifest.xml')"
