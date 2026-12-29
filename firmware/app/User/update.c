#include <string.h>
#include "bootutil/bootutil_public.h"
#include "bootutil/image.h"
#include "flash_map_backend/flash_map_backend.h"
#include "crash.h"
#include "log.h"
#include "update.h"

#define IMAGE_OFFSET (FLASH_SECTOR_BYTES)              /* swap using offset: 새 이미지는 둘째 섹터부터 */
#define IMAGE_MAX    (SLOT0_SIZE - FLASH_SECTOR_BYTES) /* 마지막 섹터는 교체 상태 자리 */

static uint8_t buf[1024];
static uint32_t left; /* 지금 메시지의 값에서 아직 읽지 않은 바이트 수 */

uint32_t crc32(uint32_t crc, const uint8_t *p, uint32_t len) /* zlib.crc32 와 같은 식 */
{
    for (crc = ~crc; len--; p++) {
        crc ^= *p;
        for (int i = 0; i < 8; i++) crc = crc >> 1 ^ (0xEDB88320u & -(crc & 1));
    }
    return ~crc;
}

/* 지금 앱이 확정되지 않아 다음 리셋에 이전 앱으로 돌아갈 상태인가.
 * ST-Link 로 구운 앱은 교체 기록이 없어 확정된 것으로 친다. */
static bool will_revert(void)
{
    return boot_swap_type() == BOOT_SWAP_TYPE_REVERT;
}

uint8_t msg_read(void *dst, uint32_t len)
{
    if (len > left) return ST_LENGTH;
    left -= len;
    if (io_read(dst, len)) return ST_OK;
    left = 0; /* 나머지도 오지 않는다 */
    return ST_TIMEOUT;
}

/* 종류 다음에 오는 길이를 읽는다 */
static bool read_length(void)
{
    uint16_t len;
    if (!io_read(&len, sizeof len)) return false;
    left = len;
    return true;
}

/* 지금 메시지에서 읽지 않은 값을 버린다 */
static void skip(void)
{
    while (left) msg_read(buf, left < sizeof buf ? left : sizeof buf);
}

/* 새 앱을 받는다. 끝까지 성공해야만 교체를 요청한다. 돌려주는 상태는 *type 의 답이다: 지우기까지는 UPDATE, 그 뒤는 DATA */
static uint8_t receive(uint8_t *type)
{
    const struct flash_area *fa;
    uint32_t head[2], n, crc = 0; /* 크기, CRC32 */
    uint8_t t, st = msg_read(head, sizeof head);

    if (st) return st;
    skip();
    uint32_t size = head[0];
    if (size == 0 || size > IMAGE_MAX) return ST_SIZE;
    if (will_revert()) return ST_NOT_CONFIRMED; /* 슬롯 1 에 되돌아갈 앱이 있다 */
    if (flash_area_open(FLASH_AREA_SLOT1, &fa)) return ST_OPEN;
    LOGI("update started: %u B", (unsigned)size);

    for (uint32_t off = 0; off < fa->fa_size; off += FLASH_SECTOR_BYTES) {
        if (flash_area_erase(fa, off, FLASH_SECTOR_BYTES)) return ST_ERASE;
        io_poll();
        io_feed();
    }
    LOGI("update: erased, receiving");
    io_status(*type, ST_OK);
    *type = MSG_DATA;

    for (uint32_t off = 0; off < size; off += n) {
        io_feed();
        if (!io_read(&t, 1) || !read_length()) return ST_TIMEOUT;
        n = left;
        if (t != MSG_DATA || n == 0 || n > sizeof buf || n > size - off || (n % 16 && n != size - off)) return ST_LENGTH;
        memset(buf, 0xFF, sizeof buf); /* 끝을 16바이트에 맞출 때 남는 자리 */
        if ((st = msg_read(buf, n))) return st;
        if (flash_area_write(fa, IMAGE_OFFSET + off, buf, (n + 15) & ~15u)) return ST_WRITE;
    }
    LOGI("update: received, checking CRC");
    for (uint32_t off = 0; off < size; off += n) {
        n = size - off < sizeof buf ? size - off : sizeof buf;
        if (flash_area_read(fa, IMAGE_OFFSET + off, buf, n)) return ST_READ;
        crc = crc32(crc, buf, n);
    }
    if (crc != head[1]) return ST_CRC;
    return boot_set_pending(0) ? ST_PENDING : ST_OK; /* 0: 한 번만 시험 */
}

static void send_info(void)
{
    const struct flash_area *fa;
    struct image_header h;
    if (flash_area_open(FLASH_AREA_SLOT0, &fa) || flash_area_read(fa, 0, &h, sizeof h)) {
        io_status(MSG_INFO, ST_OPEN);
        return;
    }
    const msg_info_t m = { ST_OK, h.ih_ver.iv_major, h.ih_ver.iv_minor, h.ih_ver.iv_revision,
                           (uint8_t)((will_revert() ? 0 : 1) | (tasks_ok() ? 0 : 2)), app_out_size() };
    io_send(MSG_INFO | MSG_REPLY, &m, sizeof m);
}

void update_poll(void)
{
    uint8_t type, st;
    /* 확정 전에는 일부러 초기화하지 않는다. 60초 안에 확정되지 않으면 리셋되고 이전 앱으로 돌아간다.
     * 확정한 뒤에도 멈춘 태스크가 있으면 초기화하지 않는다. */
    if (tasks_ok() && !will_revert()) io_feed();
    if (!io_command(&type) || !read_length()) return;
    log_rx(type);

    if (type == MSG_INFO) {
        send_info();
    } else if (type == MSG_CONFIRM) {
        st = !tasks_ok() ? ST_STALLED : boot_set_confirmed() || will_revert() ? ST_CONFIRM : ST_OK;
        if (st) LOGE("confirm failed: ST_%u", st);
        else LOGI("confirmed");
        io_status(type, st);
    } else if (type == MSG_UPDATE) { /* 멈춤이어도 받는다. 거부하면 확정한 앱이 멈췄을 때 USB 로 고칠 길이 없다 */
        st = receive(&type);
        if (st) LOGE("update failed: ST_%u", st);
        io_status(type, st);
        if (!st) io_reset();
    } else if (type == MSG_DATA) {
        /* 실패한 업데이트의 남은 조각. 실패는 이미 답했다 */
    } else if (!crash_command(type) && !log_command(type) && !app_command(type)) {
        io_status(type, ST_UNKNOWN);
    }
    skip();
}
