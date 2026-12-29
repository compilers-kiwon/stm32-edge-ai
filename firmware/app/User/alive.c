/* 생존 확인: 태스크마다 마지막으로 살아 있던 때를 적고, 모두 살아 있는지 본다.
 * 로그는 태스크의 스택을 쓰지 않게 tasks_ok 를 부르는 USB 태스크가 남긴다. 그래서 최대 1초 늦다. */
#include "log.h"
#include "update.h"

/* 한 번에 이보다 오래 걸리는 일을 하는 태스크가 생기면 늘린다 */
#define STALL_MS (5000)

static const char *const names[ALIVE_COUNT] = { [ALIVE_INFER] = "inferTask", [ALIVE_LED] = "ledTask" };
static volatile uint32_t last[ALIVE_COUNT];
static volatile bool called[ALIVE_COUNT]; /* 한 번이라도 불렀다 */

void task_alive(int who)
{
    last[who] = io_millis();
    called[who] = true;
}

bool tasks_ok(void)
{
    static enum { NEW, RUNNING, STALLED } state[ALIVE_COUNT];
    bool ok = true;
    for (int i = 0; i < ALIVE_COUNT; i++) {
        uint32_t t = last[i]; /* 지금 시각보다 먼저 읽는다. 거꾸로면 그 사이에 갱신된 값이 미래가 되어 멈춤으로 보인다 */
        bool stall = io_millis() - t > STALL_MS;
        if (stall) {
            if (state[i] != STALLED) LOGE("%s stalled", names[i]);
            state[i] = STALLED;
            ok = false;
        } else if (called[i] && state[i] != RUNNING) {
            LOGI(state[i] == NEW ? "%s started" : "%s running again", names[i]);
            state[i] = RUNNING;
        }
    }
    return ok;
}
