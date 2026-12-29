/* PC 시험: 받는 코드(update.c)와 실제 MCUboot 를 RAM 으로 만든 가짜 플래시 위에서 함께 돌린다.
 * 가짜 플래시는 H563 처럼 16바이트씩 쓰고, 지우지 않은 곳에 다시 쓰면 실패한다.
 * 전원 차단: 쓰기나 지우기 한 번마다 거기서 전원을 끊고, 다시 켰을 때 정상 앱이 뜨고 다음 업데이트도 되는지 본다.
 * 확인하지 못하는 것: 실제 플래시·USB 의 시간, 실제 ECC 오류와 NMI, 워치독 리셋, 두 뱅크 동시 동작.
 * build.py 가 빌드해서 돌린다: test_update <0.1.0 앱> <0.2.0 앱> <1바이트 바꾼 앱> <가장 큰 앱> [시작 간격] */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bootutil/bootutil.h"
#include "bootutil/bootutil_public.h"
#include "bootutil/image.h"
#include "bootutil/sign_key.h"
#include "flash_map_backend/flash_map_backend.h"
#include "../app/User/crash.h"
#include "../app/User/update.h"

#define CHECK(x) do { if (!(x)) { printf("%d행 실패: %s (답: %s)\n", __LINE__, #x, replies); exit(1); } } while (0)

extern const unsigned char ecdsa_pub_key[];
extern const unsigned int ecdsa_pub_key_len;
const struct bootutil_key bootutil_keys[] = { { ecdsa_pub_key, &ecdsa_pub_key_len } };
const int bootutil_key_cnt = 1;
int default_CSPRNG(uint8_t *dest, unsigned int size) { (void)dest; (void)size; return 0; }
int mbedtls_mpi_read_binary(void) { abort(); } /* 부트로더에서는 쓰이지 않아 링커가 빼는 함수. PC 링커는 이름을 찾는다 */

/* ---- 가짜 플래시 ---- */
static uint8_t flash[0x200000];
static uint8_t written[0x200000 / 16], torn[0x200000 / 16]; /* torn: 쓰다가 전원이 끊겨 ECC 가 깨진 16바이트 */
static jmp_buf power_off;
static long ops, cut_at = -1; /* 플래시 작업 번호가 cut_at 이면 그 도중에 전원을 끊는다 */
static char replies[256];
static const struct flash_area areas[] = { { FLASH_AREA_SLOT0, SLOT0_OFFSET, SLOT0_SIZE }, { FLASH_AREA_SLOT1, SLOT1_OFFSET, SLOT1_SIZE } };

