"""보드에 남은 크래시 덤프를 받아 원인과 호출 경로를 보여 준다. pyserial 이 필요하다(requirements.txt).

    .venv\\Scripts\\python firmware\\crash.py                덤프를 받아 out\\crash\\ 에 저장하고, 보드의 덤프를 지운다
    .venv\\Scripts\\python firmware\\crash.py --test fault    일부러 죽인 뒤 받는다: fault, assert, stack, heap

gdb 는 CubeIDE 에 든 것을, ELF 는 build.py 가 out\\elf\\ 에 모아 둔 것을 쓴다. 덤프의 형식은 app\\User\\crash.h 에 있다.
"""
import io, re, struct, subprocess, sys, time, zlib

import serial

import build  # gdb 를 찾을 PATH 도 여기서 정한다
import msg, update
from msg import Msg, St

HEAD = struct.Struct("<4I 17I 5I 4I 20s I 4I")  # crash_t
MAGIC, LIMIT = 0x31485243, 0xE000
TESTS = {"fault": 1, "assert": 2, "stack": 3, "heap": 4}  # crash.c 의 crash_test
CFSR = {
    0: "실행할 수 없는 주소로 뛰었다", 1: "접근이 막힌 주소를 읽거나 썼다",
    3: "예외에서 돌아오다 스택을 읽지 못했다", 4: "예외로 들어가다 스택에 쓰지 못했다", 5: "FPU 값을 스택에 쓰지 못했다",
    8: "명령을 읽을 수 없는 주소로 뛰었다", 9: "없는 주소를 읽거나 썼다", 10: "없는 주소에 썼다(늦게 알려져 pc 는 그보다 뒤일 수 있다)",
    11: "예외에서 돌아오다 스택을 읽지 못했다", 12: "예외로 들어가다 스택에 쓰지 못했다", 13: "FPU 값을 스택에 쓰지 못했다",
    16: "정의되지 않은 명령을 실행했다", 17: "Thumb 가 아닌 주소로 뛰었다(함수 포인터가 깨졌을 수 있다)",
    18: "예외에서 돌아가는 값이 잘못됐다", 19: "꺼진 FPU 를 썼다", 20: "스택이 넘쳤다", 24: "정렬되지 않은 주소", 25: "0 으로 나눴다"}


def parse(dump):
    v = HEAD.unpack_from(dump)
    d = dict(zip(("magic", "size", "crc", "lost"), v))
    d["regs"] = v[4:21]  # r0~r12, sp, lr, pc, xpsr
    d.update(zip(("exc_return", "msp", "psp", "psplim", "basepri", "cfsr", "hfsr", "mmfar", "bfar"), v[21:30]))
    d["id"], d["millis"] = v[30].hex(), v[31]
    (a0, n0), (a1, n1) = v[32:34], v[34:36]
    mem = dump[HEAD.size:]
    d["mem"] = [(a, m) for a, m in ((a1, mem[n0:n0 + n1]), (a0, mem[:n0])) if m]
    assert len(dump) == d["size"] == HEAD.size + n0 + n1, "덤프의 크기가 맞지 않는다"
    return d


def core(d):
    """gdb 가 여는 ELF core 파일. 레지스터는 리눅스 ARM 의 NT_PRSTATUS(148바이트)와 같은 자리에 넣는다."""
    status = bytearray(148)
    struct.pack_into("<17I", status, 72, *d["regs"])
    note = struct.pack("<3I8s", 5, len(status), 1, b"CORE") + status
    offset = 52 + 32 * (1 + len(d["mem"]))
    head = struct.pack("<16s2H5I6H", b"\x7fELF\1\1\1", 4, 40, 1, 0, 52, 0, 0x05000000, 52, 32, 1 + len(d["mem"]), 0, 0, 0)
    head += struct.pack("<8I", 4, offset, 0, 0, len(note), 0, 0, 4)
    offset += len(note)
    for addr, data in d["mem"]:
        head += struct.pack("<8I", 1, offset, addr, addr, len(data), len(data), 6, 4)
        offset += len(data)
    return head + note + b"".join(data for _, data in d["mem"])


def frame_lost(d):
    """CPU 가 r0~r3, r12, lr, pc, xpsr 을 스택에 쓰지 못했는가. 쓸 자리가 모자라면 psp 가 한계값에서 멈춘다."""
    overflow, psp_used = d["cfsr"] >> 20 & 1, d["exc_return"] >> 2 & 1
    return bool(d["cfsr"] & (1 << 4 | 1 << 12) or overflow and (not psp_used or d["psp"] == d["psplim"]))


