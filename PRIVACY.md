# Sumi プライバシーポリシー / Privacy policy

対象は [Sumi](https://github.com/O-kagami/sumi) の Windows 向けビルドです。上流の Mozkey の配布物には、その配布元の説明を参照してください。

## 入力した文字の取り扱い

Sumi は、変換・予測候補・再変換に必要な入力文字と、入力先アプリから取得できる周辺テキストを端末内で処理します。変換にアカウントやインターネット接続は不要です。入力文字、周辺テキスト、設定、辞書、学習データを、Sumi が開発元や他のネットワークサービスに送ることはありません。

確定した文字は入力先のアプリに渡ります。そのアプリでの保存・同期・送信には、そのアプリの設定とポリシーが適用されます。

## 端末に保存されるデータ

- **設定と辞書:** 入力や外観の設定、登録した単語・読み・品詞・コメントを保存します。変換結果の学習設定に応じ、確定した候補の読み、単語、選択記録などが端末に保存される場合があります。
- **診断ログ:** 「Sumi 設定」で開始した場合のみ、タスクバー表示とモード切替の調査用に時刻、プロセス・スレッド ID、結果コードなどを保存します。入力文字、キー、候補、アプリ名は記録せず、ログを自動送信しません。
- **利用者が作成するバックアップ:** 設定のバックアップに、辞書、学習履歴、診断ログは含まれません。同期フォルダーに保存したファイルには、利用者が選んだ同期サービスの設定が適用されます。

通常の保存場所は `%USERPROFILE%\AppData\LocalLow\Sumi` です。設定画面からユーザー辞書を編集・削除できます。MSI をアンインストールしてもユーザーデータは保持されます。端末から消す場合は、アンインストール後に Sumi 専用の保存フォルダーとご自身で作成した不要なバックアップを別途削除してください。

## 配布サービスとお問い合わせ

ダウンロードやサポートに GitHub を利用した場合は [GitHub のプライバシーステートメント](https://docs.github.com/en/site-policy/privacy-policies/github-general-privacy-statement)が、Microsoft Store を利用した場合は [Microsoft のプライバシーステートメント](https://www.microsoft.com/privacy/privacystatement)が、それぞれのサービスに適用されます。コード署名サービスへ送るのはビルド成果物とその来歴です。利用者の入力や診断ログは送信しません。

メンテナーは [O-kagami](https://github.com/O-kagami) です。個人情報を含まない問い合わせは [Sumi の公開リポジトリ](https://github.com/O-kagami/sumi)から連絡してください。実際の入力履歴や未加工のログを公開の場に貼り付けないでください。

## English summary

Sumi processes typed text and any surrounding text supplied by the target application on the device. It does not send that information, dictionaries, settings, learning history or diagnostics to networked systems. Committed text goes to the receiving application. User settings, dictionaries and learning data are stored locally and preserved by MSI uninstall; delete the Sumi data directory separately to remove them. Diagnostics are opt-in, local and exclude text, keys, candidates and application names.
