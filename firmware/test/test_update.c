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
#include "../app/User/log.h"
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
static char replies[1024];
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
static int listening, lines; /* 로그를 요청했는가, 받은 줄 수 */
static msg_log_t line;       /* 마지막에 받은 줄. "rx " 로 시작하는 줄(받은 메시지)은 rx 에 따로 잇는다 */
static char text[97], rx[256];
static uint32_t room = 1 << 30, woken;
/* 답을 글자로 바꿔 replies 에 잇는다 */
static uint8_t replied; /* 마지막 답의 종류 */
void io_send(uint8_t type, const void *value, uint32_t len)
{
    static const char *const names[] = {
        [ST_UNKNOWN] = "unknown", [ST_LENGTH] = "length", [ST_TIMEOUT] = "timeout", [ST_STALLED] = "stalled", [ST_NOT_CONFIRMED] = "not confirmed",
        [ST_SIZE] = "size", [ST_CRC] = "crc", [ST_NO_DUMP] = "none", [ST_KIND] = "kind",
    };
    const uint8_t *p = value;
    char *s = replies + strlen(replies);
    if (type == MSG_LOG_LINE) {
        static uint16_t seq;
        msg_log_t h;
        uint32_t n = len - sizeof h;
        CHECK(listening && len >= sizeof h && n < sizeof text && 3 + len <= room);
        room -= 3 + len;
        memcpy(&h, p, sizeof h);
        CHECK(lines++ == 0 || h.seq == seq);
        seq = h.seq + 1;
        if (n > 3 && !memcmp(p + sizeof h, "rx ", 3)) {
            if (strlen(rx) + n + 2 > sizeof rx) rx[0] = 0;
            sprintf(rx + strlen(rx), "%.*s|", (int)n - 3, p + sizeof h + 3);
            return;
        }
        line = h;
        memcpy(text, p + sizeof h, n);
        text[n] = 0;
        return;
    }
    CHECK(type & MSG_REPLY && len >= 1);
    replied = type & ~MSG_REPLY;
    if (p[0]) {
        CHECK(len == 1);
        sprintf(s, "ERR %s|", p[0] <= ST_KIND && names[p[0]] ? names[p[0]] : "플래시");
    } else if (replied == MSG_INFO) {
        msg_info_t m;
        CHECK(len == sizeof m && len == 7);
        memcpy(&m, value, len);
        CHECK(m.out_size == 2);
        sprintf(s, "OK %u.%u.%u %s%s|", m.major, m.minor, m.revision, m.flags & 1 ? "confirmed" : "unconfirmed", m.flags & 2 ? " stalled" : "");
    } else if (replied == MSG_CRASH_READ) {
        s += sprintf(s, "OK ");
        for (uint32_t i = 1; i < len; i++) s += sprintf(s, "%02x", p[i]);
        strcpy(s, "|");
    } else {
        CHECK(len == 1);
        strcpy(s, replied == MSG_UPDATE ? "OK ready|" : "OK|");
    }
}
uint32_t io_room(void) { return room; }
void io_wake(uint32_t event) { woken |= event; }
void io_poll(void) { }
void io_feed(void) { feeds++; }
void io_reset(void) { resets++; }
uint32_t io_millis(void) { return now; }
bool io_command(uint8_t *type) { return io_read(type, 1); }
static uint8_t passed; /* 앱의 기능은 train/check.py 가 시험한다. 여기서는 넘어오는지만 본다 */
bool app_command(uint8_t type) { passed = type; return type == MSG_IMAGE; }
uint8_t app_out_size(void) { return 2; }

static void all_alive(void) { for (int i = 0; i < ALIVE_COUNT; i++) task_alive(i); }

/* PC 가 보낸 바이트를 넣고 메시지 하나를 처리한다 */
static const char *receive(const void *data, uint32_t len)
{
    replies[0] = 0;
    in = data;
    in_left = len;
    update_poll();
    log_send(); /* usb_task 와 같이 메시지 사이에서 부른다 */
    return replies;
}

/* 메시지 하나를 p 에 적고 그 끝을 돌려준다 */
static uint8_t *pack(uint8_t *p, uint8_t type, const void *value, uint32_t len)
{
    *p++ = type;
    *p++ = (uint8_t)len;
    *p++ = (uint8_t)(len >> 8);
    if (len) memcpy(p, value, len);
    return p + len;
}

