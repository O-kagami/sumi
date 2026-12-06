# ライセンスと配布方針

公開するコードの許諾と、インストーラーの配布可否は別に判断する。出荷する依存関係の全件監査は未完了。

## 1. 方針

Sumi は Mozkey（さらに上流は Mozc）の派生プロジェクト。公開リポジトリに含まれる Sumi 独自の貢献は、貢献者が権利を持つ範囲で [BSD-3-Clause](../../LICENSE-SUMI.md) で許諾する。

- 上流のLICENSE、各ファイルの著作権・免責、AUTHORS、CONTRIBUTORS、辞書・モデル等の通知をそのまま保持する。
- BSD 3-Clauseは、条件を満たすソース／バイナリ再配布と商用利用を許容し、通常は独自改変のソース公開を要求しない。ただし第三者部品の個別条件は別である。
- Sumi 独自部分の許諾は上流コード・第三者部品の再許諾ではない。第三者のデータ・商標・素材を Sumi 独自の著作物として扱わない。
- 既存の許諾は遡及的に取り消さない。第三者の権利、法定の利用、GitHub利用規約に反する制限を加えない。

## 2. 公開する範囲

[O-kagami/sumi](https://github.com/O-kagami/sumi) は Mozkey の公開 Fork。公開するコード・ビルド手順・素材はファイル単位で確認する。公開前の開発履歴、ローカル検証記録、実際の入力・診断ログ、個人の連絡先は公開に含めない。秘密鍵やトークンは公開・非公開を問わずコミットしない。

## 3. 部品別の管理

| 部品 | 現時点の根拠 | 方針 |
| --- | --- | --- |
| Mozc/Mozkeyのコード | 上流LICENSE、各ファイルの通知 | BSD系の適用範囲を保持。改変バイナリにも必要な通知を添付 |
| Mozc基本辞書 | 上流LICENSEと辞書通知に記載されるNAIST/ICOT等の混在条件 | 出典・条件・免責を確認して保持 |
| 追加辞書 daily | merge-utの混在条件、Wikipedia由来コスト、Sudachi由来、Nico/pixiv由来等 | 各出典を個別監査。CC BY-SA等が適用される成果物はその条件に従う。権利不明・互換性未確認の材料は出荷前に除外または許諾取得 |
| Zenz v3.2 small GGUF | 現行Windows同梱通知ではApache-2.0 | 正確な出荷モデル・出典・NOTICE・変更表示等を確認 |
| llama.cpp / ggml | 現行同梱通知ではMIT | ライセンス・著作権表示を同梱、実際のビルド依存も確認 |
| Qt | モジュールによりLGPL/GPL/商用等 | WinUI 3移行で出荷物から除去を目標。残す場合は該当条件を満たすか商用許諾を取得 |
| Windows App SDK / WinUI 3 / VC++ runtime | 実際の利用バージョンのライセンス・再配布条件 | 許可された同梱方法と通知を確認 |
| 新規Rust依存 | crateごとのライセンス | BSD/MIT/Apache-2.0等の許容的な依存を優先。コピーレフトや不明な条件は導入前にレビュー |
| Sumi独自のコード・デザイン・アイコン | [LICENSE-SUMI.md](../../LICENSE-SUMI.md)、アイコンの生成ソース | 公開された独自の貢献は BSD-3-Clause。Apple や Mozkey の商標・素材は対象外 |

ライセンス名は現行の通知で確認した範囲であり、依存の全件監査が済んだ意味ではない。Sumi の現行候補は基本辞書、WinUI 3、VC++ CRT、フォントを同梱し、追加 `daily` 辞書、Zenz、Qt は同梱しない。上流の別ターゲットをビルドしても同じ構成になるとは限らない。

辞書については、Wikipedia由来データの使用が生成辞書全体に継承義務を生じさせるかは未確定。Nico/pixiv由来データは生成者が著作権を主張しないことだけでは第三者の許諾にならない。上流の注意を引き継ぐ。辞書を除外する場合は変換品質を比較し、精度低下を隠さない。

## 4. 実装・リリース時の必須事項

1. 公開・配布前に、送信先と公開対象の差分を確認する。コードを公開してもインストーラーが配布済みとはみなさない。
2. 新規依存、モデル、フォント、画像、辞書データの導入時に出典、固定版、ライセンス、再配布条件、変更の有無を記録する。
3. 出荷バイナリ・DLL・モデル・辞書・配布データのSBOM／ライセンス一覧を生成し、実際のMSI内容と照合する。
4. 上流LICENSE、必要な個別LICENSE/NOTICE、帰属、免責、該当するソース提供や再リンク手段を配布物に同梱または条件どおり提供する。Web上へのリンクだけで足りるとは仮定しない。
5. Sumiの利用条件は独自部分とOSS部分の範囲を明示し、OSSが認める権利を制限しない。EULAは配布前にレビューする。
6. WinUI 3化によるQt依存の除去、サービス依存、署名、Store要件、配布用名称を確認する。
7. 出荷可否が不明な部品・データを残した状態で一般配布しない。

## 5. 参照と現状

- [上流LICENSE](../../LICENSE)
- [THIRD_PARTY_NOTICES](../../THIRD_PARTY_NOTICES.md)
- [辞書の配布通知](../../src/data/installer/DICTIONARY_NOTICES.md)
- [Windows Zenz通知](../../src/win32/installer/zenz_runtime/licenses/THIRD_PARTY_NOTICES.md)
- [GitHub Forks](https://docs.github.com/en/pull-requests/reference/forks)
- [GitHub Terms of Service §D](https://docs.github.com/en/site-policy/github-terms/github-terms-of-service#d-user-generated-content)
- [BSD 3-Clause](https://opensource.org/license/bsd-3-clause)
- [Qt GPL/LGPL obligations](https://www.qt.io/development/open-source-lgpl-obligations)

最終パッケージは、実際に含まれるコード・データ・ランタイムの再配布条件を確認してから公開する。SignPath と Microsoft Store の条件については[署名の準備手順](../../tools/release/signpath/README.md)を参照。
