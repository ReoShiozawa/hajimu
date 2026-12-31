# チェンジログ

すべての注目すべき変更はこのプロジェクトに記録されます。

## [未リリース]

## [v1.7.0] - 2026-12-31

- 空の埋め込み式を診断する際に未初期化のトークンを参照する問題を修正

- 厳密なJSON読込、決定的なJSON出力、JSON Linesの逐次読込を追加
- 数値変換時の範囲検査、例外と繰り返しの巻き戻し、非同期タスクの取消・待機・結果取得を改善
- モジュールの循環参照を診断し、読込に成功した名前空間を再利用。Windowsでのパス保持・解放も修正
- 実行プロファイル、Native/WASMの長さ指定UTF-8 API、オフラインSBOM検査を追加

## [v1.6.0] - 2026-12-28

- fmt・lint・test、依存グラフ、更新前の確認と復旧処理、LSPとDAPの検査を追加
- 組み込み関数と公式パッケージのAPI一覧を生成し、VS Code拡張と公式資料に反映
- build --app によるフォルダ配布、スクリプトライブラリの公開候補作成を追加
- f64テンソル、バッチ行列積、JSONの実数精度改善、C・PythonのJSON相互運用を追加
- Web 5.4.3、GUI 14.51.0に更新し、連続実行時の一時値の解放と操作性を改善
- 非同期終了・再初期化、SQLite連携、WASM、インストール後の動作確認を拡充
- 公式GitHub取得元を明記した依存でも登録済み配布物を使い、起動ファイルの欠落を監査で検出

## [v1.5.4] - 2026-12-28

- 深い構文の解析に上限を設け、文字列補間とチャネル選択の境界処理を修正
- 並列評価中のGC走査を延期し、WebSocket切断と非同期処理終了時の競合を修正
- WASMの生成・実行確認と配列10万回の反復検査をリリースCIへ追加

## [v1.5.3] - 2026-12-27

- `hajimu audit` で署名付きレジストリのセキュリティ最低版と直接・推移依存を照合
- `pkg info` と `pkg outdated` に最低版・更新警告を追加し、`pkg runtime` で実行環境の導入を支援
- 公式25パッケージの3環境向け配布物と5件のセキュリティ更新を収録

## [v1.5.2] - 2026-12-22

- 配列内包表記、圧縮、平坦化、一意、挿入で不要なコピーと一時配列の解放漏れを修正
- SQLite、PostgreSQL、画像処理を含む公式15パッケージの署名付きレジストリを同梱

### 評価器のメモリ管理

- メンバー・添字参照、条件比較、反復、引数・戻り値・文の一時データの解放漏れを修正
- GC収集中の二重ロックによる停止と、借用した親環境の参照数を誤って減算する問題を修正
- 入れ子の戻り値・辞書メンバーの寿命と、GCの回収・親スコープ保護を確認する回帰テストを追加
- 型判定・JSON化・配列追加・辞書キー・デフォルト引数・例外ブロック・インポート時の残存一時値と、デフォルト引数のASTを解放
- プラグインが引数を保持しない関数を任意に宣言できる `hajimu_plugin_borrows_arguments` を追加。ABI構造体は変更せず、未宣言APIの既存動作を維持
- プラグイン引数2,000回とAST解析／解放5,000回のメモリ回帰試験を追加

## [v1.5.1] - 2026-12-20

- 公式12パッケージに対し macOS arm64、Linux x64、Windows x64 の配布物を登録。署名付き一覧と lock で取得コミット・OS別ハッシュを固定
- `pkg info` と `pkg outdated` を追加。ビルド失敗時の旧成果物の誤採用、Windows のプラグイン読み込み判定、日本語フォルダでの初期化と削除を修正
- Windows 向けにプラグインの実行時依存を同梱し、クリーンなPATHでの再インストール・読み込み・削除をリリース前に試験

### 開発基盤

- 本体の`--analyze`、共通LSP、評価器と接続するDAP、VS Code連携を追加
- ABI descriptorによる初期化前検証と文字列ベースの埋め込みC APIを追加
- 言語仕様、日英準拠試験、ABI/LSP/DAP/署名改ざん試験、サニタイザーCIを追加
- 配布成果物のSPDX SBOM、OIDC来歴証明、署名付きレジストリを追加

### パッケージ管理・サプライチェーン

