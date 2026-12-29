"""손글씨 폴더를 골라 학습하거나, 보드로 판별한 결과를 그림과 함께 보는 화면. 브라우저로 열린다.

    .venv\\Scripts\\python ui\\ui.py        (start.cmd 를 두 번 클릭해도 된다. 끝낼 때는 Ctrl+C)

학습은 train/train.py 를 따로 띄우고, 판별은 train/check_board.py 의 전송 코드를 쓴다.
"""
import json
import re
import subprocess
import sys
import threading
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import serial

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / "train"), str(ROOT / "firmware")]
import check_board, digits, update  # noqa: E402

PAGE = Path(__file__).with_name("index.html")
MODEL = ROOT / "firmware" / "model.h"
STATE = ROOT / "train" / "out" / "ui_folder.txt"  # 마지막에 고른 폴더


def pick(start):
    """폴더 고르는 창. tkinter 는 주 스레드에서만 안전해서 따로 띄운 프로세스에서 부른다."""
    import tkinter
    from tkinter import filedialog
    window = tkinter.Tk()
    window.withdraw()
    window.attributes("-topmost", True)
    print(filedialog.askdirectory(title="손글씨 폴더 선택", initialdir=start, mustexist=True, parent=window), end="")


def reason(e):
    """도구들은 오류를 sys.exit 로 알린다. 화면에 보일 글로 바꾼다."""
    if isinstance(e, serial.SerialException):
        return f"보드와 통신하지 못했습니다. 다른 프로그램이 포트를 쓰고 있거나 케이블이 빠졌을 수 있습니다. ({e})"
    return str(e) or type(e).__name__


