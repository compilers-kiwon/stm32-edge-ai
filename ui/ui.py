"""손글씨 폴더를 골라 학습하거나, 보드로 판별한 결과를 그림과 함께 보는 화면. 브라우저로 열린다.

    .venv\\Scripts\\python ui\\ui.py        (start.cmd 를 두 번 클릭해도 된다. 끝낼 때는 Ctrl+C)

학습은 train/train.py 를 따로 띄우고, 판별은 train/check_board.py 의 전송 코드를 쓴다.
보드의 로그를 받느라 화면이 떠 있는 동안 포트를 열어 둔다. 화면에서 포트를 놓거나 탭을 닫아야 update.py 같은 다른 도구가 열 수 있다.
"""
import json
import re
import struct
import subprocess
import sys
import threading
import time
import webbrowser
from collections import deque
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import serial

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / "train"), str(ROOT / "firmware")]
import check_board, digits, msg, update  # noqa: E402
from msg import Msg, St  # noqa: E402

PAGE = Path(__file__).with_name("index.html")
MODEL = ROOT / "firmware" / "model.h"
STATE = ROOT / "train" / "out" / "ui_folder.txt"  # 마지막에 고른 폴더
NAMES = {"t10k": "MNIST 시험용", "train": "MNIST 학습용", digits.IMAGES: "그림 파일"}  # 로그에 적을 이름. 화면과 같다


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


class Board:
    """보드의 포트. 열어 둔 채 로그를 받고, 판별할 때는 같은 연결을 빌려준다.
    빌린 쪽에는 시리얼 포트처럼 보인다. read 가 답 사이에 끼어든 로그 줄을 빼낸다."""
    RELEASED, AWAY = "포트를 놓았습니다. 다른 도구를 쓸 수 있습니다.", "화면이 닫혀 포트를 놓았습니다."

    def __init__(self, note):
        self.note = note
        self.lock = threading.Lock()  # 포트를 열고, 닫고, 읽고, 쓰는 것은 한 번에 한 스레드만 한다
        self.s, self.rest = None, b""  # 포트, 아직 읽어 가지 않은 메시지
        self.hold = True  # 아니면 포트를 놓은 것이다. 판별하는 동안만 연다
        self.until = 0.0  # 이때까지는 화면을 보는 탭이 있는 것으로 친다(time.monotonic)
        self.ok, self.text = False, "확인 중"
        self.last, self.expected = b"", None  # 마지막으로 받은 줄, 다음 줄의 순번

    def show(self, ok, text):
        if (ok, text) != (self.ok, self.text):  # 1초마다 다시 해 보므로 달라졌을 때만 적는다
            self.note("PC", "I" if ok or text in (self.RELEASED, self.AWAY) else "W", f"보드 연결: {text} ({self.s.port})" if ok else text)
        self.ok, self.text = ok, text

    def open(self):
        self.s = update.connect()
        app = update.hello(self.s)
        self.show(True, f"{app.type} {app.version}" + (" (멈춘 태스크 있음)" if app.stalled else ""))
        self.s.write(msg.pack(Msg.LOG))
        status, _ = msg.reply(self.s, Msg.LOG)
        if status == St.UNKNOWN:
            return self.note("PC", "W", "지금 앱은 로그를 보내지 않습니다.")
        msg.check(status)
        old, quiet = [], 0
        while quiet < 2:  # 쌓인 줄은 한꺼번에 온다. 0.2초 동안 더 오지 않으면 다 받은 것이다
            while self.s.in_waiting:
                kind, value = msg.receive(self.s)
                if kind == Msg.LOG_LINE: old.append(value)
                quiet = 0
            time.sleep(0.1)
            quiet += 1
        self.expected = None
        new = old[old.index(self.last) + 1 if self.last in old else 0:]  # 리셋되지 않았으면 이미 받은 줄부터 다시 온다
        self.note("PC", "I", f"보드에 남아 있던 로그 {len(old)}줄 중 새 {len(new)}줄을 받았습니다.")
        for value in new:
            self.line(value)

    def close(self, why):
        if self.s: self.s.close()
        self.s, self.rest = None, b""
        self.show(False, why)

    def line(self, value):
        """보드가 보낸 줄을 그대로 적는다: [켜진 뒤 지난 초] 단계 글"""
        seq, ms = struct.unpack_from("<HI", value)
        level, text = (b.decode("utf-8", "backslashreplace") for b in (value[6:7], value[7:]))  # 한글이 잘려 올 수 있다
        if self.expected not in (None, seq):
            self.note("PC", "W", f"보드 로그 {seq - self.expected & 0xFFFF}줄이 지워졌습니다.")
        self.last, self.expected = value, seq + 1 & 0xFFFF
        self.note("보드", level, f"[{ms / 1000:9.3f}] {level} {text}")

    def take(self):
        kind, value = msg.receive(self.s)
        if kind == Msg.LOG_LINE: self.line(value)
        return kind, value

    def read(self, n):
        while n and not self.rest:
            kind, value = self.take()
            if kind is None: break
            if kind != Msg.LOG_LINE: self.rest = msg.pack(kind, value)
        out, self.rest = self.rest[:n], self.rest[n:]
        return out

    def write(self, data): self.s.write(data)

    @contextmanager
    def borrow(self):
        with self.lock:
            try:
                if not self.s: self.open()
                yield self
            except BaseException as e:
                self.close(reason(e))  # 늦게 온 답이 다음 판별에 섞이지 않게 한다. 포트를 닫으면 보드도 남은 일을 버린다
                raise
            finally:
                if not self.hold: self.close(self.RELEASED)

    def step(self):
        """온 로그를 받는다. 연결이 없으면 다시 해 보고, 화면을 보는 탭이 없으면 놓는다."""
        with self.lock:
            try:
                watched = time.monotonic() < self.until
                if self.s and not watched: self.close(self.AWAY)
                if not self.s and self.hold and watched: self.open()
                while self.s and self.s.in_waiting: self.take()
            except (Exception, SystemExit) as e:
                self.close(reason(e))

    def listen(self):
        while True:
            self.step()
            time.sleep(0.2 if self.s else 1)

    def release(self, hold):
        """다른 도구가 열 수 있게 포트를 놓거나(False), 다시 잡는다. 놓을 때는 닫은 뒤에 돌아온다."""
        self.hold = hold
        if not hold:
            with self.lock: self.close(self.RELEASED)


