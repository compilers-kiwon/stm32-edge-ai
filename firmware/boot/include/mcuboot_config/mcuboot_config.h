/* MCUboot 설정. 부트로더와 앱(확정 표시를 쓸 때)이 함께 쓴다. */
#ifndef MCUBOOT_CONFIG_H
#define MCUBOOT_CONFIG_H

#define MCUBOOT_SIGN_EC256
#define MCUBOOT_USE_TINYCRYPT

#define MCUBOOT_SWAP_USING_OFFSET (1) /* 두 슬롯을 맞바꾼다. 확정하지 않으면 되돌아간다 */
#define MCUBOOT_BOOT_MAX_ALIGN (16)  /* H563 플래시는 16바이트씩 쓴다 */
#define MCUBOOT_MAX_IMG_SECTORS (128)
#define MCUBOOT_IMAGE_NUMBER (1)

#define MCUBOOT_VALIDATE_PRIMARY_SLOT /* 리셋할 때마다 서명을 검사한다 */
#define MCUBOOT_USE_FLASH_AREA_GET_SECTORS

#define MCUBOOT_WATCHDOG_FEED() do { } while (0) /* 워치독을 쓰지 않는다 */

#endif
