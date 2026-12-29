/* USB 태스크와 TinyUSB 연결: USB 시리얼 장치 정보와 바이트 주고받기. 클럭과 핀은 CubeMX 코드가 켠다.
 * TinyUSB 는 이 태스크에서만 부른다. 다른 태스크는 큐에 넣고 io_wake 로 깨운다. */
#include "cmsis_os2.h"
#include "stm32h5xx_hal.h"
#include "tusb.h"
#include "infer.h"
#include "log.h"
#include "update.h"

#define TIMEOUT_MS (2000)
#define COMMAND_MS (1000)

extern osThreadId_t usbTaskHandle; /* app_freertos.c. CubeMX 가 만든다 */

static bool opened; /* PC 가 포트를 열고 있다 */
static bool gone; /* 지금 명령을 보낸 프로그램이 포트를 닫았다. 남은 그림을 기다리지 않고 답도 보내지 않는다 */

void usb_task(void *arg)
{
    const tusb_rhport_init_t init = { .role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL };
    (void)arg;
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk; /* io_cycles 가 쓰는 카운터를 켠다 */
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    tusb_init(0, &init);
    LOGI("usbTask started");
    for (;;) {
        app_results();
        log_send();
        update_poll();
    }
}

void io_wake(uint32_t event) { osThreadFlagsSet(usbTaskHandle, event); }

/* 쌓인 USB 일을 모두 처리한다. tud_task() 는 일이 생길 때까지 영원히 기다리므로 쓰지 않는다 */
void io_poll(void)
{
    do tud_task_ext(0, false); while (tud_task_event_ready());
}

/* 이벤트가 오거나 ms 가 지날 때까지 잔다. 자기 전에 생긴 이벤트는 남아 있어 놓치지 않는다. FreeRTOS 의 1틱이 1 ms 다 */
static void wait(uint32_t events, uint32_t ms)
{
    osThreadFlagsWait(events, osFlagsWaitAny, ms);
    io_poll();
}

/* PC 가 포트를 닫거나 USB 를 다시 연결했다. 앞 프로그램이 보내다 만 것과 받지 않은 답이 다음 프로그램에 섞이지 않게 버린다 */
static void closed(void)
{
    gone = true;
    opened = false;
    app_disconnect();
    log_stop();
    tud_cdc_read_flush();
    tud_cdc_write_clear();
}

void tud_cdc_line_state_cb(uint8_t itf, bool dtr, bool rts)
{
    (void)itf;
    (void)rts;
    if (dtr != opened) LOGI(dtr ? "port opened by PC" : "port closed by PC"); /* rts 만 바뀌어도 불린다 */
    opened = dtr;
    if (!dtr) closed();
}

void tud_mount_cb(void)
{
    LOGI("USB connected");
    closed();
}

/* 케이블을 뽑거나 PC 가 잠들면 불린다. 이 보드는 둘을 구별하지 못한다 */
void tud_suspend_cb(bool remote_wakeup)
{
    (void)remote_wakeup;
    LOGI("USB suspended");
}

void tud_resume_cb(void) { LOGI("USB resumed"); }

uint32_t io_millis(void) { return HAL_GetTick(); }

uint32_t tusb_time_millis_api(void) { return io_millis(); }

void io_feed(void) { IWDG->KR = 0xAAAA; } /* 워치독이 꺼져 있으면 아무 일도 없다 */

uint32_t io_cycles(void) { return DWT->CYCCNT; }

bool io_command(uint8_t *type)
{
    if (!tud_cdc_read(type, 1)) { /* 앞 명령을 처리하는 동안 이미 와 있으면 기다리지 않는다 */
        wait(EVT_USB | EVT_RESULT | EVT_LOG, COMMAND_MS);
        if (!tud_cdc_read(type, 1)) return false;
    }
    gone = false;
    return true;
}

bool io_read(void *dst, uint32_t len)
{
    uint8_t *p = dst;
    uint32_t last = io_millis();
    while (!gone) {
        uint32_t n = tud_cdc_read(p, len);
        p += n;
        len -= n;
        if (len == 0) return true;
        if (n) last = io_millis();
        uint32_t idle = io_millis() - last;
        if (idle > TIMEOUT_MS) return false;
        wait(EVT_USB, TIMEOUT_MS + 1 - idle);
    }
    return false;
}

/* 보낼 자리가 모자라면 start 부터 2초까지 PC 가 읽어 가기를 기다린다. 그래도 안 되면 나머지를 버린다 */
static void put(const uint8_t *p, uint32_t len, uint32_t start)
{
    while (!gone) {
        uint32_t n = tud_cdc_write(p, len);
        p += n;
        len -= n;
        uint32_t spent = io_millis() - start;
        if (len == 0 || spent > TIMEOUT_MS) return;
        tud_cdc_write_flush();
        wait(EVT_USB, TIMEOUT_MS + 1 - spent);
    }
}

void io_send(uint8_t type, const void *value, uint32_t len)
{
    const uint8_t head[] = { type, (uint8_t)len, (uint8_t)(len >> 8) };
    uint32_t start = io_millis();
    put(head, sizeof head, start);
    put(value, len, start);
    tud_cdc_write_flush();
    io_poll();
}

uint32_t io_room(void) { return tud_cdc_write_available(); }

void io_reset(void)
{
    for (uint32_t start = io_millis(); io_millis() - start < 100;) wait(EVT_USB, 10);
    tud_disconnect();
    osDelay(100); /* PC 가 뽑힌 것으로 알아챌 시간 */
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
