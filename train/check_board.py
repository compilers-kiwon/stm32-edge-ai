"""시험 그림 10,000장을 USB 로 보드에 보내고, 받은 답을 기준값과 대조한다. 보드에 든 앱의 자료형을 적는다.
결과를 기다리지 않고 다음 그림을 보낸다. 보드의 큐가 가득 차면(BUSY) 잠시 쉬었다가 다시 보낸다.

실행: python train\\check_board.py INT16   (pyserial, numpy 필요. 앱은 firmware\\update.py 로 바꾼다)
"""
import struct
import sys
import time

import numpy as np

from check import OUT, ROOT, TYPES, judge

sys.path.insert(0, str(ROOT / "firmware"))
import msg, update  # noqa: E402
from msg import Msg, St  # noqa: E402


def connect(name, timeout=10):
    """보드에 연결해 name 자료형의 앱인지 본다. 옛 앱이나 다른 자료형에는 그림을 보내지 않는다."""
    s = update.connect(timeout)
    now = update.hello(s)
    if now.type != name:
        sys.exit(f"{name} 앱이 아닙니다. 보드: {now}")
    return s


def submit(s, px, results):
    """그림 하나를 보내고 보드가 받을 때까지 되풀이한다. 돌려주는 값은 다시 보낸 횟수다.
    그동안 온 앞 그림들의 결과는 results 에 붙인다."""
    retries, end = 0, time.time() + 2  # 2초면 큐를 여러 번 비울 시간이다
    while True:
        s.write(msg.pack(Msg.IMAGE, px))
        status, _ = msg.reply(s, Msg.IMAGE, results)
        if status != St.BUSY or time.time() >= end:
            msg.check(status)
            return retries
        time.sleep(0.01)  # 추론 한 장이 약 9 ms
        retries += 1


def collect(s, count, results):
    """results 가 count 개가 될 때까지 남은 결과를 받는다."""
    while len(results) < count:
        kind, value = msg.receive(s)
        if kind != Msg.RESULT:
            sys.exit(f"{len(results)}번째 결과 대신 온 것: {kind} {value.hex()}")
        results.append(value)


def parse(name, results):
    """숫자, 사이클 수, 출력 10개"""
    rows = [(*struct.unpack_from("<BI", r), np.frombuffer(r, TYPES[name], 10, 5)) for r in results]
    return tuple(map(np.array, zip(*rows)))


def main():
    if len(sys.argv) != 2 or sys.argv[1] not in TYPES:
        sys.exit(__doc__)
    name = sys.argv[1]
    with np.load(OUT / "ref.npz") as z:
        ref = dict(z)
    x = ref["x"]
    results, retries = [], 0
    start = time.time()
    with connect(name) as s:
        for px in x:
            retries += submit(s, px.tobytes(), results)
        collect(s, len(x), results)
    seconds = time.time() - start
    digit, cycles, got = parse(name, results)
    np.savez(OUT / f"board_{name}.npz", digit=digit, cycles=cycles, out=got)
    ok, msg = judge(name, ref, digit, got)
    print(msg)
    print(f"사이클 평균 {cycles.mean():,.0f}  최소 {cycles.min():,}  최대 {cycles.max():,}  (USB 포함 {seconds:.0f}초)")
    print(f"큐가 가득 차 다시 보낸 횟수 {retries:,}")
    print("통과" if ok else "실패")
    sys.exit(not ok)


if __name__ == "__main__":
    main()