def gdb(elf, core_path, *steps):
    cmd = ["arm-none-eabi-gdb", "-nx", "-batch", *(a for s in steps for a in ("-ex", s)), str(elf), str(core_path)]
    return subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8", errors="replace").stdout


def backtrace(elf, core_path):
    out = gdb(elf, core_path, "info address prvTaskExitError", "bt 20")
    end = re.search(r"at address 0x(\w+)", out)  # 태스크 함수가 돌아갈 자리. 여기부터는 호출이 아니다
    frames = list(dict.fromkeys(re.findall(r"^#\d+ .*", out, re.M)))  # gdb 는 멈춘 자리를 두 번 적는다
    stop = next((i for i, f in enumerate(frames) if end and re.match(rf"#\d+ +0x0*{end[1]} ", f)), len(frames))
    return frames[:stop]


def stack_guess(d, elf, core_path):
    """스택에 남은 복귀 주소로 보이는 값의 함수. 이미 끝난 호출이 섞일 수 있다(리눅스 oops 의 '?' 와 같다)."""
    sp = d["psp"] if d["exc_return"] >> 2 & 1 else d["msp"]
    mem = next((m[sp - a:sp - a + 1024] for a, m in d["mem"] if a <= sp < a + len(m)), b"")
    words = [w for w, in struct.iter_unpack("<I", mem[:len(mem) & ~3]) if w & 1 and 0x08010400 <= w < 0x08100000]
    out = gdb(elf, core_path, *(f"info line *{w - 1:#x}" for w in words))
    found = re.findall(r'^Line (\d+) of "([^"]*)".*? <(\w+)', out, re.M)
    return [f"  {name} ({file}:{line})" for line, file, name in dict.fromkeys(found)][:12] or ["  없음"]


def last_log(d, elf):
    """덤프에 든 로그(log.c 의 log_buf)의 마지막 줄들. 로그가 없던 앱이면 비어 있다."""
    found = re.search(r"^(\w+) (\w+) \w log_buf$", build.run("arm-none-eabi-nm", "-S", elf), re.M)
    if not found: return []
    addr, size = int(found[1], 16), int(found[2], 16)
    raw = next((m[addr - a:addr - a + size] for a, m in d["mem"] if a <= addr < a + len(m)), b"")
    if len(raw) < size: return ["", "마지막 로그: 덤프에서 잘려 볼 수 없다"]
    head, tail, _ = struct.unpack_from("<3I", raw)
    ring, used = raw[12:], head - tail & 0xFFFFFFFF
    if used > len(ring): return ["", "마지막 로그: 깨졌다"]
    s, lines = io.BytesIO(bytes(ring[(tail + i) % len(ring)] for i in range(used))), []
    while True:
        kind, value = msg.receive(s)
        if kind != Msg.LOG_LINE or len(value) < 7: break  # 끝이거나, 죽기 전에 메모리가 깨졌다
        lines.append("  " + msg.log_line(value)[1])
    return ["", "마지막 로그:", *(lines[-20:] or ["  없음"])]


