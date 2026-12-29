"""PC 와 보드가 주고받는 메시지(TLV): 종류 1바이트, 길이 2바이트(리틀엔디언), 값.
종류마다 값에 무엇이 드는지는 보드의 app/User/msg.h 에 있다. 번호가 같은지는 build.py 가 본다.
"""
import re, struct, sys
from enum import IntEnum

REPLY = 0x80  # 답의 종류는 요청에 이것을 더한 것이고, 답의 값은 상태(St) 1바이트로 시작한다


class Msg(IntEnum):
    INFO = 0x01
    UPDATE = 0x02
    DATA = 0x03
    CONFIRM = 0x04
    IMAGE = 0x05
    RESULT = 0x86
    CRASH_READ = 0x07
    CRASH_ERASE = 0x08
    CRASH_TEST = 0x09
    LOG = 0x0A
    LOG_LINE = 0x8B


class St(IntEnum):
    OK = 0
    UNKNOWN = 1
    LENGTH = 2
    TIMEOUT = 3
    BUSY = 4
    QUEUE = 5
    STALLED = 6
    NOT_CONFIRMED = 7
    SIZE = 8
    CRC = 9
    OPEN = 10
    ERASE = 11
    WRITE = 12
    READ = 13
    PENDING = 14
    CONFIRM = 15
    NO_DUMP = 16
    KIND = 17


def pack(kind, value=b""):
    return struct.pack("<BH", kind, len(value)) + value


def receive(s):
    """메시지 하나 (종류, 값). 시간 안에 다 오지 않으면 (None, b"")"""
    head = s.read(1)  # 기다리다 끝나는 순간에 온 바이트를 잃지 않게 하나부터 읽는다
    if head: head += s.read(2)
    if len(head) == 3:
        kind, size = struct.unpack("<BH", head)
        value = s.read(size)
        if len(value) == size:
            return kind, value
    return None, b""


def log_line(value):
    """LOG_LINE 의 값을 (순번, 보여 줄 글)로 바꾼다. 글에 적힌 상태 번호(ST_9)는 이름(CRC)으로 바꾼다."""
    seq, ms = struct.unpack_from("<HI", value)
    level, text = (b.decode("utf-8", "backslashreplace") for b in (value[6:7], value[7:]))  # 96바이트에서 한글이 잘릴 수 있다
    text = re.sub(r"ST_(\d+)", lambda m: St(int(m[1])).name if int(m[1]) in iter(St) else m[0], text)
    return seq, f"[{ms / 1000:9.3f}] {level} {text}"


def reply(s, kind, results=None):
    """kind 의 답 (상태, 나머지 값). 답이 없거나 다른 것이 오면 (None, b"").
    results 를 주면 그 전에 온 추론 결과의 값을 거기에 붙인다."""
    while True:
        got, value = receive(s)
        if got == Msg.RESULT and results is not None:
            results.append(value)
        elif got == kind | REPLY and value:
            return value[0], value[1:]
        else:
            return None, b""


def check(status, value=b""):
    """상태가 OK 면 값을 돌려주고, 아니면 이유를 적고 끝낸다."""
    if status is None:
        sys.exit("보드: 답이 없습니다")
    if status != St.OK:
        sys.exit(f"보드: 오류 {St(status).name if status in iter(St) else status}")
    return value


def ask(s, kind, value=b""):
    """요청을 보내고 답의 값을 돌려준다."""
    s.write(pack(kind, value))
    return check(*reply(s, kind))
