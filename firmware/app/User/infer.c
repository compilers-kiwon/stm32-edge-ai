/* 숫자 인식 명령 D: 자료형을 먼저 답하고, 그림 784바이트를 받아 요청 큐에 넣는다. 결과는 끝나는 대로 답한다.
 *   OK ready <자료형>
 *   OK <숫자> <사이클 수> <출력 10개>   출력은 메모리의 바이트를 그대로 16진수로 적는다(리틀엔디언)
 *   ERR busy                            요청이 가득 찼다. 그림을 보내지 말고, 잠시 뒤 D 를 다시 보낸다
 * PC 는 결과를 기다리지 않고 다음 D 를 보내도 된다. 결과는 보낸 순서대로 오고, 명령의 답 사이에 끼어들지 않는다.
 * 사이클 수에는 추론하는 동안 다른 태스크와 인터럽트가 쓴 시간도 들어간다.
 * 자료형을 먼저 답하므로, 이 명령이 없는 옛 앱에 그림을 보내 명령으로 잘못 읽히는 일을 PC 가 막을 수 있다.
 * -DFLOAT32, -DINT8, -DINT16 은 이 파일과 nn.c 에만 준다. HAL 과 RTOS 를 쓰지 않아 PC 에서도 돌린다(train/check.py). */
#include <stdio.h>
#include <string.h>
#include "infer.h"
#include "nn.h"
#include "update.h"

#if defined(FLOAT32)
#define TYPE "FLOAT32"
#elif defined(INT8)
#define TYPE "INT8"
#else
#define TYPE "INT16"
#endif

static uint32_t pending; /* 받았고 아직 결과를 꺼내지 않은 요청 수 */
static uint32_t discard; /* 그중 앞에서부터 결과를 버릴 수 */

void app_command(char cmd)
{
    static infer_req_t req; /* 크기 때문에 스택에 두지 않는다 */

    if (cmd != 'D') return;
    if (pending >= infer_capacity()) { /* 여기서 자리를 기다리면 결과를 보낼 태스크가 없어 서로 막힌다 */
        io_reply("ERR busy");
        return;
    }
    io_reply("OK ready " TYPE);
    if (!io_read(&req, sizeof req)) {
        io_reply("ERR timeout");
        return;
    }
    if (infer_submit(&req)) pending++;
    else io_reply("ERR queue"); /* 두 큐의 길이가 다를 때만 생긴다 */
}

void infer_run(const infer_req_t *req, infer_res_t *res)
{
    nn_t out[10];
    _Static_assert(sizeof out <= sizeof res->out, "infer_res_t.out");
    uint32_t start = io_cycles();
    res->digit = nn_run(req->px, out);
    res->cycles = io_cycles() - start;
    memcpy(res->out, out, sizeof out);
}

void app_results(void)
{
    infer_res_t res;
    char line[32 + 2 * sizeof res.out];

    while (infer_take(&res)) {
        pending--; /* io_reply 도중에 포트가 닫히면 app_disconnect 가 이 값을 쓴다 */
        if (discard) {
            discard--;
            continue;
        }
        int n = snprintf(line, sizeof line, "OK %ld %lu ", (long)res.digit, (unsigned long)res.cycles);
        for (uint32_t i = 0; i < 10 * sizeof(nn_t); i++)
            n += snprintf(line + n, sizeof line - (uint32_t)n, "%02x", res.out[i]);
        io_reply(line);
    }
}

void app_disconnect(void) { discard = pending; }
