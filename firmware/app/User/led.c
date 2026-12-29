/* LED 태스크: USB LED(D4)를 1초에 한 번 깜빡인다. 새 태스크를 더할 때 본보기로 쓴다. */
#include "cmsis_os2.h"
#include "main.h"
#include "update.h"

void led_task(void *arg)
{
    (void)arg;
    for (;;) {
        HAL_GPIO_TogglePin(USB_LED_GPIO_Port, USB_LED_Pin);
        task_alive(ALIVE_LED);
        osDelay(500);
    }
}
