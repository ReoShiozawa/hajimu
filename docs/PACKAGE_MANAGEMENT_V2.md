# はじむパッケージ管理 v2

### v1.7.0 の配布形式

公式索引の `kind: "script"` は純はじむのパッケージです。ネイティブ成果物の代わりに固定Gitコミットからソースを導入し、ロックファイルのコミットと読み込みを検証します。ネイティブ版は `targets` に記載されたOSの配布物とSHA-256を確認してください。未指定のネイティブ版は従来の3環境に対応します。

パッケージ管理 v2 は、依存関係を再現可能かつ安全に導入するための仕様です。

## 最初のパッケージを使う

以下は v1.5.1 の操作です。空の作業フォルダで、Git が使える状態で始めます。
既存プロジェクトでは初期化を省いてください。
フォルダ名に日本語や空白がある場合は、フォルダを変更せず、マニフェスト内の名前を `my_project` として初期化します。

```sh
hajimu pkg init
hajimu pkg search gui
hajimu pkg info hajimu_gui
hajimu pkg add hajimu_gui
hajimu pkg audit
```

`main.jp` に次の2行を書き、`hajimu main.jp` で確認します。

```jp
取り込む "hajimu_gui" として GUI
表示("読み込み成功")
```

「ビルド不要」の場合は Git でソースを取得した後、対象OS・CPUの配布物を検証して使用します。
macOS（Apple Silicon）、Ubuntu 24.04 x64、Windows x64 の各41件が対象です。コンパイラは不要ですが、Git・署名検証用の openssl コマンド、各プラグインの実行時ライブラリが必要です。`pkg info` で確認してください。

追加の16件は v0.2.0 で macOS arm64・Ubuntu 24.04 x64・Windows x64 に対応します。はじむ v1.6.0 で検証しています。[公式API一覧](API_INDEX.md) から各リポジトリの README と実行例（`examples/workflow.jp`）を参照できます。
v0.1.1 のロックファイルがある場合は、更新内容を確認してからパッケージごとに更新してください。新しい学習状態や前処理の保存形式は旧版で読めない場合があります。

|用途|パッケージ|
|---|---|
|通信・認証・Web|`hajimu_http`、`hajimu_auth`、`hajimu_crypto`、`hajimu_html`|
|設定・ログ・日時・日本語|`hajimu_config`、`hajimu_log`、`hajimu_datetime`、`hajimu_japanese`|
|機械学習・統計|`hajimu_features`、`hajimu_nn`、`hajimu_onnx`、`hajimu_stats`|
|科学計算|`hajimu_science`、`hajimu_linalg`、`hajimu_chemistry`、`hajimu_signal`|

ONNX Runtime は固定コミットに同梱しているため `.hjp` 単体ではなく `hajimu pkg add hajimu_onnx` で導入します。新規パッケージを検索できない場合は、下記の `HAJIMU_REGISTRY` とインストール済みの公開鍵を指定する手順を使ってください。

既存の v1.6.0 配布物では新規ライブラリが同梱されていない場合があります。必要なものだけ導入し、Windows は MSYS2 UCRT64 の bin を PATH に追加してください。

| パッケージ | macOS | Ubuntu 24.04 | Windows UCRT64（mingw-w64-ucrt-x86_64- 以下） |
|---|---|---|---|
| auth / crypto | libsodium、auth は openssl@3 も使用 | libsodium23、auth は libssl3t64 と libcurl4t64 も使用 | libsodium、auth は openssl、curl も使用 |
| datetime / japanese | icu4c@78 | libicu74 | icu |
| linalg / nn / signal | Accelerate | libopenblas0 | openblas |
| http / html | OS標準 | libcurl4t64 / libxml2 | curl / libxml2 |
| config | 静的リンク | libyaml-0-2 | libyaml |

日本語の読みは macOS ではシステム辞書、Windows・Linux では同梱の基本語彙とユーザー辞書を利用します。

