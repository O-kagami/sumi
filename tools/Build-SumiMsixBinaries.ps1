# Sumi-specific code. See LICENSE-SUMI.md.
# Build the same Sumi IME runtime as the preview MSI for two native targets.
#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Bazelisk,
    [Parameter(Mandatory)][string]$MSBuild,
    [string[]]$BazelStartupOptions = @(),
    [ValidateSet('arm64', 'x64')][string[]]$Architecture = @('arm64', 'x64'),
    [switch]$ElevationLab,
    [ValidateRange(1, 64)][int]$Jobs = 3
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$bazel = (Resolve-Path -LiteralPath $Bazelisk).Path
$ms = (Resolve-Path -LiteralPath $MSBuild).Path
$repo = Split-Path -Parent $PSScriptRoot
$variant = if ($ElevationLab) { 'msix-elevation-lab-binaries' } else { 'msix-binaries' }
$config = if ($ElevationLab) { 'sumi_msix_input_test' } else { 'sumi_ime_preview' }
$lists = Join-Path $repo "out\sumi-ime-settings\$variant"
[IO.Directory]::CreateDirectory($lists) | Out-Null
$common = @('//win32/tip:mozc_tip32', '//win32/tip:mozc_tip64', '//server:mozc_server_win',
            '//renderer/win32:win32_renderer_main', '//win32/sumi_settings:settings_backend',
            '//win32/installer:sumi_ime_registration', '//win32/installer:sumi_msix_catalog')
$smokes = @('//win32/tip:tip_client_smoke_x64', '//win32/tip:tip_client_smoke_x86')
foreach ($arch in ($Architecture | Select-Object -Unique)) {
    if ($arch -eq 'arm64') {
        $platform = 'arm64'
        $winuiPlatform = 'ARM64'
        $targets = $common + $smokes + @('//win32/tip:mozc_tip64arm', '//win32/tip:sumi_tip64x',
                                         '//win32/tip:tip_client_smoke_arm64')
    } else {
        $platform = 'x86_64'
        $winuiPlatform = 'x64'
        $targets = $common + $smokes
    }
    $list = Join-Path $lists "bazel-$arch.txt"
    if (Test-Path -LiteralPath $list) { Remove-Item -LiteralPath $list }
    $options = @('--config=release_build', "--config=$config", "--platforms=//:windows-$platform")
    Push-Location (Join-Path $repo 'src')
    try {
        & $bazel @BazelStartupOptions build @options "--jobs=$Jobs" @targets
        if ($LASTEXITCODE -ne 0) { throw "Bazel build failed for $arch." }
        # Local Bazel wrappers may print toolchain settings to stdout.
        $outputs = @(& $bazel @BazelStartupOptions cquery ("set({0})" -f ($targets -join ' ')) @options --output=files |
            Where-Object { $_ -cmatch '^bazel-out/.+\.(dll|exe)$' })
        if ($LASTEXITCODE -ne 0 -or $outputs.Count -ne $targets.Count) {
            throw "Could not resolve the $arch Bazel outputs."
        }
        # Bazel can reuse transition output paths across top-level platforms.
        # Copy the current architecture before asking Bazel to build another.
        $staged = foreach ($output in $outputs) {
            $relative = ($output -csplit '/bin/', 2)[1]
            $file = Join-Path (Join-Path $lists $arch) $relative
            [IO.Directory]::CreateDirectory((Split-Path -Parent $file)) | Out-Null
            [IO.File]::Copy((Resolve-Path -LiteralPath $output).Path, $file, $true)
            $file.Replace('\', '/')
        }
    } finally { Pop-Location }

    & $ms (Join-Path $repo 'src\win32\sumi_settings\SumiSettings.vcxproj') /restore /m:1 /nr:false `
        /p:Configuration=Release "/p:Platform=$winuiPlatform" /p:SumiImeSettings=true
    if ($LASTEXITCODE -ne 0) { throw "MSBuild failed for $arch." }
    $staged | Set-Content -LiteralPath $list -Encoding utf8NoBOM
    Write-Output "Sumi $arch Release binaries: $list"
}
