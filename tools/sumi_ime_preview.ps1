# Sumi-specific code. See LICENSE-SUMI.md.
# Local ARM64 developer trial. No services, legacy MSI, or default IME change.
[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidateSet('Stage', 'InstallMachine', 'EnableUser', 'DisableUser', 'UnregisterMachine')]
    [string]$Action,
    [string]$BazelFiles,
    [string]$CrtDirectory,
    [string]$StageDirectory,
    [ValidateSet('arm64', 'x64')][string]$Architecture = 'arm64',
    [switch]$ForMsix
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if ($ForMsix -and ($Action -ne 'Stage' -or -not $StageDirectory)) {
    throw '-ForMsix requires Stage and an explicit -StageDirectory.'
}
if (-not $ForMsix -and $Architecture -ne 'arm64') {
    throw 'Only MSIX staging supports x64 layouts.'
}
if (-not $ForMsix -and
    ([System.Runtime.InteropServices.RuntimeInformation]::OSArchitecture.ToString() -ne 'Arm64' -or
     [System.Runtime.InteropServices.RuntimeInformation]::ProcessArchitecture.ToString() -ne 'Arm64')) {
    throw 'Run this local trial from native PowerShell on ARM64 Windows.'
}
$repo = Split-Path -Parent $PSScriptRoot
$stage = Join-Path $repo 'out\sumi-ime-settings\bundle'
if ($StageDirectory) {
    if ($Action -ne 'Stage') { throw '-StageDirectory is only for Stage.' }
    $stage = [IO.Path]::GetFullPath($StageDirectory)
}
$installed = Join-Path ([Environment]::GetFolderPath('ProgramFiles')) 'Sumi IME Preview'
$registrar = 'sumi_ime_registration.exe'
$tipDll = 'sumi_tip64arm.dll'

