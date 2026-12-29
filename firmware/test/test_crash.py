"""crash.py 가 덤프를 받아 원인과 자리를 바르게 알려 주는지 가짜 보드로 본다. build.py 가 앱을 빌드한 뒤 돌린다.
덤프는 마지막에 빌드한 앱의 ELF 에서 주소를 가져와 만든다. 실제 스택을 거슬러 올라가는 것은 보드에서 본다.

    .venv\\Scripts\\python -B firmware\\test\\test_crash.py
"""
import contextlib, io, re, struct, sys, tempfile, types, zlib
from pathlib import Path

sys.modules.update({"serial": types.SimpleNamespace(), "serial.tools": types.SimpleNamespace(list_ports=None)})
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import build, crash  # noqa: E402
from msg import Msg, REPLY, St, pack  # noqa: E402

elf = max((build.OUT / "elf").glob("*.elf"), key=lambda p: p.stat().st_mtime)
symbols = {n: int(a, 16) for a, n in re.findall(r"^(\w+) \w (\w+)$", build.run("arm-none-eabi-nm", elf), re.M)}
udf = [int(a, 16) for a in re.findall(r"^ (\w+):\s+de01", build.run("arm-none-eabi-objdump", "-d", elf), re.M)]


def dump(pc, cfsr, bfar=0, build_id=elf.stem.split("_")[-1], ram=bytes(range(256)) * 8, psplim=0x20000000):
    head = [0] * 17
    head[13:17] = 0x20000400, symbols["usb_task"] | 1, pc, 0x01000000
    body = struct.pack("<I17I5I4I20sI4I", 0, *head, 0xFFFFFFBC, 0x2009FFF0, 0x20000400, psplim, 0, cfsr, 1 << 30, 0, bfar,
                       bytes.fromhex(build_id), 12345, 0x2009FFF0, 16, 0x20000000, len(ram)) + b"M" * 16 + ram
    return struct.pack("<3I", crash.MAGIC, 12 + len(body), zlib.crc32(body)) + body


class Board:
    """CRASH_READ 만 아는 보드"""
    def __init__(self, data): self.data = data
    def write(self, sent):
        kind, size, arg = struct.unpack("<BHI", sent)
        assert (kind, size) == (Msg.CRASH_READ, 4)
        value = bytes([St.NO_DUMP]) if self.data is None else bytes([St.OK]) + self.data[arg:arg + 240]
        self.out = io.BytesIO(pack(kind | REPLY, value))
    def read(self, n): return self.out.read(n)


def text(data):
    assert crash.fetch(Board(data)) == data
    d = crash.parse(data)
    with tempfile.TemporaryDirectory() as t:
        path = Path(t) / "t.core"
        path.write_bytes(crash.core(d))
        return crash.report(d, path)


assert crash.fetch(Board(None)) is None
broken = bytearray(dump(0, 0))
broken[500] ^= 1
with contextlib.redirect_stderr(io.StringIO()):
    try: crash.fetch(Board(bytes(broken)))
    except SystemExit as e: assert "CRC" in str(e)
    else: raise AssertionError("깨진 덤프를 받아들였다")

t = text(dump(symbols["led_task"], 1 << 9 | 1 << 15, 0xCCCCCCCC))
assert "없는 주소" in t and "0xcccccccc" in t and "#0  led_task" in t and "led.c" in t and "인터럽트 처리 중" not in t, t
hook = next(a for a in udf if symbols["vApplicationMallocFailedHook"] <= a < symbols["vApplicationMallocFailedHook"] + 8)
t = text(dump(hook, 1 << 16))
assert "스스로 멈췄다" in t and "정의되지 않은" not in t and "vApplicationMallocFailedHook" in t and "app_freertos.c" in t, t
# 넘친 스택: psp 가 한계값과 같으면 pc 를 믿지 않고 스택에 남은 복귀 주소를 보인다
ram = struct.pack("<256I", *range(1, 255), symbols["led_task"] + 9, 0xA5A5A5A5) * 2
t = text(dump(0xA5A5A5A4, 1 << 20, psplim=0x20000400, ram=ram))
assert "스택이 넘쳤다" in t and "틀린 값이다" in t and "led_task (" in t and "처리 중" not in t and "#0" not in t, t
t = text(dump(symbols["led_task"], 1 << 20, ram=ram))
assert "스택이 넘쳤다" in t and "틀린 값" not in t and "#0  led_task" in t, t
# 죽기 직전의 로그. 고리의 끝에서 처음으로 넘어가는 줄도 읽는다
def log(text, seq): return pack(Msg.LOG_LINE, struct.pack("<HIB", seq, seq * 1000, ord("I")) + text.encode())
base, room = symbols["log_buf"], 4096
lines = b"".join(log(f"줄 {i}", i) for i in range(30)) + log("업데이트 실패: ST_9", 30)
ring, tail = bytearray(room), room - 100
for i, b in enumerate(lines): ring[(tail + i) % room] = b
ram = bytes(base - 0x20000000) + struct.pack("<3I", tail + len(lines), tail, 31) + ring
t = text(dump(symbols["led_task"], 1 << 9, ram=ram))
assert "[   30.000] I 업데이트 실패: CRC" in t and "줄 11\n" in t and "줄 10\n" not in t, t
t = text(dump(symbols["led_task"], 1 << 9, ram=ram[:-1]))
assert "잘려 볼 수 없다" in t and "줄 11" not in t, t
t = text(dump(symbols["led_task"], 1 << 9, build_id="00" * 20))
assert "ELF 가" in t and f"{symbols['led_task']:08x}" in t, t
print("crash.py PC 시험 통과")
