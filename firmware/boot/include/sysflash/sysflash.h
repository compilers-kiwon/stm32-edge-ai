/* 플래시 배치. README 의 "플래시 배치"와 같다.
 * 같은 값이 링커 스크립트 두 개와 build.py 에도 있고, build.py 가 서로 맞는지 검사한다. */
#ifndef SYSFLASH_H
#define SYSFLASH_H

#define FLASH_SECTOR_BYTES (0x2000u) /* 지우기 단위 8 KB */

#define SLOT0_OFFSET (0x010000u) /* 실행하는 앱: 960 KB */
#define SLOT0_SIZE   (0x0F0000u)
#define SLOT1_OFFSET (0x100000u) /* 새 앱을 받는 자리: swap using offset 이라 한 섹터 더 크다 */
#define SLOT1_SIZE   (0x0F2000u)
#define CRASH_OFFSET (0x1F2000u) /* 크래시 덤프: 앱만 쓴다(app/User/crash.c) */
#define CRASH_SIZE   (0x00E000u)

#define FLASH_AREA_SLOT0 (1)
#define FLASH_AREA_SLOT1 (2)

#define FLASH_AREA_IMAGE_PRIMARY(image)   ((image) == 0 ? FLASH_AREA_SLOT0 : 255)
#define FLASH_AREA_IMAGE_SECONDARY(image) ((image) == 0 ? FLASH_AREA_SLOT1 : 255)
#define FLASH_AREA_IMAGE_SCRATCH          (255) /* 쓰지 않는다 */

#endif
