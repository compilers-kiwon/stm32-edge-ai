/* MCUboot 로 서명을 검사하고(필요하면 슬롯을 교체하고) 앱으로 넘어간다.
 * 클럭은 리셋 기본값 그대로 쓰고 캐시와 USB 는 켜지 않는다. */
#include "stm32h5xx_hal.h"
#include "bootutil/bootutil.h"
#include "bootutil/image.h"
#include "bootutil/sign_key.h"
#include "flash_map_backend/flash_map_backend.h"

extern const unsigned char ecdsa_pub_key[]; /* pubkey.c, imgtool getpub 로 만든다 */
extern const unsigned int ecdsa_pub_key_len;
const struct bootutil_key bootutil_keys[] = { { ecdsa_pub_key, &ecdsa_pub_key_len } };
const int bootutil_key_cnt = 1;

#define TRIAL_SECONDS 60

/* 멈춘 이유. LED 배선을 모르므로 ST-Link 로 이 변수를 읽는다. */
enum { BOOT_RUNNING = 0xB0070001, BOOT_NO_VALID_IMAGE, BOOT_BAD_VECTOR, BOOT_ASSERT, BOOT_FAULT };
volatile uint32_t boot_status;

static void stop(uint32_t why)
{
    boot_status = why;
    for (;;) { }
}

void __assert_func(const char *file, int line, const char *func, const char *expr)
{
    (void)file; (void)line; (void)func; (void)expr;
    stop(BOOT_ASSERT);
    __builtin_unreachable();
}

/* tinycrypt 가 서명을 만들 때만 쓰는 난수. 부트로더는 검사만 하므로 늘 실패(0)를 돌려준다. */
int default_CSPRNG(uint8_t *dest, unsigned int size)
{
    (void)dest; (void)size;
    return 0;
}

void SysTick_Handler(void) { HAL_IncTick(); }
void NMI_Handler(void) { if (!flash_map_nmi()) stop(BOOT_FAULT); }
void HardFault_Handler(void) { stop(BOOT_FAULT); }

/* 확정 전 앱으로 넘어갈 때만 켠다. TRIAL_SECONDS 안에 확정되지 않으면 리셋되고, 다음 부팅에서
 * MCUboot 가 이전 앱으로 되돌린다. 고장 난 앱은 스스로 켜지 못할 수 있어 여기서 켠다.
 * 한 번 켜면 리셋할 때까지 끌 수 없으므로, 확정한 앱은 그 부팅 동안 계속 초기화해야 한다. */
static void start_watchdog(void)
{
    IWDG->KR = 0xCCCC; /* 켜기 */
    IWDG->KR = 0x5555; /* 설정 바꾸기 허용 */
    IWDG->PR = IWDG_PR_PR_3; /* 약 32 kHz / 1024 */
    IWDG->RLR = TRIAL_SECONDS * LSI_VALUE / 1024;
    while (IWDG->SR & (IWDG_SR_PVU | IWDG_SR_RVU)) { }
    IWDG->KR = 0xAAAA; /* 처음부터 다시 세기 */
}

static void jump(uint32_t vectors)
{
    uint32_t sp = ((const uint32_t *)vectors)[0], pc = ((const uint32_t *)vectors)[1];
    if (sp <= SRAM1_BASE || sp > SRAM1_BASE + 640 * 1024 || (sp & 7) ||
        pc < vectors || pc >= FLASH_BASE + SLOT0_OFFSET + SLOT0_SIZE || !(pc & 1)) stop(BOOT_BAD_VECTOR);

    /* 부트로더가 켠 것은 SysTick 하나다. 끄고, 걸려 있던 요청도 지운다. */
    SysTick->CTRL = 0;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
    SCB->VTOR = vectors;
    __set_MSPLIM(0);
    __DSB();
    __ISB();
    __asm volatile("msr msp, %0\n bx %1" : : "r"(sp), "r"(pc));
    __builtin_unreachable();
}

int main(void)
{
    /* 사이클 카운터를 0 부터 돌린다. 앱이 시작하자마자 읽으면 부팅에 걸린 사이클 수다. */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    boot_status = BOOT_RUNNING;
    HAL_Init();

    struct boot_rsp rsp;
    FIH_DECLARE(ok, FIH_FAILURE);
    FIH_CALL(boot_go, ok, &rsp);
    if (FIH_NOT_EQ(ok, FIH_SUCCESS)) stop(BOOT_NO_VALID_IMAGE);

    if (boot_swap_type() == BOOT_SWAP_TYPE_REVERT) start_watchdog(); /* 다음 리셋에 되돌아갈 앱이다 */

    jump(FLASH_BASE + rsp.br_image_off + rsp.br_hdr->ih_hdr_size);
}
