"""firmware/nn.c 와 앱의 추론 명령(infer.c)을 세 옵션으로 PC 에서 빌드해, 시험 그림 10,000장을
명령으로 보내고 받은 답을 기준값과 대조한다.

실행: .venv\\Scripts\\python -I train\\check.py   (먼저 train.py 를 돌려야 한다. gcc 필요)
"""
import ctypes
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "train" / "out"
FW = ROOT / "firmware"
TYPES = {"FLOAT32": np.float32, "INT8": np.int8, "INT16": np.int16}


def gcc(dll, *types):
    return subprocess.run(
        ["gcc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-Wdouble-promotion", "-shared",
         *[f"-D{t}" for t in types], "-o", str(dll), f"-I{FW}",
         str(FW / "nn.c"), str(FW / "app/User/infer.c"), str(FW / "test/host_infer.c")],
        capture_output=True, text=True, encoding="utf-8", errors="replace")


def check(name, ref):
    dll = OUT / f"nn_{name}.dll"
    r = gcc(dll, name)
    if r.returncode:
        return False, f"{name}: 빌드 실패\n{r.stderr}"
    run = ctypes.CDLL(str(dll)).host_infer
    run.argtypes, run.restype = [ctypes.c_void_p, ctypes.c_uint32], ctypes.c_char_p
    x = np.ascontiguousarray(ref["x"])
    ready = f"OK ready {name}|"
    if run(x[0].ctypes.data, 783).decode() != ready + "ERR timeout|":
        return False, f"{name}: 모자란 그림을 거부하지 않음"
    digit, got = np.zeros(len(x), int), np.zeros((len(x), 10), TYPES[name])
    for i in range(len(x)):
        answer = run(x[i].ctypes.data, 784).decode()
        ok, digit[i], cycles, raw = answer.removeprefix(ready).rstrip("|").split(" ")
        if not answer.startswith(ready) or ok != "OK" or cycles != "1000":
            return False, f"{name}: 답의 형식이 다름: {answer}"
        got[i] = np.frombuffer(bytes.fromhex(raw), TYPES[name])

    return judge(name, ref, digit, got)


def judge(name, ref, digit, got):
    """받은 숫자와 출력을 기준값과 비교한다. 보드 대조(check_board.py)도 쓴다."""
    y, want = ref["y"], ref[name]
    diff = np.abs(got.astype(np.float64) - want)
    tol = 1e-3 if name == "FLOAT32" else 0
    bad_out, bad_digit = int((diff > tol).sum()), int((digit != want.argmax(1)).sum())
    return not (bad_out or bad_digit), (
        f"{name:8s} 정답률 {(digit == y).mean() * 100:.2f} %  "
        f"출력 불일치 {bad_out}/{want.size} (허용 {tol}, 최대 차이 {diff.max():.2g})  숫자 불일치 {bad_digit}/{len(y)}")


def main():
    with np.load(OUT / "ref.npz") as z:
        ref = dict(z)
    with ThreadPoolExecutor() as ex:
        results = list(ex.map(lambda n: check(n, ref), TYPES))
        guards = list(ex.map(lambda t: gcc(OUT / "guard.dll", *t), [(), ("INT8", "INT16")]))
    for _, msg in results:
        print(msg)
    guard_ok = all(g.returncode and "#error" in g.stderr for g in guards)
    print("옵션이 없거나 둘이면 빌드가 멈춤:", "확인" if guard_ok else "실패")
    ok = guard_ok and all(r[0] for r in results)
    print("통과" if ok else "실패")
    sys.exit(not ok)


if __name__ == "__main__":
    main()
