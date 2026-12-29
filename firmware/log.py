"""보드의 로그를 보여 준다. 남아 있는 줄부터 생기는 대로 찍는다. Ctrl+C 로 끝낸다. pyserial 이 필요하다(requirements.txt).

    .venv\\Scripts\\python firmware\\log.py          보드가 리셋되면 다시 연결한다
    .venv\\Scripts\\python firmware\\log.py --once   남아 있는 줄만 찍고 끝낸다

포트는 한 프로그램만 열 수 있다. 다른 도구가 도는 동안의 줄은 그 도구가 끝난 뒤에 본다.
"""
import sys

import serial

import msg, update
from msg import Msg, St


def show(s, once):
    """once 면 1초 동안 새 줄이 없을 때 돌아온다. 아니면 포트가 사라질 때까지 찍는다."""
    print("지금 앱:", update.hello(s), flush=True)
    s.write(msg.pack(Msg.LOG))
    status, _ = msg.reply(s, Msg.LOG)
    if status == St.UNKNOWN: sys.exit("지금 앱은 로그를 보내지 않습니다.")
    msg.check(status)
    expected = None
    while True:
        kind, value = msg.receive(s)
        if kind is None and once: return
        if kind != Msg.LOG_LINE: continue
        seq, line = msg.log_line(value)
        if expected is not None and seq != expected:
            print(f"({seq - expected & 0xFFFF}줄이 지워졌다)")
        expected = seq + 1 & 0xFFFF
        print(line, flush=True)


def main():
    args = sys.argv[1:]
    if args not in ([], ["--once"]): sys.exit(__doc__)
    s = update.connect(1)
    while True:
        try:
            with s: return show(s, bool(args))
        except serial.SerialException:
            print("보드와 끊겼습니다. 다시 연결합니다.", flush=True)
        update.wait_new_app()
        s = update.connect(1)


if __name__ == "__main__":
    try: main()
    except KeyboardInterrupt: pass
