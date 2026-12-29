"""화면 서버(ui.py)를 가짜 보드로 돌려 본다: 판별, 도중에 끊긴 보드, 보드 없음, 학습할 수 없는 폴더, 다른 사이트의 요청.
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
    """그림의 첫 픽셀을 숫자로 답한다. life 장을 넘기면 답을 멈춘다."""
    def __init__(self, life): self.life, self.out, self.timeout = life, io.BytesIO(), 1
    def __enter__(self): return self
    def __exit__(self, *_): pass
    def read(self, n): return self.out.read(n)

    def write(self, data):
        kind, value = data[0], data[3:]
        if kind == Msg.INFO: answer = pack(Msg.INFO | REPLY, struct.pack("<BBBHBB", 0, 0, 10, 0, 1, 1))
        elif self.life <= 0: return
        else:
            self.life -= 1
            answer = pack(Msg.IMAGE | REPLY, b"\0") + pack(Msg.RESULT, struct.pack("<BI10b", value[0], 1000, *range(10)))
        self.out = io.BytesIO(self.out.read() + answer)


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


def plug(life): ui.update.connect = lambda *_: Board(life)
def unplugged(*_): sys.exit("보드를 찾지 못했습니다(USB CAFE:4001).")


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

    plug(99)
    code, seen = call("/scan")
    assert code == 200 and seen["sets"] == {"그림": 13} and seen["folder"] == str(folder)
    assert seen["board"] == {"ok": True, "text": "INT8 0.10.0"}, seen

    # 판별: 이름, 정답(-1 은 없음), 보드의 답
    job = run(kind="judge", set="그림", count=100)
    assert job["error"] == "" and job["done"] == job["total"] == 13
    assert job["items"][:2] == [["0/00.png", 0, 0], ["1/01.png", 1, 1]]
    assert job["items"][9:] == [["4/05.png", 4, 2], ["09.png", -1, 0], ["10.png", -1, 1], ["11.png", -1, 2]]
    assert call("/status", {"from": 11})[1]["items"] == job["items"][11:]
    code, pixels = call("/pixels", raw=True)
    assert code == 200 and len(pixels) == 13 * 784 and pixels[784] == 1 and pixels[10 * 28 + 10] == 255
    assert run(kind="judge", set="그림", count=2)["total"] == 2

    # 도중에 답이 끊기면 이유를 보이고 그때까지의 결과는 남긴다
    plug(5)
    job = run(kind="judge", set="그림", count=100)
    assert "답이 없습니다" in job["error"] and len(job["items"]) == job["done"] == 5

    # 보드 없음
    ui.update.connect = unplugged
    assert call("/scan")[1]["board"]["ok"] is False
    assert "찾지 못했습니다" in run(kind="judge", set="그림", count=100)["error"]

    # 숫자 9 가 없는 폴더로는 학습하지 않고, model.h 도 그대로다
    before = ui.MODEL.read_bytes()
    job = run(kind="train")
    assert "학습할 그림이 없는 숫자" in job["error"] and "9" in job["error"], job
    assert ui.MODEL.read_bytes() == before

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
