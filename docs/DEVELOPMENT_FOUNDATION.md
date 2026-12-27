# 開発基盤と配布

更新日: 2026-12-28

[スクリプトパッケージの公開](PACKAGE_PUBLISH.md) / [CとPythonからの呼び出し](INTEROP.md) / [アプリ配布](APP_BUNDLE.md)

## CLIとCI

`fmt`（整形）、`lint`（静的検査）、`test`（テスト）は複数のファイルまたはディレクトリを指定できます。ディレクトリは再帰的に調べ、隠し項目、シンボリックリンク、build、dist、node_modules、hajimu_packagesを除きます。終了値は成功0、要整形・検査指摘・テスト失敗1、引数や読み込みのエラー2です。

- `hajimu fmt main.jp` はプレビュー、`fmt --check src` は差分のあるパスの列挙、`fmt --write src` はファイルごとの保存です。書き込みを伴わない場合は `-` で標準入力を使用できます。インデント幅は `--indent-size 1..8`（既定4）です。
- `hajimu lint src` はプログラムを実行せず構文と到達不能な文（HJ101）、重複引数（HJ102）、辞書のキー重複（HJ103）を検査します。LSPは補足として、公式カタログのうち引数の個数が確定したモジュール関数も検査します（HJ104）。展開引数は対象外です。ローカルの別バージョンと差がある場合は登録版も確認してください。
- `hajimu test` は tests 以下の `test_*`、`*_test`、`*.test`（拡張子 .jp / .haj / .hajimu の前）を探索します。直接ファイル名を指定すれば命名規則に関係なく実行します。個別のテストコードは通常のプログラムと同じ権限で動きます。
- `--list` は一覧のみ、`--filter 文字列` はパスの部分一致、`--fail-fast` は最初のファイル失敗で終了、`--timeout 秒` はファイルごとの上限（既定60、1〜86400秒）です。各ファイルは別プロセスで実行し、登録済みで未実行のテストだけを末尾で実行します。

例: `tests/test_sum.jp` を次の内容にして `hajimu test` を実行します。

```hajimu
関数 足し算を確認():
    期待(19 + 23, 42)
終わり
テスト("整数の加算", 足し算を確認)
```

## パーサー共有とエディタ

`hajimu --analyze filename.haj < source.haj`はソースを実行せず、通常実行と同じ字句解析器・パーサーで診断、宣言、識別子位置、組み込み名をJSONで返します。位置は1始まりのUnicode文字単位です。LSP側でUTF-16位置へ変換します。

`node tools/lsp.cjs /path/to/hajimu`でLSPを標準入出力上に起動します。対応要求はinitialize、shutdown、文書同期、診断、補完、hover、documentSymbol、definition、references、prepareRename、rename、formattingです。現在の名前解決は開いている文書内です。動的import、別ファイルへの参照、文字列補間を含む名前変更は自動変換の保証範囲外です。整形はCLIの `fmt` に委譲し、文字列内部とコメントを保ったまま再解析と字句列一致を確認します。

VS Code拡張は`hajimu.languageServer.enabled`を既定で有効にし、旧独自診断・定義移動・フォーマッターとの二重登録を避けます。`hajimu.executablePath`にはこの解析APIに対応した本体を設定してください。拡張に含まれる`tools/`は本体の同名ディレクトリから同期します。

## 共通のAPI定義

`make generate-api` は本体の `--builtin-api` と配布検査用の公開名・引数データ、公式索引から [API一覧](API_INDEX.md) と `tools/api.json` を生成します。`make test-tooling` は再生成との差分を検査します。公式サイト側では `node scripts/catalog.cjs /path/to/hajimu --check`、拡張では本体の tools 以下を同期後に `npm test` を実行します。モジュールをロードせずに補完でき、エディタで開いただけで外部のコードが走ることはありません。

## DAP

`node tools/dap.cjs /path/to/hajimu`は標準DAPでlaunch、setBreakpoints、configurationDone、threads、stackTrace、scopes、variables、evaluate、continue、next、stepIn、stepOut、disconnectを受け付けます。本体の`--debug-protocol`へ接続し、評価器の文実行直前に停止します。条件付きブレークポイントも同じ評価器を使用します。

停止中の評価は識別子、リテラル、単項・二項式、添字に限定し、関数呼出し、代入、文字列補間を拒否します。標準出力はDAPのoutputイベントへ転送し、制御イベントは本体のstderr上の専用接頭辞で分離します。停止対象はメイン実行スレッドです。変数は現在フレームと呼出元フレームの環境を表示し、評価式は現在フレームを対象にします。実行中に要求したブレークポイント変更は次の停止で反映します。

## ネイティブABI

