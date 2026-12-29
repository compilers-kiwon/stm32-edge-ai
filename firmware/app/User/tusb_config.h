/* TinyUSB 설정: USB 시리얼(CDC) 하나 */
#ifndef TUSB_CONFIG_H
#define TUSB_CONFIG_H

#define CFG_TUSB_MCU (OPT_MCU_STM32H5)
#define CFG_TUSB_OS  (OPT_OS_FREERTOS)

#define CFG_TUD_ENABLED        (1)
#define CFG_TUD_MAX_SPEED      (OPT_MODE_FULL_SPEED)
#define CFG_TUD_ENDPOINT0_SIZE (64)

#define CFG_TUD_CDC            (1)
#define CFG_TUD_CDC_RX_BUFSIZE (1024)
#define CFG_TUD_CDC_TX_BUFSIZE (256)

#endif
