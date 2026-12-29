"""보드 시험: 그림을 미리 보내고, 도중에 포트를 닫아 본다. 하나라도 어긋나면 종료 코드 1 이다.
보드에는 앱이 확정돼 있어야 하고, train\\out\\ref.npz 가 있어야 한다(train.py).

    python -B firmware\\test\\check_queue.py [자료형, 기본 INT8]
"""
import sys
import time
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "train"))
from check_board import collect, connect, judge, msg, parse, submit, update, Msg, St, OUT, TYPES  # noqa: E402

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

    with connect(name) as s:  # 자료형이 다르면 여기서 끝난다
        results, retries = [], 0
        for px in x:
            retries += submit(s, px, results)
        collect(s, 40, results)
        report(retries >= 1 and matches(name, ref, results), f"40장을 쉬지 않고 보냄: 다시 보낸 횟수 {retries}")

        s.write(b"".join(msg.pack(Msg.IMAGE, px) for px in x[:16]))
        time.sleep(3)
        got = [msg.receive(s) for _ in range(32)]
        results = [value for kind, value in got if kind == Msg.RESULT]
        report(got.count((Msg.IMAGE | msg.REPLY, bytes([St.OK]))) == 16 == len(results) and matches(name, ref, results),
               f"16장을 보내고 3초 뒤에 읽음: 결과 {len(results)}개")

    def reopen(what):
        """바로 다시 연결해 INFO 를 보냈을 때 첫 메시지가 그 답인가"""
        with update.connect(1) as s:
            start = time.time()
            s.write(msg.pack(Msg.INFO))
            kind, value = msg.receive(s)
            report(kind == Msg.INFO | msg.REPLY and value[0] == St.OK, f"{what}: {time.time() - start:.2f}초에 {kind} {value.hex()}")

    with connect(name) as s:
        s.write(msg.pack(Msg.IMAGE, x[0])[:100])
    reopen("그림 100 B 만 보내고 닫음")

    with connect(name) as s:
        for px in x[:3]:
            submit(s, px, [])
    reopen("요청 셋을 보내고 닫음")
    sys.exit(failed > 0)


if __name__ == "__main__":
    main()
