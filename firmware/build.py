"""부트로더와 앱을 빌드하고, 앱에 서명하고, 주소·서명·업데이트를 PC 에서 검사한다. 보드에는 아무것도 쓰지 않는다.

    .venv\\Scripts\\python -I firmware\\build.py [버전, 기본 0.1.0] [자료형, 기본 INT8]

자료형은 INT8, INT16, FLOAT32 중 하나다. 앱 하나에 자료형 하나만 들어간다.
결과: firmware\\out\\boot.bin                -> 0x08000000
      firmware\\out\\app_<자료형>_signed.bin -> 0x08010000 (슬롯 0), 또는 update.py 로 USB 전송
      firmware\\out\\elf\\                     -> crash.py 가 크래시 덤프를 풀 때 쓴다. 빌드마다 쌓인다
"""
import glob, os, re, shutil, struct, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

FW = Path(__file__).resolve().parent
sys.path.insert(0, str(FW))
import msg  # noqa: E402
OUT = FW / "out"
KEY = FW.parent / "keys" / "dev.pem"
IMGTOOL = str(Path(sys.executable).with_name("imgtool.exe"))
FLASH, HEADER, SECTOR = 0x08000000, 0x400, 0x2000
TYPES = "INT8", "INT16", "FLOAT32"

# CMake, Ninja, GCC 는 CubeIDE 에 든 것을 쓴다
IDE = r"C:\ST\STM32CubeIDE_2.1.0\STM32CubeIDE\plugins\*externaltools."
tools = [glob.glob(IDE + n + r"*win32*\tools\bin")[-1] for n in ("cmake", "ninja", "gnu-tools-for-stm32")]
os.environ["PATH"] = os.pathsep.join(tools + [os.environ["PATH"]])


def run(*cmd):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, encoding="utf-8", errors="replace")
    if r.returncode:
        sys.exit(f"실패: {' '.join(map(str, cmd))}\n{r.stdout}{r.stderr}")
    return r.stdout


def number(path, pattern):
    m = re.search(pattern, (FW / path).read_text(encoding="utf-8"))
    assert m, f"{path}: {pattern} 을 찾지 못함"
    return int(m[1], 0) * (1024 if m[0].endswith("K") else 1)


def check_layout():
    """주소가 적힌 네 파일이 서로 맞는지 본다."""
    slot = {n: number("boot/include/sysflash/sysflash.h", rf"#define {n}\s+\((0x\w+?)u\)") for n in
            ("SLOT0_OFFSET", "SLOT0_SIZE", "SLOT1_OFFSET", "SLOT1_SIZE", "CRASH_OFFSET", "CRASH_SIZE")}
    s0, app = slot["SLOT0_OFFSET"], FLASH + slot["SLOT0_OFFSET"] + HEADER
    ld = r"FLASH\s+\(rx\)\s*: ORIGIN = (0x\w+)", r"FLASH\s+\(rx\)\s*: ORIGIN = 0x\w+,\s*LENGTH = (\d+)K"
    assert number("boot/boot.ld", ld[0]) == FLASH and number("boot/boot.ld", ld[1]) == s0
    assert number("app/STM32H563xx_FLASH.ld", ld[0]) == app
    assert HEADER + number("app/STM32H563xx_FLASH.ld", ld[1]) <= slot["SLOT0_SIZE"] - SECTOR  # 마지막 섹터는 교체 상태
    assert number("app/CMakeLists.txt", r"VECT_TAB_OFFSET=(0x\w+)") == s0 + HEADER
    assert slot["SLOT1_SIZE"] == slot["SLOT0_SIZE"] + SECTOR  # swap using offset
    assert s0 + slot["SLOT0_SIZE"] <= slot["SLOT1_OFFSET"] == 0x100000  # 슬롯 하나가 뱅크 하나 안에
    assert slot["SLOT1_OFFSET"] + slot["SLOT1_SIZE"] <= slot["CRASH_OFFSET"]
    assert slot["CRASH_OFFSET"] + slot["CRASH_SIZE"] == 0x200000 and slot["CRASH_OFFSET"] % SECTOR == 0  # 플래시의 끝까지
    assert number("app/User/crash.c", r"RAM_COPY\s+\((0x\w+)\)") == number("app/STM32H563xx_FLASH.ld", r"ASSERT\(_ebss <= (0x\w+)")
    return slot, app