Windows の公式インストーラーとポータブルZIPには openssl とプラグインが使用する UCRT64 の DLL を同梱しています。Git for Windows は別途必要です。ポータブル版では展開先を PATH に追加してください。Linux は Ubuntu 24.04 で確認したため、古い glibc や musl の環境では動作を保証しません。
「要ビルド」の場合はコンパイラ、make、パッケージによっては CMake や外部ライブラリが必要です。
取得元と固定コミットのビルド内容を確認してから、信頼できる場合だけ
`hajimu pkg add 名前 --allow-scripts` を使います。許可はその呼び出しの依存先にも及びます。
日本語では `hajimu パッケージ 詳細 hajimu_gui` のように指定できます。

## 共同開発と更新

1.6.0以降では、依存にGitHubの取得元を明記していても、名前と正規化したURLが登録内容と一致し、対象OS用ハッシュがあり、独自のチェックサム指定がない場合は、初回導入・更新時に索引の固定コミットと配布物を使用します。既存のロックは自動で置き換えません。古い直接指定で起動ファイルがない場合は、対象を指定して更新してください。別の取得元やローカルパスは直接指定のままです。

依存のないスクリプトを公開する場合は[作者向け手順](PACKAGE_PUBLISH.md)を参照してください。

1. `hajimu pkg install` で固定した版を復元し、`hajimu pkg tree` で経路を確認します。角括弧は親が要求した版です。共有依存は一度だけ展開し、循環、未固定、版の不一致は終了値1です。ツリーはネットワークに接続しません。
2. `hajimu pkg update --dry-run [名前]` で、登録版がプロジェクトと導入済みの親の要求を満たすか確認します。新しい依存や直接指定したGit取得元の中身はダウンロードしないため、導入時に初めて分かる変更があります。
3. `hajimu pkg update 名前` の後で `hajimu audit` と `hajimu test` を実行します。更新は直接依存ごとです。複数件を一括で元に戻す操作ではありません。失敗した場合は元のロックと対象パッケージの復旧を試みます。退避フォルダが残っていたら、削除せず内容を照合してください。

1. `hajimu.json` と `hajimu.lock` を一緒に Git へ保存します。各PCで生成する `hajimu_packages/` は共有しません。
2. 別のPCでは `hajimu pkg install`。固定済みなら登録版が変わっても同じコミットと配布方式を使います。Git の取得やビルドにはネット接続が必要な場合があります。
3. `hajimu pkg outdated`（更新確認）はファイルを変更しません。直接依存の制約・固定版・登録版を比較します。
4. `hajimu pkg update 名前` で更新し、`hajimu pkg audit` と実行テストを行い、lockの変更を確認します。

登録名から追加すると `source` は省略され、次回更新でもレジストリを使います。
`source` を書くと Git の取得先を直接指定するため、登録版の選択・配布方式の適用対象外です。
既存の直接指定を移行するときは、取得元が同じことを確認して `source` を外し、
`pkg update 名前` で再解決します。従来のlockは自動で書き換えません。

## オフラインSBOM（依存一覧と導入済みentryの照合）

本体のソースcheckoutから、対象プロジェクトのルートを指定します。ネットワークに接続せず、lock/manifestも更新しません。

```sh
node scripts/offline-sbom.cjs /path/to/project > bom.json
node scripts/offline-sbom.cjs /path/to/project --require-pinned-binary > verified-bom.json
node scripts/offline-sbom.cjs /path/to/project --lock-only > pinned-bom.json
```

CycloneDX 1.5 JSONに固定版・commit・依存グラフ・導入されたmanifest/entryのSHA-256を記録します。対象OS/CPUは実行環境（明示する場合は `--target macos-arm64` 等）。lockの公式バイナリハッシュがある場合は実entryがprebuiltかどうかとSHA-256を比較し、Mach-O/ELF/PEのヘッダーによるOS/CPU/種類照合を行います（HJPBはportable形式のヘッダー確認のみ）。未対応のバイナリヘッダーは拒否します。合成ヘッダーでのテストはOS上でロードできることの保証ではありません。