class App:
    def __init__(self, folder):
        self.folder, self.seen = Path(folder), None  # seen: 마지막에 로그로 적은 폴더와 장수
        self.lock = threading.Lock()  # 작업은 한 번에 하나만 시작한다
        self.lines, self.next, self.noting = deque(maxlen=2000), 0, threading.Lock()
        self.board = Board(self.note)
        self.job = dict(id=0, kind="", running=False, done=0, total=0, log=[], error="")
        self.results, self.labels, self.names, self.pixels = [], [], [], b""

    def note(self, source, level, text):
        """로그 한 줄 [순번, 적은 시각(ms), PC 나 보드, 단계(I, W, E), 글]"""
        with self.noting:
            self.lines.append([self.next, round(time.time() * 1000), source, level, text])
            self.next += 1

    def log(self, start=0):
        with self.noting:
            lines = [e for e in self.lines if e[0] >= start]
        return {"lines": lines, "board": {"ok": self.board.ok, "text": self.board.text, "hold": self.board.hold}}

    def port(self, hold):
        if self.job["running"] and self.job["kind"] == "judge":
            raise ValueError("판별이 끝난 뒤에 해 주세요.")
        self.board.release(hold is not False)
        return {}

    def scan(self):
        sets = digits.listing(self.folder)
        text = f"폴더: {self.folder} ({', '.join(f'{NAMES[name]} {n:,}장' for name, n in sets.items()) or '그림 없음'})"
        if text != self.seen: self.note("PC", "I", text)  # 화면을 새로 고칠 때마다 부른다
        self.seen = text
        return {"folder": str(self.folder), "sets": sets, "model": str(MODEL)}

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
            sets = digits.listing(self.folder)
            if name not in sets or type(count) is not int or count < 1:
                raise ValueError("판별할 그림과 장수를 골라 주세요.")
        elif kind != "train":
            raise ValueError("모르는 작업입니다.")
        with self.lock:
            if self.job["running"]:
                raise ValueError("이미 진행 중인 작업이 있습니다.")
            self.results, self.labels, self.names, self.pixels = [], [], [], b""
            self.job = dict(id=self.job["id"] + 1, kind=kind, running=True, done=0, total=0, log=[], error="")
        self.note("PC", "I", f"학습 시작: train.py {self.folder}" if kind == "train" else f"판별 시작: {NAMES[name]} {min(count, sets[name]):,}장")
        work = self.train if kind == "train" else lambda: self.judge(name, count)
        threading.Thread(target=self.run, args=(work,), daemon=True).start()
        return self.status()

    def run(self, work):
        try:
            work()
        except (Exception, SystemExit) as e:
            self.job["error"] = reason(e)
            self.note("PC", "E", f"{'학습' if self.job['kind'] == 'train' else '판별'}을 끝내지 못했습니다: {self.job['error']}")
        finally:
            self.job["running"] = False

    def train(self):
        start = time.monotonic()
        cmd = [sys.executable, "-I", "-X", "utf8", "-u", str(ROOT / "train" / "train.py"), str(self.folder)]
        with subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8", errors="replace") as p:
            for line in p.stdout:
                self.job["log"].append(line.rstrip())
                if line.strip(): self.note("PC", "I", line.rstrip())
                if m := re.match(r"epoch (\d+)/(\d+)", line):
                    self.job.update(done=int(m[1]), total=int(m[2]))
        if p.returncode:
            raise ValueError(next((s for s in reversed(self.job["log"]) if s), "학습이 멈췄습니다."))
        self.note("PC", "I", f"학습 완료: {MODEL} 를 새로 썼습니다. ({time.monotonic() - start:.0f}초)")

    def judge(self, name, count):
        start = time.monotonic()
        s = digits.load(self.folder, name, count)
        self.note("PC", "I", f"그림 {len(s.x):,}장을 읽었습니다. ({time.monotonic() - start:.1f}초)")
        if s.bad:
            self.note("PC", "W", f"읽지 못해 뺀 그림 {len(s.bad)}장: {', '.join(s.bad)}")
        if not len(s.x):
            raise ValueError("읽을 수 있는 그림이 없습니다.")
        self.labels, self.names, self.pixels = s.y.tolist(), s.names, s.x.tobytes()
        self.job["total"] = len(s.x)
        with self.board.borrow() as port:
            self.note("PC", "I", "보드로 보내기 시작")
            start, retries = time.monotonic(), 0
            for i, px in enumerate(s.x, 1):
                retries += check_board.submit(port, px.tobytes(), self.results)
                if i % 100 == 0: self.note("PC", "I", f"{i:,}장 보냄, 결과 {len(self.results):,}개 받음")
            check_board.collect(port, len(s.x), self.results)
            seconds = time.monotonic() - start
        none = self.labels.count(-1)
        right = sum(label == r[0] for label, r in zip(self.labels, self.results))
        self.note("PC", "I", f"판별 완료: 맞음 {right:,}, 틀림 {len(s.x) - none - right:,}" + (f", 정답 없음 {none:,}" if none else ""))
        self.note("PC", "I", f"걸린 시간 {seconds:.1f}초, 한 장에 {seconds / len(s.x) * 1000:.0f} ms, 큐가 가득 차 다시 보낸 횟수 {retries:,}")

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
            if self.path == "/log":
                app.board.until = time.monotonic() + 90  # 브라우저는 가려진 탭의 타이머를 1분에 한 번까지 늦춘다
                return self.reply(200, app.log(max(0, int(args.get("from", 0)))))
            if self.path == "/bye":
                app.board.until = time.monotonic() + 2  # 새로 고침이거나 다른 탭이 있으면 그 안에 /log 가 온다
                return self.reply(200, {})
            if self.path == "/port": return self.reply(200, app.port(args.get("hold")))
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
    app = App(saved if saved and saved.is_dir() else ROOT / "train" / "data")
    server = serve(app)
    threading.Thread(target=app.board.listen, daemon=True).start()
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
