# Sumi の Windows ビルド

成果物は未署名の開発用候補です。ビルドと展開テストは IME のシステム登録、署名、公開、Store への提出を行いません。MSIX の導入と実入力を試す場合は既存の Sumi がないテスト機を使ってください。

## ビルド環境

- Windows 11、ホスト向けの PowerShell 7、Python 3.12 以上、Git for Windows、Bazelisk。.NET SDK は MSI ビルドの WiX 5.0.2 に必要。
- Visual Studio 2022 の C++ Build Tools／ATL、WinUI の C++ XAML ビルドターゲットと Windows SDK `10.0.26100.0`。[Visual Studio のコンポーネント一覧](windows-build.vsconfig)をインポートできる。
- 同じ Visual Studio から ARM64／x64 の再配布可能 `Microsoft.VC143.CRT` を選ぶ。ビルドには LLVM、NuGet、同梱フォントなどの依存取得がある。パッケージのセットアップ・入力時のダウンロードとは別。

以下はリポジトリ直下の PowerShell 7 で実行する。`$vs` には使用する Visual Studio 2022 のインストール先を、`$crtRoot` にはその `VC\Redist\MSVC\<version>` のパスを設定する。

```powershell
$env:PYTHONUTF8 = '1'
$env:BAZEL_VC = Join-Path $vs 'VC'
$env:BAZEL_SH = Join-Path $env:ProgramFiles 'Git\bin\bash.exe'
$arch = [System.Runtime.InteropServices.RuntimeInformation]::OSArchitecture
$msbuildArch = if ($arch -eq 'Arm64') { 'arm64' } else { 'amd64' }
$sdkArch = if ($arch -eq 'Arm64') { 'arm64' } else { 'x64' }
$msbuild = Join-Path $vs "MSBuild\Current\Bin\$msbuildArch\MSBuild.exe"
$makeAppx = Join-Path ${env:ProgramFiles(x86)} "Windows Kits\10\bin\10.0.26100.0\$sdkArch\MakeAppx.exe"
$bazelisk = (Get-Command bazelisk.exe).Source

Push-Location src
try {
    python build_tools/update_deps.py --noqt --noninja --nomsys2 --nowix
    if ($LASTEXITCODE -ne 0) { throw 'LLVM の準備に失敗しました。' }
} finally { Pop-Location }
```

## ARM64／x64 MSIX と Bundle

```powershell
$version = '1.0.22'
.\tools\Build-SumiMsixBinaries.ps1 -Bazelisk $bazelisk -MSBuild $msbuild
$lists = 'out\sumi-ime-settings\msix-binaries'
.\tools\Build-SumiMsix.ps1 -Version $version -MakeAppx $makeAppx -CrtRoot $crtRoot `
    -BazelFilesArm64 "$lists\bazel-arm64.txt" -BazelFilesX64 "$lists\bazel-x64.txt"
```

出力は `dist/sumi-arm64.msix`、`dist/sumi-x64.msix`、`dist/sumi.msixbundle`。既存の成果物は上書きしない。バイナリをアーキテクチャ別に保持し、MakeAppx で展開したファイルのハッシュと PE のアーキテクチャを確認する。

同じホストで `.\tools\Test-SumiMsix.ps1 -Version $version -Architecture x64 -BazelFiles "$lists\bazel-x64.txt"` を実行できる。ARM64 版の直接ロード検査は Windows on ARM で `-Architecture arm64 -BazelFiles "$lists\bazel-arm64.txt"` を指定する。これらは DLL と設定アプリのチェックであり、システムへの IME 登録や実入力のチェックではない。

## ARM64 MSI

ネイティブ ARM64 Windows でのみ利用できる開発用手順。以下は ARM64 の `cquery` によるビルド例。同じ ARM64 製品ビルドの `msix-binaries/bazel-arm64.txt` を保持している場合、その絶対パスのスナップショットと対応する WinUI の Release 出力も使える。昇格実験版の出力は使わない。`$version` は未使用の三要素版（1.0.3 以上）を選ぶ。

```powershell
$targets = @('//win32/tip:mozc_tip64arm', '//server:mozc_server_win',
    '//renderer/win32:win32_renderer_main', '//win32/sumi_settings:settings_backend',
    '//win32/installer:sumi_ime_registration')
$options = @('--config=release_build', '--config=sumi_ime_preview', '--platforms=//:windows-arm64')
$output = Join-Path (Get-Location).Path 'out\sumi-ime-settings'
New-Item -ItemType Directory -Path $output -Force | Out-Null
$list = Join-Path $output 'bazel-msi-arm64.txt'
Push-Location src
try {
    & $bazelisk build @options @targets
    if ($LASTEXITCODE -ne 0) { throw 'Bazel ビルドに失敗しました。' }
    $files = @(& $bazelisk cquery ("set({0})" -f ($targets -join ' ')) @options --output=files |
        Where-Object { $_ -cmatch '^bazel-out/.+\.(exe|dll)$' })
    if ($LASTEXITCODE -ne 0 -or $files.Count -ne $targets.Count) { throw 'Bazel の出力を解決できません。' }
    $files | Set-Content -LiteralPath $list -Encoding utf8NoBOM
} finally { Pop-Location }
& $msbuild src/win32/sumi_settings/SumiSettings.vcxproj /restore /m:1 /nr:false `
    /p:Configuration=Release /p:Platform=ARM64 /p:SumiImeSettings=true
if ($LASTEXITCODE -ne 0) { throw '設定アプリのビルドに失敗しました。' }
$wixDir = Join-Path $output 'wix'
# 初回のみ:
dotnet tool install wix --version 5.0.2 --tool-path $wixDir
if ($LASTEXITCODE -ne 0) { throw 'WiX の準備に失敗しました。' }
.\tools\Build-SumiPreviewMsi.ps1 -Version $version -BazelFiles $list `
    -CrtDirectory (Join-Path $crtRoot 'arm64\Microsoft.VC143.CRT') -Wix (Join-Path $wixDir 'wix.exe')
```

出力は `out/sumi-ime-settings/msi/Sumi-IME-Preview-<version>-arm64.msi`。必要に応じ、同じビルドの `msi/build-*/bundle` を使って `.\tools\Test-SumiPreviewMsi.ps1 -Msi <MSI> -Bundle <bundle>` で展開・照合する。上流 Mozkey の x64 MSI を Sumi の MSI として使用しない。

ステージングには MSBuild の復元結果 `out/sumi-ime-settings/obj/project.assets.json` も必要。実際の復元先から Windows App SDK などの通知を `licenses/` に取り込む。通知の同梱は再配布条件の最終確認に代わるものではない。

ビルドの来歴・署名の判定は[署名の準備手順](../../tools/release/signpath/README.md)、GitHub Releases と WinGet の配布判定は[公開手順](github-winget-release.md)を参照。
