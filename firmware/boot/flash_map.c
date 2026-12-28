/* MCUboot 의 flash_area_* 를 ST HAL 플래시 드라이버로 잇는다. 부트로더와 앱이 함께 쓴다. */
#include <string.h>
#include "stm32h5xx_hal.h"
#include "flash_map_backend/flash_map_backend.h"

static const struct flash_area areas[] = {
    { FLASH_AREA_SLOT0, SLOT0_OFFSET, SLOT0_SIZE },
    { FLASH_AREA_SLOT1, SLOT1_OFFSET, SLOT1_SIZE },
};

static volatile uint32_t ecc_errors;

int flash_map_nmi(void)
{
    if (!__HAL_FLASH_GET_FLAG(FLASH_FLAG_ECCD)) return 0;
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_ECCD);
    ecc_errors++;
    return 1;
}

static int in_range(const struct flash_area *fa, uint32_t off, uint32_t len)
{
    return off <= fa->fa_size && len <= fa->fa_size - off;
}

/* 쓰거나 지운 뒤 캐시에 남은 옛 값을 버린다. 부트로더는 캐시를 쓰지 않아 HAL 에 이 모듈이 없다. */
static int finish(HAL_StatusTypeDef status)
{
    HAL_FLASH_Lock();
#ifdef HAL_ICACHE_MODULE_ENABLED
    if (ICACHE->CR & ICACHE_CR_EN) HAL_ICACHE_Invalidate();
#endif
    return status == HAL_OK ? 0 : -1;
}

int flash_area_open(uint8_t id, const struct flash_area **fa)
{
    for (unsigned i = 0; i < sizeof areas / sizeof areas[0]; i++) {
        if (areas[i].fa_id == id) {
            *fa = &areas[i];
            return 0;
        }
    }
    return -1;
}

void flash_area_close(const struct flash_area *fa)
{
    (void)fa;
}

int flash_area_read(const struct flash_area *fa, uint32_t off, void *dst, uint32_t len)
{
    if (!in_range(fa, off, len)) return -1;
    ecc_errors = 0;
    memcpy(dst, (const void *)(FLASH_BASE + fa->fa_off + off), len);
    __DSB();
    __ISB();
    /* 쓰다가 전원이 끊긴 16바이트는 ECC 가 맞지 않는다. ST 예제처럼 0 으로 읽어,
     * MCUboot 가 "지워진 상태가 아닌 잘못된 값"으로 보고 이어서 복구하게 한다. */
    if (ecc_errors) memset(dst, 0, len);
    return 0;
}

int flash_area_write(const struct flash_area *fa, uint32_t off, const void *src, uint32_t len)
{
    if (!in_range(fa, off, len) || off % 16 || len % 16) return -1;
    uint32_t addr = FLASH_BASE + fa->fa_off + off;
    const uint8_t *p = src;
    HAL_StatusTypeDef status = HAL_FLASH_Unlock();
    for (uint32_t i = 0; i < len && status == HAL_OK; i += 16) {
        uint32_t quad[4]; /* HAL 은 4바이트 정렬된 원본을 바란다 */
        memcpy(quad, p + i, 16);
        status = HAL_FLASH_Program(FLASH_TYPEPROGRAM_QUADWORD, addr + i, (uint32_t)quad);
    }
    return finish(status);
}

int flash_area_erase(const struct flash_area *fa, uint32_t off, uint32_t len)
{
    if (!in_range(fa, off, len) || off % FLASH_SECTOR_BYTES || len % FLASH_SECTOR_BYTES) return -1;
    /* 뱅크를 맞바꾼 상태면 주소와 뱅크 번호가 어긋나 부트로더를 지울 수 있다. */
    if (FLASH->OPTSR_CUR & FLASH_OPTSR_SWAP_BANK) return -1;
    if (len == 0) return 0;
    uint32_t sector = (fa->fa_off + off) / FLASH_SECTOR_BYTES;
    FLASH_EraseInitTypeDef e = {
        .TypeErase = FLASH_TYPEERASE_SECTORS,
        .Banks = sector < FLASH_SECTOR_NB ? FLASH_BANK_1 : FLASH_BANK_2, /* 한 슬롯은 한 뱅크 안에 있다 */
        .Sector = sector % FLASH_SECTOR_NB,
        .NbSectors = len / FLASH_SECTOR_BYTES,
    };
    uint32_t bad;
    HAL_StatusTypeDef status = HAL_FLASH_Unlock();
    if (status == HAL_OK) status = HAL_FLASHEx_Erase(&e, &bad);
    return finish(status);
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
    if (flash_area_open((uint8_t)id, &fa)) return -1;
    uint32_t n = fa->fa_size / FLASH_SECTOR_BYTES;
    if (n > *count) return -1;
    for (uint32_t i = 0; i < n; i++) flash_area_get_sector(fa, i * FLASH_SECTOR_BYTES, &sectors[i]);
    *count = n;
    return 0;
}

int flash_area_id_from_multi_image_slot(int image, int slot)
{
    return slot == 0 ? FLASH_AREA_IMAGE_PRIMARY(image) : slot == 1 ? FLASH_AREA_IMAGE_SECONDARY(image) : 255;
}

int flash_area_id_from_image_slot(int slot)
{
    return flash_area_id_from_multi_image_slot(0, slot);
}

int flash_area_id_to_multi_image_slot(int image, int id)
{
    return id == FLASH_AREA_IMAGE_PRIMARY(image) ? 0 : id == FLASH_AREA_IMAGE_SECONDARY(image) ? 1 : -1;
}

int flash_device_base(uint8_t device, uintptr_t *base)
{
    if (device != 0) return -1;
    *base = FLASH_BASE;
    return 0;
}
