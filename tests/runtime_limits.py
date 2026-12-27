"""構文深度と単一プロセスでの配列反復を検査する。"""
import pathlib
import resource
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    program = pathlib.Path(tmp) / "limits.jp"

    def run(source, timeout=10):
        program.write_text(source, encoding="utf-8")
        return subprocess.run([root / "nihongo", program], timeout=timeout,
                              capture_output=True, text=True)

    for left, right in [("(", ")"), ("[", "]"), ("-", ""), ("1 ** ", "")]:
        result = run("print(" + left * 70 + "1" + right * 70 + ")\n")
        assert result.returncode > 0 and "入れ子" in result.stderr, result
    assert run("print(" + "(" * 30 + "42" + ")" * 30 + ")\n").stdout.strip() == "42"
    if "--soak" in sys.argv:
        loops = 100000
        source = (root / "tests/array_lifetime.jp").read_text(encoding="utf-8")
        result = run(source.replace("count < 500", f"count < {loops}"), 600)
        assert result.returncode == 0 and result.stdout.splitlines() == [str(loops * 512), "abc"], result
        rss = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
        mib = rss / (1024**2 if sys.platform == "darwin" else 1024)
        print(f"{loops} iterations: peak RSS {mib:.1f} MiB")
        assert mib < 96
        result = run("""var n = 0
while n < 20000:
    let t = reshape(tensor(range(128)), [16,8])
    let y = tensor_sum(tensor_mul(transpose(t), 2), 1)
    n += 1
end
print(n)
""", 120)
        assert result.returncode == 0 and result.stdout.strip() == "20000", result
        mib = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss / (1024**2 if sys.platform == "darwin" else 1024)
        print(f"20000 tensor iterations: peak RSS {mib:.1f} MiB")
        assert mib < 96
