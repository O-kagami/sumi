# GitHub Releases と WinGet での配布準備

**配布の初回候補は Windows 11 ARM64 の MSI。** WinGet コミュニティリポジトリと Microsoft Store は別の経路で、MSI に Store の全 PE 署名要件をそのまま適用しない。未署名でも WinGet のセキュリティ検査・導入検査は必要。MSIX は削除しないが、署名・IME 登録を確認するまでは今回の配布に使わない。既存 MSI には ARM64 ネイティブ TIP しかないため、x64 Windows と ARM64 上の x64/x86 エミュレーションアプリを対応対象に含めない。

## 公開前の条件

1. **再配布条件。** 現行の MSI は Windows App SDK と VC++ CRT をアプリローカルに同梱する。実際に使用した Windows App SDK Runtime NuGet `1.8.260921001` の `license.txt` 第3条は、自己完結型ビルドが配置したファイルを再配布できる一方、配布者と外部利用者に、Microsoft と対象コードを同等以上に保護する条件への同意を求めている。WinUI NuGet `1.8.260803003` の同条にも同じ条件がある。Sumi の BSD-3-Clause は Microsoft のランタイムを再許諾しない。製品の配布条件と同意方法を発行者が確定し、該当する Microsoft の通知、CRT の REDIST、Mozc 基本辞書の帰属、フォント、リンク済みライブラリを最終 MSI の実体と照合する。ライセンス文書の同梱だけで同意条件を満たしたとしない。
2. **版とハッシュ。** [公開ソース](https://github.com/O-kagami/sumi/tree/oss-source)の確定コミットを指定し、[Windows ビルド手順](build-sumi.md)で未使用の版を作る。ローカル試験 MSI をそのまま初回リリースとしない。`Test-SumiPreviewMsi.ps1` で埋め込み CAB・プロパティ・更新処理・全ファイルのハッシュを確認する。最終成果物の SHA-256 とソースタグをリリースに記載し、同じ URL のバイナリを差し替えない。未署名の場合は明記し、保護機能を無効にする手順は案内しない。
3. **クリーンな ARM64 Windows 11 での検証。** 標準の保護機能を維持し、既存 Sumi がない使い捨て環境で、`/qn /norestart` と `/passive /norestart` の導入、`Win+Space` と日本語入力、設定画面、更新・アンインストールと設定の保持を確認する。実際の登録はテスト機の承認を得てから実施する。既存 MSI がある Surface では行わない。`msiexec /a` での展開はこの試験の代わりではない。

### 利用条件の同意方法

自己完結型 MSI を保つ場合は、Microsoft ランタイムに限定したエンドユーザー・配布者向け条項を発行者が確認する。Sumi と第三者 OSS の既存の権利は変更しない。GitHub からの直接インストールでは対話型 MSI での同意、WinGet ではリリースごとの条件 URL と `Agreements` の利用を検討する。コミュニティリポジトリの `Agreements` には Microsoft のレビューがあり、検証済み開発者としての扱いも確認する。条件が適用される MSI を同意なしで実行できる形で公開しない。

それが難しい場合は、自己完結型ではなく Microsoft が配布する Windows App SDK Runtime を前提にできるかを別案として検証する。依存関係、オフライン導入、クリーン環境での動作が変わるため、自動では切り替えない。

## マニフェストの生成と検証

`New-SumiWingetManifest.ps1` は既存 ARM64 MSI のバージョン、ProductCode、UpgradeCode、製品名、発行元、アーキテクチャ、SHA-256 を元に WinGet 1.28 の **下書き**を作る。実行しても MSI をインストールせず、URL のファイルも公開しない。

```powershell
$manifest = .\tools\release\New-SumiWingetManifest.ps1 -Msi $msi -OutputRoot $draftRoot
winget validate --manifest $manifest
```

公開時の方針が確定したら、`v<version>` のソース・ライセンス・プライバシー文書、同じ版の MSI を GitHub Releases に揃える。匿名で MSI の直リンクを取得してハッシュが一致することを確認する。利用条件の同意が必要な場合は、[WinGet の Manifest Agreements 方針](https://github.com/microsoft/winget-pkgs/blob/master/doc/Policies.md#manifest-agreements)にも従い、承認済みの URL とラベルを使用する。手元の下書きは同意や公開許可を宣言していない。

`microsoft/winget-pkgs` への PR は、同じバージョンの `manifests/o/O-kagami/Sumi/<version>/` にあるマニフェストだけを含める。同じパッケージの既存 PR がないことを確認する。CLA は要求された場合に発行者本人が対応する。PR の作成と掲載は別であり、マージしてインデックスに反映された後に `winget show --id O-kagami.Sumi --exact --source winget` で確認する。

## ローカル試験の記録

- 未署名の ARM64 MSI 試作 `Sumi-IME-Preview-1.0.24-arm64.msi` は WiX 5.0.2 で生成した。`Test-SumiPreviewMsi.ps1` は全329ファイルを照合した。新たに上流・NuGet のライセンス／通知19ファイルを同梱した。`SumiSettings.exe --check-window` と Sumi の PE 6ファイルのネットワークインポート検査に合格した。SHA-256 は `6086E2F024DBA4C241A57AC809525117A35F0DBCA3ECBDFF3A48BE58CDB4033E`。
- WinGet `1.30.310` の `winget validate --manifest` に合格し、`winget hash` と `InstallerSha256` の一致を確認した。URL は公開前の想定値。`winget install --manifest`、無人導入・更新・削除、Windows 上の実入力は、この MSI では未検証。
- MSIX は同じ通知を付けた ARM64/x64 の昇格実験用パッケージで、それぞれ338／340ファイルの展開照合と Bundle の生成・展開に成功した。`Test-SumiMsix.ps1` の DLL 直接ロードと設定画面チェックは ARM64 の Windows 上で両版とも合格（x64 はエミュレーション）。これらは WinGet に提出しない。

[WinGet 初回投稿チェックリスト](https://github.com/microsoft/winget-pkgs/blob/master/doc/FirstContribution.md) · [Visual C++ 再配布の公式資料](https://learn.microsoft.com/en-us/cpp/windows/redistributing-visual-cpp-files?view=msvc-170)
