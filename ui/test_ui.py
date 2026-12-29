"""화면 서버(ui.py)를 가짜 보드로 돌려 본다: 판별, 도중에 끊긴 보드, 보드 없음, 보드 로그, 포트 놓기, 탭 닫기, 학습할 수 없는 폴더,
다른 사이트의 요청.
보드가 없어도 된다.

    .venv\\Scripts\\python -B ui\\test_ui.py
"""
import http.client, io, json, struct, sys, tempfile, threading, time
from pathlib import Path

import numpy as np
from PIL import Image

import ui
from msg import Msg, REPLY, pack


class Board:
    """그림의 첫 픽셀을 숫자로 답한다. life 장을 넘기면 답을 멈춘다. lines 는 요청하면 보낼 로그이고, None 이면 로그를 모르는 앱이다."""
    def __init__(self, life, lines=()): self.life, self.lines, self.out, self.closed, self.timeout, self.port = life, lines, io.BytesIO(), False, 1, "COM9"
    def read(self, n): return self.out.read(n)
    def close(self): self.closed = True

    @property
    def in_waiting(self):
        if self.closed: raise ui.serial.SerialException("뽑힘")
        return len(self.out.getvalue()) - self.out.tell()

    def send(self, data): self.out = io.BytesIO(self.out.read() + data)

    def write(self, data):
        kind, value = data[0], data[3:]
        if kind == Msg.INFO: self.send(pack(Msg.INFO | REPLY, struct.pack("<BBBHBB", 0, 0, 10, 0, 1, 1)))
        elif kind == Msg.LOG: self.send(pack(Msg.LOG | REPLY, bytes([self.lines is None])) + b"".join(self.lines or ()))
        elif self.life > 0:
            self.life -= 1
            result = pack(Msg.RESULT, struct.pack("<BI10b", value[0], 1000, *range(10)))
            log = b"" if self.lines is None else line(500 - self.life, 9000, "판별 중")  # 답 사이에 로그가 끼어든다
            self.send(pack(Msg.IMAGE | REPLY, b"\0") + log + result)


def line(seq, ms, text, level="I"): return pack(Msg.LOG_LINE, struct.pack("<HIB", seq, ms, ord(level)) + text.encode())


def call(path, body=None, method="POST", raw=False, **headers):
    c = http.client.HTTPConnection("127.0.0.1", server.server_port)
    c.request(method, path, json.dumps(body or {}), {"X-UI": "1", **headers})
    r = c.getresponse()
    data = r.read()
    return (r.status, data) if raw else (r.status, json.loads(data))


def run(**body):
    code, answer = call("/start", body)
    assert code == 200, answer
    while (job := call("/status")[1])["running"]: time.sleep(0.02)
    return job


def plug(life, lines=()):
    """꽂혀 있던 보드를 뽑고 새 보드를 꽂는다."""
    if app.board.s: app.board.s.close()
    app.board.step()
    board = Board(life, lines)
    ui.update.connect = lambda *_: board
    return board


def unplugged(*_): sys.exit("보드를 찾지 못했습니다(USB CAFE:4001).")


def logs(source, start=0):
    """[단계, 글]"""
    return [e[3:] for e in call("/log", {"from": start})[1]["lines"] if e[2] == source]


