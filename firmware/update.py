"""USB 로 앱을 업데이트한다. pyserial 이 필요하다(requirements.txt).

    .venv\\Scripts\\python firmware\\update.py                                      지금 앱의 버전 보기
    .venv\\Scripts\\python firmware\\update.py firmware\\out\\app_INT8_signed.bin          보내고, 새 앱을 20초 지켜본 뒤 확정
    .venv\\Scripts\\python firmware\\update.py firmware\\out\\app_INT8_signed.bin --no-confirm   확정하지 않음(60초 뒤 되돌아감)
"""
import struct, sys, time, zlib
from typing import NamedTuple

import serial
from serial.tools import list_ports

import msg
from msg import Msg

VID, PID = 0xCAFE, 0x4001  # User/usb.c 와 같다. 다른 장치의 포트는 열지 않는다
WATCH = 20  # 확정하기 전에 새 앱을 지켜보는 시간(초). 부트로더의 60초(boot.c 의 TRIAL_SECONDS) 안에 확정까지 끝나야 한다
TYPES = {1: "INT8", 2: "INT16", 4: "FLOAT32"}  # 추론 출력 하나의 바이트 수


class Info(NamedTuple):
    version: str
    confirmed: bool
    stalled: bool = False  # 멈춘 태스크가 있다
    type: str = ""         # 추론 자료형. 옛 앱은 알려 주지 않는다
    old: bool = False      # 메시지(TLV)를 모르는 앱이다(0.8.1 까지)

    def __str__(self):
        return " ".join(filter(None, (self.version, self.type, "confirmed" if self.confirmed else "unconfirmed",
                                      "stalled" if self.stalled else "")))


def find():
    ports = [p.device for p in list_ports.comports() if (p.vid, p.pid) == (VID, PID)]
    if len(ports) > 1:
        sys.exit(f"같은 번호의 장치가 여러 개입니다: {ports}. 하나만 꽂아 주세요.")
    return ports[0] if ports else None


def connect(timeout=10):
    port = find()
    if not port:
        sys.exit(f"보드를 찾지 못했습니다(USB {VID:04X}:{PID:04X}).")
    return serial.Serial(port, timeout=timeout, write_timeout=10)


def info(s):
    """지금 앱의 버전과 상태. 답이 없으면 None.
    옛 앱은 INFO 의 바이트를 모두 버리므로, 1초 안에 답이 없으면 옛 명령 I 로 다시 묻는다."""
    timeout, s.timeout = s.timeout, 1
    try:
        s.write(msg.pack(Msg.INFO))
        status, value = msg.reply(s, Msg.INFO)
        if status is not None:
            major, minor, revision, flags, size = struct.unpack_from("<BBHBB", msg.check(status, value))
            return Info(f"{major}.{minor}.{revision}", bool(flags & 1), bool(flags & 2), TYPES.get(size, "?"))
        s.write(b"I")
        words = s.readline().decode("ascii", "replace").split()
        return Info(words[1], words[2] == "confirmed", "stalled" in words, old=True) if words[:1] == ["OK"] else None
    finally:
        s.timeout = timeout


def hello(s):
    """메시지를 아는 앱인지 확인한다. 옛 앱은 그림이나 숫자 속의 글자를 명령으로 읽으므로, 값을 보내기 전에 부른다."""
    now = info(s) or sys.exit("보드: 답이 없습니다")
    if now.old:
        sys.exit(f"지금 앱({now})은 옛 방식으로 통신합니다. update.py 로 새 앱을 넣은 뒤 다시 해 주세요.")
    return now


def old_ask(s, data):
    """옛 앱의 명령. 답은 OK 또는 ERR 로 시작하는 한 줄이다."""
    s.write(data)
    line = s.readline().decode("ascii", "replace").strip()
    if not line.startswith("OK"):
        sys.exit(f"보드: {line or '답이 없습니다'}")


def send(image):
    head = struct.pack("<2I", len(image), zlib.crc32(image))
    parts = [image[i:i + 1024] for i in range(0, len(image), 1024)]
    with connect() as s:
        old = (info(s) or sys.exit("보드: 답이 없습니다")).old
        if old: old_ask(s, b"U" + head)
        else: msg.ask(s, Msg.UPDATE, head)  # 슬롯 1 을 다 지웠다
        start = time.time()
        for part in parts:
            s.write(part if old else msg.pack(Msg.DATA, part))
        if old: old_ask(s, b"")
        else: msg.check(*msg.reply(s, Msg.DATA))
        print(f"{len(image):,} B 전송 {time.time() - start:.1f}초. 보드가 리셋됩니다.")


def confirm():
    with connect() as s:
        now = info(s) or sys.exit("보드: 답이 없습니다")
        if now.old: old_ask(s, b"C")
        else: msg.ask(s, Msg.CONFIRM)
        return info(s)


def wait_new_app():
    """리셋, 서명 검사, 교체가 끝나고 다시 연결될 때까지 기다린다."""
    time.sleep(1)
    end = time.time() + 150  # 새 앱의 USB 가 안 되면 60초 뒤 워치독이 리셋하고 이전 앱이 돌아온다
    while time.time() < end:
        if find():
            try:
                with connect(2) as s:
                    if now := info(s): return now
            except serial.SerialException:
                pass  # 아직 준비 중
        time.sleep(0.3)
    sys.exit("150초 동안 다시 연결되지 않았습니다. USB 케이블을 확인하고, 안 되면 ST-Link 로 상태를 읽어야 합니다.")


def keeps_answering(now):
    """새 앱이 WATCH 초 동안 멈추거나 리셋되지 않고 계속 답하는지 본다."""
    try:
        with connect(2) as s:
            end = time.time() + WATCH
            while time.time() < end:
                if info(s) != now:
                    print("새 앱이 답을 멈췄습니다. 포트를 닫는 데 30초쯤 걸릴 수 있습니다.", flush=True)
                    return False
                time.sleep(0.5)
            return True
    except serial.SerialException:
        return False  # 새 앱이 리셋되어 포트가 사라졌다


def main():
    args = [a for a in sys.argv[1:] if a != "--no-confirm"]
    with connect() as s:
        print("지금 앱:", info(s) or sys.exit("보드: 답이 없습니다"))
    if not args:
        return
    image = open(args[0], "rb").read()
    if len(image) < 32 or struct.unpack_from("<I", image)[0] != 0x96F3B83D:
        sys.exit("서명된 앱 이미지가 아닙니다. build.py 가 만든 app_<자료형>_signed.bin 을 주세요.")
    version = "%d.%d.%d" % struct.unpack_from("<BBH", image, 20)
    print("보낼 앱:", version)
    send(image)
    now = wait_new_app()
    print("지금 앱:", now)
    if now.version != version or now.confirmed:
        sys.exit("새 앱이 남지 않았습니다. 부트로더가 거부했거나, 새 앱이 USB 로 연결되지 않아 이전 앱으로 돌아왔습니다.")
    if "--no-confirm" in sys.argv:
        print("확정하지 않았습니다. 60초 뒤 리셋되어 이전 앱으로 돌아갑니다.")
        return
    print(f"{WATCH}초 동안 지켜본 뒤 확정합니다.", flush=True)
    if not keeps_answering(now):
        sys.exit("새 앱이 멈췄거나 리셋되어 확정하지 않았습니다. 새 앱이 뜬 지 60초 안에 이전 앱으로 돌아갑니다.")
    print("확정했습니다:", confirm())


if __name__ == "__main__":
    main()
