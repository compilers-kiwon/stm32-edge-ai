/* TinyUSB 연결: USB 시리얼 장치 정보와 바이트 주고받기. 클럭과 핀은 CubeMX 코드가 켠다. */
#include <string.h>
#include "stm32h5xx_hal.h"
#include "tusb.h"
#include "update.h"

#define TIMEOUT_MS (2000)

void app_main(void)
{
    const tusb_rhport_init_t init = { .role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL };
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk; /* io_cycles 가 쓰는 카운터를 켠다 */
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    tusb_init(0, &init);
    for (;;) update_poll();
}

uint32_t tusb_time_millis_api(void) { return HAL_GetTick(); }

void io_poll(void) { tud_task(); }

void io_feed(void) { IWDG->KR = 0xAAAA; } /* 워치독이 꺼져 있으면 아무 일도 없다 */

uint32_t io_cycles(void) { return DWT->CYCCNT; }

bool io_read(void *dst, uint32_t len)
{
    uint8_t *p = dst;
    uint32_t last = HAL_GetTick();
    while (len) {
        tud_task();
        uint32_t n = tud_cdc_read(p, len);
        p += n;
        len -= n;
        if (n) last = HAL_GetTick();
        else if (HAL_GetTick() - last > TIMEOUT_MS) return false;
    }
    return true;
}

void io_reply(const char *line)
{
    tud_cdc_write_str(line);
    tud_cdc_write_str("\r\n");
    tud_cdc_write_flush();
    tud_task();
}

void io_reset(void)
{
    for (uint32_t start = HAL_GetTick(); HAL_GetTick() - start < 100;) tud_task();
    tud_disconnect();
    HAL_Delay(100); /* PC 가 뽑힌 것으로 알아챌 시간 */
    NVIC_SystemReset();
}

/* ---- 장치 정보 ---- */

static const tusb_desc_device_t device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC, /* 인터페이스 둘(제어, 데이터)을 하나로 묶는다 */
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = 0xCAFE, /* TinyUSB 예제의 시험용 번호. update.py 가 이 번호로 보드를 찾는다 */
    .idProduct = 0x4001,
    .bcdDevice = 0x0100,
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 3,
    .bNumConfigurations = 1,
};

#define CONFIG_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN)
static const uint8_t configuration[] = {
    TUD_CONFIG_DESCRIPTOR(1, 2, 0, CONFIG_LEN, 0x00, 100),
    TUD_CDC_DESCRIPTOR(0, 0, 0x81, 16, 0x02, 0x82, 64),
};

/* 일련번호는 고정이다. 이 칩은 ICACHE 를 켠 뒤 고유번호를 읽으면 HardFault 가 난다. */
static const char *const strings[] = { NULL, "stm32-edge-ai", "H563 app", "H563-0001" };

const uint8_t *tud_descriptor_device_cb(void) { return (const uint8_t *)&device; }

const uint8_t *tud_descriptor_configuration_cb(uint8_t index)
{
    (void)index;
    return configuration;
}

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    static uint16_t desc[33];
    uint32_t n = 1;
    (void)langid;
    if (index == 0) {
        desc[1] = 0x0409; /* 영어 */
    } else {
        if (index >= TU_ARRAY_SIZE(strings)) return NULL;
        for (n = 0; n < TU_ARRAY_SIZE(desc) - 1 && strings[index][n]; n++) desc[1 + n] = (uint8_t)strings[index][n];
    }
    desc[0] = (uint16_t)(TUSB_DESC_STRING << 8 | (2 * n + 2));
    return desc;
}
