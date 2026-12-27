"""任意の独立照合: python3 tests/tensor_numpy.py ./nihongo (NumPy が必要)。"""
import json
import pathlib
import subprocess
import sys
import tempfile

import numpy as np


def literal(data):
    return json.dumps(data.tolist(), separators=(",", ":"))


def main():
    binary = pathlib.Path(sys.argv[1] if len(sys.argv)>1 else "nihongo").resolve()
    rng = np.random.default_rng(154)
    cases = []
    precise = np.array([np.pi, 0.12345678901234567, -1.234567891234567])
    cases.append((f"tensor({literal(precise)})",precise))
    for rank in range(1, 9):
        shape = tuple(int(i) for i in rng.integers(1, 4, rank))
        x = rng.integers(-9, 10, shape)
        y = rng.integers(-9, 10, tuple(d if i % 2 else 1 for i, d in enumerate(shape)))
        a, b = f"tensor({literal(x)})", f"tensor({literal(y)})"
        axes = rng.permutation(rank)
        cases.extend([
            (f"tensor_add({a},{b})", x+y),
            (f"tensor_mul({a},{b})", x*y),
            (f"tensor_transpose({a},{literal(axes)})", x.transpose(axes)),
            (f"reshape({a},[1,-1])", x.reshape(1, -1)),
        ])
        for axis in range(-rank, rank):
            cases.append((f"tensor_sum({a},{axis})", x.sum(axis=axis)))
    for left,right in [((2,3),(3,4)), ((2,1,3,4),(3,4,5)), ((4,2),(2,3,2,1))]:
        x = rng.integers(-9, 10, left)
        y = rng.integers(-9, 10, right)
        cases.append((f"matmul(tensor({literal(x)}),tensor({literal(y)}))", x @ y))
    with tempfile.TemporaryDirectory() as work:
        program = pathlib.Path(work, "compare.jp")
        program.write_text("".join(f"print(json_encode({expr}))\n" for expr,_ in cases),encoding="utf8")
        run = subprocess.run([binary,program],capture_output=True,text=True,timeout=30,check=False)
        if run.returncode or run.stderr:
            raise RuntimeError(run.stderr)
        lines = run.stdout.splitlines()
        if len(lines)!=len(cases):
            raise AssertionError(f"expected {len(cases)} outputs, got {len(lines)}")
        for (expr,expected),actual in zip(cases,lines):
            np.testing.assert_array_equal(json.loads(actual),expected,err_msg=expr)
    print(f"NumPy: {len(cases)} comparisons passed")


if __name__=="__main__":
    main()
