# Sumi-specific code. See LICENSE-SUMI.md.
# Builds an unsigned, offline ARM64 trial MSI from a new Sumi staging directory.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Version,
    [Parameter(Mandatory)][string]$BazelFiles,
    [Parameter(Mandatory)][string]$CrtDirectory,
    [Parameter(Mandatory)][string]$Wix
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if ($Version -cnotmatch '^(0|[1-9][0-9]{0,2})\.(0|[1-9][0-9]{0,2})\.(0|[1-9][0-9]{0,4})$' -or
    [int]$Matches[1] -gt 255 -or [int]$Matches[2] -gt 255 -or [int]$Matches[3] -gt 65535 -or
    $Version -eq '0.0.0') {
    throw 'Use a three-part MSI product version (major/minor 0–255, build 0–65535), e.g. 1.0.0.'
}
if ([version]$Version -lt [version]'1.0.3') {
    throw 'Use 1.0.3 or newer. Earlier product versions are reserved for the flat-layout MSI.'
}

$wixPath = (Resolve-Path -LiteralPath $Wix).Path
$wixVersion = & $wixPath --version
if ($LASTEXITCODE -ne 0 -or $wixVersion -notmatch '^5\.0\.2(\+|$)') {
    throw 'Use WiX 5.0.2, the same version pinned in src/MODULE.bazel.'
}

$repo = Split-Path -Parent $PSScriptRoot
$output = Join-Path $repo 'out\sumi-ime-settings\msi'
$msi = Join-Path $output "Sumi-IME-Preview-$Version-arm64.msi"
if (Test-Path -LiteralPath $msi) { throw "Refusing to overwrite $msi. Increase -Version." }
$build = Join-Path $output ('build-' + [guid]::NewGuid().ToString('N'))
$bundle = Join-Path $build 'bundle'
& (Join-Path $PSScriptRoot 'sumi_ime_preview.ps1') -Action Stage `
    -BazelFiles $BazelFiles -CrtDirectory $CrtDirectory -StageDirectory $bundle

# Use the actual CLSID from the Sumi registrar rather than a separate GUID in
# the WiX source. The version-derived ProductCode prevents duplicate products
# if a local build is rebuilt at the same version. UpgradeCode stays constant.
$registrar = Join-Path $bundle 'sumi_ime_registration.exe'
$inputTip = & $registrar --input-tip
if ($LASTEXITCODE -ne 0 -or $inputTip -notmatch '^0411:(\{[0-9a-f-]{36}\})\{[0-9a-f-]{36}\}$') {
    throw 'Could not read the Sumi language profile.'
}
$tipClsid = [guid]::Parse($Matches[1]).ToString('B')
$hash = [Security.Cryptography.SHA256]::Create()
try {
    $bytes = $hash.ComputeHash([Text.Encoding]::UTF8.GetBytes("Sumi.IME.Preview.MSI.Arm64/$Version"))
} finally {
    $hash.Dispose()
}
$productCode = [guid]::ParseExact(([BitConverter]::ToString($bytes) -replace '-', '').Substring(0, 32), 'N')
$wxs = Join-Path $repo 'src\win32\installer\sumi_preview.wxs'
$icon = Join-Path $repo 'src\data\images\win\sumi\app.ico'
$package = Join-Path $build ([IO.Path]::GetFileName($msi))
& $wixPath build -nologo -arch arm64 -bindpath "bundle=$bundle" `
    -define "Version=$Version" -define "ProductCode=$($productCode.ToString('B'))" `
    -define "TipClsid=$tipClsid" -define "Icon=$icon" -out $package $wxs
if ($LASTEXITCODE -ne 0) { throw "WiX failed to build the ARM64 preview MSI ($LASTEXITCODE)." }

# WiX copies the WinUI XAML DLLs' language lists into the MSI's legacy
# File.Language field. The multi-language lists and several modern LANGIDs in
# these DLLs and their satellites cannot be represented there (ICE03).
# Treat only these app-local XAML files as language-neutral for MSI servicing.
# This does not rewrite the DLLs, drop any translations, or change the CAB.
$installer = New-Object -ComObject WindowsInstaller.Installer
$db = $installer.OpenDatabase($package, 1)  # transact, before signing
try {
    $view = $db.OpenView('SELECT `File`, `FileName` FROM `File`')
    $xamlFiles = @(
        try {
            $null = $view.Execute()
            while ($null -ne ($record = $view.Fetch())) {
                try {
                    $name = ($record.StringData(2) -split '\|')[-1]
                    if ($name -match '^Microsoft\.UI\.Xaml(?:\.Phone)?\.dll(?:\.mui)?$') {
                        $record.StringData(1)
                    }
                } finally {
                    [void][Runtime.InteropServices.Marshal]::ReleaseComObject($record)
                }
            }
        } finally {
            $null = $view.Close()
            [void][Runtime.InteropServices.Marshal]::ReleaseComObject($view)
        }
    )
    foreach ($id in $xamlFiles) {
        if ($id -cnotmatch '^[a-zA-Z_][a-zA-Z0-9_.]*$') { throw 'Unexpected MSI file identifier.' }
        $view = $db.OpenView(('UPDATE `File` SET `Language` = ''0'' WHERE `File` = ''{0}''' -f $id))
        try { $null = $view.Execute() }
        finally {
            $null = $view.Close()
            [void][Runtime.InteropServices.Marshal]::ReleaseComObject($view)
        }
    }
    $null = $db.Commit()
} finally {
    [void][Runtime.InteropServices.Marshal]::ReleaseComObject($db)
    [void][Runtime.InteropServices.Marshal]::ReleaseComObject($installer)
}
& $wixPath msi validate $package
if ($LASTEXITCODE -ne 0) { throw "The ARM64 preview MSI failed Windows Installer validation ($LASTEXITCODE)." }

[IO.File]::Move($package, $msi)
Write-Output $msi
