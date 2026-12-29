/* 숫자 인식 태스크: 요청 큐에서 그림을 꺼내 추론하고, 결과를 결과 큐에 넣은 뒤 USB 태스크를 깨운다. */
#include "cmsis_os2.h"
#include "infer.h"
#include "update.h"

extern osMessageQueueId_t requestQueueHandle, resultQueueHandle; /* app_freertos.c. CubeMX 가 만든다 */

void infer_task(void *arg)
{
    static infer_req_t req; /* 크기 때문에 스택에 두지 않는다 */
    infer_res_t res;
    (void)arg;
    for (;;) {
        task_alive(ALIVE_INFER);
        if (osMessageQueueGet(requestQueueHandle, &req, NULL, 1000) != osOK) continue; /* 요청이 없어도 1초마다 깨어난다 */
        infer_run(&req, &res);
        osMessageQueuePut(resultQueueHandle, &res, 0, osWaitForever); /* 요청 수가 이 큐의 길이를 넘지 않아 기다릴 일이 없다 */
        io_wake(EVT_RESULT);
    }
}

uint32_t infer_capacity(void) { return osMessageQueueGetCapacity(resultQueueHandle); }

bool infer_submit(const infer_req_t *req) { return osMessageQueuePut(requestQueueHandle, req, 0, 0) == osOK; }

bool infer_take(infer_res_t *res) { return osMessageQueueGet(resultQueueHandle, res, NULL, 0) == osOK; }