公開ヘッダーは`hajimu_plugin.h`と`hajimu_abi.h`です。プラグインのエントリポイントがある翻訳単位で`HAJIMU_PLUGIN_ABI_EXPORT()`を一度展開してください。ABI版、descriptorサイズ、Valueサイズ、plugin情報サイズ、runtimeサイズ、文字列長フィールドの位置、必要機能フラグを初期化前に検証します。

descriptorのない旧プラグインは既定で拒否します。移行時のみ、信頼しているプラグインに限って`HAJIMU_ALLOW_LEGACY_ABI=1`を指定できます。この指定は互換性の証明にはなりません。公式パッケージは同時に再ビルドしてください。

埋め込みホストは`include/hajimu_embed.h`の文字列ベースAPIを使用できます。`make embed`で共有ライブラリを構築し、`hajimu_embed_analyze`／`hajimu_embed_run`が返すJSONを`hajimu_embed_free`で解放します。解析と実行はプロセス内で共通の排他制御を使い、別の呼び出しが使用中ならNULLを返します。実行するソースはホストと同じ権限を持ち、サンドボックスではありません。

## 署名と由来証明

公式レジストリはRSA-3072/SHA-256の署名を`registry/index.json.sig`に保存します。本体へ公開鍵を組み込んでおり、署名が不正な索引は拒否します。秘密鍵はリポジトリ外で管理し、`HAJIMU_REGISTRY_SIGNING_KEY`で指定できます。更新時は`bash scripts/sign-registry.sh`を実行してください。公開鍵の変更には本体に組み込む鍵と配布鍵の両方をレビューします。

独自HTTPSレジストリには`HAJIMU_REGISTRY_PUBLIC_KEY`が必須です。明示的に指定したローカルレジストリは開発用の信頼入力として扱い、公開鍵指定時は署名検証します。署名検証にはOpenSSL CLIが必要です。

各配布CIはSPDX SBOMを作成し、GitHub OIDCでビルド来歴とSBOMを署名します。[GitHub公式の検証方法](https://docs.github.com/en/actions/how-tos/secure-your-work/use-artifact-attestations/use-artifact-attestations)に従い、ダウンロードした成果物を次で検証できます。

```sh
gh attestation verify ./artifact -R ReoShiozawa/hajimu
gh attestation verify ./artifact -R ReoShiozawa/hajimu --predicate-type https://spdx.dev/Document/v2.3
```

GitHub来歴証明はOSのコード署名とは別です。Developer ID、notarization、Authenticodeに必要な証明書はこの環境にありません。これらのOS署名済み成果物はまだ発行していません。Windows ARM64配布とパッケージマネージャー公式カタログへの登録も運用上の残項目です。macOSはx64/ARM64を別名で配布し、互換用の`nihongo-macos`はARM64です。Windowsにはインストーラーと、DLL・ライセンスを含むポータブルZIPを生成します。

`scripts/generate-install-manifests.cjs`は実ビルドのSHA-256からHomebrew/Scoop/Winget用ファイルを生成し、架空のハッシュを埋めません。タグの配布CIは全OSビルドの成功後に定義を生成・署名してリリースへ添付します。Scoopは管理者権限を要求するインストーラーではなくポータブルZIPを使用します。公式カタログでの受理や実インストール試験は、この生成処理とは別の受け入れ項目です。

Windows用curlの取得は8.23.0_5の公式ZIPとSHA-256を固定し、HTTPS限定・タイムアウト付きで行います。ハッシュ検証前に展開しません。旧ローカル環境は削除せず`win/.curl-backup.*`へ退避します。`HAJIMU_CURL_ARCHIVE`で指定するオフライン配布物も同じ固定ハッシュで検証します。

## 試験

JSONの解析・生成は`src/json.c`をネイティブ版とWASM版で共有します。深くネストした入力や値によるスタック枯渇を防ぐため、配列・辞書のネストは64段までです。上限を超える解析は失敗し、生成は`無`を返します。`make test-json`で通常入力・不正入力・深さ上限を検査し、`HAJIMU_WASM_JS=/path/to/hajimu_wasm.js node tests/json.test.cjs`で実際のWASMとネイティブの結果を照合します。HTTP通信のWASM側ブラウザ連携制限は、このJSON共有とは別です。

`make test`、`make test-package`、`make test-conformance`、`make test-tooling`、`make test-abi`、`make test-utf8`、`make test-embed`を使用します。Linux CIではASan/UBSanとlibFuzzer、macOS/Linuxのx64/ARM64で開発基盤試験を実行します。ファズテストで見つかった途切れたUTF-8の境界外読み取りを修正し、不正な開始バイト・継続バイト・過長表現・サロゲート・Unicode範囲外も回帰試験します。失敗時のファズ入力はCIアーティファクトに保存します。ローカルでのコンパイル成功、ホスティング側CI成功、Windows実機起動は区別して記録します。
