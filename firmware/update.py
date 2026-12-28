"""USB 로 앱을 업데이트한다. pyserial 이 필요하다(requirements.txt).

    .venv\\Scripts\\python firmware\\update.py                                      지금 앱의 버전 보기
    .venv\\Scripts\\python firmware\\update.py firmware\\out\\app_INT8_signed.bin          보내고, 새 앱이 뜨면 확정
    .venv\\Scripts\\python firmware\\update.py firmware\\out\\app_INT8_signed.bin --no-confirm   확정하지 않음(60초 뒤 되돌아감)
"""
import struct, sys, time, zlib

import serial
from serial.tools import list_ports

VID, PID = 0xCAFE, 0x4001  # User/usb.c 와 같다. 다른 장치의 포트는 열지 않는다


def find():
    ports = [p.device for p in list_ports.comports() if (p.vid, p.pid) == (VID, PID)]
    if len(ports) > 1:
        sys.exit(f"같은 번호의 장치가 여러 개입니다: {ports}. 하나만 꽂아 주세요.")
    return ports[0] if ports else None


def reply(s):
    line = s.readline().decode("ascii", "replace").strip()
    if not line.startswith("OK"):
        sys.exit(f"보드: {line or '답이 없습니다'}")
    return line[2:].strip()


def ask(cmd):
    port = find()
    if not port:
        sys.exit(f"보드를 찾지 못했습니다(USB {VID:04X}:{PID:04X}).")
    with serial.Serial(port, timeout=10, write_timeout=10) as s:
        s.write(cmd)
        return reply(s)


def send(image):
    with serial.Serial(find(), timeout=10, write_timeout=10) as s:
        s.write(b"U" + struct.pack("<2I", len(image), zlib.crc32(image)))
        reply(s)  # 슬롯 1 을 다 지웠다
        start = time.time()
        for i in range(0, len(image), 4096):
            s.write(image[i:i + 4096])
        reply(s)
        print(f"{len(image):,} B 전송 {time.time() - start:.1f}초. 보드가 리셋됩니다.")


def wait_new_app():
    """리셋, 서명 검사, 교체가 끝나고 다시 연결될 때까지 기다린다."""
    time.sleep(1)
    end = time.time() + 150  # 새 앱의 USB 가 안 되면 60초 뒤 워치독이 리셋하고 이전 앱이 돌아온다
    while time.time() < end:
        if port := find():
            try:
                with serial.Serial(port, timeout=2, write_timeout=2) as s:
                    s.write(b"I")
                    return reply(s)
            except serial.SerialException:
                pass  # 아직 준비 중
        time.sleep(0.3)
    sys.exit("150초 동안 다시 연결되지 않았습니다. USB 케이블을 확인하고, 안 되면 ST-Link 로 상태를 읽어야 합니다.")


def main():
    args = [a for a in sys.argv[1:] if a != "--no-confirm"]
    print("지금 앱:", ask(b"I"))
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
    if now != f"{version} unconfirmed":
        sys.exit("새 앱이 남지 않았습니다. 부트로더가 거부했거나, 새 앱이 USB 로 연결되지 않아 이전 앱으로 돌아왔습니다.")
    if "--no-confirm" in sys.argv:
        print("확정하지 않았습니다. 60초 뒤 리셋되어 이전 앱으로 돌아갑니다.")
        return
    ask(b"C")
    print("확정했습니다:", ask(b"I"))


if __name__ == "__main__":
    main()
