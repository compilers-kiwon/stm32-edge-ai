"""손글씨 폴더를 읽는다. 학습(train.py)과 화면(ui/ui.py)이 쓴다. 폴더에는 아래 둘 중 하나나 둘 다 있으면 된다.

  MNIST 파일  train-images-idx3-ubyte, train-labels-idx1-ubyte, t10k-... (.gz 도 된다)
  그림        0 ~ 9 폴더에 든 PNG, JPG, BMP. 폴더에 바로 든 그림은 정답이 없어 판별에만 쓴다

그림은 모두 28x28, 0~255, 검은 바탕에 흰 글씨로 바꾼다(firmware/nn.h 의 입력). 정답이 없으면 -1 이다.
"""
import gzip
import zlib
from pathlib import Path
from typing import NamedTuple

import numpy as np
from PIL import Image, ImageOps

IMAGES = "그림"
SUFFIXES = {".png", ".jpg", ".jpeg", ".bmp"}
HOLDOUT = 10  # 그림은 숫자마다 이만큼에 1장을 시험용으로 뺀다


class Set(NamedTuple):
    x: np.ndarray  # uint8 N,28,28,1
    y: np.ndarray  # int64 N
    names: list    # 화면에 보일 이름
    bad: list      # 읽지 못한 그림


def idx_file(folder, split, kind):
    names = [f"{split}-{kind.replace('-', dot, 1)}{gz}" for dot in ("-", ".") for gz in ("", ".gz")]
    return next((folder / n for n in names if (folder / n).is_file()), None)


def read_idx(path, dims, size=-1):
    """머리말(장수, 높이, 폭)과 값. size 를 주면 그만큼만 읽는다."""
    try:
        with (gzip.open if path.suffix == ".gz" else open)(path, "rb") as f:
            head = np.frombuffer(f.read(4 + 4 * dims), ">u4").tolist()
            data = np.frombuffer(f.read(size), np.uint8)
    except (OSError, EOFError, zlib.error, ValueError) as e:
        raise ValueError(f"{path.name}: 읽지 못했습니다({e})") from e
    if len(head) != 1 + dims or head[0] != 0x800 + dims or head[2:] != [28, 28][:dims - 1]:
        raise ValueError(f"{path.name}: 28x28 MNIST 파일이 아닙니다")
    if size < 0 and len(data) != np.prod(head[1:]):
        raise ValueError(f"{path.name}: 파일이 잘렸습니다")
    return head[1], data


def load_idx(folder, split, limit=None):
    path, labels = idx_file(folder, split, "images-idx3-ubyte"), idx_file(folder, split, "labels-idx1-ubyte")
    count, x = read_idx(path, 3)
    y = np.full(count, -1)
    if labels:
        n, y = read_idx(labels, 1)
        if n != count:
            raise ValueError(f"{path.name} 와 {labels.name} 의 장수가 다릅니다({count}, {n})")
    x, y = x.reshape(-1, 28, 28, 1)[:limit], y[:limit].astype(np.int64)
    return Set(x, y, [f"{i + 1}번" for i in range(len(x))], [])


def image_files(folder):
    """(숫자 안의 순번, 정답, 경로). 숫자를 돌아가며 늘어놓아, 앞에서부터 잘라 써도 한 숫자로 몰리지 않는다."""
    files = []
    for label, d in [*((n, folder / str(n)) for n in range(10)), (-1, folder)]:
        if d.is_dir():
            found = sorted(p for p in d.iterdir() if p.suffix.lower() in SUFFIXES and p.is_file())
            files += [(i, label, p) for i, p in enumerate(found)]
    return sorted(files, key=lambda f: (f[1] < 0, f[0], f[1]))


