# Sumi

Sumi は、macOS 標準の日本語入力に近い操作感を目指す Windows 11 向け日本語 IME です。入力中に変換するライブ変換、候補表示、WinUI 3 の設定画面、ユーザー辞書を備えています。かな漢字変換は端末内で行います。

[Mozkey](https://github.com/koyasi777/mozkey)（上流は [Mozc](https://github.com/google/mozc)）を基にした独立プロジェクトです。Apple、Google、Mozkey の公式製品ではありません。元の [Mozkey の README](README-MOZKEY.md) は、Sumi のダウンロード案内ではありません。

## ダウンロードとビルド

Windows 11 の ARM64 と x64 が対象です。[Sumi の GitHub Releases](https://github.com/O-kagami/sumi/releases) では、まだ Windows インストーラーを公開していません。

[Windows ビルド手順](docs/windows-live-ime/build-sumi.md)で、ARM64 の開発用 MSI と、ARM64・x64 の MSIX／Bundle を作成できます。Sumi 専用の x64 MSI は未実装です。MSIX からシステム全体の IME として利用するための登録・更新・削除は、配布向けには未検証です。試作パッケージは専用テスト環境で検証してください。

## Code signing policy

[Code signing policy](CODE_SIGNING.md) · [プライバシーポリシー](PRIVACY.md)

SignPath Foundation による署名はまだ承認されていません。一般配布版・Microsoft Store 版の提供を示すものではありません。

## ライセンス

公開ソースに含まれる Sumi 独自の変更とオリジナル素材は [BSD-3-Clause](LICENSE-SUMI.md) です。[上流 LICENSE](LICENSE)、ファイルごとの著作権表示、[第三者通知](THIRD_PARTY_NOTICES.md)を維持します。辞書など他の条件が適用される素材については[ライセンスと配布方針](docs/windows-live-ime/licensing.md)を参照してください。

初期の設計資料にある閉鎖型のライセンス方針は当時の計画です。公開ソースの現行方針は上記のライセンス文書を参照してください。
