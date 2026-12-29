"""log.py 를 가짜 보드로 돌린다. 보드와 pyserial 이 없어도 된다.

    .venv\\Scripts\\python -B firmware\\test\\test_log.py
"""
import contextlib, io, struct, sys, types
from pathlib import Path


class SerialException(IOError):
    pass


class Board:
    """lines 를 보낸 뒤 끊긴다. lines 가 None 이면 로그를 모르는 앱이다"""
    def __init__(self, lines): self.lines, self.out, self.timeout = lines, io.BytesIO(), 1
    def __enter__(self): return self
    def __exit__(self, *_): pass

    def write(self, data):
        kind, old = data[0], self.lines is None
        assert data == pack(kind)
        if kind == Msg.INFO: value = struct.pack("<BBBHBB", 0, 0, 10, 0, 1, 1)
        else: assert kind == Msg.LOG; value = bytes([St.UNKNOWN if old else St.OK])
        self.out = io.BytesIO(pack(kind | REPLY, value) + (b"" if old or kind == Msg.INFO else b"".join(self.lines)))

    def read(self, n):
        data = self.out.read(n)
        if not data and "--once" not in sys.argv: raise SerialException
        return data


sys.modules.update({"serial": types.SimpleNamespace(SerialException=SerialException), "serial.tools": types.SimpleNamespace(list_ports=None)})
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import log, update  # noqa: E402
from msg import Msg, REPLY, St, pack  # noqa: E402


def line(seq, text): return pack(Msg.LOG_LINE, struct.pack("<HIB", seq, 1234, ord("W")) + text)


def run(*boards, args=()):
    boards, out = list(boards), io.StringIO()
    update.connect, update.wait_new_app = lambda timeout: boards.pop(0), lambda: None
    sys.argv = ["log.py", *args]
    with contextlib.redirect_stdout(out):
        try: log.main()
        except (SystemExit, IndexError) as e: out.write(str(e))  # IndexError: 준비한 보드를 다 썼다
    return out.getvalue()


first = Board([line(65535, "확정 실패: ST_6 ST_99".encode()), line(0, b"a"), line(3, "가".encode()[:2])])
t = run(first, args=["--once"])
assert "[    1.234] W 확정 실패: STALLED ST_99\n[    1.234] W a\n(2줄이 지워졌다)\n[    1.234] W \\xea\\xb0\n" in t and "끊겼" not in t, t
t = run(Board([line(7, b"a")]), Board([line(0, b"b")]))  # 리셋되면 다시 연결한다. 순번이 처음으로 돌아가도 지워진 줄이 아니다
assert t.index(" a\n") < t.index("끊겼습니다") < t.index(" b\n") and "지워졌다" not in t, t
assert "로그를 보내지 않습니다" in run(Board(None))
print("log.py PC 시험 통과")
