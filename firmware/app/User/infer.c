/* 숫자 인식 메시지: MSG_IMAGE 로 그림을 받아 요청 큐에 넣고, 결과는 끝나는 대로 MSG_RESULT 로 보낸다.
 * 요청이 가득 차면 ST_BUSY 로 답한다. PC 는 잠시 뒤 같은 그림을 다시 보낸다.
 * PC 는 결과를 기다리지 않고 다음 그림을 보내도 된다. 결과는 보낸 순서대로 온다.
 * 사이클 수에는 추론하는 동안 다른 태스크와 인터럽트가 쓴 시간도 들어간다.
 * -DFLOAT32, -DINT8, -DINT16 은 이 파일과 nn.c 에만 준다. HAL 과 RTOS 를 쓰지 않아 PC 에서도 돌린다(train/check.py). */
#include <stddef.h>
#include <string.h>
#include "infer.h"
#include "nn.h"
#include "update.h"

static uint32_t pending; /* 받았고 아직 결과를 꺼내지 않은 요청 수 */
static uint32_t discard; /* 그중 앞에서부터 결과를 버릴 수 */

uint8_t app_out_size(void) { return sizeof(nn_t); }

bool app_command(uint8_t type)
{
    static infer_req_t req; /* 크기 때문에 스택에 두지 않는다 */
    uint8_t st;

    if (type != MSG_IMAGE) return false;
    if (pending >= infer_capacity()) st = ST_BUSY; /* 여기서 자리를 기다리면 결과를 보낼 태스크가 없어 서로 막힌다 */
    else if ((st = msg_read(&req, sizeof req)) == ST_OK) {
        if (infer_submit(&req)) pending++;
        else st = ST_QUEUE;
    }
    io_status(type, st);
    return true;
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
    msg_result_t m;

    while (infer_take(&res)) {
        pending--; /* io_send 도중에 포트가 닫히면 app_disconnect 가 이 값을 쓴다 */
        if (discard) {
            discard--;
            continue;
        }
        m.digit = (uint8_t)res.digit;
        m.cycles = res.cycles;
        memcpy(m.out, res.out, 10 * sizeof(nn_t));
        io_send(MSG_RESULT, &m, offsetof(msg_result_t, out) + 10 * sizeof(nn_t));
    }
}

void app_disconnect(void) { discard = pending; }