class App:
    def __init__(self, folder):
        self.folder = Path(folder)
        self.lock = threading.Lock()  # 작업을 시작하는 것과 보드에 버전을 묻는 것이 겹치지 않게 한다
        self.board = {"ok": False, "text": ""}
        self.job = dict(id=0, kind="", running=False, done=0, total=0, log=[], error="")
        self.results, self.labels, self.names, self.pixels = [], [], [], b""

    def scan(self):
        with self.lock:
            if not self.job["running"]:  # 판별하는 동안에는 포트가 열려 있다
                try:
                    with update.connect(2) as s:
                        now = update.hello(s)
                    self.board = {"ok": True, "text": f"{now.type} {now.version}" + (" (멈춘 태스크 있음)" if now.stalled else "")}
                except (SystemExit, OSError) as e:  # SerialException 도 OSError 다
                    self.board = {"ok": False, "text": reason(e)}
        return {"folder": str(self.folder), "sets": digits.listing(self.folder), "board": self.board, "model": str(MODEL)}

    def choose(self):
        if self.job["running"]:
            raise ValueError("작업이 끝난 뒤에 폴더를 바꿔 주세요.")
        chosen = subprocess.run([sys.executable, "-X", "utf8", __file__, "--pick", str(self.folder)],
                                stdout=subprocess.PIPE, encoding="utf-8", check=True).stdout
        if chosen:
            digits.listing(chosen)  # 읽을 수 없는 파일이 있으면 폴더를 바꾸지 않는다
            self.folder = Path(chosen)
            STATE.parent.mkdir(parents=True, exist_ok=True)
            STATE.write_text(str(self.folder), encoding="utf-8")
        return self.scan()

    def start(self, kind, name=None, count=None):
        if kind == "judge":
            if name not in digits.listing(self.folder) or type(count) is not int or count < 1:
                raise ValueError("판별할 그림과 장수를 골라 주세요.")
        elif kind != "train":
            raise ValueError("모르는 작업입니다.")
        with self.lock:
            if self.job["running"]:
                raise ValueError("이미 진행 중인 작업이 있습니다.")
            self.results, self.labels, self.names, self.pixels = [], [], [], b""
            self.job = dict(id=self.job["id"] + 1, kind=kind, running=True, done=0, total=0, log=[], error="")
        work = self.train if kind == "train" else lambda: self.judge(name, count)
        threading.Thread(target=self.run, args=(work,), daemon=True).start()
        return self.status()

    def run(self, work):
        try:
            work()
        except (Exception, SystemExit) as e:
            self.job["error"] = reason(e)
        finally:
            self.job["running"] = False

    def train(self):
        cmd = [sys.executable, "-I", "-X", "utf8", "-u", str(ROOT / "train" / "train.py"), str(self.folder)]
        with subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8", errors="replace") as p:
            for line in p.stdout:
                self.job["log"].append(line.rstrip())
                if m := re.match(r"epoch (\d+)/(\d+)", line):
                    self.job.update(done=int(m[1]), total=int(m[2]))
        if p.returncode:
            raise ValueError(next((s for s in reversed(self.job["log"]) if s), "학습이 멈췄습니다."))

    def judge(self, name, count):
        s = digits.load(self.folder, name, count)
        if s.bad:
            self.job["log"].append(f"읽지 못해 뺀 그림 {len(s.bad)}장: {', '.join(s.bad)}")
        if not len(s.x):
            raise ValueError("읽을 수 있는 그림이 없습니다.")
        self.labels, self.names, self.pixels = s.y.tolist(), s.names, s.x.tobytes()
        self.job["total"] = len(s.x)
        with update.connect() as port:
            update.hello(port)
            for px in s.x:
                check_board.submit(port, px.tobytes(), self.results)
            check_board.collect(port, len(s.x), self.results)

    def status(self, start=0):
        """작업의 상태와, start 번째부터의 결과 [이름, 정답, 보드의 답]"""
        job = dict(self.job)  # 끝났다는 표시를 먼저 읽어야 마지막 결과를 빠뜨리지 않는다
        got = self.results[start:]
        if job["kind"] == "judge":
            job["done"] = start + len(got)
        items = [[self.names[i], self.labels[i], r[0]] for i, r in enumerate(got, start)]
        return {**job, "items": items}


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_): pass

    def reply(self, code, data, mime="application/json"):
        if not isinstance(data, bytes):
            data = json.dumps(data).encode()
        self.send_response(code)
        for name, value in (("Content-Type", mime + "; charset=utf-8"), ("Content-Length", str(len(data))),
                            ("Cache-Control", "no-store"), ("X-Content-Type-Options", "nosniff"),
                            ("Content-Security-Policy", "default-src 'none'; connect-src 'self'; img-src data:; "
                             "script-src 'unsafe-inline'; style-src 'unsafe-inline'; frame-ancestors 'none'")):
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(data)

    def local(self):
        """이름을 127.0.0.1 로 돌려놓은 다른 사이트를 막는다."""
        return self.headers.get("Host") == f"127.0.0.1:{self.server.server_port}"

    def do_GET(self):
        ok = self.local() and self.path == "/"
        self.reply(200 if ok else 404, PAGE.read_bytes() if ok else b"", "text/html")

    def do_POST(self):
        # 다른 사이트의 페이지는 이 머리말을 붙일 수 없다(브라우저가 먼저 허락을 묻고, 이 서버는 답하지 않는다)
        body = self.rfile.read(min(int(self.headers.get("Content-Length") or 0), 65536))
        if not self.local() or self.headers.get("X-UI") != "1":
            return self.reply(403, {"error": "허용하지 않는 요청입니다."})
        app = self.server.app
        try:
            args = json.loads(body)
            if self.path == "/pixels": return self.reply(200, app.pixels, "application/octet-stream")
            if self.path == "/scan": return self.reply(200, app.scan())
            if self.path == "/choose": return self.reply(200, app.choose())
            if self.path == "/start": return self.reply(200, app.start(args.get("kind"), args.get("set"), args.get("count")))
            if self.path == "/status": return self.reply(200, app.status(max(0, int(args.get("from", 0)))))
            self.reply(404, {"error": "없는 요청입니다."})
        except (ValueError, TypeError, AttributeError, OSError, subprocess.SubprocessError) as e:
            self.reply(400, {"error": reason(e)})


def serve(app):
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    server.app = app
    return server


def main():
    if sys.argv[1:2] == ["--pick"]:
        return pick(sys.argv[2])
    saved = Path(STATE.read_text(encoding="utf-8")) if STATE.is_file() else None
    server = serve(App(saved if saved and saved.is_dir() else ROOT / "train" / "data"))
    url = f"http://127.0.0.1:{server.server_port}/"
    print(f"손글씨 학습·판별: {url}\n쓰는 동안 이 창을 켜 두세요. 끝낼 때는 Ctrl+C 를 누릅니다.", flush=True)
    if "--no-open" not in sys.argv:
        webbrowser.open(url)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