int flash_area_open(uint8_t id, const struct flash_area **fa)
{
    for (int i = 0; i < 2; i++) if (areas[i].fa_id == id) { *fa = &areas[i]; return 0; }
    return -1;
}
void flash_area_close(const struct flash_area *fa) { (void)fa; }
static int bad(const struct flash_area *fa, uint32_t off, uint32_t len) { return off > fa->fa_size || len > fa->fa_size - off; }
int flash_area_read(const struct flash_area *fa, uint32_t off, void *dst, uint32_t len)
{
    if (bad(fa, off, len)) return -1;
    uint32_t a = fa->fa_off + off;
    memcpy(dst, flash + a, len);
    for (uint32_t q = a / 16; len && q <= (a + len - 1) / 16; q++) if (torn[q]) { memset(dst, 0, len); break; } /* flash_map.c 와 같다 */
    return 0;
}
int flash_area_write(const struct flash_area *fa, uint32_t off, const void *src, uint32_t len)
{
    if (bad(fa, off, len) || off % 16 || len % 16) return -1;
    if (len == 0) return 0;
    uint32_t q = (fa->fa_off + off) / 16, n = len / 16, i;
    int cut = ops++ == cut_at;
    uint32_t stop = cut ? (uint32_t)cut_at * 7 % n : n;
    for (i = 0; i < stop; i++) {
        CHECK(!written[q + i]); /* 지우지 않고 두 번 쓰면 안 된다 */
        written[q + i] = 1;
        memcpy(flash + (q + i) * 16, (const uint8_t *)src + i * 16, 16);
    }
    if (cut) {
        CHECK(!written[q + i]);
        written[q + i] = torn[q + i] = 1;
        longjmp(power_off, 1);
    }
    return 0;
}
int flash_area_erase(const struct flash_area *fa, uint32_t off, uint32_t len)
{
    if (bad(fa, off, len) || off % FLASH_SECTOR_BYTES || len % FLASH_SECTOR_BYTES) return -1;
    for (uint32_t a = fa->fa_off + off, end = a + len; a < end; a += FLASH_SECTOR_BYTES) {
        int cut = ops++ == cut_at;
        uint32_t q = a / 16, n = FLASH_SECTOR_BYTES / 16, done = cut ? (uint32_t)cut_at % 3 * n / 2 : n; /* 0, 절반, 전부 */
        memset(flash + a, 0xFF, done * 16);
        memset(written + q, 0, done);
        memset(torn + q, 0, done);
        if (cut) {
            memset(written + q + done, 1, n - done);
            memset(torn + q + done, 1, n - done);
            longjmp(power_off, 1);
        }
    }
    return 0;
}
int flash_area_get_sector(const struct flash_area *fa, uint32_t off, struct flash_sector *fs)
{
    if (off >= fa->fa_size) return -1;
    fs->fs_off = off / FLASH_SECTOR_BYTES * FLASH_SECTOR_BYTES;
    fs->fs_size = FLASH_SECTOR_BYTES;
    return 0;
}
int flash_area_get_sectors(int id, uint32_t *count, struct flash_sector *sectors)
{
    const struct flash_area *fa;
    if (flash_area_open((uint8_t)id, &fa) || fa->fa_size / FLASH_SECTOR_BYTES > *count) return -1;
    *count = fa->fa_size / FLASH_SECTOR_BYTES;
    for (uint32_t i = 0; i < *count; i++) flash_area_get_sector(fa, i * FLASH_SECTOR_BYTES, &sectors[i]);
    return 0;
}
int flash_area_id_from_multi_image_slot(int image, int slot) { (void)image; return slot == 0 ? FLASH_AREA_SLOT0 : slot == 1 ? FLASH_AREA_SLOT1 : 255; }
int flash_area_id_from_image_slot(int slot) { return flash_area_id_from_multi_image_slot(0, slot); }
int flash_area_id_to_multi_image_slot(int image, int id) { (void)image; return id == FLASH_AREA_SLOT0 ? 0 : id == FLASH_AREA_SLOT1 ? 1 : -1; }
int flash_device_base(uint8_t device, uintptr_t *base) { (void)device; *base = (uintptr_t)flash; return 0; }

/* ---- 가짜 USB ---- */
static const uint8_t *in;
static uint32_t in_left;
static int resets, feeds;
static uint32_t now; /* 가짜 시각(ms) */
bool io_read(void *dst, uint32_t len)
{
    uint32_t n = len < in_left ? len : in_left;
    memcpy(dst, in, n);
    in += n;
    in_left -= n;
    return n == len;
}
void io_reply(const char *line) { strcat(strcat(replies, line), "|"); }
void io_poll(void) { }
void io_feed(void) { feeds++; }
void io_reset(void) { resets++; }
uint32_t io_millis(void) { return now; }
bool io_command(char *cmd) { return io_read(cmd, 1); }
static char passed; /* 앱의 기능은 train/check.py 가 시험한다. 여기서는 넘어오는지만 본다 */
void app_command(char cmd) { passed = cmd; }

static void all_alive(void) { for (int i = 0; i < ALIVE_COUNT; i++) task_alive(i); }

static const char *command(const void *data, uint32_t len)
{
    replies[0] = 0;
    in = data;
    in_left = len;
    update_poll();
    return replies;
}

/* ---- 크래시 덤프(crash.c) ---- */
_Alignas(4) uint8_t crash_ram[CRASH_SIZE]; /* 보드에서는 리셋해도 남는 RAM */
static uint32_t killed;
void crash_test(uint32_t kind) { killed = kind; }

/* 폴트 처리기가 RAM 에 남긴 덤프를 흉내 낸다 */
static void fault(uint32_t size, uint32_t seed)
{
    crash_t *c = (crash_t *)crash_ram;
    for (uint32_t i = 0; i < CRASH_SIZE; i++) crash_ram[i] = (uint8_t)(i * 7 + i / 256 + seed);
    c->size = size;
    c->crc = crc32(0, crash_ram + 12, size - 12);
    c->magic = CRASH_MAGIC;
}

static const char *ask(char cmd, uint32_t arg)
{
    uint8_t msg[5] = { (uint8_t)cmd };
    memcpy(msg + 1, &arg, 4);
    return command(msg, 5);
}

