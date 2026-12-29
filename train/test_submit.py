"""check_board.py 의 submit 이 답을 순서대로 모으고, 보드가 바쁘면 기다렸다 같은 그림을 다시 보내는지 가짜 포트로 본다.
보드와 pyserial 이 없어도 된다.

    .venv\\Scripts\\python -B train\\test_submit.py
"""
import io, itertools, sys, types

clock = 0.0  # 가짜 시각(초)


def sleep(s):
    global clock
    clock += s


sys.modules.update({"serial": types.SimpleNamespace(), "serial.tools": types.SimpleNamespace(list_ports=None)})
import check_board  # noqa: E402
from msg import Msg, REPLY, St, pack  # noqa: E402

check_board.time = types.SimpleNamespace(time=lambda: clock, sleep=sleep)
PX = bytes(784)


def status(st): return pack(Msg.IMAGE | REPLY, bytes([st]))
def result(value): return pack(Msg.RESULT, value)


class Port:
    def __init__(self, *messages):
        self.out, self.sent = io.BytesIO(b"".join(messages)), []

    def write(self, data): self.sent.append(data)
    def read(self, n): return self.out.read(n)


def fails(*messages):
    try: check_board.submit(Port(*messages), PX, [])
    except SystemExit as e: return str(e)
    raise AssertionError("오류로 끝나지 않음")


# 다시 보낼 때마다 10 ms 쉰다
port, results = Port(*[status(St.BUSY)] * 3, status(St.OK)), []
assert check_board.submit(port, PX, results) == 3
assert port.sent == [pack(Msg.IMAGE, PX)] * 4 and results == [] and abs(clock - 0.03) < 1e-9

# 기다리는 동안 온 결과는 순서대로 모으고, 결과가 왔다고 그림을 다시 보내지는 않는다
port, results = Port(result(b"b"), status(St.BUSY), result(b"c"), status(St.OK)), [b"a"]
assert check_board.submit(port, PX, results) == 1
assert len(port.sent) == 2 and results == [b"a", b"b", b"c"]

# 2초 동안 계속 바쁘면 숫자 인식 태스크가 멈춘 것이다
clock = 100.0
assert "BUSY" in fails(*itertools.repeat(status(St.BUSY), 1000)) and 102 <= clock < 102.1

# 다른 오류, 답 없음, 오다가 끊긴 답
assert "TIMEOUT" in fails(status(St.TIMEOUT))
assert "답이 없습니다" in fails()
assert "답이 없습니다" in fails(status(St.OK)[:3])

print("통과: submit")
