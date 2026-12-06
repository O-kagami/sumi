# Sumi の Windows 署名の準備

**まだ SignPath プロジェクトの承認もリリース署名もない。** このディレクトリは設定例で、GitHub Actions や SignPath を起動しない。[Code signing policy](../../../CODE_SIGNING.md) · [プライバシーポリシー](../../../PRIVACY.md) · [Windows ビルド](../../../docs/windows-live-ime/build-sumi.md)

## 応募と署名の前に確認する条件

| 条件 | Sumi の状況 |
| --- | --- |
| OSI 承認ライセンス、商用デュアルライセンスなし | 公開した Sumi 独自部分は BSD-3-Clause。上流・辞書・フォントの条件は別。Windows App SDK のソースは MIT だが、使用中の Windows App SDK／Runtime `1.8.260921001` と WinUI `1.8.260803003` の NuGet 配布物には Microsoft Software License Terms が付く。出荷するファイル単位で再配布条件を確認し、VC++ CRT と併せて SignPath の System Libraries の例外に該当するかは未確認。 |
| 署名対象形式で既に一般配布、ダウンロードページに機能の説明、検証可能な評判 | 公開ソースやローカルの MSI は一般配布の実績ではない。Sumi の公開インストーラーと独自の利用実績はまだない。上流の実績は Sumi のものとして申告しない。 |
| 派生バイナリの署名範囲 | GitHub の直接の Fork 元は [Mozkey](https://github.com/koyasi777/mozkey)。[Mozkey の署名方針](https://github.com/koyasi777/mozkey/blob/main/CODE_SIGNING_POLICY.md)と [v1.1.0 配布ページ](https://github.com/koyasi777/mozkey/releases/tag/v1.1.0)では Windows MSI は未署名。署名済み上流ビルドおよびその署名対象ブランチからの系譜は未確認。Google 日本語入力の署名を Mozc や Mozkey の OSS ビルドの署名とはみなさない。Sumi が改変した TIP／サーバー等を署名できることも、MSI のみなら承認されることも前提にしない。 |
| 役割、MFA、人による承認 | ポリシーに担当と手動承認を記載。GitHub・SignPath の実際の MFA、ロール・単独メンテナー構成の承認は未確認。 |
| ビルドとバイナリのメタデータ | ARM64・x64 のネイティブ PE はビルドできるが、Sumi 専用 MSI は ARM64 のみ。1.0.22 の候補では TIP・サーバー・レンダラーに `Mozkey` / `1.1.0`、ARM64X に `Sumi` / `3.33.6153.100`、設定・登録ヘルパー等に空のメタデータを確認した。承認された Sumi の PE が `ProductName=Sumi` と同一の `ProductVersion` になるようビルド時に統一してから署名する。 |

[SignPath Foundation の条件](https://signpath.org/terms.html) · [Trusted Build System: GitHub](https://docs.signpath.io/trusted-build-systems/github)

## GitHub Actions と成果物

1. 承認後、SignPath の Trusted Build System に `GitHub.com` を登録し、必要なときのみ GitHub App のアクセスを公開 Fork に限定する。レビュー済み公開リビジョンから GitHub-hosted Windows runner でビルドし、ソース SHA、実行 ID、アーキテクチャ、製品版、PE 一覧と未署名ハッシュを保存する。後からローカルで作ったファイルを同じワークフロー由来として再アップロードしない。
2. 最初は開発／テスト用ポリシーで検証する。Sumi 用の組織・プロジェクト ID とスラッグを使用し、提出権限だけの専用トークンを GitHub Environment の Secret に設定する。Mozkey のワークフローや資格情報を転用しない。
3. 承認済みの PE のみを、アーキテクチャごとの専用 ZIP artifact のルートに置く。[ARM64 MSI 用 PE の設定例](sumi-arm64-pe.example.xml)は完全一致のファイル名と Sumi の製品名・版で制限する。現在の未署名バイナリではメタデータが一致しない。`sumi_tip64x.dll`、x64 と x86 TIP を含むレイアウトでは、実物を確認してアーキテクチャ別の設定を追加する。Microsoft DLL の既存署名は保持する。
4. 承認済み PE を署名してから WiX で MSI を生成し、最後に外側の MSI に署名する。特に、登録 EXE は MSI のインストール先ファイルだけでなく [`Binary` テーブルのカスタムアクション](../../../src/win32/installer/sumi_preview.wxs)にも入る。先に署名した同一 PE を両方に使用し、署名済み MSI を再パックしない。別案の [SignPath deep signing](https://docs.signpath.io/artifact-configuration/examples#deep-signing-an-msi-installer-with-nested-executables) は、`Binary` ストリームまで署名対象になり、再パック後に署名が有効と実証できる場合だけ使う。どちらも未検証。
5. GitHub の同じ実行でアップロードした**元の artifact ID**を SignPath に渡す。以下は承認後に組み込むステップ例。実際には、利用する Action の完全なコミット SHA を検証して固定し、公開ブランチと Environment を制限する。提出・承認・配布は別の操作とする。

```yaml
- name: Submit approved Sumi artifact to the test signing policy
  uses: signpath/github-action-submit-signing-request@v3
  with:
    api-token: ${{ secrets.SUMI_SIGNPATH_SUBMIT_TOKEN }}
    organization-id: ${{ vars.SUMI_SIGNPATH_ORGANIZATION_ID }}
    project-slug: ${{ vars.SUMI_SIGNPATH_PROJECT }}
    signing-policy-slug: ${{ vars.SUMI_SIGNPATH_TEST_POLICY }}
    artifact-configuration-slug: ${{ vars.SUMI_SIGNPATH_PE_CONFIGURATION }}
    github-artifact-id: ${{ steps.upload-pe.outputs.artifact-id }}
    parameters: |
      version: ${{ toJSON(steps.release-metadata.outputs.pe-version) }}
```

## Microsoft Store の MSI/EXE 提出は別判定

[Microsoft の提出要件](https://learn.microsoft.com/en-us/windows/apps/publish/publish-your-app/msi/app-package-requirements)では、外側の MSI/EXE と**すべての PE ファイル**に、Microsoft Trusted Root Program の CA に連なる署名が必要。未署名の上流 PE を含むインストーラーが SignPath で許可されても、それだけでは Store を通らない。

クリーンな Windows で外側の MSI、展開したすべての PE、埋め込みのカスタムアクションを `signtool verify /pa /v` で検査し、証明書チェーン・タイムスタンプ・発行元を確認する。署名対象外の PE でもこの検査が必要。固定版の HTTPS 直リンク、オフラインのサイレント導入（UAC は可）、ARM64/x64 での実入力・更新・削除も検証する。署名済みの実物がない現状では Store 適合を確認できない。MSIX は独立した配布経路として維持する。