function Copy-Bundle([string]$Source, [string]$Destination) {
    foreach ($file in Get-ChildItem -LiteralPath $Source -Recurse -File) {
        if ($file.Extension -in '.pdb', '.exp', '.lib' -or
            ($file.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) { continue }
        $target = Join-Path $Destination $file.FullName.Substring($Source.Length + 1)
        [IO.Directory]::CreateDirectory((Split-Path -Parent $target)) | Out-Null
        [IO.File]::Copy($file.FullName, $target, $false)
    }
}

function Invoke-Registrar([string]$Directory, [string]$Command, [string]$TipPath) {
    $exe = Join-Path $Directory $registrar
    if ($TipPath) { & $exe $Command $TipPath }
    else { & $exe $Command }
    if ($LASTEXITCODE -ne 0) { throw "Sumi registration helper failed: $Command ($LASTEXITCODE)" }
}

if ($Action -eq 'Stage') {
    if (-not $BazelFiles -or -not $CrtDirectory) {
        throw 'Specify -BazelFiles from cquery --output=files and -CrtDirectory for the target redistributable CRT.'
    }
    if (Test-Path -LiteralPath $stage) { throw "The staging directory already exists: $stage" }
    $outputs = @(Get-Content -LiteralPath $BazelFiles)
    function Find-Output([string]$Suffix) {
        $matches = @($outputs | Where-Object {
            $_.EndsWith("/$Suffix", [StringComparison]::Ordinal) -and
                ($_.StartsWith('bazel-out/') -or [IO.Path]::IsPathFullyQualified($_))
        })
        if ($matches.Count -ne 1) { throw "Expected one Bazel output for $Suffix." }
        if ([IO.Path]::IsPathFullyQualified($matches[0])) { return $matches[0] }
        return Join-Path (Join-Path $repo 'src') $matches[0]
    }

    $winuiPlatform = if ($Architecture -eq 'arm64') { 'ARM64' } else { 'x64' }
    $winui = Join-Path $repo "out\sumi-ime-settings\bin\$winuiPlatform\Release"
    $components = @{
        'sumi_server.exe' = Find-Output 'server/mozc_server_win.exe'
        'sumi_renderer.exe' = Find-Output 'renderer/win32/win32_renderer_main.exe'
        'sumi_settings_backend.dll' = Find-Output 'win32/sumi_settings/settings_backend.dll'
        $registrar = Find-Output "win32/installer/$registrar"
    }
    if ($Architecture -eq 'arm64') {
        $components[$tipDll] = Find-Output 'win32/tip/mozc_tip64arm.dll'
        if ($ForMsix) {
            $components['sumi_tip64x.dll'] = Find-Output 'win32/tip/sumi_tip64x.dll'
        }
    }
    if ($ForMsix) {
        $components['sumi_tip32.dll'] = Find-Output 'win32/tip/mozc_tip32.dll'
        $components['sumi_tip64.dll'] = Find-Output 'win32/tip/mozc_tip64.dll'
        $components['SumiMsixCatalog.exe'] = Find-Output 'win32/installer/sumi_msix_catalog.exe'
    }
    foreach ($name in 'msvcp140.dll', 'msvcp140_1.dll', 'msvcp140_2.dll', 'vcruntime140.dll', 'vcruntime140_1.dll') {
        $components[$name] = Join-Path $CrtDirectory $name
    }
    foreach ($name in 'LICENSE', 'LICENSE-SUMI.md', 'THIRD_PARTY_NOTICES.md') {
        $components[$name] = Join-Path $repo $name
    }
    foreach ($name in 'SumiSettings.exe', 'SumiSettings.pri', 'Microsoft.UI.Xaml.dll', 'MainWindow.xbf') {
        if (-not (Test-Path -LiteralPath (Join-Path $winui $name) -PathType Leaf)) {
            throw "The IME-connected WinUI build is missing $name."
        }
    }
    if (Test-Path -LiteralPath (Join-Path $winui 'preview-profile')) {
        throw 'Build into a clean WinUI output directory; do not stage a development profile.'
    }
    foreach ($source in $components.Values) {
        if (-not (Test-Path -LiteralPath $source -PathType Leaf)) { throw "Missing bundle input: $source" }
    }
    New-Item -ItemType Directory -Path $stage | Out-Null
    foreach ($name in $components.Keys) {
        [IO.File]::Copy((Resolve-Path -LiteralPath $components[$name]).Path, (Join-Path $stage $name), $false)
    }
    # WinUI may bring a duplicate app-local CRT; use the single explicit CRT
    # set selected above for these five files.
    foreach ($file in Get-ChildItem -LiteralPath $winui -Recurse -File) {
        if ($file.Extension -in '.pdb', '.exp', '.lib') { continue }
        $relative = $file.FullName.Substring($winui.Length + 1)
        if ($components.ContainsKey($relative)) { continue }
        $target = Join-Path $stage $relative
        [IO.Directory]::CreateDirectory((Split-Path -Parent $target)) | Out-Null
        [IO.File]::Copy($file.FullName, $target, $false)
    }
    & (Join-Path $PSScriptRoot 'Copy-SumiPackageNotices.ps1') `
        -Assets (Join-Path $repo 'out\sumi-ime-settings\obj\project.assets.json') `
        -Destination (Join-Path $stage 'licenses')
    & (Join-Path $PSScriptRoot 'Copy-SumiPreviewFonts.ps1') `
        -Destination (Join-Path $stage 'fonts')
    if (-not $ForMsix) {
        Invoke-Registrar $stage '--probe' (Join-Path $stage $tipDll)
    }
    Write-Output "Staged $Architecture Sumi IME and WinUI settings: $stage"
    return
}

if (Get-ItemPropertyValue -LiteralPath 'HKLM:\SOFTWARE\Sumi\Installer' -Name ProductCode -ErrorAction SilentlyContinue) {
    throw 'This Sumi installation is managed by Windows Installer. Use the MSI or Installed apps in Windows Settings.'
}
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
$admin = $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if ($Action -in 'InstallMachine', 'UnregisterMachine') {
    if (-not $admin) { throw 'Open an elevated native PowerShell to change the machine-wide Sumi registration.' }
    $path = Join-Path $installed $tipDll
    if ($Action -eq 'UnregisterMachine') {
        Invoke-Registrar $installed '--unregister' $path
        Write-Output "Unregistered Sumi. After closing applications using it, remove only $installed if desired."
        return
    }
    if (Test-Path -LiteralPath $installed) { throw "Refusing to overwrite $installed." }
    foreach ($name in $registrar, $tipDll, 'SumiSettings.exe', 'sumi_server.exe', 'sumi_renderer.exe',
                       'sumi_settings_backend.dll', 'SumiSettings.pri') {
        if (-not (Test-Path -LiteralPath (Join-Path $stage $name) -PathType Leaf)) {
            throw "Stage the native trial before installing: missing $name."
        }
    }
    New-Item -ItemType Directory -Path $installed | Out-Null
    Copy-Bundle $stage $installed
    Invoke-Registrar $installed '--register' $path
    Write-Output "Installed Sumi IME in $installed. Run EnableUser from normal PowerShell to add it to your input list."
    return
}

if ($admin) { throw 'Enable or disable Sumi from the normal account that will use it, not an elevated shell.' }
$tip = Invoke-Registrar $installed '--input-tip'
$name = 'Sumi IME Settings'
$link = Join-Path ([Environment]::GetFolderPath('Programs')) "$name.lnk"
$settings = Join-Path $installed 'SumiSettings.exe'
$shell = New-Object -ComObject WScript.Shell
$linkExists = Test-Path -LiteralPath $link
if ($linkExists -and $shell.CreateShortcut($link).TargetPath -ne $settings) {
    throw 'The requested Start menu shortcut belongs to a different program.'
}
if ($Action -eq 'DisableUser') {
    Invoke-Registrar $installed '--disable-user'
    if ($linkExists) { Remove-Item -LiteralPath $link }
    return
}

function Get-DefaultInputTip {
    $override = Get-WinDefaultInputMethodOverride
    if ($null -ne $override) { return [string]$override.InputMethodTip }
    return ''
}

$defaultBefore = Get-DefaultInputTip
$before = @((Get-WinUserLanguageList).InputMethodTips | Where-Object { $_ -ne $tip })
Invoke-Registrar $installed '--enable-user'
$current = @((Get-WinUserLanguageList).InputMethodTips)
$after = @($current | Where-Object { $_ -ne $tip })
$defaultAfter = Get-DefaultInputTip
if ($tip -notin $current -or ($before -join ';') -ne ($after -join ';') -or
    $defaultBefore -ne $defaultAfter) {
    throw 'Could not verify that only the Sumi input method was added.'
}
if (-not $linkExists) {
    $shortcut = $shell.CreateShortcut($link)
    $shortcut.TargetPath = $settings
    $shortcut.WorkingDirectory = $installed
    $shortcut.Description = 'Settings for the installed Sumi IME trial'
    $shortcut.Save()
}
if (-not (Test-Path -LiteralPath $link -PathType Leaf) -or
    $shell.CreateShortcut($link).TargetPath -ne $settings) {
    throw 'Sumi was enabled but the Start menu shortcut could not be verified.'
}
Write-Output 'Sumi is enabled alongside your existing keyboards. Start menu: Sumi IME Settings.'
