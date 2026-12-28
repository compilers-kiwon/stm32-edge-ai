/* MCUboot 가 플래시를 다룰 때 부르는 함수들. 구현은 flash_map.c */
#ifndef FLASH_MAP_BACKEND_H
#define FLASH_MAP_BACKEND_H

#include <stdint.h>
#include "sysflash/sysflash.h"

struct flash_area {
    uint8_t fa_id;
    uint32_t fa_off; /* 플래시 시작(0x08000000)부터의 거리 */
    uint32_t fa_size;
};

struct flash_sector {
    uint32_t fs_off; /* 영역 시작부터의 거리 */
    uint32_t fs_size;
};

static inline uint8_t flash_area_get_id(const struct flash_area *fa) { return fa->fa_id; }
static inline uint8_t flash_area_get_device_id(const struct flash_area *fa) { (void)fa; return 0; }
static inline uint32_t flash_area_get_off(const struct flash_area *fa) { return fa->fa_off; }
static inline uint32_t flash_area_get_size(const struct flash_area *fa) { return fa->fa_size; }
static inline uint32_t flash_area_align(const struct flash_area *fa) { (void)fa; return 16; }
static inline uint8_t flash_area_erased_val(const struct flash_area *fa) { (void)fa; return 0xFF; }
static inline uint32_t flash_sector_get_off(const struct flash_sector *fs) { return fs->fs_off; }
static inline uint32_t flash_sector_get_size(const struct flash_sector *fs) { return fs->fs_size; }

int flash_area_open(uint8_t id, const struct flash_area **fa);
void flash_area_close(const struct flash_area *fa);
int flash_area_read(const struct flash_area *fa, uint32_t off, void *dst, uint32_t len);
int flash_area_write(const struct flash_area *fa, uint32_t off, const void *src, uint32_t len);
int flash_area_erase(const struct flash_area *fa, uint32_t off, uint32_t len);
int flash_area_get_sector(const struct flash_area *fa, uint32_t off, struct flash_sector *fs);
int flash_area_get_sectors(int id, uint32_t *count, struct flash_sector *sectors);
int flash_area_id_from_multi_image_slot(int image, int slot);
int flash_area_id_from_image_slot(int slot);
int flash_area_id_to_multi_image_slot(int image, int id);
int flash_device_base(uint8_t device, uintptr_t *base);

/* NMI_Handler 에서 부른다. 플래시 이중 ECC 오류였으면 처리하고 1 을 돌려준다. */
int flash_map_nmi(void);

#endif
