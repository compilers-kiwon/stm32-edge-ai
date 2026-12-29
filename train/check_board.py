"""시험 그림 10,000장을 USB 로 보드에 보내고, 받은 답을 기준값과 대조한다. 보드에 든 앱의 자료형을 적는다.
결과를 기다리지 않고 다음 그림을 보낸다. 보드의 큐가 가득 차면(ERR busy) 잠시 쉬었다가 다시 보낸다.

실행: python train\\check_board.py INT16   (pyserial, numpy 필요. 앱은 firmware\\update.py 로 바꾼다)
"""
import re
import sys
import time

import numpy as np
import serial

from check import OUT, ROOT, TYPES, judge

sys.path.insert(0, str(ROOT / "firmware"))
import update  # noqa: E402


def answer(s):
    line = s.readline().decode("ascii", "replace").strip()
    return line or sys.exit("보드: 답이 없습니다")


def is_result(line):
    return re.match(r"OK \d+ \d+ [0-9a-f]+$", line)


def wait_ready(s, name, results):
    """D 를 보내고, 보드가 그림을 받겠다고 할 때까지 기다린다. 돌려주는 값은 다시 보낸 횟수다.
    그동안 온 앞 그림들의 결과는 "OK " 를 떼고 results 에 붙인다."""
    retries, end = 0, time.time() + 2
    s.write(b"D")
    while (line := answer(s)) != f"OK ready {name}":  # 옛 앱이나 다른 자료형에는 그림을 보내지 않는다
        if is_result(line):
            results.append(line[3:])
        elif line == "ERR busy" and time.time() < end:  # 2초면 큐를 여러 번 비울 시간이다
            time.sleep(0.01)  # 추론 한 장이 약 9 ms
            retries += 1
            s.write(b"D")
        else:
            sys.exit(f"{name} 앱이 그림을 받지 않습니다. 보드: {line}")
    return retries


def collect(s, count, results):
    """results 가 count 개가 될 때까지 남은 결과를 받는다."""
    while len(results) < count:
        line = answer(s)
        if not is_result(line):
            sys.exit(f"{len(results)}번째 결과 대신 온 답: {line}")
        results.append(line[3:])


def parse(name, results):
    """숫자, 사이클 수, 출력 10개"""
    rows = [r.split(" ") for r in results]
    return (np.array([int(d) for d, _, _ in rows]), np.array([int(c) for _, c, _ in rows]),
            np.array([np.frombuffer(bytes.fromhex(raw), TYPES[name]) for _, _, raw in rows]))


def main():
    if len(sys.argv) != 2 or sys.argv[1] not in TYPES:
        sys.exit(__doc__)
    name = sys.argv[1]
    with np.load(OUT / "ref.npz") as z:
        ref = dict(z)
    x = ref["x"]
    results, retries = [], 0
    port = update.find() or sys.exit("보드를 찾지 못했습니다.")
    start = time.time()
    with serial.Serial(port, timeout=10, write_timeout=10) as s:
        for px in x:
            retries += wait_ready(s, name, results)
            s.write(px.tobytes())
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
