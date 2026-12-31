# Python・Cとの相互運用

## Pythonからはじむを呼ぶ

macOS / Linuxの配布アーカイブを展開したディレクトリを使います。
ソースから作る場合は `make test-embed` で共有ライブラリのビルドとC・Python両方の試験を実行します。

```python
from bindings.python.hajimu import Runtime, HajimuError
import sys

ext = "dylib" if sys.platform == "darwin" else "so"
runtime = Runtime(f"build/libhajimu.{ext}")
try:
    print(runtime.run("tensor_sum(tensor(input_data), 0)", [[1, 2], [3, 4]]))
    # [4, 6]
except HajimuError as error:
    print(error.diagnostics)
```

`入力データ` と `input_data` は同じ内容の読み取り専用変数です。呼び出しごとに新しい環境を作ります。
返すのは最後の式の値です。関数や非有限数は受け渡せません。実数は倍精度で、大きな整数を正確に運ぶ場合は文字列にします。
`analyze(source)` は実行せずに診断を返します。標準出力は呼び出し元と共有します。
このAPIはサンドボックスではありません。信頼済みコードだけを渡してください。

## Cからはじむを呼ぶ

```c
#include <stdio.h>
#include "hajimu_embed.h"

int main(void) {
    char *json = hajimu_embed_run_json("input_data + 1", "demo.jp", "41");
    if (!json) return 1;
    puts(json);
    hajimu_embed_free(json);
    return 0;
}
```

`cc -Iinclude demo.c -Lbuild -lhajimu -Wl,-rpath,"$PWD/build" -o demo` でリンクします。
UTF-8の応答の `ok`、`value`、`diagnostics` を読み取り、失敗時も非NULLの返値を必ず一度解放します。
旧 `hajimu_embed_run` は従来どおり文字列の結果です。ABI 1の追加関数は1.6.0以降で使えます。
同一ライブラリの同時実行・再入はできず、使用中や割り当て失敗ではNULLが返ります。呼び出し側で直列化してください。

## はじむからPythonを呼ぶ

既存プロジェクトで `hajimu pkg add hajimu_python` と `hajimu pkg audit` を実行します。
[パッケージの手順](https://github.com/ReoShiozawa/hajimu_python)に従い、対応するCPythonを用意します。

```hajimu
取り込む "hajimu_python" として P
表示(P["呼出"]("math", "sqrt", [81]))
表示(P["call_kw"]("builtins", "sorted", [[1,3,2]], [["reverse", 真]]))
```

例外が発生した場合は `P["last_error"]()` を次の呼び出し前に確認します。利用者入力をそのままモジュール名や関数名に渡さないでください。


## 長さ付きUTF-8のホスト境界

C側の `hajimu_embed_run_utf8(source, length, filename)` とWebAssembly側の `_hajimu_run_source_utf8(ptr, length)` を使うと、NUL終端文字列に変換せずUTF-8ソースの長さを指定できます。最大16MiB。不正UTF-8・過長形式・孤立surrogate・埋込NULを実行前に拒否し、受け取ったソースは実行側でコピーします。ネイティブAPIでは無効な引数/使用中の場合NULL（返値の所有権は従来のembed_freeで解放）、WASMでは終了コード2がホスト入力の不正/確保失敗、1が解析/実行エラー、0が成功です。

ヘッダー同様、ネイティブ呼出側はlengthの領域が本当に割り当て済みであることを保証してください。WASMでは線形メモリ全体の範囲外を拒否しますが、個別のmalloc領域を認証する機能ではありません。ホストは自分が確保した領域だけを渡してください。

```js
const data = new TextEncoder().encode('表示("Hello")');
if (runtime._hajimu_wasm_utf8_abi_version() !== 1) throw Error('ABI mismatch');
const ptr = runtime._malloc(Math.max(1, data.length));
if (!ptr) throw Error('allocation failed');
try {
  // mallocその他の実行でWebAssembly memory.growが起きうる。
  // 過去に保持したTypedArrayを再利用せず毎回runtime.HEAPU8を取り直す。
  runtime.HEAPU8.set(data, ptr);
  const status = runtime._hajimu_run_source_utf8(ptr, data.length);
  if (status !== 0) throw Error('run failed: '+status);
} finally {
  runtime._free(ptr);
}
```

WebAssemblyインスタンスを呼ぶJavaScriptとは別に、Worker境界で実行を隔離し、長時間処理はWorkerを終了する方式も選択できます。このABI自体は非同期import、native Cプラグインの実行、WebGL/DOMブリッジ、Workerのライフサイクルを提供しません。
