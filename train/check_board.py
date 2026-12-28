"""시험 그림 10,000장을 USB 로 보드에 보내고, 받은 답을 기준값과 대조한다. 보드에 든 앱의 자료형을 적는다.

실행: python train\\check_board.py INT16   (pyserial, numpy 필요. 앱은 firmware\\update.py 로 바꾼다)
"""
import sys
import time

import numpy as np
import serial

from check import OUT, ROOT, TYPES, judge

sys.path.insert(0, str(ROOT / "firmware"))
import update  # noqa: E402


def main():
    if len(sys.argv) != 2 or sys.argv[1] not in TYPES:
        sys.exit(__doc__)
    name = sys.argv[1]
    with np.load(OUT / "ref.npz") as z:
        ref = dict(z)
    x = ref["x"]
    digit, cycles, got = np.zeros(len(x), int), np.zeros(len(x), int), np.zeros((len(x), 10), TYPES[name])
    port = update.find() or sys.exit("보드를 찾지 못했습니다.")
    start = time.time()
    with serial.Serial(port, timeout=10, write_timeout=10) as s:
        for i in range(len(x)):
            s.write(b"D")
            ready = update.reply(s)
            if ready != f"ready {name}":  # 옛 앱이나 다른 자료형에는 그림을 보내지 않는다
                sys.exit(f"{i}번째: {name} 앱이 아닙니다 ({ready})")
            s.write(x[i].tobytes())
            d, c, raw = update.reply(s).split(" ")
            digit[i], cycles[i], got[i] = int(d), int(c), np.frombuffer(bytes.fromhex(raw), TYPES[name])
    seconds = time.time() - start
    np.savez(OUT / f"board_{name}.npz", digit=digit, cycles=cycles, out=got)
    ok, msg = judge(name, ref, digit, got)
    print(msg)
    print(f"사이클 평균 {cycles.mean():,.0f}  최소 {cycles.min():,}  최대 {cycles.max():,}  (USB 포함 {seconds:.0f}초)")
    print("통과" if ok else "실패")
    sys.exit(not ok)


if __name__ == "__main__":
    main()
