# Sumi-specific code. See LICENSE-SUMI.md.
# Install the local settings preview only. This does not register a TSF TIP
# or modify another IME, Windows input preferences, services or startup.
[CmdletBinding(SupportsShouldProcess)]
param(
    [string]$BazelBin
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$platform = [System.Runtime.InteropServices.RuntimeInformation]::OSArchitecture.ToString()
switch ($platform) {
    'Arm64' { $platform = 'ARM64'; $expectedMachine = 0xAA64 }
    'X64'   { $platform = 'x64';   $expectedMachine = 0x8664 }
    default { throw "Unsupported preview architecture: $platform" }
}

function Get-PeMachine([string]$Path) {
    $reader = [System.IO.BinaryReader]::new([System.IO.File]::OpenRead($Path))
    try {
        if ($reader.ReadUInt16() -ne 0x5A4D) { throw "Not a PE image: $Path" }
        $reader.BaseStream.Position = 0x3C
        $reader.BaseStream.Position = $reader.ReadUInt32()
        if ($reader.ReadUInt32() -ne 0x00004550) { throw "Invalid PE header: $Path" }
        return $reader.ReadUInt16()
    } finally {
        $reader.Dispose()
    }
}

$winui = Join-Path $repo "out\sumi-settings\bin\$platform\Release"
if (-not $BazelBin) { $BazelBin = Join-Path $repo 'src\bazel-bin' }
$backend = Join-Path $BazelBin 'win32\sumi_settings'
$appFiles = @{
    'SumiSettings.exe' = Join-Path $winui 'SumiSettings.exe'
    'sumi_settings_backend.dll' = Join-Path $backend 'settings_backend.dll'
    'sumi_settings_preview_server.exe' = Join-Path $backend 'settings_preview_server.exe'
}
foreach ($file in $appFiles.Values) {
    if ((Get-PeMachine $file) -ne $expectedMachine) {
        throw "Build the $platform version before installing: $file"
    }
}
foreach ($name in 'App.xbf', 'MainWindow.xbf', 'SumiSettings.pri', 'Microsoft.UI.Xaml.dll') {
    if (-not (Test-Path -LiteralPath (Join-Path $winui $name) -PathType Leaf)) {
        throw "The self-contained WinUI build is missing $name."
    }
}
if (Test-Path -LiteralPath (Join-Path $winui 'preview-profile')) {
    throw 'Build into a clean WinUI output directory; do not install a development profile.'
}

$local = [Environment]::GetFolderPath('LocalApplicationData')
$programs = [Environment]::GetFolderPath('Programs')
if (-not $local -or -not $programs) {
    throw 'Cannot locate the local application or Start menu folder for this user.'
}
$label = 'Sumi Settings Preview'
$destination = Join-Path $local $label
$shortcutPath = Join-Path $programs "$label.lnk"
if ((Test-Path -LiteralPath $destination) -or (Test-Path -LiteralPath $shortcutPath)) {
    throw 'A preview folder or shortcut already exists; refusing to overwrite it.'
}
if (-not $PSCmdlet.ShouldProcess($destination, 'Install WinUI settings preview for the current user')) {
    return
}

New-Item -ItemType Directory -Path $destination | Out-Null
foreach ($file in Get-ChildItem -LiteralPath $winui -File -Recurse) {
    if ($file.Extension -in '.pdb', '.exp', '.lib') { continue }
    $relative = $file.FullName.Substring($winui.Length + 1)
    if ($relative -in 'sumi_settings_backend.dll', 'sumi_settings_preview_server.exe') { continue }
    $target = Join-Path $destination $relative
    [System.IO.Directory]::CreateDirectory((Split-Path -Parent $target)) | Out-Null
    [System.IO.File]::Copy($file.FullName, $target, $false)
}
foreach ($name in 'sumi_settings_backend.dll', 'sumi_settings_preview_server.exe') {
    $source = (Resolve-Path -LiteralPath $appFiles[$name]).Path
    [System.IO.File]::Copy($source, (Join-Path $destination $name), $false)
}
foreach ($name in 'LICENSE', 'LICENSE-SUMI.md', 'THIRD_PARTY_NOTICES.md') {
    Copy-Item -LiteralPath (Join-Path $repo $name) -Destination $destination
}

$shell = New-Object -ComObject WScript.Shell
$shortcut = $shell.CreateShortcut($shortcutPath)
$shortcut.TargetPath = Join-Path $destination 'SumiSettings.exe'
$shortcut.WorkingDirectory = $destination
$shortcut.Description = 'Sumi WinUI settings preview (does not install an input method)'
$shortcut.Save()
if ((-not (Test-Path -LiteralPath $shortcutPath -PathType Leaf)) -or
    $shell.CreateShortcut($shortcutPath).TargetPath -ne $shortcut.TargetPath) {
    throw 'Could not verify the Start menu shortcut.'
}
Write-Output "Installed $platform settings preview: $destination"
Write-Output "Start menu: $label"