ハッシュの無いsourceビルドは `measured_only` として区別します。 `--require-pinned-binary` は固定バイナリハッシュの無いentryを拒否します。未導入でも利用できる `--lock-only` は導入済みdigestや推移依存の検証を行わず、固定一覧・rootの依存だけを出力します。破損、定義重複、依存循環、未到達のlock、経路逸脱、symlink等の異常では非ゼロで終了し、標準出力に途中のBOMは出しません。ローカル絶対パス・時刻・URLの認証情報をBOMに書かず、同一入力に対し同じJSONになります（自己管理の信頼できる作業ディレクトリで使用）。lockのrelease archive SHA-256はentryハッシュと区別して記載します。

これは固定された自分のlockと導入状態の照合であり、lockの署名、配布元の真正性、リンクライブラリの列挙・完全なSBOM、native ABI/署名/公証を検証するものではありません。既存の署名付きレジストリ・ `pkg audit` ・実OSでの読み込み試験も行ってください。標準出力に出すため外部送信は使用者が必要に応じて別途行います。

## 主な変更

- `hajimu.json`に`schema_version: 2`を追加
- 依存ごとにSemVer制約、取得元、SHA-256を記録可能
- 実際のバージョン、取得元、Gitコミットを`hajimu.lock`へ固定
- 公式レジストリからパッケージ名を解決
- SHA-256を持たない配布バイナリの自動取得を禁止
- 外部ビルドスクリプトは`--allow-scripts`指定時だけ実行
- `validate`、`search`、`audit`コマンドを追加
- HTTPS限定、原子的更新、パストラバーサルとシンボリックリンク削除の防止

## マニフェスト例

```json
{
  "schema_version": 2,
  "name": "sample",
  "version": "1.0.0",
  "entry": "main.jp",
  "dependencies": {
    "hajimu_gui": {
      "version": "^14.50.0"
    }
  }
}
```

日本語キーを使用したv1マニフェストは引き続き読み込めます。新規作成および更新時はv2形式で保存されます。

## コマンド

```sh
hajimu pkg search gui
hajimu pkg validate
hajimu pkg install
hajimu pkg install --allow-scripts
hajimu pkg update [パッケージ名]
hajimu pkg audit
```

`HAJIMU_REGISTRY`にローカルファイルまたはHTTPS URLを指定すると、使用するレジストリを切り替えられます。ネットワーク上のレジストリ、ソース、配布物にHTTPは使用できません。

## 信頼境界

公式レジストリの署名を確認し、登録コミットと実際の取得コミットを照合します。
OS・CPU別のハッシュがある場合は `registry/binaries/<SHA-256>.hjp` を優先し、手元になければ公式GitHubから取得します。
登録者向け: `targets` に対応するOS・CPUを明記します。省略した既存の登録は3環境すべてが必須です。署名前に `node scripts/package-binaries.cjs --strict` で、各対象の配布物とハッシュを検査してください。
ハッシュ不一致はエラーで停止し、旧成果物には切り替えません。各OSのハッシュをlockにも保存し、`pkg audit` で現在の環境の配布物を再検査できます。
対象のハッシュが未登録の場合のみ、`dist` は固定したGitツリー内のOS別ファイルを使用し、`source` は同梱の旧成果物を採用しません。
別URLから取得する配布物にはSHA-256が必要です。署名は導入済みファイル全体の再検証ではありません。
外部HTTPSレジストリには `HAJIMU_REGISTRY_PUBLIC_KEY` が必要です。ローカルファイル指定では公開鍵を省略すると署名検証を行いません。

[各パッケージの状態とリリース判定](PACKAGE_RELEASE_1_5_1.md)

## 追加のネイティブ依存（v0.3.0）

本体v1.5.1のリリース時点の同梱レジストリには下記3件は含まれません。更新済みの署名付きレジストリを使ってください。
ビルド済みプラグインの利用時にコンパイラは不要ですが、次のランタイムは別途必要です。

