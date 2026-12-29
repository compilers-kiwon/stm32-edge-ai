"""update.py 가 새 앱을 지켜본 뒤에만 확정하는지 가짜 보드로 본다. 보드와 pyserial 이 없어도 된다.

    .venv\\Scripts\\python -B firmware\\test\\test_watch.py
"""
import contextlib, io, struct, sys, types
from pathlib import Path

NEW = "OK 0.6.1 unconfirmed"
clock, sent = 0.0, []  # 가짜 시각(초), 보드가 받은 명령
hang = reset = None    # 새 앱이 멈추는 때, 리셋되는 때


class SerialException(IOError):
    pass


class Serial:
    def __init__(self, port, timeout, write_timeout):
        self.timeout = timeout

    def __enter__(self): return self
    def __exit__(self, *_): pass

    def write(self, data):
        if reset is not None and clock >= reset: raise SerialException
        self.cmd = data
        if hang is None or clock < hang: sent.append(data)

    def readline(self):
        if hang is not None and clock >= hang:
            sleep(self.timeout)
            return b""
        return (b"OK" if self.cmd == b"C" else NEW.encode()) + b"\r\n"


def sleep(s):
    global clock
    clock += s


ports = types.SimpleNamespace(comports=lambda: [types.SimpleNamespace(device="COM1", vid=0xCAFE, pid=0x4001)])
sys.modules.update({"serial": types.SimpleNamespace(Serial=Serial, SerialException=SerialException),
                    "serial.tools": types.SimpleNamespace(list_ports=ports)})
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import update  # noqa: E402

update.time = types.SimpleNamespace(time=lambda: clock, sleep=sleep)
update.send = lambda image: None
image = Path(__file__).with_name("test_watch.bin")


def confirmed(**when):
    """새 앱이 when 처럼 고장 날 때 확정 명령을 보냈는가. 60초 전에 끝났는지도 본다."""
    global clock, hang, reset
    clock, hang, reset = 0.0, when.get("hang"), when.get("reset")
    sent.clear()
    sys.argv = ["update.py", str(image)]
    with contextlib.redirect_stdout(io.StringIO()):
        try: update.main()
        except SystemExit: assert b"C" not in sent
    assert clock < 55
    return b"C" in sent


image.write_bytes(struct.pack("<I16xBBH8x", 0x96F3B83D, 0, 6, 1))
try:
    assert confirmed()
    assert not confirmed(hang=12)
    assert not confirmed(reset=12)
finally:
    image.unlink()
print("통과: 계속 답하는 앱만 확정했다")
