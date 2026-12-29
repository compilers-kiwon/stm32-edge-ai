#include <stdio.h>
#include <string.h>
#include "bootutil/bootutil_public.h"
#include "bootutil/image.h"
#include "flash_map_backend/flash_map_backend.h"
#include "crash.h"
#include "update.h"

#define IMAGE_OFFSET (FLASH_SECTOR_BYTES)              /* swap using offset: 새 이미지는 둘째 섹터부터 */
#define IMAGE_MAX    (SLOT0_SIZE - FLASH_SECTOR_BYTES) /* 마지막 섹터는 교체 상태 자리 */

static uint8_t buf[1024];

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

/* 성공하면 NULL, 아니면 답할 오류. 끝까지 성공해야만 교체를 요청한다. */
static const char *receive(void)
{
    const struct flash_area *fa;
    uint32_t head[2], n, crc = 0; /* 크기, CRC32. 둘 다 리틀엔디언 */

    if (!io_read(head, sizeof head)) return "ERR timeout";
    uint32_t size = head[0];
    if (size == 0 || size > IMAGE_MAX) return "ERR size";
    if (will_revert()) return "ERR not confirmed"; /* 슬롯 1 에 되돌아갈 앱이 있다 */
    if (flash_area_open(FLASH_AREA_SLOT1, &fa)) return "ERR flash";

    for (uint32_t off = 0; off < fa->fa_size; off += FLASH_SECTOR_BYTES) {
        if (flash_area_erase(fa, off, FLASH_SECTOR_BYTES)) return "ERR erase";
        io_poll();
        io_feed();
    }
    io_reply("OK ready");

    for (uint32_t off = 0; off < size; off += n) {
        n = size - off < sizeof buf ? size - off : sizeof buf;
        io_feed();
        memset(buf, 0xFF, sizeof buf); /* 끝을 16바이트에 맞출 때 남는 자리 */
        if (!io_read(buf, n)) return "ERR timeout";
        if (flash_area_write(fa, IMAGE_OFFSET + off, buf, (n + 15) & ~15u)) {
            while (io_read(buf, 1)) { } /* 남은 이미지를 명령으로 읽지 않게 버린다 */
            return "ERR write";
        }
    }
    for (uint32_t off = 0; off < size; off += n) {
        n = size - off < sizeof buf ? size - off : sizeof buf;
        if (flash_area_read(fa, IMAGE_OFFSET + off, buf, n)) return "ERR read";
        crc = crc32(crc, buf, n);
    }
    if (crc != head[1]) return "ERR crc";
    return boot_set_pending(0) ? "ERR pending" : NULL; /* 0: 한 번만 시험 */
}

void update_poll(void)
{
    char cmd, line[48];
    /* 확정 전에는 일부러 초기화하지 않는다. 60초 안에 확정되지 않으면 리셋되고 이전 앱으로 돌아간다.
     * 확정한 뒤에도 멈춘 태스크가 있으면 초기화하지 않는다. */
    if (tasks_ok() && !will_revert()) io_feed();
    if (!io_command(&cmd)) return;

    if (cmd == 'I') {
        const struct flash_area *fa;
        struct image_header h;
        if (flash_area_open(FLASH_AREA_SLOT0, &fa) || flash_area_read(fa, 0, &h, sizeof h)) {
            io_reply("ERR flash");
            return;
        }
        snprintf(line, sizeof line, "OK %u.%u.%u %s%s", h.ih_ver.iv_major, h.ih_ver.iv_minor,
                 h.ih_ver.iv_revision, will_revert() ? "unconfirmed" : "confirmed",
                 tasks_ok() ? "" : " stalled");
        io_reply(line);
    } else if (cmd == 'C') {
        if (!tasks_ok()) io_reply("ERR stalled");
        else io_reply(boot_set_confirmed() || will_revert() ? "ERR confirm" : "OK");
    } else if (cmd == 'U') { /* 멈춤이어도 받는다. 거부하면 확정한 앱이 멈췄을 때 USB 로 고칠 길이 없다 */
        const char *err = receive();
        io_reply(err ? err : "OK");
        if (!err) io_reset();
    } else if (!crash_command(cmd)) {
        app_command(cmd);
    }
}
