"""check_board.py 의 wait_ready 가 답을 순서대로 모으고, ERR busy 면 기다렸다 다시 보내는지 가짜 포트로 본다.
보드와 pyserial 이 없어도 된다.

    .venv\\Scripts\\python -B train\\test_wait_ready.py
"""
import itertools, sys, types

clock = 0.0  # 가짜 시각(초)


def sleep(s):
    global clock
    clock += s


sys.modules.update({"serial": types.SimpleNamespace(), "serial.tools": types.SimpleNamespace(list_ports=None)})
import check_board  # noqa: E402

check_board.time = types.SimpleNamespace(time=lambda: clock, sleep=sleep)


class Port:
    def __init__(self, *lines):
        self.lines, self.sent = iter(lines), []

    def write(self, data): self.sent.append(data)
    def readline(self): return next(self.lines, "").encode() + b"\r\n"


def fails(*lines):
    try: check_board.wait_ready(Port(*lines), "INT8", [])
    except SystemExit as e: return str(e)
    raise AssertionError("오류로 끝나지 않음")


# 다시 보낼 때마다 10 ms 쉰다
port, results = Port("ERR busy", "ERR busy", "ERR busy", "OK ready INT8"), []
assert check_board.wait_ready(port, "INT8", results) == 3
assert port.sent == [b"D"] * 4 and results == [] and abs(clock - 0.03) < 1e-9

# 기다리는 동안 온 결과는 순서대로 모으고, 결과가 왔다고 D 를 다시 보내지는 않는다
port, results = Port("OK 7 100 0a", "ERR busy", "OK 1 200 0b", "OK ready INT8"), ["3 50 0c"]
assert check_board.wait_ready(port, "INT8", results) == 1
assert port.sent == [b"D"] * 2 and results == ["3 50 0c", "7 100 0a", "1 200 0b"]

# 2초 동안 계속 ERR busy 면 숫자 인식 태스크가 멈춘 것이다
clock = 100.0
assert "ERR busy" in fails(*itertools.repeat("ERR busy", 1000)) and 102 <= clock < 102.1

# 다른 자료형, 다른 오류, 답 없음
assert "INT16" in fails("OK ready INT16")
assert "ERR timeout" in fails("ERR timeout")
assert "답이 없습니다" in fails()

print("통과: wait_ready")
