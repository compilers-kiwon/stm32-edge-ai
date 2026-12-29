/* 크래시 덤프(crash.h). __arm__ 구역은 보드에서만 빌드한다. 나머지는 test_update.c 가 PC 에서 시험한다. */
#include <stddef.h>
#include <string.h>
#include "crash.h"
#include "flash_map_backend/flash_map_backend.h"
#include "log.h"
#include "update.h"

/* 리셋해도 남는 RAM. 부트로더의 변수(맨 앞)와 스택(맨 뒤)을 피한 자리이고, 폴트 처리기의 스택이 바로 뒤에 온다.
 * 폴트부터 다음 부팅까지만 쓰므로 링커에서 떼어 두지 않는다. 변수가 여기까지 커지면 링커가 멈춘다. */
#define RAM_COPY  (0x20050000)
#define STACK_TOP (0x20060000)

#ifdef __arm__
#define COPY ((crash_t *)RAM_COPY)
#else
extern uint8_t crash_ram[];
#define COPY ((crash_t *)crash_ram)
#endif

static const struct flash_area area = { 255, CRASH_OFFSET, CRASH_SIZE };

static uint32_t crc(const crash_t *c)
{
    return crc32(0, (const uint8_t *)&c->lost, c->size - offsetof(crash_t, lost));
}

static bool valid(const crash_t *c)
{
    return c->magic == CRASH_MAGIC && c->size >= sizeof *c && c->size <= CRASH_SIZE;
}

/* 플래시에 덤프가 있으면 그 머리를 head 에 읽는다 */
static bool stored(crash_t *head)
{
    return !flash_area_read(&area, 0, head, sizeof *head) && valid(head);
}

void crash_store(void)
{
    crash_t *c = COPY, old;
    uint32_t first[4];

    if (!valid(c)) return;
    memcpy(first, c, sizeof first);
    c->magic = 0; /* 저장하다가 죽어도 같은 덤프를 다시 저장하지 않는다 */
    if (crc(c) != c->crc) return;
    if (stored(&old)) {
        LOGW("previous boot crashed, dump dropped (an unread one is kept)");
        return;
    }
    /* magic 이 든 앞 16바이트를 마지막에 쓴다. 도중에 전원이 끊기면 덤프가 없는 것이 된다 */
    if (flash_area_erase(&area, 0, CRASH_SIZE) ||
        flash_area_write(&area, sizeof first, (const uint8_t *)c + sizeof first, ((c->size + 15) & ~15u) - sizeof first) ||
        flash_area_write(&area, 0, first, sizeof first)) LOGE("previous boot crashed, saving the dump failed");
    else LOGW("previous boot crashed, dump saved (read it with crash.py)");
}

bool crash_command(uint8_t type)
{
    static uint8_t buf[1 + 240]; /* 상태와 덤프. 메시지 하나가 USB 송신 버퍼(256바이트) 안에 든다 */
    crash_t c;
    uint32_t arg, n = 0;

    if (type != MSG_CRASH_READ && type != MSG_CRASH_ERASE && type != MSG_CRASH_TEST) return false;
    buf[0] = msg_read(&arg, sizeof arg);
    if (buf[0] != ST_OK) {
        /* 그대로 답한다 */
    } else if (type == MSG_CRASH_TEST) {
        uint32_t kind = arg - 0xDEAD0000u;
        if (kind >= 1 && kind <= 4) crash_test(kind);
        else buf[0] = ST_KIND;
    } else if (!stored(&c)) {
        buf[0] = ST_NO_DUMP;
    } else if (type == MSG_CRASH_ERASE) {
        if (arg != c.crc) buf[0] = ST_CRC;
        else if (flash_area_erase(&area, 0, FLASH_SECTOR_BYTES)) buf[0] = ST_ERASE;
    } else {
        n = arg < c.size ? c.size - arg : 0;
        if (n > sizeof buf - 1) n = sizeof buf - 1;
        if (n && flash_area_read(&area, arg, buf + 1, n)) {
            buf[0] = ST_READ;
            n = 0;
        }
    }
    io_send(type | MSG_REPLY, buf, 1 + n);
    return true;
}

#ifdef __arm__
#include "FreeRTOS.h"
#include "stm32h5xx_hal.h"

#define RAM_END    (SRAM1_BASE + 640 * 1024)
#define MAIN_STACK (4096u) /* 메인 스택에서 남길 최대 크기 */