def to_mnist(im):
    """MNIST 를 만든 규칙대로 바꾼다: 글씨만 잘라 20x20 안에 맞추고, 무게중심을 28x28 의 가운데에 놓는다.
    ponytail: 바탕 밝기를 하나로 본다. 그림자가 지거나 얼룩이 있는 사진은 글씨를 잘못 자른다. 필요하면 구역별 문턱값으로 바꾼다."""
    im = ImageOps.exif_transpose(im)
    if im.has_transparency_data:
        im = im.convert("RGBA")
        for back in ("white", "black"):  # 흰 글씨는 흰 바탕에 놓으면 사라진다
            flat = Image.alpha_composite(Image.new("RGBA", im.size, back), im).convert("L")
            if np.ptp(np.asarray(flat)): break
        im = flat
    a = np.asarray(im.convert("L")).astype(np.float32)
    paper = np.median(np.concatenate([a[0], a[-1], a[:, 0], a[:, -1]]))
    ink = a - paper
    light = ink.max() > -ink.min()  # 바탕보다 밝은 글씨
    if light and paper < 32 and a.shape == (28, 28):
        return a.astype(np.uint8)  # 이미 MNIST 모양이다
    ink = ink if light else -ink
    if ink.max() < 30:
        raise ValueError("글씨가 없다")
    ink = np.where(ink < 0.2 * ink.max(), 0, ink)
    ys, xs = np.nonzero(ink)
    ink = ink[ys.min():ys.max() + 1, xs.min():xs.max() + 1]
    h, w = (max(1, round(n * 20 / max(ink.shape))) for n in ink.shape)
    ink = np.asarray(Image.fromarray(ink).resize((w, h), Image.Resampling.BOX if max(ink.shape) > 20 else Image.Resampling.BILINEAR))
    ink = np.clip(ink * (255 / ink.max()), 0, 255)
    top, left = (int(np.clip(round(13.5 - (ink.sum(1 - k) @ np.arange(n)) / ink.sum()), 0, 28 - n)) for k, n in enumerate((h, w)))
    out = np.zeros((28, 28), np.uint8)
    out[top:top + h, left:left + w] = ink
    return out


def load_images(folder, files):
    x, y, names, bad = [], [], [], []
    for _, label, path in files:
        name = path.relative_to(folder).as_posix()
        try:
            with Image.open(path, formats=("PNG", "JPEG", "BMP")) as im:
                x.append(to_mnist(im))
        except (OSError, ValueError, SyntaxError, Image.DecompressionBombError):
            bad.append(name)
            continue
        y.append(label)
        names.append(name)
    return Set(np.array(x, np.uint8).reshape(-1, 28, 28, 1), np.array(y, np.int64), names, bad)


def listing(folder):
    """있는 묶음과 장수. 그림은 열어 보지 않고 센다."""
    folder = Path(folder)
    sets = {s: read_idx(p, 3, 0)[0] for s in ("t10k", "train") if (p := idx_file(folder, s, "images-idx3-ubyte"))}
    if n := len(image_files(folder)):
        sets[IMAGES] = n
    return sets


def load(folder, name, limit=None):
    """묶음 하나. limit 를 주면 앞에서부터 그만큼만 읽는다."""
    folder = Path(folder)
    return load_images(folder, image_files(folder)[:limit]) if name == IMAGES else load_idx(folder, name, limit)


def split(folder):
    """학습용 x, y 와 시험용 x, y, 읽지 못한 그림. MNIST 와 그림이 함께 있으면 합친다."""
    folder, has = Path(folder), listing(folder)
    files = [f for f in image_files(folder) if f[1] >= 0]
    parts = {"train": [load_images(folder, [f for f in files if f[0] % HOLDOUT != HOLDOUT - 1])],
             "t10k": [load_images(folder, [f for f in files if f[0] % HOLDOUT == HOLDOUT - 1])]}
    for s in parts:
        if s in has and (part := load_idx(folder, s)).y.min(initial=0) >= 0:  # 정답 파일이 없으면 쓰지 않는다
            parts[s].append(part)
    (x, y), (tx, ty) = ((np.concatenate([p.x for p in ps]), np.concatenate([p.y for p in ps])) for ps in parts.values())
    if missing := sorted(set(range(10)) - set(y.tolist())):
        raise ValueError(f"학습할 그림이 없는 숫자가 있습니다: {', '.join(map(str, missing))}")
    if not len(tx):
        raise ValueError(f"시험용 그림이 없습니다. MNIST 의 t10k 파일을 넣거나, 숫자마다 그림을 {HOLDOUT}장 이상 넣어 주세요.")
    return x, y, tx, ty, [b for ps in parts.values() for p in ps for b in p.bad]