| パッケージ | macOS arm64 | Ubuntu 24.04 x64 | Windows x64 (MSYS2 UCRT64) |
|---|---|---|---|
| hajimu_sqlite | OS標準 | libsqlite3-0 | mingw-w64-ucrt-x86_64-sqlite3 |
| hajimu_postgres | brew install libpq | libpq5 | mingw-w64-ucrt-x86_64-postgresql |
| hajimu_image | brew install imagemagick | libmagickwand-6.q16-7t64、WebP対応のコーダー | mingw-w64-ucrt-x86_64-imagemagick |

Windowsでは対象のDLLを含むUCRT64のbinを実行プロセスのPATHに追加します。macOSは /opt/homebrew のライブラリを参照します。
サーバーを別途利用する場合、PostgreSQLはクライアントライブラリだけで接続できます。
各パッケージの README にAPIと制約を記載しています。

## 分析・テスト・ファイル連携の追加パッケージ

v1.5.2 の同梱レジストリは15件です。次の10件は更新後の公式レジストリで利用できます。

| 名前 | 主な機能 | macOS arm64 | Ubuntu 24.04 x64 | Windows x64 |
|---|---|---|---|---|
| [hajimu_plot](https://github.com/ReoShiozawa/hajimu_plot) | 棒・折れ線・軸名付き散布図・度数分布・複数系列、SVG/PNG | brew install imagemagick | libmagickwand-6.q16-7t64、fonts-dejavu-core | mingw-w64-ucrt-x86_64-imagemagick、mingw-w64-ucrt-x86_64-librsvg |
| [hajimu_dataframe](https://github.com/ReoShiozawa/hajimu_dataframe) | CSV・抽出・統計・内部/左結合・欠損処理・ピボット合計 | 標準 | libstdc++6 | UCRT64 |
| [hajimu_test](https://github.com/ReoShiozawa/hajimu_test) | 一致・近似判定とJUnit XML | 標準 | libstdc++6 | UCRT64 |
| [hajimu_zip](https://github.com/ReoShiozawa/hajimu_zip) | ZIP圧縮、指定項目の展開 | brew install libarchive | libarchive13t64 | mingw-w64-ucrt-x86_64-libarchive |
| [hajimu_python](https://github.com/ReoShiozawa/hajimu_python) | CPython呼び出し、位置・名前付き引数 | brew install python@3.13 | libpython3.12 と対応する標準ライブラリ | mingw-w64-ucrt-x86_64-python |
| [hajimu_ml](https://github.com/ReoShiozawa/hajimu_ml) | 標準化・単回帰・RMSE・MAE・決定係数・正解率・k近傍分類 | 標準 | libstdc++6 | UCRT64 |
| [hajimu_pdf](https://github.com/ReoShiozawa/hajimu_pdf) | A4帳票・自動改ページ・折り返し・ページ番号 | cairo | libcairo2、fonts-noto-cjk | cairo |
| [hajimu_browser](https://github.com/ReoShiozawa/hajimu_browser) | ローカルWebDriverで移動・要素待機・入力・クリック・本文取得 | json-c | libjson-c5、libcurl4t64 | json-c、curl |
| [hajimu_serial](https://github.com/ReoShiozawa/hajimu_serial) | 9600/115200 bps、8N1、テキスト・バイト列送受信 | /dev | /dev | COM番号 |
| [hajimu_camera](https://github.com/ReoShiozawa/hajimu_camera) | サイズ指定対応のPNG静止画。255はテスト映像 | ffmpeg、AVFoundation | ffmpeg、V4L2 | ffmpeg、DirectShow |

Windows版のDB・画像処理3本と追加10本は公式本体 v1.5.2（MSVCRT）向けです。UCRT版の本体を独自ビルドした場合は、プラグインも `-DHAJIMU_HOST_UCRT` で再ビルドしてください。

Pythonは信頼するモジュールのみ使用してください。0.3.1は通常版のCPython 3.10～3.14から新しい順に探索します。手動指定には `HAJIMU_PYTHON_LIBRARY` に信頼できる共有ライブラリの絶対パスを設定してください。標準ライブラリは同じ版が必要です。実行途中の切り替えはできません。
既存の同梱版を優先する環境では、公式の公開鍵を指定して最新の署名付き一覧を参照できます（以下はシェルの例）。

```sh
export HAJIMU_REGISTRY=https://raw.githubusercontent.com/ReoShiozawa/hajimu/main/registry/index.json
export HAJIMU_REGISTRY_PUBLIC_KEY=/path/to/installed/registry/public-key.pem
hajimu pkg add hajimu_dataframe
```

### Windows配布物の互換性確認

公式 v1.5.2 の本体は MSVCRT を使います。別のランタイムで確保した文字列や配列を本体側で解放すると、取り込みに成功しても関数呼び出し後に異常終了することがあります。

- `jp_cel`、`engine_core`、`engine_rpg`、`hajimu_gui`、`hajimu_web` は、Rebuild MSVCRT plugins で署名済み一覧のコミットから再ビルドします。
- 公式一覧を更新する前に、Native packages を候補ブランチで実行します。Windows は配布 ZIP の SHA-256 を検査し、同梱 DLL と共に実行します。
- macOS arm64 ではリポジトリ直下で `node scripts/test-package-values.cjs /path/to/nihongo` を実行します。各パッケージの代表関数を50回呼び、バージョン・完了出力・終了コードを確認します。全APIの網羅試験ではありません。
- 既存のロックファイルは以前のバイナリを指定しています。更新時は一覧を更新し、対象パッケージを再解決してロック内のハッシュを確認してください。

### 依存ライブラリの導入

開発版の本体ではNode.jsなしで、追加前にコマンドを確認できます。通常の `pkg add` はOSのパッケージを変更しません。

```sh
hajimu pkg runtime hajimu_pdf
hajimu pkg add hajimu_pdf --with-runtime
# 実行環境だけを再試行
hajimu pkg runtime hajimu_pdf --install
```

`--with-runtime` は本体の対応表にある名前だけが対象です。はじむ側の導入が済んでからOSの導入コマンドを実行します。後者が失敗した場合もパッケージとlockは残ります。自動昇格は行いません。登録情報やプロジェクトからOSコマンドを取り込むことはありません。

対応表を変更した場合は `node scripts/package-runtimes.cjs --generate` で本体用の表を再生成し、`--check` で差分を検査してください。

v1.5.2などの既存リリースでは、本体リポジトリ直下で Node.js 22 以降を使います。既定ではコマンドを表示するだけです。

```sh
node scripts/package-runtimes.cjs hajimu_pdf hajimu_plot
node scripts/package-runtimes.cjs hajimu_pdf hajimu_plot --install
node scripts/package-runtimes.cjs --all --platform=win32
```

Homebrew、Ubuntu 24.04のapt-get、MSYS2 UCRT64のpacmanに対応します。自動昇格はしません。必要な権限を持つ端末で実行してください。WindowsではUCRT64のbinをPATHに追加します。WebDriverの起動、日本語フォント、デバイスへのアクセス許可は別途確認してください。

### 公開前検査とリリース

1. 署名した一覧で `node scripts/package-binaries.cjs --strict` を実行します。
2. `node scripts/test-package-values.cjs /path/to/nihongo` で全パッケージの公開名を比較します。意図したAPI変更のみ、macOS arm64で末尾に `--record` を付けて更新し、差分をレビューします。APIの存在検査と個別動作試験は別です。
3. Native packages のLinux・Windows両方で成功し、公式一覧のmain反映を確認してから、`node scripts/package-release.cjs hajimu_pdf` で署名・3環境のハッシュ・対象コミットを確認します。
4. 公開時だけ同じコマンドに `--publish` を付けます。gh CLIの認証が必要です。登録コミットとパッケージのmainが一致しない場合や既存タグがある場合は停止します。各OSのバイナリとSHA256SUMSを添付します。