- マニフェスト仕様v2、公式レジストリ、SemVer制約、`hajimu.lock`によるGitコミット固定を追加
- `pkg search`、`pkg validate`、`pkg audit`、ロールバック付き`pkg update`を追加
- 配布バイナリのSHA-256検証、HTTPS限定取得、原子的更新、Gitキャッシュを追加
- 外部ビルドスクリプトを既定で拒否し、`--allow-scripts`指定時だけ実行するよう変更
- 不正なパッケージ名、entryパストラバーサル、シンボリックリンク再帰削除、改ざんlockfileを拒否
- 主要リポジトリへ秘密情報検査CI、pre-commit設定、エコシステム横断監査を追加

### 🐛 バグ修正・堅牢性

- `value_compare` が真偽値・型混在配列で常に 0 を返し `ソート()` が不定順序になる問題を修正（偽 < 真、異なる型は型番号順で安定化）(#28)
- `繰り返し()` / `repeat_string` の `str_len * count` 整数オーバーフロー（32bit / WASM でヒープ破壊）と `malloc` 戻り値の NULL チェック欠落を修正 (#30)
- `src/ast.c` の動的配列拡張（メソッド・パラメータ・switch ケース・ブロック文）で `realloc` 戻り値の NULL チェックを追加 (#31)
- `src/evaluator.c` のビルトイン（`ディレクトリ作成` / `分割` / `大文字` / `小文字` / `型別名`）および import パスハッシュの `strdup` / `calloc` の NULL チェックを追加 (#29)
- `src/value.c`（`value_copy` / `value_string_n`）と `src/http.c`（`sb_init`）の `malloc` 戻り値 NULL チェックを追加 (#26)
- `繰り返す`（forループ）でステップ値 0 が指定された場合に無限ループを避けるバリデーションを追加（防御的修正。現状パーサーはステップ構文未対応）(#25)

## [v1.5.0] - 2026-06-13

### ⚡ 高速標準処理・研究計算基盤

- `vector` / `matrix` / typed numeric buffer を標準実装に追加し、`f64` / `f32` / `i64` / `i32` / `bool` の dtype 変換・保存サイズ確認に対応
- 統計・機械学習向けに `mean` / `variance` / `std` / `quantile` / `median` / `covariance` / `correlation` / `histogram`、MSE / MAE / R2 / accuracy / precision / recall / F1 / confusion matrix を追加
- 線形代数 API として `matrix` / `shape` / `transpose` / `matmul` / `identity` / `determinant` / `inverse` / `solve_linear` を追加
- `linear_regression` / `predict_linear` / `logistic_regression` / `predict_logistic` / `predict_logistic_class` / `kmeans` / `knn_predict` を追加
- `make bench` と `benchmarks/` を追加し、`--profile` / `--profile-ast` で全体時間と AST ノード単位の評価時間を確認できるよう改善
- macOS Accelerate / CBLAS を使う optional BLAS ビルド `make linalg-blas` を追加

### 📊 データ読み込み

- `read_csv_numeric` / `CSV数値読込` と `read_tsv_numeric` / `TSV数値読込` を追加し、欠損値モード `"error"` / `"nan"` / `"zero"` に対応
- 数値 CSV / TSV の空セルを欠損値として扱えるよう改善
- 汎用 `read_csv` / `CSV読込` と `csv_column` / `CSV列` を追加し、ヘッダー付き辞書行・ヘッダーなし配列行に対応
- `read_json_lines` / `JSON行読込` / `JSONL読込` を追加し、JSON Lines ファイルを行ごとに読み込めるようにした

### 🛡️ HTTP / JSON / 安定性

- 非同期で起動したローカル HTTP サーバー直後の接続競合を避けるため、loopback URL への接続失敗時に短時間リトライするよう改善
- HTTP サーバーのリクエストボディコピー元、ヘッダー終端検出、レスポンスヘッダー書き出し長を修正し、境界外読み出しを防止
- HTTP レスポンスバッファ再確保失敗を検出し、エラー辞書として返すよう改善
- JSON パーサーを厳格化し、閉じ括弧不足、末尾の余分な文字、`[1,]` などを不正 JSON として扱うよう改善
- `.hjp` 読み込み時のメタデータ長・ソース長の整合性チェックを強化
- 9件以上の辞書リテラルで AST の paired array が拡張されないメモリ破壊を修正
- `try` / `試行` 内の実行時エラーを、`message` / `line` / `column` / `file` / `kind` を持つ診断辞書として捕獲できる初期実装を追加

### 📚 ドキュメント・テスト

- `docs/PERFORMANCE_AND_COMPUTE_DESIGN.md` を追加し、研究計算・高速化・BLAS・データ処理・セキュリティ方針を整理
- 日本語/英語リファレンス、README、ロードマップ、プラグイン開発ガイドに v1.5.0 の機能を反映
- 数値ベクトル、数値行列、CSV / TSV、JSON Lines、structured diagnostic、英語 alias の回帰テストを追加

## [v1.4.0] - 2026-06-07

### 🌐 英語構文 alias

- `function` / `fn`、`var` / `let`、`const`、`if` / `then` / `else`、`for ... in`、`for ... from ... to`、`return`、`import` などの英語キーワード alias を追加
- `print`、`len`、`append`、`json_encode`、`http_get`、`async_run` など、主要な標準ライブラリに英語 alias を追加
- `.haj` / `.hajimu` ソース拡張子を追加し、`.jp` と同じ実行系・import・HJPB 構築で扱えるように改善
- 英語 alias の命名・衝突方針を `docs/ENGLISH_ALIAS_POLICY.md` に整理

### 🧭 エラー表示・保護

- 予約語を変数名・関数名に使った場合、原因と代替名の例を出す診断を追加
- `print` などの組み込み alias、`pi` / `PI` / `e` / `システム` などのランタイム定数を上書きしようとした場合の診断を親切化
- `.hjp` バイトコードを直接実行できるようにし、英語向けソース拡張子からの HJPB 構築もドキュメント化

### 🐛 HTTP / 非同期安定化

- `HTTP取得` / `HTTP送信` などが通信失敗時にも `"状態": 0`、`"本文": ""`、`"ヘッダー": {}`、`"エラー"`、`"エラーコード"`、`"URL"` を返すよう統一
- HTTP レスポンス受信時のサイズ計算オーバーフローとメモリ確保失敗経路を保護
- 外部サービス依存だった HTTP テストをローカルサーバー方式へ変更し、GET / POST / カスタムヘッダーを安定検証
- 非同期ワーカーの戻り値所有権を修正し、detached 評価器解放後に値を参照しないよう改善
- GC 追跡リストと `Environment` 参照カウントをスレッド間で直列化し、非同期 alias サンプルの低頻度クラッシュを修正

### 📚 ドキュメント・テスト

- 日本語/英語のチュートリアルとリファレンスに英語構文 alias、`.haj` / `.hajimu`、`.hjp` 実行を追加
- 英語構文の基本・高度な構文・OOP・標準ライブラリ・非同期・拡張子/import のサンプルと回帰テストを追加
- `task_status`、`then_do`、`race` を含む非同期 alias テストを追加

### 🐛 Issue #2

- `VALUE_NUMBER` に整数性フラグを追加し、整数値と小数値を内部的に区別
- `型判定(値, "整数")` / `型判定(値, "小数")` に対応
- 配列・文字列インデックスに小数が渡された場合、整数が必要であることを明確に診断

### 🐛 Issue #4

- 文字列値に `byte_length` と `char_length` を分離して保持
- `長さ()` は UTF-8 文字数を返す仕様を実装上も明確化
- 日本語文字列の長さ・添字アクセスの回帰テストを追加

### 🐛 Issue #5

- ジェネレータの共有状態解放を `generator_state_release()` に集約
- `Value` と `GeneratorState` の参照カウント責務をヘッダーコメントで明文化
- ジェネレータ代入時に読み取り位置を共有する仕様をドキュメント化し、回帰テストを追加

### ♻️ Issue #9

- 通常文字列と複数行文字列のスキャン処理を `scan_string_common()` に集約
- エスケープ処理とバッファ拡張処理の重複を解消
- 通常文字列・複数行文字列のエスケープ回帰テストを追加

### ♻️ Issue #10

- `数値か` / `文字列か` などの型チェック組み込み関数をマクロ定義へ集約
- 7 種類の型チェック関数の回帰テストを追加

### ⚡ Issue #11

- lexer のキーワード判定を線形検索から FNV-1a ベースの静的ハッシュ表へ変更
- 識別子ごとのキーワード照合コストを削減

### ⚡ Issue #12

- `一意(配列)` をハッシュセット方式へ変更し、初出順を保ったまま重複判定を高速化
- 数値・文字列以外の値も `value_equals()` 基準で重複判定するよう改善
- 混在配列の重複削除回帰テストを追加

### ⚡ Issue #13

- 起動時の組み込み関数登録を `BuiltinEntry` 静的テーブルへ集約
- 同型の `env_define(... value_builtin(...))` 呼び出しを登録ループ化
- 数学定数とプラットフォーム定数は値生成が必要なため個別登録として維持

### 🐛 Issue #14

- `g_eval_for_async` を廃止し、実行中 evaluator を `evaluator_current()` に一本化
- 非同期ランタイムの cleanup 判定を単一のグローバル evaluator ライフサイクルに統一
- async モジュールから evaluator.c の内部グローバル変数へ直接依存しないよう整理

### ♻️ Issue #15

- import 解決用パスバッファ長を名前付き定数へ置換
- 文字列補間・JSON 文字列・値コレクションの初期容量を名前付き定数へ置換

### ⚡ Issue #17

- 非同期タスクに `task_id -> AsyncTask*` のハッシュインデックスを追加
- `await` / `then` / `catch` / `タスク状態` などのタスク ID 検索を O(1) 化
- タスク解放時にインデックスも削除するようライフサイクルを統一

### ⚡ Issue #18

- インポート済みパスキャッシュにハッシュセットを追加
- import 循環・重複チェックを線形検索から O(1) ルックアップへ変更
- 既存のパス配列は解放順管理用に維持し、検索用インデックスと責務を分離

### ⚡ Issue #19

- AST のメソッド・静的メソッド・メソッド引数・switch case 配列に capacity を追加
- 要素追加時の `+1 realloc` を容量 2 倍拡張に変更
- ブロック配列の初期容量も `AST_INITIAL_CAPACITY` に名前付け

### ⚡ Issue #20

- 数値リテラル解析時の短い一時文字列をスタックバッファ化
- 256 バイトを超える長い数値リテラルのみヒープへフォールバック
- 10 進数・指数表記・16 進数・2 進数リテラルの回帰テストを追加

## [v1.3.3] - 2026-05-04

### 🤝 共同開発 PR 反映

- **PR #24**: `strdup` の戻り値 NULL チェックを追加し、動的配列拡張処理を `ARRAY_GROW` マクロへ集約
- **Mark & Sweep GC**: 循環参照を含むクロージャ環境のメモリ回収テストを追加
- **Windows ビルド追従**: `gc.c` を Windows クロスコンパイル対象へ追加し、`shell32` リンクを明示

### 🧭 エラー表示の大幅改善

- **原因・直し方・例を表示**: 構文エラー、実行時エラー、型エラー、名前エラー、インデックスエラーに具体的な説明を追加
- **未定義識別子の候補**: 近い変数名・関数名を UTF-8 文字単位で検索し、`もしかして:` を表示
- **辞書・メンバー候補**: 辞書キー、インスタンスのフィールド/メソッド、静的メソッドの打ち間違い候補を表示
- **エラー位置の改善**: 改行にぶつかった構文エラーや文字列補間 `{...}` の閉じ忘れで、原因に近い列を指すよう改善
- **複数行メッセージ整形**: import 失敗などの複数行エラー本文を読みやすくインデント表示
- **カテゴリ分類の改善**: モジュール未発見、辞書キー不足、メンバーアクセス失敗などをより適切なエラー種別で表示

### 🪟 Windows 配布物

- `win/dist/hajimu.exe` と `win/dist/hajimu_setup.exe` を v1.3.3 としてリビルド

---

## [v1.3.2] - 2026-03-01

### 🐛 Windows 互換性修正

#### jp-discord
- **TLS 証明書**: Windows 証明書ストアから CA を読み込む `load_windows_ca_store()` を追加し、OpenSSL/curl の SSL 検証が正常に機能するよう修正
- **ソケットタイムアウト**: `sock_set_timeout` の単位バグ修正 (秒 → ミリ秒 × 1000)
- **curl REST API**: `CURLSSLOPT_NATIVE_CA` を設定し SSL 検証エラーを解消
- **stale 接続**: `CURLOPT_FRESH_CONNECT` + `CURLE_SEND_ERROR` 自動リトライでコマンド登録時の HTTP 0 を修正
- **yt-dlp パイプ**: リダイレクト先を `2>/tmp/...` から `2>NUL` に修正
- **popen バイナリモード**: `_setmode(_fileno(fp), _O_BINARY)` を追加しテキスト変換を抑止

#### jp-gui
- **`印刷する` / `印刷プレビュー`**: Unix 専用コマンド (`lpr`、`open /tmp/...`) を `#ifdef _WIN32` で分岐
  - Windows: `%TEMP%` にファイルを書き出し `ShellExecuteA` で印刷・プレビュー
  - Linux: `lpr` / `xdg-open` に分岐

---

## [v1.3.1] - 2026-02-28

### 🔧 改善・機能追加

- **プラットフォーム検出定数**: `システム名`・`アーキテクチャ`・`はじむバージョン`・`システム` 辞書をグローバル変数として追加
- **プラットフォーム別 .hjp 自動選択**: `取り込む` 時に `plugin-linux-x64.hjp` → `plugin.hjp` の順で OS/アーキに応じたファイルを自動選択
- **hajimu_plugin.h プラットフォームマクロ**: `HAJIMU_OS_*` / `HAJIMU_ARCH_*` / `HAJIMU_HJP_SUFFIX` を追加
- **外部パッケージ開発ガイド**: `docs/外部パッケージ開発ガイド.md` を新規作成
- **Windows インストーラー更新**: hajimu_setup.exe を v1.3.1 としてリビルド

---

## [v1.3.0] - 2026-02-25

### 🚀 デュアルモードパッケージシステム

#### 新機能
- **HJPB バイトコード形式**: `.hjp` ファイルを「クロスプラットフォームバイトコード」と「ネイティブCプラグイン」の両方に対応。マジックバイト `HJPB` で自動判別
- **純粋スクリプトパッケージ**: `hajimu.json` の `メイン: main.jp` のみのパッケージはビルド不要。macOS/Windows/Linux 全てで即座に動作
- **`nihongo 構築 <ファイル.jp> [出力.hjp]`**: `.jp` ソースを HJPB バイトコードにコンパイルし、クロスプラットフォームな `.hjp` を生成
- **`nihongo 情報 <ファイル.hjp>`**: HJPB ファイルのメタデータとソース情報を表示
- **`src/bytecode.h/c`**: HJPB フォーマットのエンコード/デコード実装
- **パッケージインストール自動分岐**: スクリプトパッケージはビルドスキップ、ネイティブ/HJPBは従来通りビルドまたはpre-builtダウンロード

#### ファイルフォーマット (HJPB v1.0)
```
[0-3]   マジック: "HJPB"
[4]     major=1
[5]     minor=0
[6-9]   フラグ (uint32_t LE)
[10-13] メタデータ JSON バイト数 (uint32_t LE)
[14-N]  メタデータ JSON
[N-N+3] ソースビート数 (uint32_t LE)
[N+4..] .jp ソースコード (UTF-8)
```

#### 後方互換性
- 既存のネイティブCプラグイン (Mach-O dylib / ELF so / PE DLL) はなんら変更なく動作続行
- HJPB バイトコードかネイティブかは先頭バイトで自動判別

## [v1.2.12] - 2026-02-24

### 🐛 Windows `hajimu pkg install` ビルド失敗の修正

#### 修正
- **package.c**: `hajimu.json` に `ビルド` フィールドがある場合も Windows で `make` → `mingw32-make` の自動切り替えが効くように修正
  - 従来: `ビルド` フィールドがあるとそのまま `make xxx` を実行し、`mingw32-make` へのフォールバックが無効だった
  - 修正後: `user_cmd` 確定後に `make` の使用可能性を確認し、必要に応じて `mingw32-make` に置き換える
- **package.c**: ビルド失敗時のエラーログを全行表示するように修正（最大40行）
  - 従来: `error`/`warning` を含む行のみ表示 → 実際のエラーが見えないことがあった
  - 修正後: 失敗時に `--- ビルドログ ---` として全出力を表示

---

## [v1.2.11] - 2026-02-24

### 🐛 パッケージビルド時の HAJIMU_INCLUDE 自動検出修正

#### 追加
- **Makefile**: `install` / `uninstall` ターゲットを追加
  - `sudo make install` で `nihongo` → `/usr/local/bin/hajimu`、`hajimu_plugin.h` → `/usr/local/include/hajimu/` にインストール
  - `PREFIX` 変数でインストール先を変更可能 (`make install PREFIX=/opt/hajimu`)

#### 修正
- **package.c**: `hajimu pkg install` 実行時の `HAJIMU_INCLUDE` 自動検出にシステム標準パスのフォールバックを追加
  - バイナリ随伴 `include/` が見つからない場合、`/usr/local/include/hajimu`、`/usr/include/hajimu`、`/opt/homebrew/include/hajimu` を順に検索
  - これにより `hajimu pkg install` 実行時に jp ソースツリーがなくても `hajimu_plugin.h` が見つかりパッケージがコンパイルできるように

---

## [v1.2.10] - 2026-02-24

### 🐛 Windows CRLF 改行対応 — 字句解析器の空行検出を修正

#### 修正
- **lexer.c**: インデント処理中の空行判定に `\r`（CR）を追加
  - 従来: `\r\n`（CRLF）の空行を空行として認識できず、DEDENTを誤発生させていた
  - 修正後: `\r` を読み飛ばしてから `\n` を判定するため、CRLF ファイルが正常解析される
  - 影響: Windows 環境で git `autocrlf=true` 等により CRLF になったファイルが正しく動作するように

---

## [v1.2.9] - 2026-02-24

### 🔧 コンパイラ警告ゼロ化 (macOS + Windows MinGW) + インストーラー修正

#### 修正
- **async.c**: Winsock `send`/`recv` の `unsigned char*` → `(const char *)` / `(char *)` キャスト — 符号拡張による文字化けを根本修正
- **async.h**: `AsyncTask.error_message` を 256 → 1024 バイトに拡張
- **parser.c**: 未使用の `check_keyword` 関数を削除
- **plugin.c**: `try_path` バッファを 1024 → 2048 バイトに拡張
- **evaluator.h**: `error_message` を 512 → 1024 バイトに拡張
- **evaluator.c**: `try_path` を 1024 → 2048 バイトに拡張
- **package.c**: `git_dir`, `manifest_path`, `makefile_path` を `PACKAGE_MAX_PATH + 32` に拡張
- **package.c**: `search_paths` を `PACKAGE_MAX_PATH + PACKAGE_MAX_NAME` に拡張
- **win/installer.nsi**: PowerShell 変数 `$p`/`$newPath`/`$_` を NSIS エスケープ `$$p`/`$$newPath`/`$$_` に修正 — インストール/アンインストール時の PATH 操作が正常動作するように修正
- **win/installer.nsi**: 静的リンクで生成されない DLL (`libcurl.dll`, `libgcc_s_seh-1.dll`, `zlib1.dll`, `libssl-3-x64.dll`, `libcrypto-3-x64.dll`) を installer から削除 — NSIS ビルド警告ゼロに

## [v1.2.8] - 2026-02-24

### 🪟 Windows 互換性強化 (package.c — ビルドコマンド引用符修正)

#### 修正
- **package.c**: `cmd /C "cd /D "スペースを含むパス" && make"` で発生していたCMD引用符誤解析を修正
  - **旧**: `cmd /C "cd /D "パス" && コマンド"` — 内側の `"` をCMDが誤解析してビルド失敗
  - **新**: `_chdir(pkg_dir)` でディレクトリ変更 → `popen(user_cmd)` を直接実行（`cd` 不要）
  - `pclose` 後に `_chdir(orig_dir)` で確実に元ディレクトリへ復帰
  - `build_cmd[0]` チェックで `_chdir` 失敗時に `popen` が実行されないよう保護

## [v1.2.7] - 2026-02-11

### 🪟 Windows 互換性強化 (plugin / package / hajimu_discord)

#### 修正
- **plugin.c**: `LoadLibraryA` → `LoadLibraryW` — 日本語などのUnicodeパスで .hjp のロードが失敗する問題を修正（`MultiByteToWideChar(CP_UTF8)` で変換）
- **plugin.c**: `GetLastError()` を`LoadLibrary`直後に保存 — 後続 Win32 呼び出しでエラーコードが失われる問題を修正
- **plugin.c**: `ERROR_BAD_EXE_FORMAT(193)` / `ERROR_EXE_MACHINE_TYPE_MISMATCH(216)` 検出時に「このプラグインは Windows 用にビルドされていません」と明確なヒントを表示
- **package.c**: Windows で `make` が見つからない場合 `mingw32-make` へ自動フォールバック
- **package.c**: Windows でのビルドコマンドを `cmd /C "cd /D \"<dir>\" && <cmd>"` でラップ（日本語ディレクトリ名対応）

## [v1.2.0] - 2026-02-10

### 🔧 プラグインランタイムコールバック & 言語改善

#### 追加
- **プラグインランタイムコールバック**: プラグインからはじむ関数を呼び出せる仕組みを実装
  - `HajimuRuntime` コールバック構造体（`hajimu_call()` ヘルパーマクロ）
  - `hajimu_plugin_set_runtime()` によるランタイム自動注入
  - `VALUE_FUNCTION` / `VALUE_BUILTIN` / ラムダの全関数型に対応
- **`返す` キーワード**: `戻す` の別名として追加（より自然な日本語表現）
- **文字列補間の改善**: JSON文字列 `{"キー":"値"}` を含む文字列が正しくリテラル処理されるように修正
  - 補間式が不完全な場合（全テキスト未消費）はリテラル `{...}` として出力

### 🌐 hajimu_web v3.0

#### 追加
- **コールバック関数ハンドラ**: はじむ関数をルートハンドラとして登録可能（Express スタイル）
  - `ウェブ.GET("/パス", 関数)` — 関数の戻り値がレスポンスボディに
  - 配列 `[ステータス, Content-Type, ボディ]` を返すと全制御可能
  - 数値を返すとステータスコードとして使用
- **Cookie 設定 / 削除**: `Cookie設定(名前, 値, オプション?)` / `Cookie削除(名前)`
- **レスポンス制御**: `ヘッダー設定`、`ステータス設定`、`コンテンツタイプ設定`
- **JSON ユーティリティ**: `JSON解析(文字列)` / `JSON生成(値)` — プラグイン内蔵パーサー/ジェネレーター
- **レートリミッタ**: `ミドルウェア("rate_limit")` / `レート制限設定(最大数, ウィンドウ秒)`
  - IP単位のレート制限、`X-RateLimit-Limit` / `X-RateLimit-Remaining` ヘッダー
  - 429 Too Many Requests レスポンス、`Retry-After` ヘッダー

### 🧩 VS Code 拡張

#### 追加
- `返す` キーワードのシンタックスハイライト対応
- hajimu_web プラグインの全42関数をIntelliSense（補完・ホバー）に追加

---

## [v1.1.0] - 2026-02-08

### 🔌 統一プラグイン形式 `.hjp`

クロスプラットフォーム対応の統一拡張子 `.hjp`（Hajimu Plugin）を導入。

#### 変更
- プラグイン拡張子を OS 固有形式（.so/.dylib/.dll）から統一 `.hjp` 形式に移行
- 拡張子なしインポート対応（`取り込む "名前"` で自動検索）
- 4段階プラグイン検索: 呼出元相対 → CWD → `hajimu_packages/` → `~/.hajimu/plugins/`
- Windows 対応のプラットフォーム抽象化レイヤー（LoadLibrary/GetProcAddress）
- ドキュメント全面更新（REFERENCE.md、README.md、ROADMAP.md）

---

## [v1.0.0] - 2026-02-XX

### 🎉 公開リリース

**はじむ（Hajimu）** として正式に一般公開。

#### 変更
- 言語名を「日本語プログラミング言語」から「**はじむ**」に正式決定
- リポジトリを https://github.com/ReoShiozawa/hajimu に移行
- ドキュメントサイトを https://reoshiozawa.github.io/hajimu-document/ に移行

#### 追加
- **Homebrew サポート**: `brew install ReoShiozawa/hajimu/hajimu`
- **パッケージ管理**: 内蔵パッケージマネージャ（`hajimu パッケージ 初期化/追加/削除/一覧/インストール`）
  - `hajimu.json` マニフェストファイルによる依存管理
  - GitHub リポジトリ / ローカルリポジトリからのパッケージインストール
  - `hajimu_packages/`（ローカル）、`~/.hajimu/packages/`（グローバル）の2層パッケージ格納
  - 再帰的な依存パッケージの自動インストール
- **取り込みの強化**: パッケージ名解決、呼び出し元相対パス解決、重複インポート防止、循環参照検出
- **C拡張プラグイン**: 統一拡張子 `.hjp` によるクロスプラットフォーム（Windows/macOS/Linux）ネイティブプラグイン
  - `hajimu_plugin.h` プラグイン開発用公開ヘッダー
  - 拡張子なしインポート対応（`取り込む "名前"` で自動検索）
  - 4段階検索: 呼出元相対 → CWD → `hajimu_packages/` → `~/.hajimu/plugins/`
  - C/C++/Rust/Go/Zig 等ではじむ用ライブラリを開発可能
  - サンプルプラグイン（examples/plugins/）を同梱
- **VS Code 拡張**: はじむ言語サポート（シンタックスハイライト、スニペット、自動補完）
- **LICENSE**: MIT License を明記
- **CONTRIBUTING.md**: コントリビューションガイドラインを追加
- **GitHub テンプレート**: Issue/PR テンプレートを追加
- **Formula/hajimu.rb**: Homebrew Formula を追加

#### ドキュメント
- README.md を公開用に全面刷新
  - バッジ追加（License, Release, Stars）
  - インストール手順（Homebrew + ソースビルド）
  - 機能リスト、クイックスタート、言語比較表を追加
- すべてのドキュメントで「はじむ」の名称に統一
- GitHub URL を ReoShiozawa/hajimu に更新

## [v0.2.0] - 2026-02-06

### 追加

#### 新機能

1. **文字列補間** (`{式}`)
   - 文字列内に `{}` を使用して式を埋め込み可能
   - 例: `"{名前}は{年齢}歳"` → `"太郎は25歳"`
   - `evaluate_string_interpolation()` で実装

2. **デフォルト引数**
   - 関数のパラメータにデフォルト値を指定可能
   - 例: `関数 foo(甲, 乙=10):`
   - 呼び出し時に引数の省略が可能
   - ast.h の Parameter 構造体に `default_value` フィールド追加

3. **else-if チェーン** (`それ以外もし`)
   - 複数の条件分岐を効率的に記述可能
   - `TOKEN_ELSE_IF` キーワード追加
   - パーサーで `pipe_expr()` → `or_expr()` 方式に統一

4. **型チェック関数**
   - `数値か()`, `文字列か()`, `真偽か()`, `配列か()`, `辞書か()`, `関数か()`, `無か()`
   - すべての型判定が可能
   - `無` リテラル (`TOKEN_NULL_LITERAL`) も追加

5. **複数行文字列** (`"""..."""`)
   - `"""` で囲んだ文字列は改行を含む
   - `scan_multiline_string()` で実装
   - エスケープシーケンスにも対応

6. **範囲関数** (`範囲`)
   - `範囲(終了)` - 0から終了まで
   - `範囲(開始, 終了)` - 開始から終了まで
   - `範囲(開始, 終了, ステップ)` - ステップ指定可能
   - `builtin_range()` で実装

7. **ビット演算関数**
   - `ビット積(a, b)` - AND (`&`)
   - `ビット和(a, b)` - OR (`|`)
   - `ビット排他(a, b)` - XOR (`^`)
   - `ビット否定(a)` - NOT (`~`)
   - `左シフト(a, b)` - 左シフト (`<<`)
   - `右シフト(a, b)` - 右シフト (`>>`)
   - ビルトイン関数として実装（`long long` で処理）

8. **パイプ演算子** (`|>`)
   - `式 |> 関数` を `関数(式)` に変換
   - 関数合成に便利
   - `TOKEN_PIPE` キーワード追加
   - パーサーの `pipe_expr()` で実装

### 変更

- lexer.h: TOKEN 追加 (`TOKEN_ELSE_IF`, `TOKEN_NULL_LITERAL`, `TOKEN_PIPE`)
- parser.c: パイプ演算子の優先度最低として処理
- evaluator.c: ビルトイン関数群を大幅追加（合計8種類）
- ドキュメント更新: REFERENCE.md に新機能の説明を追加

### テスト

- `test_all.jp` で全機能の統合テスト実施
- 29個のテストケースがすべて成功

## [v0.1.0] - 前回のリリース

### 機能

- 基本的な文法 (変数、関数、制御構文)
- 組み込み関数 (表示、長さ、配列操作など)
- UTF-8 サポート
- AST 評価
- エラーハンドリング
