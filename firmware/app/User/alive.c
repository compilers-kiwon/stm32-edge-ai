/* 생존 확인: 태스크마다 마지막으로 살아 있던 때를 적고, 모두 살아 있는지 본다. */
#include "log.h"
#include "update.h"

/* 한 번에 이보다 오래 걸리는 일을 하는 태스크가 생기면 늘린다 */
#define STALL_MS (5000)

static volatile uint32_t last[ALIVE_COUNT];

void task_alive(int who) { last[who] = io_millis(); }

bool tasks_ok(void)
{
    static bool stalled[ALIVE_COUNT];
    bool ok = true;
    for (int i = 0; i < ALIVE_COUNT; i++) {
        uint32_t t = last[i]; /* 지금 시각보다 먼저 읽는다. 거꾸로면 그 사이에 갱신된 값이 미래가 되어 멈춤으로 보인다 */
        bool stall = io_millis() - t > STALL_MS;
        if (stall && !stalled[i]) LOGE("task %d stalled (ALIVE_* in update.h)", i);
        if (!stall && stalled[i]) LOGI("task %d running again", i);
        stalled[i] = stall;
        if (stall) ok = false;
    }
    return ok;
}