static const char *request(uint8_t type, const void *value, uint32_t len)
{
    static uint8_t m[64];
    CHECK(len <= sizeof m - 3);
    receive(m, (uint32_t)(pack(m, type, value, len) - m));
    CHECK(in_left == 0); /* 읽지 않은 값도 버려야 한다 */
    return replies;
}
static const char *info(void) { return request(MSG_INFO, NULL, 0); }
static const char *confirm(void) { return request(MSG_CONFIRM, NULL, 0); }

/* ---- 로그(log.c) ---- */
/* 새 연결에서 로그를 요청해 남아 있는 줄을 모두 받는다. 마지막 줄의 글을 돌려준다 */
static const char *last_log(void)
{
    lines = 0;
    listening = 1;
    CHECK(!strcmp(request(MSG_LOG, NULL, 0), "OK|"));
    log_stop();
    listening = 0;
    return text;
}

static void test_log(void)
{
    /* 요청하기 전의 줄부터 순서대로 보내고, 그 뒤로는 생기는 대로 보낸다 */
    LOGI("먼저");
    receive("", 0);
    CHECK(woken == 0 && !strcmp(last_log(), "먼저") && line.level == 'I');
    listening = 1;
    lines = 0;
    request(MSG_LOG, NULL, 0);
    int n = lines;
    now = 1234;
    LOGW("하나 %d", 1);
    CHECK(woken == EVT_LOG);
    receive("", 0);
    CHECK(lines == n + 1 && line.level == 'W' && line.ms == 1234 && !strcmp(text, "하나 1"));

    /* 긴 글은 96바이트에서 자른다 */
    LOGI("%0200d", 0);
    receive("", 0);
    CHECK(lines == n + 2 && strlen(text) == 96);

    /* 보낼 자리가 모자라면 기다리지 않고 남겨 둔다 */
    room = 105;
    LOGE("둘");
    receive("", 0);
    CHECK(lines == n + 2);
    room = 1 << 30;
    receive("", 0);
    CHECK(lines == n + 3 && !strcmp(text, "둘"));

    /* PC 가 읽지 않는 동안 넘치면 오래된 줄부터 통째로 지운다. 남은 줄은 온전하고 이어져 있다 */
    for (int i = 0; i < 5000; i++) LOGI("%0*d", i % 97, i);
    lines = 0;
    receive("", 0);
    uint32_t sent = (1 << 30) - 3 - sizeof line - strlen("둘") - room;
    CHECK(sent <= 4096 && sent > 4096 - 106 && atoi(text) == 4999 && strlen(text) == 4999 % 97);

    /* PC 가 포트를 닫으면 보내지 않는다 */
    log_stop();
    listening = 0;
    woken = 0;
    LOGI("셋");
    receive("", 0);
    CHECK(woken == 0 && !strcmp(last_log(), "셋") && lines > 30);

    /* 받은 메시지는 종류가 바뀔 때만 적는다. 포트를 닫았다가 열면 같은 종류도 다시 적는다 */
    static const uint8_t image[4], bad[2];
    info();
    info();
    request(MSG_IMAGE, image, sizeof image);
    request(MSG_IMAGE, image, sizeof image);
    request(0x77, bad, sizeof bad);
    log_stop();
    request(0x77, bad, sizeof bad);
    rx[0] = 0;
    last_log();
    const char *end = "|INFO|IMAGE|0x77|0x77|LOG|";
    CHECK(strlen(rx) > strlen(end) && !strcmp(rx + strlen(rx) - strlen(end), end));
    passed = 0;
    now = 0;
    printf("로그 PC 시험 통과\n");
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

static const char *ask(uint8_t type, uint32_t arg) { return request(type, &arg, sizeof arg); }

/* CRASH_READ 로 끝까지 읽은 덤프가 want 와 같은가 */
static int reads(const uint8_t *want, uint32_t size)
{
    char line[512];
    for (uint32_t off = 0; off < size; off += 240) {
        int n = sprintf(line, "OK ");
        for (uint32_t i = off; i < size && i < off + 240; i++) n += sprintf(line + n, "%02x", want[i]);
        strcat(line, "|");
        if (strcmp(ask(MSG_CRASH_READ, off), line)) return 0;
    }
    return !strcmp(ask(MSG_CRASH_READ, size), "OK |") && !strcmp(ask(MSG_CRASH_READ, 0xFFFFFFFF), "OK |");
}

static void test_crash(void)
{
    static uint8_t first[CRASH_SIZE];
    crash_t *c = (crash_t *)crash_ram, *f = (crash_t *)first;

    /* 전원을 막 켜면 RAM 의 값은 아무것이나 될 수 있다 */
    memset(flash, 0xFF, sizeof flash);
    memset(written, 0, sizeof written);
    crash_store();
    CHECK(ops == 0 && !strcmp(ask(MSG_CRASH_READ, 0), "ERR none|") && !strcmp(ask(MSG_CRASH_ERASE, 0), "ERR none|"));
    fault(1000, 1);
    crash_ram[999] ^= 1;
    crash_store();
    fault(1000, 1);
    c->size = CRASH_SIZE + 1;
    crash_store();
    c->magic = CRASH_MAGIC;
    c->size = sizeof *c - 1;
    crash_store();
    CHECK(ops == 0 && !strcmp(ask(MSG_CRASH_READ, 0), "ERR none|"));

    /* 저장한다. 읽지 않은 덤프가 있으면 새 덤프로 덮어쓰지 않는다 */
    fault(CRASH_SIZE - 3, 1);
    memcpy(first, crash_ram, sizeof first);
    crash_store();
    CHECK(c->magic != CRASH_MAGIC && reads(first, f->size));
    long before = ops;
    fault(2000, 2);
    crash_store();
    CHECK(ops == before && c->magic != CRASH_MAGIC && reads(first, f->size));
    CHECK(strstr(last_log(), "dump dropped") && line.level == 'W');

    /* 받은 덤프의 CRC 를 대야 지운다. 지운 뒤에는 새 덤프를 저장한다 */
    CHECK(!strcmp(ask(MSG_CRASH_ERASE, f->crc ^ 1), "ERR crc|") && reads(first, f->size));
    CHECK(!strcmp(ask(MSG_CRASH_ERASE, f->crc), "OK|") && !strcmp(ask(MSG_CRASH_READ, 0), "ERR none|"));
    fault(sizeof *c, 3);
    memcpy(first, crash_ram, sizeof first);
    crash_store();
    CHECK(reads(first, sizeof *c) && strstr(last_log(), "dump saved"));

    /* 덜 온 메시지와 짧은 값은 버린다. 일부러 죽이는 메시지는 값이 맞아야 한다 */
    CHECK(!strcmp(receive((uint8_t[]){ MSG_CRASH_READ, 4, 0, 1, 2 }, 5), "ERR timeout|"));
    CHECK(!strcmp(request(MSG_CRASH_ERASE, &f->crc, 3), "ERR length|") && reads(first, sizeof *c));
    CHECK(!strcmp(ask(MSG_CRASH_TEST, 1), "ERR kind|") && killed == 0);
    CHECK(!strcmp(ask(MSG_CRASH_TEST, 0xDEAD0002), "OK|") && killed == 2);

    /* 지우고 저장하는 도중에 전원이 끊기면 덤프가 없거나 온전하다. 그 뒤의 덤프도 저장된다 */
    for (volatile long k = 0; k < 10; k++) { /* CRASH_ERASE 의 지우기 1번, 저장의 지우기 7번과 쓰기 2번 */
        ask(MSG_CRASH_ERASE, f->crc);
        fault(5000, 4);
        memcpy(first, crash_ram, sizeof first);
        crash_store();
        CHECK(reads(first, 5000));
        ops = 0;
        cut_at = k;
        if (!setjmp(power_off)) {
            ask(MSG_CRASH_ERASE, f->crc);
            fault(5000, 4);
            crash_store();
            CHECK(!"전원이 끊기지 않음");
        }
        cut_at = -1;
        memset(crash_ram, 0xA5, sizeof crash_ram); /* 전원이 끊기면 RAM 은 사라진다 */
        crash_store();
        if (strcmp(ask(MSG_CRASH_READ, 0), "ERR none|")) {
            CHECK(reads(first, 5000));
            ask(MSG_CRASH_ERASE, f->crc);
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
    struct image m = { calloc(1, SLOT1_SIZE), 0 };
    FILE *f = fopen(path, "rb");
    if (!f || !m.data) { printf("%s 를 열지 못함\n", path); exit(1); }
    m.len = (uint32_t)fread(m.data, 1, SLOT1_SIZE, f);
    fclose(f);
    return m;
}

/* 이미지를 step 바이트씩 나눠 보낸다. 이미지의 send 바이트까지만 보내고 끊는다 */
static const char *upload_by(struct image m, uint32_t send, uint32_t crc_error, uint32_t step)
{
    static uint8_t wire[SLOT1_SIZE + SLOT1_SIZE / 64];
    uint32_t head[2] = { m.len, crc32(0, m.data, m.len) ^ crc_error }, cut = 0;
    uint8_t *p = pack(wire, MSG_UPDATE, head, sizeof head);
    for (uint32_t off = 0; off < send; off += step) {
        uint32_t n = m.len - off < step ? m.len - off : step;
        p = pack(p, MSG_DATA, m.data + off, n);
        cut = off + n > send ? off + n - send : 0;
    }
    return receive(wire, (uint32_t)(p - wire) - cut);
}
static const char *upload(struct image m, uint32_t send, uint32_t crc_error) { return upload_by(m, send, crc_error, 1024); }

/* 실패한 업데이트의 남은 조각을 답 없이 버리는가 */
static int drains(void)
{
    char before[sizeof replies];
    strcpy(before, replies);
    CHECK(in_left > 0);
    while (in_left) update_poll();
    return !strcmp(replies, before);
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
    return strcmp(info(), expect) == 0;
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
    memcpy(flash + SLOT0_OFFSET, v1.data, v1.len);
}

/* 업데이트하고 확정, 다시 업데이트하고 확정하지 않아 되돌아가기 */
static void normal_use(void)
{
    CHECK(boots("OK 0.1.0 confirmed|"));
    CHECK(!strcmp(upload(v2, v2.len, 0), SENT) && boots("OK 0.2.0 unconfirmed|"));
    CHECK(!strcmp(confirm(), "OK|") && boots("OK 0.2.0 confirmed|"));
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
        if (strcmp(upload(v2, v2.len, 0), SENT) || !boots("OK 0.2.0 unconfirmed|") || strcmp(confirm(), "OK|") || !boots("OK 0.2.0 confirmed|")) {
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

    CHECK(crc32(0, (const uint8_t *)"123456789", 9) == 0xCBF43926u); /* 널리 쓰는 CRC-32 의 검산 값 */
    test_crash();
    factory();
    CHECK(boots("OK 0.1.0 confirmed|"));
    task_alive(ALIVE_INFER);
    CHECK(now == 0 && !strcmp(last_log(), "inferTask started")); /* 켜자마자(0 ms) 시작한 태스크도 적는다 */
    test_log();

    /* 업데이트에 쓰지 않는 메시지만 앱으로 넘긴다 */
    CHECK(passed == 0);
    CHECK(!strcmp(request(MSG_IMAGE, "그림", 6), "") && passed == MSG_IMAGE);

    /* 모르는 종류는 길이만큼 건너뛴다. 값 속의 바이트를 메시지로 읽지 않는다 */
    static const uint8_t unknown[] = { 0x77, 6, 0, MSG_CONFIRM, 0, 0, MSG_UPDATE, 0, 0, MSG_INFO, 0, 0 };
    CHECK(!strcmp(receive(unknown, sizeof unknown), "ERR unknown|") && replied == 0x77 && in_left == 3);
    update_poll();
    CHECK(!strcmp(replies, "ERR unknown|OK 0.1.0 confirmed|") && in_left == 0);
    /* 나중에 끝에 더한 항목은 버린다. 덜 온 머리는 답 없이 버린다 */
    CHECK(!strcmp(request(MSG_INFO, "새 항목", 10), "OK 0.1.0 confirmed|"));
    CHECK(!strcmp(receive("I", 1), "") && !strcmp(info(), "OK 0.1.0 confirmed|"));

    /* 업데이트. 확정 전에는 새 업데이트를 받지 않는다 */
    CHECK(!strcmp(upload(v2, v2.len, 0), SENT) && resets == 1);
    for (uint32_t i = 0; i < FLASH_SECTOR_BYTES; i++) CHECK(flash[SLOT1_OFFSET + i] == 0xFF);
    CHECK(!memcmp(flash + SLOT1_OFFSET + FLASH_SECTOR_BYTES, v2.data, v2.len));
    CHECK(boots("OK 0.2.0 unconfirmed|"));
    CHECK(!strcmp(upload(v1, v1.len, 0), "ERR not confirmed|") && replied == MSG_UPDATE && drains());

    /* 확정 전에는 워치독을 초기화하지 않아야 60초 뒤 리셋된다 */
    feeds = 0;
    info();
    receive("", 0);
    CHECK(feeds == 0);

    /* 확정하지 않고 리셋하면 되돌아간다 */
    CHECK(boots("OK 0.1.0 confirmed|"));
    CHECK(boots("OK 0.1.0 confirmed|"));

    /* 확정하면 리셋해도 남는다 */
    CHECK(!strcmp(upload(v2, v2.len, 0), SENT) && boots("OK 0.2.0 unconfirmed|"));
    /* 태스크가 멈추면 확정하지 않는다. 한 번도 부르지 않은 태스크도 멈춤이다 */
    now = 5001;
    task_alive(ALIVE_INFER); /* LED 는 부른 적이 없다 */
    CHECK(!strcmp(info(), "OK 0.2.0 unconfirmed stalled|"));
    long before = ops;
    CHECK(strstr(last_log(), "ledTask stalled")); /* 멈춤은 한 번만 적는다 */
    CHECK(!strcmp(confirm(), "ERR stalled|") && ops == before); /* 플래시에 쓰지 않는다 */
    CHECK(!strcmp(last_log(), "confirm failed: ST_6"));
    task_alive(ALIVE_LED);
    CHECK(!strcmp(info(), "OK 0.2.0 unconfirmed|"));
    CHECK(!strcmp(last_log(), "ledTask running again"));
    CHECK(!strcmp(confirm(), "OK|"));
    CHECK(!strcmp(last_log(), "confirmed"));
    receive("", 0);
    CHECK(feeds > 0); /* 확정하면 초기화를 시작한다 */
    CHECK(boots("OK 0.2.0 confirmed|"));

    /* 확정한 앱이 멈추면 워치독을 초기화하지 않지만 업데이트는 받는다 */
    now += 5000;
    CHECK(tasks_ok());
    now++;
    feeds = 0;
    CHECK(!strcmp(info(), "OK 0.2.0 confirmed stalled|"));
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
    CHECK(!strcmp(upload(v1, v1.len / 2, 0), "OK ready|ERR timeout|") && replied == MSG_DATA && boots("OK 0.2.0 confirmed|"));
    CHECK(!strcmp(upload(v1, v1.len, 1), "OK ready|ERR crc|") && boots("OK 0.2.0 confirmed|"));
    CHECK(!strcmp(last_log(), "update failed: ST_9") && line.level == 'E');
    uint32_t len = big.len;
    big.len = SLOT0_SIZE - FLASH_SECTOR_BYTES + 1;
    CHECK(!strcmp(upload(big, big.len, 0), "ERR size|") && drains());
    big.len = len;
    /* 16의 배수가 아니거나 너무 큰 조각, 업데이트 도중의 다른 메시지도 마찬가지다. 남은 조각은 답 없이 버린다 */
    CHECK(!strcmp(upload_by(v1, v1.len, 0, 1000), "OK ready|ERR length|") && drains() && boots("OK 0.2.0 confirmed|"));
    CHECK(!strcmp(upload_by(v1, v1.len, 0, 1040), "OK ready|ERR length|") && drains() && boots("OK 0.2.0 confirmed|"));
    uint8_t mixed[32], *end = pack(mixed, MSG_UPDATE, (uint32_t[]){ v1.len, 0 }, 8);
    end = pack(end, MSG_CONFIRM, NULL, 0);
    CHECK(!strcmp(receive(mixed, (uint32_t)(end - mixed)), "OK ready|ERR length|") && boots("OK 0.2.0 confirmed|"));
    CHECK(resets == 0);

    /* 슬롯을 꽉 채운 앱도 교체되고 되돌아간다 */
    CHECK(!strcmp(upload(big, big.len, 0), SENT) && boots("OK 0.3.0 unconfirmed|"));
    CHECK(boots("OK 0.2.0 confirmed|"));

    /* 버전을 낮출 수 있다 */
    CHECK(!strcmp(upload(v1, v1.len, 0), SENT) && boots("OK 0.1.0 unconfirmed|"));
    CHECK(!strcmp(confirm(), "OK|") && boots("OK 0.1.0 confirmed|"));

    printf("업데이트 PC 시험 통과 (가장 큰 앱 %u B)\n", (unsigned)big.len);
    return 0;
}