def check_msg():
    """메시지의 번호가 보드(msg.h)와 PC(msg.py)에서 같은지 본다."""
    h = {n: int(v, 0) for n, v in re.findall(r"^\s+((?:MSG|ST)_\w+)\s*= (\w+),", (FW / "app/User/msg.h").read_text(encoding="utf-8"), re.M)}
    assert h == {f"MSG_{m.name}": m for m in msg.Msg} | {f"ST_{m.name}": m for m in msg.St}, "msg.h 와 msg.py 의 번호가 다르다"
    assert not {m & 0x7F for m in msg.Msg} & set(b"CDEIPUX"), "0.8.1 까지의 앱이 명령으로 읽는 번호다"


def check_vectors(name, data, base):
    sp, pc = struct.unpack_from("<2I", data)
    assert 0x20000000 < sp <= 0x200A0000 and sp % 8 == 0, f"{name}: SP {sp:#x}"
    assert base < pc < base + len(data) and pc & 1, f"{name}: 리셋 벡터 {pc:#x}"


def verify(path):
    return subprocess.run([IMGTOOL, "verify", "-k", str(KEY), str(path)], capture_output=True).returncode == 0


def sign(src, dst, version, slot_size):
    # -S 는 크기 상한이다. 교체 상태(--pad)는 붙이지 않고 앱이 쓰게 한다
    run(IMGTOOL, "sign", "-k", KEY, "--header-size", hex(HEADER), "--pad-header", "--align", "16", "--max-align", "16",
        "-S", hex(slot_size), "-M", "128", "-v", version, src, dst)


def tamper(src, dst):
    data = bytearray(src.read_bytes())
    data[HEADER + 100] ^= 1
    dst.write_bytes(data)


def build_boot():
    d = FW / "boot/build"
    run("cmake", "-S", FW / "boot", "-B", d, "-G", "Ninja", "-DCMAKE_SYSTEM_NAME=Generic",
        "-DCMAKE_C_COMPILER=arm-none-eabi-gcc", "-DCMAKE_ASM_COMPILER=arm-none-eabi-gcc",
        "-DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY")
    return build(d, d / "boot.elf", OUT / "boot.bin")


def build_app(nn_type, version):
    d = FW / "app/build" / nn_type
    run("cmake", "-S", FW / "app", "-B", d, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", f"-DNN_TYPE={nn_type}",
        f"-DCMAKE_TOOLCHAIN_FILE={(FW / 'app/cmake/gcc-arm-none-eabi.cmake').as_posix()}")
    size = build(d, d / "app.elf", d / "app.bin")
    names = run("arm-none-eabi-nm", d / "app.elf")
    # HAL 시간(TIM6)과 FreeRTOS 의 핸들러는 약한(W) 기본 함수가 있어, 파일이 빠져도 링크가 된다
    for f in "nn_run", "HAL_InitTick", "SysTick_Handler", "SVC_Handler", "PendSV_Handler":
        assert re.search(rf" T {f}$", names, re.M), f"{nn_type}: {f} 가 빠졌다"
    # 크래시 덤프는 뒤에서부터 잘린다. 4096 은 crash.c 의 MAIN_STACK, 160 은 crash_t
    room = number("boot/include/sysflash/sysflash.h", r"#define CRASH_SIZE\s+\((0x\w+?)u\)") - 160 - number("app/User/crash.c", r"MAIN_STACK \((\d+)u\)")
    log = re.search(r"^(\w+) (\w+) B log_buf$", run("arm-none-eabi-nm", "-S", d / "app.elf"), re.M)
    assert int(log[1], 16) + int(log[2], 16) <= 0x20000000 + room, f"{nn_type}: 로그가 크래시 덤프에서 잘린다"
    build_id = re.search(r"Build ID: (\w+)", run("arm-none-eabi-readelf", "-n", d / "app.elf"))[1]
    shutil.copy(d / "app.elf", OUT / "elf" / f"{nn_type}_{version}_{build_id}.elf")
    return size


def build(folder, elf, binary):
    run("cmake", "--build", folder)
    run("arm-none-eabi-objcopy", "-O", "binary", elf, binary)
    return run("arm-none-eabi-size", elf).splitlines()[1]


