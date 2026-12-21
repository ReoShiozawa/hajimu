"""通常ビルドの配列回帰試験。python3 tests/array_memory.py [本体パス]"""
import pathlib
import resource
import subprocess
import sys

root = pathlib.Path(__file__).resolve().parents[1]
exe = pathlib.Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else root / "nihongo"
result = subprocess.run(
    [exe, root / "tests/array_lifetime.jp"],
    check=True, stdout=subprocess.PIPE, text=True, timeout=60,
)
if result.stdout.splitlines() != ["256000", "abc"]:
    raise SystemExit(f"配列の計算結果が不正です: {result.stdout!r}")

# ru_maxrssはmacOSではバイト、LinuxではKiB。ASanの隔離領域は測定対象外。
peak = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
mib = peak / (1024**2 if sys.platform == "darwin" else 1024)
print(f"配列500回の最大RSS: {mib:.1f} MiB")
if mib > 96:
    raise SystemExit("最大RSSが96 MiBを超えました")
