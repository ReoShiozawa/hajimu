"""C ABIを経由したPythonからの呼び出し。"""
import math
import sys
from hajimu import Runtime, HajimuError

runtime = Runtime(sys.argv[1])
assert runtime.analyze('let x =\n')["valid"] is False
assert runtime.analyze('print("not run")\n')["valid"]
for _ in range(50):
    data = {"本文": '日本語"\n\\', "values": [True, False, None, math.pi]}
    assert runtime.run("入力データ\n", data) == data
    assert runtime.run("tensor_sum(tensor(input_data), 0)\n", [[1, 2], [3, 4]]) == [4, 6]
    for source in ("let x =\n", "1 / 0\n", "print\n"):
        try:
            runtime.run(source)
        except HajimuError as error:
            assert error.diagnostics
        else:
            raise AssertionError(source)
print("Python embedding: OK")