/* X 로 끝까지 읽은 덤프가 want 와 같은가 */
static int reads(const uint8_t *want, uint32_t size)
{
    char line[256];
    for (uint32_t off = 0; off < size; off += 96) {
        int n = sprintf(line, "OK ");
        for (uint32_t i = off; i < size && i < off + 96; i++) n += sprintf(line + n, "%02x", want[i]);
        strcat(line, "|");
        if (strcmp(ask('X', off), line)) return 0;
    }
    return !strcmp(ask('X', size), "OK |") && !strcmp(ask('X', 0xFFFFFFFF), "OK |");
}

static void test_crash(void)
{
    static uint8_t first[CRASH_SIZE];
    crash_t *c = (crash_t *)crash_ram, *f = (crash_t *)first;

    /* 전원을 막 켜면 RAM 의 값은 아무것이나 될 수 있다 */
    memset(flash, 0xFF, sizeof flash);
    memset(written, 0, sizeof written);
    crash_store();
    CHECK(ops == 0 && !strcmp(ask('X', 0), "ERR none|") && !strcmp(ask('E', 0), "ERR none|"));
    fault(1000, 1);
    crash_ram[999] ^= 1;
    crash_store();
    fault(1000, 1);
    c->size = CRASH_SIZE + 1;
    crash_store();
    c->magic = CRASH_MAGIC;
    c->size = sizeof *c - 1;
    crash_store();
    CHECK(ops == 0 && !strcmp(ask('X', 0), "ERR none|"));

    /* 저장한다. 읽지 않은 덤프가 있으면 새 덤프로 덮어쓰지 않는다 */
    fault(CRASH_SIZE - 3, 1);
    memcpy(first, crash_ram, sizeof first);
    crash_store();
    CHECK(c->magic != CRASH_MAGIC && reads(first, f->size));
    long before = ops;
    fault(2000, 2);
    crash_store();
    CHECK(ops == before && c->magic != CRASH_MAGIC && reads(first, f->size));

    /* 받은 덤프의 CRC 를 대야 지운다. 지운 뒤에는 새 덤프를 저장한다 */
    CHECK(!strcmp(ask('E', f->crc ^ 1), "ERR crc|") && reads(first, f->size));
    CHECK(!strcmp(ask('E', f->crc), "OK|") && !strcmp(ask('X', 0), "ERR none|"));
    fault(sizeof *c, 3);
    memcpy(first, crash_ram, sizeof first);
    crash_store();
    CHECK(reads(first, sizeof *c));

    /* 덜 온 명령은 버린다. 일부러 죽이는 명령은 값이 맞아야 한다 */
    CHECK(!strcmp(command("X", 1), "ERR timeout|"));
    CHECK(!strcmp(ask('P', 1), "ERR kind|") && killed == 0);
    ask('P', 0xDEAD0002);
    CHECK(killed == 2);

    /* 지우고 저장하는 도중에 전원이 끊기면 덤프가 없거나 온전하다. 그 뒤의 덤프도 저장된다 */
    for (volatile long k = 0; k < 10; k++) { /* E 의 지우기 1번, 저장의 지우기 7번과 쓰기 2번 */
        ask('E', f->crc);
        fault(5000, 4);
        memcpy(first, crash_ram, sizeof first);
        crash_store();
        CHECK(reads(first, 5000));
        ops = 0;
        cut_at = k;
        if (!setjmp(power_off)) {
            ask('E', f->crc);
            fault(5000, 4);
            crash_store();
            CHECK(!"전원이 끊기지 않음");
        }
        cut_at = -1;
        memset(crash_ram, 0xA5, sizeof crash_ram); /* 전원이 끊기면 RAM 은 사라진다 */
        crash_store();
        if (strcmp(ask('X', 0), "ERR none|")) {
            CHECK(reads(first, 5000));
            ask('E', f->crc);
        }
        fault(3000, 5);
        memcpy(first, crash_ram, sizeof first);
        crash_store();
        CHECK(reads(first, 3000));
    }
    printf("크래시 덤프 PC 시험 통과\n");
}

/* ---- 시험 ---- */
struct image { uint8_t *data; uint32_t len; } v1, v2, tampered, big;

static struct image load(const char *path)
{
    struct image m = { calloc(1, SLOT1_SIZE + 9), 0 }; /* 앞 9바이트는 명령 자리 */
    FILE *f = fopen(path, "rb");
    if (!f || !m.data) { printf("%s 를 열지 못함\n", path); exit(1); }
    m.len = (uint32_t)fread(m.data + 9, 1, SLOT1_SIZE, f);
    fclose(f);
    return m;
}