def report(d, core_path):
    """원인과 레지스터, ELF 가 있으면 태스크 이름과 호출 경로, 마지막 로그를 글로 만든다."""
    cfsr, regs, lost = d["cfsr"], d["regs"], frame_lost(d)
    elf = next((build.OUT / "elf").glob(f"*_{d['id']}.elf"), None)
    why = [text for bit, text in CFSR.items() if cfsr >> bit & 1] or ["알 수 없음"]
    trace = [f"build-id {d['id']} 의 ELF 가 out\\elf\\ 에 없어 함수 이름과 호출 경로는 알 수 없다."]
    if elf:
        # -g 로 빌드해 gdb 가 FreeRTOS 의 구조체를 안다. 스케줄러가 뜨기 전이면 pxCurrentTCB 가 0 이다
        out = gdb(elf, core_path, "x/hx $pc", 'p pxCurrentTCB ? pxCurrentTCB->pcTaskName : ""')
        if not lost and re.search(r"^0x\w+.*:\s+0xde01$", out, re.M):  # configASSERT 의 udf #1
            why = ["코드가 스스로 멈췄다(assert, 힙 부족, 스택 넘침 훅)"]
        name = re.search(r'^\$1 = "([^"\\]+)', out, re.M)
        trace = [f"태스크: {name[1] if name else '(스케줄러가 뜨기 전)'}"]
        trace += ["스택에 남은 복귀 주소(추정, 최근 것부터):", *stack_guess(d, elf, core_path)] if lost else \
                 ["호출 경로:", *backtrace(elf, core_path)]
    if cfsr >> 7 & 1: why.append(f"주소 {d['mmfar']:#010x}")
    if cfsr >> 15 & 1: why.append(f"주소 {d['bfar']:#010x}")
    names = [f"r{i}" for i in range(13)] + ["sp", "lr", "pc", "xpsr"]
    lines = ["원인: " + ". ".join(why)]
    where = "" if lost else ", 인터럽트 처리 중" if regs[16] & 0x1FF else ", 태스크 실행 중"
    lines.append(f"앱: {elf.stem if elf else d['id']}, 켜진 뒤 {d['millis'] / 1000:.1f}초{where}")
    if d["lost"]:
        lines.append(f"뒤에서 {d['lost']:,} B 가 잘렸다(추론 버퍼)")
    lines += ["", *trace, *(last_log(d, elf) if elf else []), "", "레지스터:"]
    if lost:
        lines.append("  CPU 가 스택에 쓰지 못해 r0~r3, r12, sp, lr, pc, xpsr 은 틀린 값이다")
    lines += ["  " + "  ".join(f"{n:>4} {v:08x}" for n, v in list(zip(names, regs))[i:i + 4]) for i in range(0, 17, 4)]
    lines += ["  " + "  ".join(f"{n} {d[n]:08x}" for n in group) for group in
              (("cfsr", "hfsr", "mmfar", "bfar"), ("msp", "psp", "psplim", "basepri", "exc_return"))]
    if elf:
        lines += ["", f'gdb 로 열기: arm-none-eabi-gdb "{elf}" "{core_path}"']
    return "\n".join(lines)


def fetch(s):
    """보드의 덤프. 없으면 None."""
    def read(offset):
        s.write(msg.pack(Msg.CRASH_READ, struct.pack("<I", offset)))
        status, data = msg.reply(s, Msg.CRASH_READ)
        return None if status == St.NO_DUMP else msg.check(status, data)
    data = read(0)
    if data is None: return None
    magic, size, crc = struct.unpack_from("<3I", data)
    if magic != MAGIC or not HEAD.size <= size <= LIMIT:
        sys.exit("덤프의 형식을 모릅니다. 앱과 crash.py 의 버전을 맞춰 주세요.")
    while len(data) < size and (more := read(len(data))): data += more
    if len(data) != size or zlib.crc32(data[12:]) != crc:
        sys.exit("덤프의 CRC 가 맞지 않습니다. 지우지 않았습니다.")
    return data


def main():
    args = sys.argv[1:]
    if args and (args[0] != "--test" or len(args) != 2 or args[1] not in TESTS):
        sys.exit(__doc__)
    if args:
        with update.connect(2) as s:
            now = update.hello(s)
            print("지금 앱:", now)
            if not now.confirmed:  # 죽으면 이전 앱으로 돌아간다. 덤프를 모르는 옛 앱이면 덤프가 사라진다
                sys.exit("확정하지 않은 앱은 시험하지 않습니다.")
            if fetch(s) is not None:
                sys.exit("읽지 않은 덤프가 있습니다. 먼저 crash.py 로 받아 주세요.")
            s.write(msg.pack(Msg.CRASH_TEST, struct.pack("<I", 0xDEAD0000 + TESTS[args[1]])))
            try:
                status, _ = msg.reply(s, Msg.CRASH_TEST)  # 바로 닫으면 보드가 메시지를 읽지 않고 버린다(usb.c 의 closed)
            except serial.SerialException:
                status = None  # 죽어서 포트가 사라졌다
        if status is not None: sys.exit(f"보드가 죽지 않았습니다(상태 {status}).")
        print("죽였습니다. 다시 뜬 앱:", update.wait_new_app())
    with update.connect(5) as s:
        update.hello(s)
        data = fetch(s)
        if data is None:
            if args: sys.exit("덤프가 없습니다. 죽지 않았거나 덤프를 남기지 못했습니다.")
            print("남은 덤프가 없습니다.")
            return
        d = parse(data)
        out = build.OUT / "crash"
        out.mkdir(parents=True, exist_ok=True)
        path = out / time.strftime("%Y%m%d-%H%M%S.core")
        path.write_bytes(core(d))
        text = report(d, path)
        path.with_suffix(".txt").write_text(text + "\n", encoding="utf-8")
        print(text)
        msg.ask(s, Msg.CRASH_ERASE, struct.pack("<I", d["crc"]))  # PC 에 저장한 뒤에만 지운다
    print(f"저장: {path}, {path.with_suffix('.txt').name}. 보드의 덤프는 지웠습니다.")


if __name__ == "__main__":
    main()
