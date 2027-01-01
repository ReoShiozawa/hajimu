"""AB/BA regression of the exact native runtime change (not an end-user CAD benchmark)."""
import pathlib,json,tempfile,sys,subprocess,statistics
base,candidate=map(pathlib.Path,sys.argv[1:])
def run(program,binary):
    r=subprocess.run([str(binary),"--profile-json",str(program)],capture_output=True,text=True,timeout=40)
    assert r.returncode==0,(r.stdout,r.stderr)
    p=json.loads(next(x[len("HAJIMU_PROFILE "):] for x in r.stderr.splitlines() if x.startswith("HAJIMU_PROFILE ")))
    return r.stdout,p
workloads = [
    ("tiny", """var a=[[1,2],[3,4]]
var total=0
for i from 1 to 90000:
    var cell=a[0]
    total+=cell[1]
end
print(total)
""", "180000\n"),
    ("large", """var a=[range(0,8192)]
var total=0
for i from 1 to 1000:
    var cell=a[0]
    total+=cell[8191]
end
print(total)
""","8191000\n"),
    ("doc_rows", """var a=[[{"name":"部品", "transform":[1,0,0,0,1,0,2,3,4],"tags":["mesh","layer"]} を j から range(0,128)]]
var total=0
for i from 1 to 1200:
    var cell=a[0]
    total+=len(cell)
end
print(total)
""","153600\n"),
    ("numeric", """var a=[vector(range(0,8192))]
var total=0
for i from 1 to 4096:
    var cell=a[0]
    total+=cell[8191]
end
print(total)
""","33550336\n")
]
# Native source and bytecode both run the same AST execution; measure source, validate bytecode separately.
with tempfile.TemporaryDirectory() as td:
    for name,program,expected in workloads:
        p=pathlib.Path(td)/(name+".jp")
        p.write_text(program)
        result={"base":[],"candidate":[]}
        for i in range(7):
            pair=[("base",base),("candidate",candidate)]
            if i%2:pair.reverse()
            for label,binary in pair:
                out,prof=run(p,binary)
                assert out==expected,(name,binary,out)
                if i:result[label].append([prof['execute_ms'],prof['process_peak_rss_bytes']])
        med={k:statistics.median(x[0] for x in rr) for k,rr in result.items()}
        print(json.dumps({"workload":name,"measurements":result,"median_execute_ms":med,
                        "change_pct":100*(med["candidate"]/med["base"]-1)}),flush=True)