static const char *upload(struct image m, uint32_t send, uint32_t crc_error)
{
    uint32_t crc = ~0u;
    for (uint32_t i = 0; i < m.len; i++) {
        crc ^= m.data[9 + i];
        for (int b = 0; b < 8; b++) crc = crc & 1 ? crc >> 1 ^ 0xEDB88320u : crc >> 1;
    }
    crc = ~crc ^ crc_error;
    m.data[0] = 'U';
    memcpy(m.data + 1, &m.len, 4);
    memcpy(m.data + 5, &crc, 4);
    return command(m.data, 9 + send);
}

/* 리셋: 부트로더를 돌린 뒤 실행될 앱의 버전과 확정 여부가 기대와 같은지 본다. */
static int boots(const char *expect)
{
    struct boot_rsp rsp;
    FIH_DECLARE(rc, FIH_FAILURE);
    replies[0] = 0;
    boot_state_clear(NULL);
    FIH_CALL(boot_go, rc, &rsp);
    if (FIH_NOT_EQ(rc, FIH_SUCCESS) || rsp.br_image_off != SLOT0_OFFSET) return 0;
    return strcmp(command("I", 1), expect) == 0;
}

#define SENT "OK ready|OK|"

/* ST-Link 로 0.1.0 을 구운 상태. 슬롯 0 에는 원래 펌웨어가 0x0806FFFF 까지 남아 있다 */
static void factory(void)
{
    memset(flash, 0xFF, sizeof flash);
    memset(written, 0, sizeof written);
    memset(torn, 0, sizeof torn);
    memset(flash + SLOT0_OFFSET, 0x5A, 0x60000);
    memset(written + SLOT0_OFFSET / 16, 1, 0x60000 / 16);
    memcpy(flash + SLOT0_OFFSET, v1.data + 9, v1.len);
}

/* 업데이트하고 확정, 다시 업데이트하고 확정하지 않아 되돌아가기 */
static void normal_use(void)
{
    CHECK(boots("OK 0.1.0 confirmed|"));
    CHECK(!strcmp(upload(v2, v2.len, 0), SENT) && boots("OK 0.2.0 unconfirmed|"));
    CHECK(!strcmp(command("C", 1), "OK|") && boots("OK 0.2.0 confirmed|"));
    CHECK(!strcmp(upload(v1, v1.len, 0), SENT) && boots("OK 0.1.0 unconfirmed|"));
    CHECK(boots("OK 0.2.0 confirmed|"));
}

static void power_cut(long first, long step)
{
    static long k, total;
    factory();
    ops = 0;
    normal_use();
    total = ops;
    for (k = first; k < total; k += step) {
        factory();
        ops = 0;
        cut_at = k;
        if (!setjmp(power_off)) {
            normal_use();
            CHECK(!"전원이 끊기지 않음");
        }
        cut_at = -1;
        /* 다시 켠다. 옛 앱이든 새 앱이든 떠야 하고, 확정 전이면 다음 리셋에 확정된 앱으로 돌아가야 한다 */
        if (!boots("OK 0.1.0 confirmed|") && strcmp(replies, "OK 0.2.0 confirmed|")) {
            if (!strstr(replies, " unconfirmed|")) { printf("%ld번째 작업에서 전원을 끊은 뒤 부팅 실패 (답: %s)\n", k, replies); exit(1); }
            if (!boots("OK 0.1.0 confirmed|") && strcmp(replies, "OK 0.2.0 confirmed|")) { printf("%ld번째 작업에서 전원을 끊은 뒤 되돌아가지 않음 (답: %s)\n", k, replies); exit(1); }
        }
        if (strcmp(upload(v2, v2.len, 0), SENT) || !boots("OK 0.2.0 unconfirmed|") || strcmp(command("C", 1), "OK|") || !boots("OK 0.2.0 confirmed|")) {
            printf("%ld번째 작업에서 전원을 끊은 뒤 업데이트 실패 (답: %s)\n", k, replies);
            exit(1);
        }
    }
    printf("%ld", total);
}

