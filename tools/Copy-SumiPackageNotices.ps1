# Sumi-specific code. See LICENSE-SUMI.md.
# Copy vendor notices from the actual settings build's NuGet restore.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Assets,
    [Parameter(Mandatory)][string]$Destination
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$restored = Get-Content -LiteralPath $Assets -Encoding UTF8 -Raw | ConvertFrom-Json
$packages = @($restored.libraries.PSObject.Properties | Where-Object {
    $_.Name -match '^Microsoft\.(?:WindowsAppSDK(?:\.|/)|Web\.WebView2/)'
})
$keys = @($packages | ForEach-Object Name)
foreach ($id in 'Microsoft.WindowsAppSDK', 'Microsoft.WindowsAppSDK.WinUI', 'Microsoft.WindowsAppSDK.Runtime') {
    if (!($keys -like "$id/*")) { throw "The Sumi settings restore does not contain $id." }
}
$folders = $restored.packageFolders.PSObject.Properties.Name
$repo = Split-Path -Parent $PSScriptRoot
$files = [ordered]@{
    'upstream\credits_en.html' = Join-Path $repo 'src\data\installer\credits_en.html'
    'upstream\mozc-dictionary-licenses.txt' = Join-Path $repo 'src\data\dictionary_oss\README.txt'
}
foreach ($package in $packages) {
    $key = $package.Name
    if ($key -cnotmatch '^[A-Za-z0-9.]+/[A-Za-z0-9.+-]+$' -or
        $package.Value.type -cne 'package' -or $package.Value.path -ine $key) {
        throw "Unexpected runtime NuGet entry: $key"
    }
    $folder = $null
    foreach ($root in $folders) {
        $candidate = Join-Path $root $package.Value.path
        if (Test-Path -LiteralPath $candidate -PathType Container) {
            $folder = $candidate
            break
        }
    }
    if (!$folder -or !(Test-Path -LiteralPath (Join-Path $folder 'license.txt') -PathType Leaf)) {
        throw "The restored runtime package is missing its license: $key"
    }
    foreach ($name in 'license.txt', 'NOTICE.txt', 'ThirdPartyNotices.txt') {
        $path = Join-Path $folder $name
        if (Test-Path -LiteralPath $path -PathType Leaf) {
            $files["$key/$name"] = $path
        }
    }
}

foreach ($relative in $files.Keys) {
    $target = Join-Path $Destination $relative
    $null = [IO.Directory]::CreateDirectory((Split-Path -Parent $target))
    [IO.File]::Copy($files[$relative], $target, $false)
}
