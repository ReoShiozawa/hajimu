# 自分のPCで動かすメモ帳

はじむ 1.6.0、hajimu_web 5.4.3、hajimu_sqlite 0.4.0 を使う例です。最新の署名付き公式レジストリを使用してください。
公式索引を更新し、Git、各パッケージの実行時ライブラリを用意します。
このディレクトリで実行します。トークンは作業用シェルだけに置きます。

```sh
hajimu pkg install
hajimu pkg audit
export HAJIMU_NOTES_TOKEN="$(openssl rand -hex 32)"
hajimu notes.jp 8080 &
pid=$!
```

起動したら同じシェルで試します。

```sh
curl -i http://127.0.0.1:8080/health
curl -i http://127.0.0.1:8080/notes
curl -i -H "Authorization: Bearer $HAJIMU_NOTES_TOKEN" --data-binary 'こんにちは' http://127.0.0.1:8080/notes
curl -i -H "Authorization: Bearer $HAJIMU_NOTES_TOKEN" http://127.0.0.1:8080/notes
kill -INT "$pid"
wait "$pid"
unset HAJIMU_NOTES_TOKEN
```

順に200、401、201、200を返します。POSTは1〜200文字の本文のみ。
値はSQLパラメーターで渡し、最新の1件をHTMLにエスケープして返します。
`notes.sqlite` は終了後も残ります。テストデータのみを使用し、DBとトークンをコミットしないでください。
単一利用者・ループバック専用で、TLSや利用者ごとの権限管理はありません。外部公開には使わないでください。

本体リポジトリのルートから `node tests/local_notes.test.cjs --soak` で別の一時ディレクトリを使った再起動・連続取得試験を実行できます。
