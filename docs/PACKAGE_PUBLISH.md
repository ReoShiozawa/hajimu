# はじむのパッケージを公開する

対象は外部依存・ビルド処理のない純粋な `.jp` ライブラリです。ネイティブプラグインと既存の公式パッケージは[公式の配布手順](SECURITY_RELEASE.md)を使います。
必要なものはGit、Node.js 22、はじむ1.6.0、公開時のみGitHub CLIです。

## 1. 作成してテストする

空のリポジトリのルートで `hajimu pkg init` を実行し、`hajimu.json` を次の形式にします。

```json
{
  "schema_version": 2,
  "name": "sample",
  "version": "1.0.0",
  "entry": "main.jp",
  "description": "2つの数値の和を返します",
  "license": "MIT",
  "dependencies": {}
}
```

`main.jp`:

```hajimu
関数 加算(a, b):
    返す a + b
終わり
```

`tests/test_sum.jp`:

```hajimu
取り込む "../main.jp" として M
関数 加算を確認():
    期待(M.加算(19, 23), 42)
終わり
テスト("加算", 加算を確認)
```

`README.md` に使い方・対応版・制限を、`LICENSE` にライセンス本文と権利者を記載します。
自分で内容を確認したプロジェクトで `hajimu test` を実行し、全てをコミットしてGitHubにpushします。
名前の重複、商標、再配布の可否、履歴を含めた秘密情報の混入は作者が別途確認します。

## 2. 公開候補を作る

```sh
tool=/path/to/hajimu/tools/publish.cjs
node "$tool" OWNER/REPO
node "$tool" OWNER/REPO --out ../sample-release
```

最初のコマンドは検査のみです。必要なら `HAJIMU_BIN` で実行ファイルの絶対パスを指定します。
作業ツリーの変更、リンク、実行ファイル、指定外のファイルを拒否します。配布対象はルートのマニフェスト、README、LICENSEと通常ファイルの `.jp` のみです。
検査は構文・静的診断を含みますが、テストやビルドは自動実行しません。
2番目は新規ディレクトリにZIP、SHA256SUMS、registry-request.json、REGISTRATION.mdを生成します。ZIPの内容と申請書のリポジトリ、バージョン、コミットを照合します。

## 3. 配布と登録申請

次の操作は公開されます。例のリポジトリ名・タグ・ファイル名を実際のものに置き換え、既存タグは上書きしません。

```sh
git tag -a v1.0.0 -m "sample 1.0.0" HEAD
git push origin refs/tags/v1.0.0
gh release create v1.0.0 --repo OWNER/REPO --verify-tag --title "sample v1.0.0" --notes "初版" ../sample-release/sample-1.0.0.zip ../sample-release/SHA256SUMS
gh issue create --repo ReoShiozawa/hajimu --title "パッケージ登録: sample v1.0.0" --body-file ../sample-release/REGISTRATION.md
```

申請は自動承認ではありません。保守担当は申請内容とタグが指すコミット、配布物、利用許諾、テストを独立に確認します。
作者のZIPのSHA-256は配布物照合用で、公式ネイティブバイナリのハッシュ欄には入れません。
純粋なスクリプトは `source` と `commit` を固定した索引を審査し、配布対象の追加に伴い検査対象をネイティブと区別します。公式鍵は保守担当だけが管理し、作者のコードを動かす環境には置きません。

## 4. 登録後の確認

新しい空ディレクトリで公式の署名付き索引を使い、`hajimu pkg init`、`hajimu pkg add sample`、`hajimu pkg audit` を順に実行します。`hajimu.lock` のコミットと申請書を照合し、次のコードが42を表示することを確認します。

```hajimu
取り込む "sample" として M
表示(M.加算(19,23))
```

本体の `node tests/publish.test.cjs` は一時リポジトリで申請と導入の往復を検証します。外部への公開や公式署名は行いません。
