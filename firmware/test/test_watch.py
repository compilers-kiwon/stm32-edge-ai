"""update.py 를 가짜 보드로 끝까지 돌린다. 새 앱을 지켜본 뒤에만 확정하는지, 옛 방식(글자 명령)의 앱과도 오갈 수 있는지 본다.
보드와 pyserial 이 없어도 된다.

    .venv\\Scripts\\python -B firmware\\test\\test_watch.py
"""
import contextlib, io, struct, sys, types, zlib
from pathlib import Path

clock = 0.0


class SerialException(IOError):
    pass


def sleep(s):
    global clock
    clock += s


class Board:
    """두 방식 가운데 하나만 아는 보드. hang, reset 은 새 앱이 멈추거나 리셋되는 때(초)"""
    def __init__(self, old, new_old, hang=None, reset=None, boots=True):
        self.version, self.confirmed, self.old = (0, 6, 0), True, old
        self.new_old, self.hang, self.reset, self.boots = new_old, hang, reset, boots
        self.updated, self.confirms = False, 0
        self.open()

    def open(self): self.rx, self.out = b"", io.BytesIO()
    def broken(self, when): return self.updated and when is not None and clock >= when
    def put(self, data): self.out = io.BytesIO(self.out.read() + data)

    def write(self, data):
        if self.broken(self.reset): raise SerialException
        if self.broken(self.hang): return
        self.rx += data
        while self.rx and (self.old_step() if self.old else self.step()): pass

    def step(self):
        if len(self.rx) < 3: return False
        kind, size = struct.unpack_from("<BH", self.rx)
        if len(self.rx) < 3 + size: return False
        value, self.rx = self.rx[3:3 + size], self.rx[3 + size:]
        ok = pack(kind | REPLY, b"\0")
        if kind == Msg.INFO: self.put(pack(kind | REPLY, struct.pack("<BBBHBB", 0, *self.version, self.confirmed, 1)))
        elif kind == Msg.UPDATE: self.head, self.image = struct.unpack("<2I", value), b""; self.put(ok)
        elif kind == Msg.DATA:
            self.image += value
            assert len(value) == 1024 or len(self.image) == self.head[0]
            if len(self.image) == self.head[0]: self.put(ok); self.install()
        elif kind == Msg.CONFIRM: self.confirms += 1; self.confirmed = True; self.put(ok)
        else: raise AssertionError(kind)
        return True

    def old_step(self):
        """옛 앱은 모르는 바이트를 하나씩 버린다."""
        cmd = self.rx[:1]
        if cmd == b"U":
            if len(self.rx) < 9: return False
            size, _ = self.head = struct.unpack_from("<2I", self.rx, 1)
            if len(self.rx) == 9: self.put(b"OK ready\r\n")
            if len(self.rx) < 9 + size: return False
            self.image, self.rx = self.rx[9:9 + size], self.rx[9 + size:]
            self.put(b"OK\r\n")
            self.install()
            return True
        self.rx = self.rx[1:]
        if cmd == b"I": self.put(b"OK %d.%d.%d %s\r\n" % (*self.version, b"confirmed" if self.confirmed else b"unconfirmed"))
        elif cmd == b"C": self.confirms += 1; self.confirmed = True; self.put(b"OK\r\n")
        else: assert cmd in b"\1\0", cmd  # INFO 의 바이트 말고는 오면 안 된다
        return True

    def install(self):
        assert self.image == IMAGE and self.head == (len(IMAGE), zlib.crc32(IMAGE))
        if self.boots: self.version, self.confirmed, self.old, self.updated = (0, 6, 1), False, self.new_old, True


class Serial:
    def __init__(self, port, timeout, write_timeout): self.timeout = timeout; board.open()
    def __enter__(self): return self
    def __exit__(self, *_): pass
    def write(self, data): board.write(data)

    def got(self, data, whole):
        if not whole: sleep(self.timeout)
        return data

    def read(self, n): data = board.out.read(n); return self.got(data, len(data) == n)
    def readline(self): data = board.out.readline(); return self.got(data, data.endswith(b"\n"))


ports = types.SimpleNamespace(comports=lambda: [types.SimpleNamespace(device="COM1", vid=0xCAFE, pid=0x4001)])
sys.modules.update({"serial": types.SimpleNamespace(Serial=Serial, SerialException=SerialException),
                    "serial.tools": types.SimpleNamespace(list_ports=ports)})
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import update  # noqa: E402
from msg import Msg, REPLY, pack  # noqa: E402

update.time = types.SimpleNamespace(time=lambda: clock, sleep=sleep)
IMAGE = struct.pack("<I16xBBH8x", 0x96F3B83D, 0, 6, 1) + b"IUCDXEP" * 500  # 옛 앱이 명령으로 읽는 글자를 넣는다
path = Path(__file__).with_name("test_watch.bin")


def confirmed(old=False, new_old=False, **broken):
    """새 앱을 확정했는가. 60초 전에 끝났는지도 본다."""
    global clock, board
    clock, board = 0.0, Board(old, new_old, **broken)
    sys.argv = ["update.py", str(path)]
    with contextlib.redirect_stdout(io.StringIO()):
        try: update.main()
        except SystemExit: assert board.confirms == 0
        else: assert board.confirms == 1 and board.confirmed
    assert clock < 58
    return board.confirms == 1


path.write_bytes(IMAGE)
try:
    for old in False, True:
        for new_old in False, True:
            assert confirmed(old, new_old)
            assert not confirmed(old, new_old, hang=12)
            assert not confirmed(old, new_old, reset=12)
            assert not confirmed(old, new_old, boots=False)  # 부트로더가 거부해 앱이 그대로다
finally:
    path.unlink()

# 옛 앱에는 값을 보내지 않는다
clock, board = 0.0, Board(True, True)
try: update.hello(update.connect())
except SystemExit as e: assert "옛 방식" in str(e)
else: raise AssertionError("옛 앱을 받아들였다")
print("통과: 계속 답하는 앱만 확정했다. 옛 방식의 앱과도 오갔다")
