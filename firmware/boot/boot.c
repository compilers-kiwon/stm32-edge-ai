/* MCUboot 로 서명을 검사하고(필요하면 슬롯을 교체하고) 앱으로 넘어간다.
 * CubeMX 가 만든 main() 이 초기화를 마치고 boot_main() 을 부른다. 클럭은 리셋 상태와 같은
 * HSI 32 MHz 이고 캐시와 USB 는 켜지 않는다(boot.ioc). */
#include "stm32h5xx_hal.h"
#include "bootutil/bootutil.h"
#include "bootutil/image.h"
#include "bootutil/sign_key.h"
#include "flash_map_backend/flash_map_backend.h"

extern const unsigned char ecdsa_pub_key[]; /* pubkey.c, imgtool getpub 로 만든다 */
extern const unsigned int ecdsa_pub_key_len;
const struct bootutil_key bootutil_keys[] = { { ecdsa_pub_key, &ecdsa_pub_key_len } };
const int bootutil_key_cnt = 1;

#define TRIAL_SECONDS (60)

/* 멈춘 이유. LED1~3 을 1, 2, 4 자리로 켠다.
 *   LED1: 실행할 앱 없음    LED2: 앱의 시작 주소 이상    LED1+LED2: assert    LED3: 폴트, HAL 오류
 * ST-Link 로 이 변수를 읽어도 된다. 0 이면 boot_main() 에 오기 전이다. */
enum { BOOT_RUNNING = 0xB0070001, BOOT_NO_VALID_IMAGE, BOOT_BAD_VECTOR, BOOT_ASSERT, BOOT_FAULT };
volatile uint32_t boot_status;

/* STEVAL-MKI109D 의 LED(PINMAP.md). 핀이 Low 일 때 켜진다. */
#define LED1 (GPIO_PIN_14)
#define LED2 (GPIO_PIN_13)
#define LED3 (GPIO_PIN_15)

/* 폴트 안에서도 부르므로 인터럽트나 시간에 기대지 않는다. LED 핀은 여기서만 건드린다. */
static void stop(uint32_t why)
{
    boot_status = why;
    uint32_t code = why - BOOT_RUNNING;
    uint32_t on = (code & 1 ? LED1 : 0) | (code & 2 ? LED2 : 0) | (code & 4 ? LED3 : 0);
    GPIO_InitTypeDef led = { .Pin = LED1 | LED2 | LED3, .Mode = GPIO_MODE_OUTPUT_PP };
    __HAL_RCC_GPIOE_CLK_ENABLE();
    GPIOE->BSRR = (led.Pin & ~on) | on << 16; /* 켤 것은 Low, 나머지는 High */
    HAL_GPIO_Init(GPIOE, &led);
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

/* Core/Src/stm32h5xx_it.c 의 NMI·HardFault 와 main.c 의 Error_Handler 가 부른다. */
void boot_fault(void) { stop(BOOT_FAULT); }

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

    /* 부트로더가 켠 인터럽트는 SysTick 하나다. 끄고, 걸려 있던 요청도 지운다. */
    SysTick->CTRL = 0;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
    SCB->VTOR = vectors;
    __set_MSPLIM(0);
    __DSB();
    __ISB();
    __asm volatile("msr msp, %0\n bx %1" : : "r"(sp), "r"(pc));
    __builtin_unreachable();
}

void boot_main(void)
{
    boot_status = BOOT_RUNNING;

    struct boot_rsp rsp;
    FIH_DECLARE(ok, FIH_FAILURE);
    FIH_CALL(boot_go, ok, &rsp);
    if (FIH_NOT_EQ(ok, FIH_SUCCESS)) stop(BOOT_NO_VALID_IMAGE);

    if (boot_swap_type() == BOOT_SWAP_TYPE_REVERT) start_watchdog(); /* 다음 리셋에 되돌아갈 앱이다 */

    jump(FLASH_BASE + rsp.br_image_off + rsp.br_hdr->ih_hdr_size);
}
