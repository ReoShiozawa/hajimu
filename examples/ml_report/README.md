# CSVから予測グラフとPDFを作る

架空の測定データを使った単回帰の例です。1～6日目で学習し、7～10日目だけで評価します。標準化の平均と尺度も学習期間だけで求めます。

## 実行

このディレクトリの `main.jp` と `measurements.csv` を空のプロジェクトに置いて実行します。既存の `summary.pdf` と `comparison.svg` は置き換えられます。

必要なものは、公式一覧の hajimu_dataframe と hajimu_plot 0.4.0、hajimu_ml と hajimu_pdf 0.3.0、SQLite 3、ImageMagick、Cairo、日本語フォントです。[導入手順](../../docs/PACKAGE_MANAGEMENT_V2.md)を参照してください。v1.5.2同梱の一覧は古いため、最新の署名付き一覧を指定します。

```sh
hajimu pkg init
hajimu pkg add hajimu_dataframe
hajimu pkg add hajimu_ml
hajimu pkg add hajimu_plot
hajimu pkg add hajimu_pdf
hajimu pkg audit
hajimu main.jp
```

- `comparison.svg`: 評価期間の実測値と予測値を比較する折れ線グラフ。横軸は評価行の順番です。
- `summary.pdf`: 評価期間の実測値、予測値、MAE（平均絶対誤差）、R2（決定係数）を掲載した帳票。

同梱の例では予測値は 15, 17, 19, 21、MAEは1、R2は0.75です。これは動作確認用の結果で、実データでの予測精度を示すものではありません。

差し替えるCSVはヘッダーなしの2列（経過日数,測定値）で、日数の昇順にしてください。6日目以下と7日目以降にそれぞれ2行以上用意します。学習期間の日数や評価期間の測定値がすべて同じ場合は計算できません。
