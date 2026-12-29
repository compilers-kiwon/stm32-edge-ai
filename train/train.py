"""float 모델을 한 번 학습하고 INT8/INT16 으로 바꿔 firmware/model.h 와 대조용 기준값을 만든다.

실행: .venv\\Scripts\\python -I train\\train.py [손글씨 폴더]   (없으면 train\\data. 폴더에 둘 것은 digits.py 에 있다)
"""
import sys
import time
from pathlib import Path

import numpy as np
import torch
from torch import nn

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "train"))
import digits  # noqa: E402

DATA = ROOT / "train" / "data"
OUT = ROOT / "train" / "out"
EPOCHS = 8


class Net(nn.Module):
    def __init__(self):
        super().__init__()
        self.c1 = nn.Conv2d(1, 8, 3, padding=1)
        self.c2 = nn.Conv2d(8, 16, 3, padding=1)
        self.fc = nn.Linear(7 * 7 * 16, 10)

    def forward(self, x):  # x: N,1,28,28
        x = torch.max_pool2d(torch.relu(self.c1(x)), 2)
        x = torch.max_pool2d(torch.relu(self.c2(x)), 2)
        return self.fc(x.permute(0, 2, 3, 1).flatten(1))  # C 코드와 같은 HWC 순서로 편다


def train(x, y):
    torch.manual_seed(0)
    x = torch.from_numpy(x.transpose(0, 3, 1, 2).astype(np.float32) / 255)
    y = torch.from_numpy(y.astype(np.int64))
    net, bs = Net(), 128
    opt = torch.optim.Adam(net.parameters())
    steps = EPOCHS * -(-len(x) // bs)
    sched = torch.optim.lr_scheduler.OneCycleLR(opt, 0.01, total_steps=steps)
    for ep in range(EPOCHS):
        t, total = time.time(), 0.0
        for i in torch.randperm(len(x)).split(bs):
            loss = nn.functional.cross_entropy(net(x[i]), y[i])
            opt.zero_grad()
            loss.backward()
            opt.step()
            sched.step()
            total += loss.item() * len(i)
        print(f"epoch {ep + 1}/{EPOCHS}  loss {total / len(x):.4f}  {time.time() - t:.1f}s", flush=True)
    return net


# --- numpy 기준 계산. C 코드와 따로 짠 것이라 서로를 검산한다. ---

def conv(x, w, b):  # x: N,H,W,I  w: O,3,3,I
    _, h, wd, _ = x.shape
    p = np.pad(x, ((0, 0), (1, 1), (1, 1), (0, 0)))
    return b + sum(p[:, i:i + h, j:j + wd] @ w[:, i, j].T for i in range(3) for j in range(3))


def pool(x):
    n, h, w, c = x.shape
    return x.reshape(n, h // 2, 2, w // 2, 2, c).max((2, 4))


def forward(px, m):
    """px: uint8 N,28,28,1 → (출력 10개, 층별 출력)"""
    a1 = np.maximum(m["scale"](conv(m["input"](px), m["w1"], m["b1"]), 0), 0)
    a2 = np.maximum(m["scale"](conv(pool(a1), m["w2"], m["b2"]), 1), 0)
    out = m["scale"](pool(a2).reshape(len(px), -1) @ m["w3"].T + m["b3"], 2)
    return out, (a1, a2, out)


def make_float(net):
    s = {k: v.detach().numpy() for k, v in net.state_dict().items()}
    return dict(
        w1=s["c1.weight"].transpose(0, 2, 3, 1), b1=s["c1.bias"],
        w2=s["c2.weight"].transpose(0, 2, 3, 1), b2=s["c2.bias"],
        w3=s["fc.weight"], b3=s["fc.bias"],
        input=lambda px: px.astype(np.float32) / np.float32(255), scale=lambda acc, _: acc)


def quantize(f, act_max, bits):
    """act_max: 층별 출력의 최대 절댓값(학습 그림으로 잰 값)"""
    qmax = 2 ** (bits - 1) - 1
    pre = -1 if bits == 8 else 7  # 픽셀 >> 1, 픽셀 << 7
    s_in = 1 / (255 * 2.0 ** pre)
    m, q = {}, []
    for n in (1, 2, 3):
        w, b = f[f"w{n}"].astype(np.float64), f[f"b{n}"].astype(np.float64)
        wmax = np.abs(w).reshape(len(w), -1).max(1)
        if n == 3:
            wmax = np.full_like(wmax, wmax.max())  # FC 는 층 하나에 스케일 하나
        s_w = wmax / qmax
        s_out = act_max[n - 1] / qmax
        if bits == 16:  # 2의 거듭제곱으로 올려 시프트만으로 변환한다
            s_w = 2.0 ** np.ceil(np.log2(s_w))
            s_out = s_in * 2.0 ** np.ceil(np.log2(s_out / s_in))
        m[f"w{n}"] = np.rint(w / s_w.reshape(-1, *[1] * (w.ndim - 1))).astype(np.int64)
        m[f"b{n}"] = np.rint(b / (s_in * s_w)).astype(np.int64)
        assert np.abs(m[f"w{n}"]).max() <= qmax
        frac, exp = np.frexp(s_in * s_w / s_out)  # 비율 = frac * 2^exp, frac 는 [0.5, 1)
        if bits == 8:
            mult = np.rint(frac * 2 ** 31).astype(np.int64)
            over = mult == 2 ** 31
            mult, shift = np.where(over, 2 ** 30, mult), exp + over
            assert np.abs(m[f"b{n}"]).max() < 2 ** 31 and (shift <= 0).all()
        else:
            assert (frac == 0.5).all()
            mult, shift = None, 1 - exp
            assert (shift >= 1).all()
        q.append((mult, shift.astype(np.int64)))
        s_in = s_out

    def scale(acc, i):
        mult, shift = q[i]
        if bits == 8:
            r = ((acc * mult >> (30 - shift)) + 1) >> 1
        else:
            r = (acc + (1 << (shift - 1))) >> shift
        return np.clip(r, -qmax - 1, qmax)

    def to_input(px):
        px = px.astype(np.int64)
        return px >> 1 if bits == 8 else px << 7

    return dict(m, q=q, input=to_input, scale=scale)


# --- model.h ---

def c_array(ctype, name, v, fmt):
    v = [fmt(x) for x in np.asarray(v).ravel()]
    rows = "\n".join("    " + ", ".join(v[i:i + 12]) + "," for i in range(0, len(v), 12))
    return f"static const {ctype} {name}[{len(v)}] = {{\n{rows}\n}};\n"


def header(models):
    s = "/* train/train.py 가 만든 파일. 손으로 고치지 않는다. */\n"
    for i, (name, m) in enumerate(models.items()):
        s += f"\n#{'el' if i else ''}if defined({name})\n\n"
        fmt = (lambda x: f"{x:.8e}f") if name == "FLOAT32" else str
        for n in (1, 2, 3):
            s += c_array("nn_t", f"W{n}", m[f"w{n}"], fmt)
            s += c_array("acc_t", f"B{n}", m[f"b{n}"], fmt)
            if name == "FLOAT32":
                s += f"#define Q{n} (0)\n"
                continue
            mult, shift = m["q"][n - 1]
            if n == 3:
                mult, shift = (None if mult is None else mult[:1]), shift[:1]
            pairs = [f"{{{x}}}" for x in shift] if mult is None else [f"{{{a}, {x}}}" for a, x in zip(mult, shift)]
            s += f"static const quant_t Q{n}[{len(pairs)}] = {{{', '.join(pairs)}}};\n"
    return s + "\n#endif\n"


def main():
    OUT.mkdir(exist_ok=True)
    try:
        x, y, tx, ty, bad = digits.split(sys.argv[1] if len(sys.argv) > 1 else DATA)
    except (ValueError, OSError) as e:
        sys.exit(str(e))
    print(f"학습용 {len(x):,}장, 시험용 {len(tx):,}장", flush=True)
    if bad:
        print(f"읽지 못해 뺀 그림 {len(bad)}장: {', '.join(bad[:10])}", flush=True)
    net = train(x, y)

    f = make_float(net)
    acts = [forward(x[i:i + 1000], f)[1] for i in range(0, min(len(x), 5000), 1000)]  # 시험 그림은 쓰지 않는다
    act_max = [max(float(np.abs(a[n]).max()) for a in acts) for n in range(3)]
    models = {"FLOAT32": f, "INT8": quantize(f, act_max, 8), "INT16": quantize(f, act_max, 16)}

    refs = {}
    for name, m in models.items():
        o = np.concatenate([forward(tx[i:i + 500], m)[0] for i in range(0, len(tx), 500)])
        refs[name] = o.astype(np.float32 if name == "FLOAT32" else np.int32)
        print(f"{name:8s} 정답률 {(o.argmax(1) == ty).mean() * 100:.2f} %")

    with torch.no_grad():  # numpy 쪽 층 순서·축이 맞는지 PyTorch 와 견준다
        t = net(torch.from_numpy(tx.transpose(0, 3, 1, 2).astype(np.float32) / 255)).numpy()
    print(f"PyTorch 와 numpy float 의 최대 차이 {np.abs(t - refs['FLOAT32']).max():.2e}")
    assert np.abs(t - refs["FLOAT32"]).max() < 1e-3

    (ROOT / "firmware" / "model.h").write_text(header(models), encoding="utf-8", newline="\n")
    np.savez_compressed(OUT / "ref.npz", x=tx, y=ty, **refs)


if __name__ == "__main__":
    main()
