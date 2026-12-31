"""Compare the same generic dense multiply against an independent exact integer oracle.

Usage: python3 benchmarks/dense_oracle.py /path/to/hajimu [/path/to/blas-hajimu ...]
Profiling includes script construction/evaluation/serialization; not just the BLAS kernel.
"""
import json
import pathlib
import statistics
import subprocess
import sys
import tempfile

n = 80
left = [[(i*3+j*7)%17-8 for j in range(n)] for i in range(n)]
right = [[(i*11+j*5)%19-9 for j in range(n)] for i in range(n)]
expected = [[sum(a*b for a,b in zip(row,col)) for col in zip(*right)] for row in left]
with tempfile.TemporaryDirectory() as temp:
    p = pathlib.Path(temp)/"dense.haj"
    p.write_text("var a=matrix("+json.dumps(left,separators=(",",":"))+")\n"+
                 "var b=matrix("+json.dumps(right,separators=(",",":"))+")\n"+
                 "var c=matmul(a,b)\n"+
                 "for trial from 1 to 4:\n    c=matmul(a,b)\nend\n"+
                 "print(json_encode(c))\n",encoding="utf-8")
    for filename in sys.argv[1:]:
        binary = pathlib.Path(filename).resolve()
        elapsed=[]
        for _ in range(3):
            r=subprocess.run([binary,"--profile-json",p],capture_output=True,text=True,timeout=30)
            assert r.returncode==0,(binary,r.stderr)
            assert json.loads(r.stdout)==expected,binary
            report=json.loads(next(s[len("HAJIMU_PROFILE "):] for s in r.stderr.splitlines() if s.startswith("HAJIMU_PROFILE ")))
            elapsed.append(report["execute_ms"])
        print(binary.name, "exact", n*n, "values;", round(statistics.median(elapsed),3), "ms median execution (end-to-end)")
