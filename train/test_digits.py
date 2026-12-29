"""digits.py 가 MNIST 파일과 그림 폴더를 읽고, 그림을 MNIST 모양으로 바꾸는지 본다. 보드가 없어도 된다.

    .venv\\Scripts\\python -B train\\test_digits.py
"""
import gzip, struct, tempfile
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

import digits


def idx(folder, split, x, y=None, dot="-", gz=True):
    def write(name, head, data):
        raw = struct.pack(f">{len(head)}I", *head) + data.tobytes()
        (folder / (name + (".gz" if gz else ""))).write_bytes(gzip.compress(raw) if gz else raw)
    write(f"{split}-images{dot}idx3-ubyte", (0x803, len(x), 28, 28), x)
    if y is not None: write(f"{split}-labels{dot}idx1-ubyte", (0x801, len(y)), y)


def picture(path, paper=255, ink=0, size=(200, 120), at=(20, 30, 30, 90), mode="L"):
    """paper 바탕에 ink 로 세로획 하나"""
    path.parent.mkdir(exist_ok=True)
    im = Image.new(mode, size, paper)
    ImageDraw.Draw(im).rectangle(at, fill=ink)
    im.save(path)


def fails(f, *args):
    try: f(*args)
    except ValueError as e: return str(e)
    raise AssertionError("오류로 끝나지 않음")


def folder(): return Path(tempfile.mkdtemp(dir=root))


with tempfile.TemporaryDirectory() as root:
    rng = np.random.default_rng(0)
    x = rng.integers(0, 256, (30, 28, 28), np.uint8)
    y = (np.arange(30) % 10).astype(np.uint8)

    # MNIST: 압축한 것과 푼 것, 이름에 점을 쓰는 것
    for gz, dot in ((True, "-"), (False, "."), (False, "-")):
        d = folder()
        idx(d, "train", x, y, dot, gz)
        idx(d, "t10k", x[:20], y[:20], dot, gz)
        assert digits.listing(d) == {"t10k": 20, "train": 30}
        s = digits.load(d, "train", 7)
        assert (s.x == x[:7, ..., None]).all() and s.y.tolist() == [0, 1, 2, 3, 4, 5, 6] and len(s.names) == 7
        a, b, c, e, bad = digits.split(d)
        assert (a == x[..., None]).all() and (b == y).all() and len(c) == len(e) == 20 and not bad

    # 정답 파일이 없으면 -1. 학습은 못 한다
    d = folder()
    idx(d, "t10k", x)
    assert (digits.load(d, "t10k").y == -1).all()
    assert "학습" in fails(digits.split, d)

    # 잘린 파일, 장수가 다른 정답
    d = folder()
    idx(d, "t10k", x, y[:5])
    assert "장수" in fails(digits.load, d, "t10k")
    (d / "t10k-images-idx3-ubyte.gz").write_bytes(b"\x1f\x8b broken")
    assert "t10k-images" in fails(digits.listing, d)

    # 흰 종이에 검은 글씨든 검은 바탕에 흰 글씨든 같은 그림이 된다. 획은 20 높이로 가운데에 온다
    d = folder()
    picture(d / "a.png")
    picture(d / "b.PNG", 0, 255)
    picture(d / "c.png", (0, 0, 0, 0), (0, 0, 0, 255), mode="RGBA")      # 투명한 바탕에 검은 글씨
    picture(d / "d.png", (0, 0, 0, 0), (255, 255, 255, 255), mode="RGBA")  # 투명한 바탕에 흰 글씨
    picture(d / "e.jpg", 200, 60)                                        # 회색 종이에 연한 글씨
    s = digits.load(d, "그림")
    assert digits.listing(d) == {"그림": 5} and (s.y == -1).all() and s.names == ["a.png", "b.PNG", "c.png", "d.png", "e.jpg"]
    assert s.x.shape == (5, 28, 28, 1) and s.x.dtype == np.uint8
    for px in s.x[..., 0]:
        ys, xs = np.nonzero(px > 128)
        assert px.max() > 240 and px[0].max() == 0 and (ys.min(), ys.max()) == (4, 23), (ys.min(), ys.max())
        assert abs(xs.mean() - 13.5) <= 1
        assert np.abs(px.astype(int) - s.x[0, ..., 0]).max() < 40

    # 이미 MNIST 모양인 그림은 그대로 둔다
    d = folder()
    digit = np.zeros((28, 28), np.uint8)
    digit[4:20, 8:12] = 200
    Image.fromarray(digit).save(d / "m.png")
    assert (digits.load(d, "그림").x[0, ..., 0] == digit).all()

    # 숫자별 폴더: 숫자를 돌아가며 늘어놓고, 10장에 1장을 시험용으로 뺀다. 깨졌거나 빈 그림은 건너뛴다
    d = folder()
    for n in range(10):
        for i in range(10): picture(d / str(n) / f"{i}.png", at=(20, 30, 30 + n * 5, 90))
    (d / "3" / "0.png").write_bytes(b"not a picture")
    picture(d / "4" / "0.png", 255, 255)
    (d / "4" / "memo.txt").write_text("x")
    assert digits.listing(d) == {"그림": 100}
    s = digits.load(d, "그림", 12)
    assert s.y.tolist() == [0, 1, 2, 5, 6, 7, 8, 9, 0, 1] and s.names[0] == "0/0.png" and s.bad == ["3/0.png", "4/0.png"]
    a, b, c, e, bad = digits.split(d)
    assert len(a) == len(b) == 88 and sorted(e.tolist()) == list(range(10)) and bad == ["3/0.png", "4/0.png"]

    # MNIST 와 그림이 함께 있으면 합친다. 그림이 앞에 온다
    idx(d, "train", x, y)
    idx(d, "t10k", x[:20], y[:20])
    assert digits.listing(d) == {"t10k": 20, "train": 30, "그림": 100}
    a, b, c, e, _ = digits.split(d)
    assert len(a) == 118 and len(c) == 30 and (a[88:, ..., 0] == x).all()

    # 숫자 하나가 빠졌거나 시험용이 없으면 학습하지 않는다
    d = folder()
    for n in range(9): picture(d / str(n) / "0.png")
    assert "9" in fails(digits.split, d)
    picture(d / "9" / "0.png")
    assert "10장" in fails(digits.split, d)
    assert digits.listing(folder()) == {}

print("통과: digits")
