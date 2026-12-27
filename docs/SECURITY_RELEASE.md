# 公式パッケージのセキュリティ対応

対象は各パッケージの最新安定版。旧版へのバックポートは保証しません。
報告は対象リポジトリの Security → Report a vulnerability で受け付けます。

## 公開前

1. 非公開のまま報告を確認し、影響を受ける版・修正版・回避策を整理する。CVE は既存番号の有無と発行対象を確認して個別に申請する。
2. PR の SHA と最新 main を固定し、組み合わせた状態で回帰テストを実施する。非公開フォークのチェック欄が空でも合格とはみなさない。
3. macOS arm64、Linux x64、Windows x64 でビルドし、公式ホストで読み込み・代表操作を確認する。依存 DLL、ライセンス、配布物の SHA-256 とバージョンを照合する。
4. 修正版のタグ、リリース文、レジストリ差分を準備する。公開前に公開 CI や Issue に修正や詳細を転記しない。

## 公開と確認

1. main と PR の SHA が変わっていないことを確認し、アドバイザリ画面からマージする。タグと配布物を公開する。
2. registry/index.json の対象項目に修正版の version、commit、各 OS のハッシュと security_minimum を設定する。最低版は既存値より下げない。
3. scripts/sign-registry.sh で署名し、node scripts/package-binaries.cjs --strict とインストール試験を通す。署名と索引は同一コミットで公開する。
4. 公開先から新規導入と旧版からの更新を確認した後、影響範囲、修正版、回避策、更新手順を含むアドバイザリを公開する。配布障害時は公開済みの修正を隠せると考えず、暫定対策を速やかに案内する。

## v1.5.4 時点のCVE申請判断

以下は公開済みの報告に対する保守側の判断で、CVEの発行や申請を示すものではありません。
申請前に重複を確認し、独立した修正単位で担当CNAに相談します。

| 報告 | 判断 | 理由 |
| --- | --- | --- |
| [Discord](https://github.com/ReoShiozawa/hajimu_discord/security/advisories/GHSA-jr8w-8pgv-56gr) | 申請推奨 | TLS 接続先名の確認不足が通信相手の認証に影響するため |
| [Cel](https://github.com/ReoShiozawa/hajimu_cel/security/advisories/GHSA-rrq4-x36m-wr85) | 申請推奨 | 共有ディレクトリでのファイルの完全性に関わるため |
| [Engine Core](https://github.com/ReoShiozawa/hajimu_engine_core/security/advisories/GHSA-428m-3gqc-f282) | 申請推奨 | 仮想ファイルシステムのアクセス境界に関わるため |
| [Web](https://github.com/ReoShiozawa/hajimu_web/security/advisories/GHSA-v8g6-px4h-3rfq) | 分割して申請判断 | 応答処理とセッション生成は別に評価し、待受の既定値変更だけでは申請しない |
| [Engine 3D](https://github.com/ReoShiozawa/hajimu_engine_3d/security/advisories/GHSA-wvqm-974q-f3qj) | 保留 | 入力検証の強化と、外部モデルに起因する具体的なセキュリティ影響を区別する必要がある |

## 利用者の確認方法

この機能を含む本体でプロジェクト直下から `hajimu audit` を実行する。
署名付き公式索引を毎回取得し、直接・推移依存の固定版を照合する。
最低版未満は更新推奨の意味で、全旧版が影響を受けるという判定ではない。
未掲載の問題は検出できない。正確な影響範囲は各リポジトリの Security Advisories を確認する。

- 終了値 0: 対象の照合と導入状態の確認が完了。
- 終了値 1: 更新が必要、または固定・導入状態に問題あり。
- 終了値 2: 取得・検証失敗、未登録、取得元の相違などで照合未完了。

`HAJIMU_REGISTRY` 指定時は指定先を使用する。ローカルファイルは鍵を指定しないと署名を検証しないため、信頼できる索引に限る。
オフラインの `hajimu pkg audit` は導入状態のみを検査する。
必要に応じて依存のバージョン制約を見直し、`hajimu pkg update パッケージ名` 後に再監査する。
