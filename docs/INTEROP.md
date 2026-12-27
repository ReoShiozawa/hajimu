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
