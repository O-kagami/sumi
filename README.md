# Sumi IME Preview 1.0.32

Windows 11 on ARM の **ARM64 ネイティブアプリ向け**プレビューです。x64 版 Windows、および ARM64 上でエミュレーション動作する x64／x86 アプリは対象外です。MSI は未署名で、インストールには管理者権限が必要です。セキュリティ設定や組織のポリシーは変更しないでください。

## この版の変更

- **変換なしの半角英数字:** 入力中に未確定の下線が出たり、Enter でひらがなに戻ったりする問題を修正しました。
- **半角スペース:** 「Sumi 設定」で、変換モードにかかわらず入力する空白を半角にする設定を追加しました。

## ダウンロード

先に [Sumi 固有部分と同梱ランタイムの利用条件](https://github.com/O-kagami/sumi/releases/download/v1.0.32/Sumi-Install-Terms-1.0.32.txt) をお読みください。指定の Sumi 固有部分は**個人の私的・非商用利用**向けです。業務利用・再配布には別途書面許諾が必要です。条件の指定は、すでに公開された BSD-3-Clause のコードや第三者部品の許諾を変更しません。

[Sumi-IME-Preview-1.0.32-arm64.msi](https://github.com/O-kagami/sumi/releases/download/v1.0.32/Sumi-IME-Preview-1.0.32-arm64.msi) を開き、内容に同意する場合のみインストールしてください。ランタイムは同梱され、セットアップ中に別途ダウンロードはしません。導入後は `Win+Space` で Sumi を選びます。表示されない場合は、Windows の日本語の言語オプションで Sumi を入力方式として追加してください。

- [プライバシーポリシー](https://github.com/O-kagami/sumi/blob/v1.0.32/PRIVACY.md)
- [既公開のソースとライセンス](https://github.com/O-kagami/sumi/tree/oss-source) · [AUTHORS](https://github.com/O-kagami/sumi/blob/v1.0.32/AUTHORS) · [CONTRIBUTORS](https://github.com/O-kagami/sumi/blob/v1.0.32/CONTRIBUTORS)
- [同梱した標準 WiX UI の対応ソース（WiX 5.0.2、MS-RL）](https://github.com/O-kagami/sumi/releases/download/v1.0.32/WiX-5.0.2-source.zip)。他の第三者通知は MSI にも同梱しています。

GitHub が生成する「Source code」アーカイブは、配布文書・公開済みのライセンス・通知です。プレビュー MSI に含まれる未公開の Sumi 固有部分のソースは含みません。

インストーラーの展開照合と設定アプリの起動チェックは実施済みです。クリーンな端末でのインストール・更新・アンインストールと実際の入力は、この版では未検証です。

## SHA-256

- `Sumi-IME-Preview-1.0.32-arm64.msi`: `67C8F019CFAF3F392E31E44CBF449C73F98D3328831035D9228E59A0A6D21B8F`
- `Sumi-Install-Terms-1.0.32.txt`: `3C07E4913181D9433412AEC0821F76115EF75D77BAB768BC8BC1E255687AA4FC`
- `WiX-5.0.2-source.zip`: `AC593BF21864D9AD4B44720A702DAE3651A51D199CFD5AEE080AAA1286AB72F1`
