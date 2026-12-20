# v1.5.1 目標: 公式パッケージの導入と配布

2026-12-20 時点の配布記録。完了条件は「第三者が新規環境から名前で追加でき、別PCで同じ版を復元して読み込めること」。新しいライブラリの追加より既存12件の正常化を優先する。

## 現在の配布状況

登録先は [署名付き一覧](../registry/index.json)。開発ブランチの先頭、GitHub Release、実際に取得するコミットは別に扱う。
**macOS arm64・Linux x64・Windows x64 の全12件でビルド済み配布物を優先する。** 表の最終列は対象CPUのハッシュが未登録の場合の従来方式。
GitHubの個別Releaseと本体の署名付き配布セットは別管理。本体の導入時に各パッケージの latest を参照しない。
表の Release は確認時点の最新版で、添付の有無や利用可否までは意味しない。

| パッケージ | 登録版 | GitHub Release | 従来方式 |
|---|---|---|---|
| jp_cel | 0.2.0 | なし | ソース |
| engine_2d | 1.2.0 | 1.2.0 | ソース |
| engine_3d | 2.0.0 | 2.0.0（添付なし） | ソース |
| engine_audio | 1.3.0 | 1.3.0 | ソース |
| engine_core | 1.1.0 | 1.1.0 | ソース |
| engine_physics | 1.0.0 | なし | ソース |
| engine_render | 1.4.1 | 1.3.0 | ソース |
| engine_rpg | 1.3.0 | 1.3.0 | ソース |
| engine_ui | 1.2.0 | 1.2.0 | ソース |
| hajimu_gui | 14.50.0 | 14.5.0 | OS別同梱 |
| hajimu_web | 5.4.1 | なし | ソース |
| hajimu_discord | 2.3.1 | なし | ソース |

macOS arm64 では全12件を空のプロジェクトからビルド許可なしで追加・監査・読み込み、導入ファイルの改変検出とlockからの復元を確認。
GitHub上の固定コミットを使用。macOS実機では公開Gitから12件の追加、監査、読み込み、復元、削除も確認。
Linux は [Ubuntu 24.04 x64](https://github.com/ReoShiozawa/hajimu/actions/runs/50506782676/job/155842006405)、Windows は [Windows Server 2022 x64](https://github.com/ReoShiozawa/hajimu/actions/runs/50507112548/job/155843028230) で全件をビルドし、各OSの本体で直接読み込んだ。両者はGitHubホスト型VMであり、市販PCや配布先のクリーン環境とは異なる。
各ライブラリの個別機能、画面・音声デバイスでの動作は別検証。macOSの engine_3d と engine_render は Homebrew の sdl2-compat が必要。hajimu_discord は macOS では OpenSSL・Opus・libsodium を静的リンクし、ライセンスを registry/licenses に同梱する。WindowsではUCRT64版DLLとその依存先、Linuxでは各共有ライブラリが必要。導入前に pkg info で確認する。
旧エンジン7件の同梱版はABI情報がなく、版文字列だけでは判定できなかった。登録用には現行ヘッダーから再構築した。

## 公開判定

Windows の公式配布は UCRT64 のDLL、署名検証用の openssl、ライセンス一覧を同梱する。Windows Server 2022 の別ランナーで、PATH を Windows 標準と Git に限定し、実際のインストーラーを2回実行する。PATHの重複、12件のハッシュ・導入・読み込み・削除、アンインストール後のPATH復元のいずれかが失敗すると公開処理には進まない。

- [x] 登録名・バージョン・コミットを照合し、公式12件の取得先を署名で固定。
- [x] 固定版の復元、登録版の更新失敗時の復旧、署名不一致、旧成果物を残したビルド失敗を試験。
- [x] macOS arm64 の12件にSHA-256付きの配布物を登録し、CIでファイル内容を照合する。
- [x] Windows x64、Linux x64でソースの版とコミット、ABI・実ロードを検査し、合格したものを登録する。
- [x] 本体の配布経路をタグ起点のReleaseワークフローに統一。各OSが個別に公開せず、署名・36件の形式とハッシュ・導入テスト・本体ビルドを通過後にドラフトを作成する。
- [ ] 全件で同一版のタグ・Release・各OSの配布物・SHA-256を照合。過去タグを移動せず修正版は新しい版で公開する。
- [x] [Windows Server 2022 のインストーラー試験](https://github.com/ReoShiozawa/hajimu/actions/runs/50567852105/job/156033464852)で再インストールと全12件の追加・読み込み・削除、アンインストール時のPATH復元を確認。
- [x] macOS実機と [Windows・Linux のネイティブ試験](https://github.com/ReoShiozawa/hajimu/actions/runs/50567852065) で公開Gitからの追加、監査、読み込み、lockからの復元、削除を確認。
- [ ] Kaname が必要とする GUI 14.51.0 以上を正式に配布してから実プロジェクトで試験。手元だけの変更を登録しない。
- [ ] レジストリ更新の提案と差分検査をCI化し、署名と公開はレビュー後に行う。

## 保守手順

1. `node scripts/check-package-distribution.cjs --strict` で GitHub の差分を確認する（gh 認証が必要）。開発コミットとの差分は即座に公開すべきという意味ではない。
2. 対象コミット、マニフェスト、配布方式をレビューして一覧を更新。署名担当者が `bash scripts/sign-registry.sh` を実行する。鍵の追加・変更は不要。
3. `make test-package test-registry`。公式リポジトリを隣接配置した開発環境では、対象のコードを確認した後に限り `node tests/package_distribution.test.cjs` を実行する。全件のビルドスクリプトとプラグインを実行するため、未確認の変更では実行しない。
4. 対象OSで `node tests/package_distribution.test.cjs --stage` を実行する。対象OSの既存ハッシュがある場合は新しい登録候補から対象キーを外し、再署名してから実行する。成果物と対象コミットの記録は `build/packages/<OS-CPU>/` に置かれる。
5. 各ファイルの実行時依存・配布条件を確認し、`node scripts/package-binaries.cjs --register macos-arm64` のように登録する。差分を確認して一覧を再署名し、`node scripts/package-binaries.cjs` と `node tests/package_distribution.test.cjs --prebuilt` を実行する。`--strict` を前者に付けると3環境の未登録を失敗とする。
6. 一覧、署名、`registry/binaries/` の新しい成果物は同じコミットに含める。過去のlockが参照するファイルは消さない。差分検査と実機試験の両方を記録する。

## 配布の流れ

- Windows/Linux は Actions の Native packages を使用する。対象OSに未登録の項目がある場合、署名済みのコミットからビルドし、直接読み込み後に成果物と版情報を保存する。管理者が実行IDと対象コミットを照合し、`gh run download 実行ID -n plugins-linux-x64 -D build/packages/linux-x64` などで取得する。
- すべて登録済みのOSはビルドを省略し、`scripts/test-installed-packages.sh` で実際の導入と復元を検査する。macOSで再作成する際は登録前に `bash scripts/discord-macos.sh` で静的リンク版を用意する。
- リリース担当者は本体の版と変更履歴を確認し、クリーンな main で `./release.sh v1.5.1` を実行する。タグ送信は公開完了を意味しない。Releaseドラフトで各OS本体、Windowsインストーラー、レジストリZIP、チェックサム、配布定義を確認後、手動で公開する。ローカルの dist/ は自動公開しない。