/* HardFault_Handler 가 곧바로 넘어온다. C 코드가 바꾸기 전에 r4~r11 을 적고, 넘쳤을 수도 있는 스택을 버린다 */
__attribute__((naked, used)) void crash_entry(void)
{
    __asm volatile(
        "mov   r3, #0           \n"
        "msr   msplim, r3       \n"
        "mrs   r0, msp          \n"
        "mov   r1, lr           \n"
        "ldr   r2, =%c0         \n"
        "stmia r2, {r4-r11}     \n"
        "ldr   r3, =%c1         \n"
        "mov   sp, r3           \n"
        "b     crash_save       \n"
        ".ltorg                 \n"
        :: "i"(RAM_COPY + offsetof(crash_t, r) + 4 * sizeof(uint32_t)), "i"(STACK_TOP));
}

static bool in_ram(uint32_t addr, uint32_t len)
{
    return addr % 4 == 0 && addr >= SRAM1_BASE && addr <= RAM_END && len <= RAM_END - addr;
}

/* HardFault 안이라 여기서 또 폴트가 나면 코어가 영영 멈춘다. 스택 주소는 RAM 안인지 보고 읽는다 */
__attribute__((noreturn, used)) void crash_save(uint32_t msp, uint32_t exc_return)
{
    extern uint32_t _sdata, _ebss, _estack; /* 링커 스크립트 */
    extern const uint8_t _build_id[];
    crash_t *c = COPY;
    uint32_t psp = __get_PSP(), frame = exc_return & 4 ? psp : msp;

    c->magic = 0;
    if (in_ram(frame, 32)) { /* CPU 가 쌓은 r0~r3, r12, lr, pc, xpsr. FPU 를 썼으면 72바이트가 더 있다 */
        const uint32_t *f = (const uint32_t *)frame;
        memcpy(c->r, f, 16);
        c->r[12] = f[4];
        c->lr = f[5];
        c->pc = f[6];
        c->xpsr = f[7];
        c->sp = frame + (exc_return & 0x10 ? 32 : 104) + (f[7] >> 9 & 1) * 4; /* 9번 비트: 8바이트에 맞추느라 4를 더 뺐다 */
    } else {
        memset(c->r, 0, 16);
        c->r[12] = c->lr = c->pc = c->xpsr = 0;
        c->sp = frame;
    }
    c->exc_return = exc_return;
    c->msp = msp;
    c->psp = psp;
    c->psplim = __get_PSPLIM();
    c->basepri = __get_BASEPRI();
    c->cfsr = SCB->CFSR;
    c->hfsr = SCB->HFSR;
    c->mmfar = SCB->MMFAR;
    c->bfar = SCB->BFAR;
    memcpy(c->build_id, _build_id + 16, sizeof c->build_id); /* 앞 16바이트는 ELF note 의 머리 */
    c->millis = HAL_GetTick();

    uint32_t len = in_ram(msp, 0) ? (uint32_t)&_estack - msp : 0;
    c->seg[0].addr = msp;
    c->seg[0].size = len < MAIN_STACK ? len : MAIN_STACK;
    memcpy(c + 1, (const void *)msp, c->seg[0].size);

    uint32_t room = CRASH_SIZE - sizeof *c - c->seg[0].size;
    len = (uint32_t)&_ebss - (uint32_t)&_sdata;
    c->seg[1].addr = (uint32_t)&_sdata;
    c->seg[1].size = len < room ? len : room;
    c->lost = len - c->seg[1].size;
    memcpy((uint8_t *)(c + 1) + c->seg[0].size, &_sdata, c->seg[1].size);

    c->size = sizeof *c + c->seg[0].size + c->seg[1].size;
    c->crc = crc(c);
    c->magic = CRASH_MAGIC;
    NVIC_SystemReset(); /* DSB 가 들어 있어 위의 쓰기가 끝난 뒤 리셋한다 */
}

static uint32_t deep(uint32_t n)
{
    volatile uint32_t pad[16];
    pad[0] = n;
    return n ? deep(n - 1) + pad[0] : 0;
}

void crash_test(uint32_t kind)
{
    if (kind == 1) *(volatile uint32_t *)UID_BASE; /* 캐시를 켠 뒤 고유번호를 읽으면 버스 오류가 난다. 아무 주소나 폴트가 나지는 않는다(0xCCCCCCCC 는 나지 않았다) */
    if (kind == 2) configASSERT(0);
    if (kind == 3) deep(1000);
    if (kind == 4) pvPortMalloc(configTOTAL_HEAP_SIZE);
}
#endif
