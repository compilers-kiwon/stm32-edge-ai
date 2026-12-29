/* 로그(log.h). __arm__ 구역은 보드에서만 빌드한다. 나머지는 test_update.c 가 PC 에서 시험한다. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "log.h"
#include "update.h"

#ifdef __arm__
#include "stm32h5xx_hal.h"
/* FreeRTOS 의 임계 구역은 스케줄러가 뜨기 전에 쓰면 인터럽트를 막은 채로 남는다 */
static uint32_t lock(void)
{
    uint32_t key = __get_PRIMASK();
    __disable_irq();
    return key;
}
static void unlock(uint32_t key) { __set_PRIMASK(key); }
#else
static uint32_t lock(void) { return 0; }
static void unlock(uint32_t key) { (void)key; }
#endif

#define RING (4096) /* 2의 거듭제곱이어야 한다. head 와 tail 은 줄어들지 않고 2^32 에서 넘친다 */
#define HEAD (3)    /* 메시지의 종류와 길이 */
#define TEXT (96)
#define LINE (HEAD + sizeof(msg_log_t) + TEXT)

/* MSG_LOG_LINE 메시지를 그대로 잇는다. crash.py 가 덤프에서 이 이름과 모양으로 읽는다 */
struct {
    uint32_t head, tail; /* 다음에 쓸 자리, 가장 오래된 줄 */
    uint32_t seq;
    uint8_t data[RING];
} log_buf;

static uint32_t next;    /* 다음에 보낼 줄. tail 보다 뒤처지지 않는다 */
static volatile bool on; /* PC 가 요청했다 */
static uint8_t received; /* 마지막으로 받은 메시지의 종류. 0 이면 없다 */

static uint32_t line_size(uint32_t at)
{
    return HEAD + (log_buf.data[(at + 1) % RING] | (uint32_t)log_buf.data[(at + 2) % RING] << 8);
}

void log_put(char level, const char *fmt, ...)
{
    uint8_t m[LINE + 1]; /* 1: vsnprintf 가 끝에 붙이는 0 */
    va_list ap;
    va_start(ap, fmt);
    int len = vsnprintf((char *)m + HEAD + sizeof(msg_log_t), TEXT + 1, fmt, ap);
    va_end(ap);
    uint32_t n = sizeof(msg_log_t) + (len < 0 ? 0 : len > TEXT ? TEXT : len);
    m[0] = MSG_LOG_LINE;
    m[1] = (uint8_t)n;
    m[2] = 0;

    uint32_t key = lock(); /* 백여 바이트를 복사하는 동안만 */
    const msg_log_t h = { (uint16_t)log_buf.seq++, io_millis(), (uint8_t)level };
    memcpy(m + HEAD, &h, sizeof h);
    n += HEAD;
    while (log_buf.head + n - log_buf.tail > RING) log_buf.tail += line_size(log_buf.tail);
    if ((int32_t)(log_buf.tail - next) > 0) next = log_buf.tail;
    for (uint32_t i = 0; i < n; i++) log_buf.data[(log_buf.head + i) % RING] = m[i];
    log_buf.head += n;
    unlock(key);
    if (on) io_wake(EVT_LOG);
}

void log_rx(uint8_t type)
{
    static const char *const names[] = {
        [MSG_INFO] = "INFO", [MSG_UPDATE] = "UPDATE", [MSG_DATA] = "DATA", [MSG_CONFIRM] = "CONFIRM", [MSG_IMAGE] = "IMAGE",
        [MSG_CRASH_READ] = "CRASH_READ", [MSG_CRASH_ERASE] = "CRASH_ERASE", [MSG_CRASH_TEST] = "CRASH_TEST", [MSG_LOG] = "LOG",
    };
    if (type == received) return;
    received = type;
    if (type < sizeof names / sizeof *names && names[type]) LOGI("rx %s", names[type]);
    else LOGW("rx 0x%02x", type);
}

bool log_command(uint8_t type)
{
    if (type != MSG_LOG) return false;
    uint32_t key = lock();
    next = log_buf.tail;
    unlock(key);
    on = true; /* 답보다 먼저 켠다. 답하는 동안 PC 가 포트를 닫으면 log_stop 이 끈다 */
    io_status(type, ST_OK);
    return true;
}

void log_send(void)
{
    static uint8_t m[LINE];
    while (on && io_room() >= LINE) {
        uint32_t key = lock();
        uint32_t n = next == log_buf.head ? 0 : line_size(next);
        for (uint32_t i = 0; i < n; i++) m[i] = log_buf.data[(next + i) % RING];
        next += n;
        unlock(key);
        if (n == 0) return;
        io_send(m[0], m + HEAD, n - HEAD);
    }
}

void log_stop(void)
{
    on = false;
    received = 0;
}

#ifdef __arm__
#include "bootutil/bootutil_public.h"
#include "bootutil/image.h"
#include "flash_map_backend/flash_map_backend.h"

void log_boot(void)
{
    static const struct { uint32_t bit; const char *name; } why[] = {
        { RCC_RSR_BORRSTF, " power" }, { RCC_RSR_IWDGRSTF, " watchdog" }, { RCC_RSR_SFTRSTF, " software" }, { RCC_RSR_PINRSTF, " pin" },
    };
    const struct flash_area *fa;
    struct image_header h = { 0 };
    char text[48] = "";
    for (unsigned i = 0; i < sizeof why / sizeof *why; i++) if (RCC->RSR & why[i].bit) strcat(text, why[i].name);
    RCC->RSR = RCC_RSR_RMVF; /* 지우지 않으면 다음 리셋의 원인과 섞인다 */
    if (!flash_area_open(FLASH_AREA_SLOT0, &fa)) flash_area_read(fa, 0, &h, sizeof h);
    LOGI("%u.%u.%u %s started, %s, reset by:%s", h.ih_ver.iv_major, h.ih_ver.iv_minor, h.ih_ver.iv_revision,
         app_out_size() == 1 ? "INT8" : app_out_size() == 2 ? "INT16" : "FLOAT32",
         boot_swap_type() == BOOT_SWAP_TYPE_REVERT ? "unconfirmed" : "confirmed", text);
}
#endif
