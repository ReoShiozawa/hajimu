"""配布バイナリから実際のChromeを操作し、DOMの変更まで確認する。"""
import hashlib
import http.server
import json
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request

root = Path(__file__).resolve().parents[1]
packages = json.loads((root / "registry/index.json").read_text())["packages"]
digest = packages["hajimu_browser"]["linux-x64"]
plugin = root / "registry/binaries" / (digest + ".hjp")
if hashlib.sha256(plugin.read_bytes()).hexdigest() != digest:
    raise RuntimeError("ブラウザパッケージのハッシュ不一致")


class Page(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.end_headers()
        self.wfile.write(b"""<title>Bridge</title>
        <form onsubmit="event.preventDefault(); setTimeout(()=>{const o=document.createElement('output');o.textContent=this.elements.q.value;document.body.append(o)},300)">
        <input name="q" value="before"><button id="go">Send</button></form>""")


with tempfile.TemporaryDirectory() as tmp, http.server.HTTPServer(("127.0.0.1", 0), Page) as server:
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    driver = subprocess.Popen(["chromedriver", f"--port={port}"], cwd=tmp)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        for _ in range(100):
            if driver.poll() is not None:
                raise RuntimeError("ChromeDriver起動失敗")
            try:
                with urllib.request.urlopen(f"http://127.0.0.1:{port}/status", timeout=1) as response:
                    if json.load(response)["value"]["ready"]:
                        break
            except OSError:
                pass
            time.sleep(0.1)
        else:
            raise TimeoutError("ChromeDriver起動待ち")
        code = f"""取り込む "{plugin}" として P
変数 session = P["開始"]({port})
表示(P["navigate"](session,"http://127.0.0.1:{server.server_port}/"))
表示(P["題名"](session))
表示(P["現在URL"](session))
表示(P["clear"](session,"input"))
表示(P["入力"](session,"input","はじむ123"))
表示(P["クリック"](session,"#go"))
表示(P["要素待機"](session,"output",5000))
表示(P["text"](session,"output"))
表示(P["終了"](session))
"""
        src = Path(tmp) / "live.jp"
        src.write_text(code, encoding="utf-8")
        result = subprocess.run([Path(sys.argv[1]).resolve(), src], cwd=tmp, timeout=90,
                                check=True, stdout=subprocess.PIPE, encoding="utf-8")
        if result.stdout.splitlines() != ["真","Bridge",f"http://127.0.0.1:{server.server_port}/","真","真","真","真","はじむ123","真"]:
            raise RuntimeError(result.stdout)
        print("PASS: Chrome form submission")
    finally:
        server.shutdown()
        driver.terminate()
        try:
            driver.wait(timeout=5)
        except subprocess.TimeoutExpired:
            driver.kill()
            driver.wait()