with tempfile.TemporaryDirectory() as tmp:
    ui.STATE = Path(tmp) / "state.txt"
    folder = Path(tmp) / "글씨"
    for i in range(12):  # 첫 픽셀이 보드의 답이다. 0~8 폴더는 맞고, 마지막 셋은 정답이 없다
        d = folder / str(i) if i < 9 else folder
        d.mkdir(parents=True, exist_ok=True)
        px = np.zeros((28, 28), np.uint8)
        px[10:20, 10:20], px[0, 0] = 255, i % 9
        Image.fromarray(px).save(d / f"{i:02}.png")
    Image.fromarray(px).save(folder / "4" / "05.png")  # 정답은 4, 보드의 답은 2
    app = ui.App(folder)
    server = ui.serve(app)
    threading.Thread(target=server.serve_forever, daemon=True).start()

    ui.update.connect = unplugged
    code, seen = call("/scan")
    assert code == 200 and seen["sets"] == {"그림": 13} and seen["folder"] == str(folder)
    call("/scan")
    assert [e[2:] for e in app.lines] == [["PC", "I", f"폴더: {folder} (그림 파일 13장)"]], app.lines  # 새로 고쳐도 한 번만 적는다
    plug(99)
    app.board.step()
    assert app.board.s is None  # 화면을 연 탭이 없으면 포트를 잡지 않는다
    call("/log")
    app.board.step()
    assert call("/log")[1]["board"] == {"ok": True, "text": "INT8 0.10.0", "hold": True}, call("/log")[1]

    # 판별: 이름, 정답(-1 은 없음), 보드의 답
    job = run(kind="judge", set="그림", count=100)
    assert job["error"] == "" and job["done"] == job["total"] == 13
    assert job["items"][:2] == [["0/00.png", 0, 0], ["1/01.png", 1, 1]]
    assert job["items"][9:] == [["4/05.png", 4, 2], ["09.png", -1, 0], ["10.png", -1, 1], ["11.png", -1, 2]]
    assert call("/status", {"from": 11})[1]["items"] == job["items"][11:]
    code, pixels = call("/pixels", raw=True)
    assert code == 200 and len(pixels) == 13 * 784 and pixels[784] == 1 and pixels[10 * 28 + 10] == 255
    flow = [e[1] for e in logs("PC")]
    for text in ("보드 연결: INT8 0.10.0 (COM9)", "보드에 남아 있던 로그 0줄 중 새 0줄을 받았습니다.", "판별 시작: 그림 파일 13장", "그림 13장을 읽었습니다",
                 "보드로 보내기 시작", "판별 완료: 맞음 9, 틀림 1, 정답 없음 3", "걸린 시간"):
        while flow and not flow[0].startswith(text): flow.pop(0)  # 이 순서대로 나온다
        assert flow, (text, logs("PC"))
    assert run(kind="judge", set="그림", count=2)["total"] == 2
    assert sum(e[1] == "[    9.000] I 판별 중" for e in logs("보드")) == 15  # 답 사이에 끼어든 줄이 모두 로그로 갔다

    # 도중에 답이 끊기면 이유를 보이고 그때까지의 결과는 남긴다
    plug(5)
    job = run(kind="judge", set="그림", count=100)
    assert "답이 없습니다" in job["error"] and len(job["items"]) == job["done"] == 5
    assert app.board.s is None  # 늦게 온 답이 다음 판별에 섞이지 않게 포트를 닫았다

    # 보드 없음. 1초마다 다시 해 봐도 같은 이유는 한 번만 적는다
    ui.update.connect = unplugged
    start = app.next
    for _ in range(3): app.board.step()
    assert call("/log")[1]["board"]["ok"] is False and len(logs("PC", start)) == 1, logs("PC", start)
    assert "찾지 못했습니다" in run(kind="judge", set="그림", count=100)["error"]

    # 연결하면 쌓인 줄부터 보드가 보낸 그대로 나온다. 순번이 건너뛰면 PC 가 지워진 줄 수를 적는다
    boot, lost, opened = line(0, 1000, "시작"), line(3, 61000, "확정 실패: ST_6", "E"), line(4, 121000, "열었다")
    start = app.next
    board = plug(99, [boot, lost, opened])
    app.board.step()
    got = logs("보드", start)
    assert got == [["I", "[    1.000] I 시작"], ["E", "[   61.000] E 확정 실패: ST_6"], ["I", "[  121.000] I 열었다"]], got
    assert logs("PC", start)[-1] == ["W", "보드 로그 2줄이 지워졌습니다."]

    # 연결된 뒤에 온 줄은 바로 보인다. 다시 연결하면 이미 받은 줄은 빼고, 리셋된 보드의 줄은 모두 더한다
    start = app.next
    late, again = line(5, 130000, "멈춤", "E"), line(6, 140000, "다시 열었다")
    board.send(late)
    app.board.step()
    assert logs("보드", start) == [["E", "[  130.000] E 멈춤"]]
    plug(99, [boot, lost, opened, late, again])
    app.board.step()
    assert [e[1][14:] for e in logs("보드", start)] == ["멈춤", "다시 열었다"]
    plug(99, [boot, line(1, 1500, "열었다")])
    app.board.step()
    assert [e[1][14:] for e in logs("보드", start)] == ["멈춤", "다시 열었다", "시작", "열었다"]

    # 포트 놓기: 답이 왔을 때 이미 닫혀 있고, 판별하는 동안만 연다. 판별 중에는 놓지 않는다
    board = app.board.s
    assert call("/port", {"hold": False})[0] == 200 and board.closed and call("/log")[1]["board"]["hold"] is False
    app.board.step()
    assert app.board.s is None
    board = plug(99)
    assert run(kind="judge", set="그림", count=2)["error"] == "" and board.closed and app.board.s is None
    app.job["running"] = True
    assert call("/port", {"hold": True})[0] == 400
    app.job["running"] = False
    plug(99)
    call("/port", {"hold": True})
    app.board.step()
    assert call("/log")[1]["board"]["ok"] is True

    # 탭 닫기: 다른 탭이 2초 안에 로그를 받아 가면 그대로 두고, 아니면 놓는다. 다시 열면 연결한다
    board = app.board.s
    assert call("/bye")[0] == 200
    app.board.step()
    assert not board.closed
    call("/log")
    assert app.board.until > time.monotonic() + 60
    call("/bye")
    assert app.board.until < time.monotonic() + 3
    app.board.until = 0
    app.board.step()
    assert board.closed and app.board.s is None and app.board.hold
    plug(99)
    call("/log")
    app.board.step()
    assert call("/log")[1]["board"]["ok"] is True

    # 로그를 모르는 앱도 판별은 된다
    plug(99, None)
    start = app.next
    assert run(kind="judge", set="그림", count=2)["error"] == "" and any("로그를 보내지 않습니다" in e[1] for e in logs("PC", start)), logs("PC", start)

    # 숫자 9 가 없는 폴더로는 학습하지 않고, model.h 도 그대로다
    before, start = ui.MODEL.read_bytes(), app.next
    job = run(kind="train")
    assert logs("PC", start)[0] == ["I", f"학습 시작: train.py {folder}"]
    assert "학습할 그림이 없는 숫자" in job["error"] and "9" in job["error"], job
    assert ui.MODEL.read_bytes() == before and logs("PC")[-1][0] == "E"

    # 잘못된 요청
    for body in ({"kind": "x"}, {"kind": "judge", "set": "없음", "count": 1}, {"kind": "judge", "set": "그림", "count": 0},
                 {"kind": "judge", "set": "그림", "count": "1"}):
        assert call("/start", body)[0] == 400, body
    app.job["running"] = True
    assert "진행" in call("/start", {"kind": "train"})[1]["error"]
    app.job["running"] = False

    # 다른 사이트에서 온 요청
    assert call("/scan", Host="evil.example")[0] == 403
    assert call("/scan", **{"X-UI": ""})[0] == 403
    code, page = call("/", method="GET", raw=True)
    assert code == 200 and "손글씨" in page.decode()
    assert call("/../README.md", method="GET", raw=True)[0] == 404
    server.shutdown()

print("통과: ui")