def test_update(slot, app):
    """그림을 받고 결과를 보내는 규칙(test/test_infer.c)을 보고, 앱의 받는 코드와 크래시 덤프 저장, MCUboot 를 PC 에서 함께 돌린다(test/test_update.c)."""
    t = OUT / "test"
    t.mkdir(exist_ok=True)
    run("gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-DINT8", f"-I{FW}", "-o", t / "test_infer.exe", FW / "test/test_infer.c", FW / "app/User/infer.c")
    print(run(t / "test_infer.exe").strip())
    (t / "big.bin").write_bytes(os.urandom(slot["SLOT0_SIZE"] - SECTOR - HEADER - 160))  # 160: 서명과 해시 자리
    extras = 1, 4  # v2 가 더 차지하는 섹터 수. 2 이상이어야 드러나는 MCUboot 버그가 있었다(swap_offset.c 의 "Local change")
    for e in extras:
        (t / f"v2_{e}.bin").write_bytes(app.read_bytes() + os.urandom(e * SECTOR))
    for name, src, version in ("v1", app, "0.1.0"), ("max", t / "big.bin", "0.3.0"), *((f"v2_{e}", t / f"v2_{e}.bin", "0.2.0") for e in extras):
        sign(src, t / f"{name}.signed", version, slot["SLOT0_SIZE"])
    tamper(t / "v1.signed", t / "tampered.signed")
    boot, ext = FW / "mcuboot/boot/bootutil", FW / "mcuboot/ext"
    # MCUboot 원본 목록은 부트로더의 CMakeLists.txt 에서 가져온다
    names = re.findall(r"\$\{(BL|EXT)\}/(\S+\.c)", (FW / "boot/CMakeLists.txt").read_text(encoding="utf-8"))
    src = [{"BL": boot, "EXT": ext}[a] / b for a, b in names]
    run("gcc", "-O2", "-w", "-o", t / "test_update.exe", FW / "test/test_update.c", FW / "app/User/update.c", FW / "app/User/crash.c", FW / "app/User/alive.c", FW / "app/User/log.c", FW / "boot/pubkey.c", *src,
        *(f"-I{d}" for d in (FW / "boot/include", boot / "include", boot / "src", ext / "tinycrypt/lib/include", ext / "mbedtls-asn1/include")))
    n = min(8, max(1, (os.cpu_count() or 2) // 2))
    for e in extras:
        test = [str(t / "test_update.exe"), *(str(t / f"{i}.signed") for i in ("v1", f"v2_{e}", "tampered", "max"))]
        print(run(*test).strip())
        # 전원 차단 시험은 나눠서 동시에 돌린다
        jobs = [subprocess.Popen([*test, str(i), str(n)], stdout=subprocess.PIPE, text=True, encoding="utf-8") for i in range(n)]
        out = [(j.communicate()[0], j.returncode) for j in jobs]
        if any(code for _, code in out):
            sys.exit(f"전원 차단 시험 실패(섹터 차이 {e})\n" + "\n".join(o for o, code in out if code))
        print(f"전원 차단 시험 통과(섹터 차이 {e}): 플래시 작업 {out[0][0]}곳에서 각각 끊어 봄")


def main():
    args = sys.argv[1:]
    nn_type = args.pop() if args and args[-1] in TYPES else "INT8"
    version = args.pop() if args else "0.1.0"
    if args or not re.fullmatch(r"\d+\.\d+\.\d+", version):
        sys.exit(f"사용법: build.py [버전, 예 0.1.0] [{', '.join(TYPES)} 중 하나]")
    app = FW / "app/build" / nn_type / "app.bin"
    slot, app_addr = check_layout()
    check_msg()
    (OUT / "elf").mkdir(parents=True, exist_ok=True)
    if not KEY.exists():
        sys.exit(f"서명 키가 없습니다: {KEY}\nREADME 의 '서명 키 만들기' 를 먼저 하세요.")
    assert run(IMGTOOL, "getpub", "-k", KEY, "-e", "lang-c").split() == \
        (FW / "boot/pubkey.c").read_text().split(), "부트로더의 공개 키가 서명 키와 다르다"

    with ThreadPoolExecutor() as ex:
        jobs = {"boot": ex.submit(build_boot), nn_type: ex.submit(build_app, nn_type, version)}
    for name, job in jobs.items():
        print(f"{name:8}{job.result()}")

    boot = (OUT / "boot.bin").read_bytes()
    assert len(boot) <= slot["SLOT0_OFFSET"]
    check_vectors("boot", boot, FLASH)
    signed = OUT / f"app_{nn_type}_signed.bin"
    sign(app, signed, version, slot["SLOT0_SIZE"])
    data = signed.read_bytes()
    check_vectors("app", data[HEADER:], app_addr)
    assert verify(signed), "앱: 서명 검사 실패"
    broken = OUT / "tampered.bin"  # 1바이트를 바꾸면 검사에서 걸려야 한다
    tamper(signed, broken)
    assert not verify(broken), "바꾼 이미지가 검사를 통과했다"
    broken.unlink()
    print(run(sys.executable, "-B", FW / "test/test_crash.py").strip())
    test_update(slot, app)
    print(f"통과({version}). boot.bin {len(boot):,} B -> {FLASH:#010x}\n{signed.name} {len(data):,} B -> {FLASH + slot['SLOT0_OFFSET']:#010x}")


if __name__ == "__main__":
    main()
