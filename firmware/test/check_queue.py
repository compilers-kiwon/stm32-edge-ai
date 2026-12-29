"""보드 시험: 그림을 미리 보내고, 도중에 포트를 닫아 본다. 하나라도 어긋나면 종료 코드 1 이다.
보드에는 앱이 확정돼 있어야 하고, train\\out\\ref.npz 가 있어야 한다(train.py).

    python -B firmware\\test\\check_queue.py [자료형, 기본 INT8]
"""
import re
import sys
import time
from pathlib import Path

import numpy as np
import serial

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "train"))
from check_board import answer, collect, is_result, judge, parse, update, wait_ready, OUT, TYPES  # noqa: E402

failed = 0


def report(ok, what):
    global failed
    failed += not ok
    print("통과" if ok else "실패", what, flush=True)


def matches(name, ref, results):
    """결과가 앞에서부터 순서대로 기준값과 같은가"""
    n = len(results)
    digit, _, got = parse(name, results)
    return judge(name, {"y": ref["y"][:n], name: ref[name][:n]}, digit, got)[0]


def main():
    name = sys.argv[1] if len(sys.argv) > 1 else "INT8"
    if name not in TYPES:
        sys.exit(__doc__)
    with np.load(OUT / "ref.npz") as z:
        ref = dict(z)
    x = [px.tobytes() for px in ref["x"][:40]]
    port = update.find() or sys.exit("보드를 찾지 못했습니다.")
    connect = lambda timeout=10: serial.Serial(port, timeout=timeout, write_timeout=10)

    with connect() as s:
        results, retries = [], 0
        for px in x:
            retries += wait_ready(s, name, results)  # 자료형이 다르면 여기서 끝난다
            s.write(px)
        collect(s, 40, results)
        report(retries >= 1 and matches(name, ref, results), f"40장을 쉬지 않고 보냄: 다시 보낸 횟수 {retries}")

        s.write(b"".join(b"D" + px for px in x[:16]))
        time.sleep(3)
        lines = [answer(s) for _ in range(32)]
        results = [line[3:] for line in lines if is_result(line)]
        report(lines.count(f"OK ready {name}") == 16 == len(results) and matches(name, ref, results),
               f"16장을 보내고 3초 뒤에 읽음: 결과 {len(results)}개")

    def reopen(what):
        """바로 다시 연결해 I 를 보냈을 때 첫 줄이 버전인가"""
        with connect(1) as s:
            start = time.time()
            s.write(b"I")
            line = s.readline().decode("ascii", "replace").strip()
            report(re.fullmatch(r"OK \d+\.\d+\.\d+ confirmed", line), f"{what}: {time.time() - start:.2f}초에 '{line}'")

    with connect() as s:
        wait_ready(s, name, [])
        s.write(x[0][:100])
    reopen("그림 100 B 만 보내고 닫음")

    with connect() as s:
        for px in x[:3]:
            wait_ready(s, name, [])
            s.write(px)
    reopen("요청 셋을 보내고 닫음")
    sys.exit(failed > 0)


if __name__ == "__main__":
    main()