int main(int argc, char **argv)
{
    if (argc != 5 && argc != 7) return 1;
    v1 = load(argv[1]); v2 = load(argv[2]); tampered = load(argv[3]); big = load(argv[4]);

    if (argc == 7) { /* 전원 차단: 몇 번째 작업부터 몇 개씩 건너뛸지 */
        power_cut(atol(argv[5]), atol(argv[6]));
        return 0;
    }

    test_crash();
    factory();
    CHECK(boots("OK 0.1.0 confirmed|"));

    /* 업데이트에 쓰지 않는 명령만 앱으로 넘긴다 */
    CHECK(passed == 0);
    command("D", 1);
    CHECK(passed == 'D');

    /* 업데이트. 확정 전에는 새 업데이트를 받지 않는다 */
    CHECK(!strcmp(upload(v2, v2.len, 0), SENT) && resets == 1);
    for (uint32_t i = 0; i < FLASH_SECTOR_BYTES; i++) CHECK(flash[SLOT1_OFFSET + i] == 0xFF);
    CHECK(!memcmp(flash + SLOT1_OFFSET + FLASH_SECTOR_BYTES, v2.data + 9, v2.len));
    CHECK(boots("OK 0.2.0 unconfirmed|"));
    CHECK(!strcmp(upload(v1, v1.len, 0), "ERR not confirmed|"));

    /* 확정 전에는 워치독을 초기화하지 않아야 60초 뒤 리셋된다 */
    feeds = 0;
    command("I", 1);
    command("", 0);
    CHECK(feeds == 0);

    /* 확정하지 않고 리셋하면 되돌아간다 */
    CHECK(boots("OK 0.1.0 confirmed|"));
    CHECK(boots("OK 0.1.0 confirmed|"));

    /* 확정하면 리셋해도 남는다 */
    CHECK(!strcmp(upload(v2, v2.len, 0), SENT) && boots("OK 0.2.0 unconfirmed|"));
    /* 태스크가 멈추면 확정하지 않는다. 한 번도 부르지 않은 태스크도 멈춤이다 */
    now = 5001;
    task_alive(ALIVE_INFER); /* LED 는 부른 적이 없다 */
    CHECK(!strcmp(command("I", 1), "OK 0.2.0 unconfirmed stalled|"));
    long before = ops;
    CHECK(!strcmp(command("C", 1), "ERR stalled|") && ops == before); /* 플래시에 쓰지 않는다 */
    task_alive(ALIVE_LED);
    CHECK(!strcmp(command("I", 1), "OK 0.2.0 unconfirmed|"));
    CHECK(!strcmp(command("C", 1), "OK|"));
    command("", 0);
    CHECK(feeds > 0); /* 확정하면 초기화를 시작한다 */
    CHECK(boots("OK 0.2.0 confirmed|"));

    /* 확정한 앱이 멈추면 워치독을 초기화하지 않지만 업데이트는 받는다 */
    now += 5000;
    CHECK(tasks_ok());
    now++;
    feeds = 0;
    CHECK(!strcmp(command("I", 1), "OK 0.2.0 confirmed stalled|"));
    CHECK(feeds == 0 && !strcmp(upload(v1, v1.len, 0), SENT));
    all_alive();
    CHECK(boots("OK 0.1.0 unconfirmed|") && boots("OK 0.2.0 confirmed|"));

    /* 켜 둔 지 49.7일이 지나 밀리초가 0 으로 돌아가도 멈춤이 아니다 */
    now = 0xFFFFFFF0u;
    all_alive();
    now = 100;
    CHECK(tasks_ok());

    /* 1바이트를 바꾼 앱은 부트로더가 거부한다 */
    CHECK(!strcmp(upload(tampered, tampered.len, 0), SENT) && boots("OK 0.2.0 confirmed|"));

    /* 끊긴 전송, 깨진 전송, 너무 큰 이미지는 교체를 요청하지 않는다 */
    resets = 0;
    CHECK(!strcmp(upload(v1, v1.len / 2, 0), "OK ready|ERR timeout|") && boots("OK 0.2.0 confirmed|"));
    CHECK(!strcmp(upload(v1, v1.len, 1), "OK ready|ERR crc|") && boots("OK 0.2.0 confirmed|"));
    uint32_t len = big.len;
    big.len = SLOT0_SIZE - FLASH_SECTOR_BYTES + 1;
    CHECK(!strcmp(upload(big, big.len, 0), "ERR size|"));
    big.len = len;
    CHECK(resets == 0);

    /* 슬롯을 꽉 채운 앱도 교체되고 되돌아간다 */
    CHECK(!strcmp(upload(big, big.len, 0), SENT) && boots("OK 0.3.0 unconfirmed|"));
    CHECK(boots("OK 0.2.0 confirmed|"));

    /* 버전을 낮출 수 있다 */
    CHECK(!strcmp(upload(v1, v1.len, 0), SENT) && boots("OK 0.1.0 unconfirmed|"));
    CHECK(!strcmp(command("C", 1), "OK|") && boots("OK 0.1.0 confirmed|"));

    printf("업데이트 PC 시험 통과 (가장 큰 앱 %u B)\n", (unsigned)big.len);
    return 0;
}
