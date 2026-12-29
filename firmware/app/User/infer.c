/* 숫자 인식 메시지: MSG_IMAGE 로 그림을 받아 요청 큐에 넣고, 결과는 끝나는 대로 MSG_RESULT 로 보낸다.
 * 요청이 가득 차면 ST_BUSY 로 답한다. PC 는 잠시 뒤 같은 그림을 다시 보낸다.
 * PC 는 결과를 기다리지 않고 다음 그림을 보내도 된다. 결과는 보낸 순서대로 온다.
 * 사이클 수에는 추론하는 동안 다른 태스크와 인터럽트가 쓴 시간도 들어간다.
 * 이어서 온 그림들을 한 묶음으로 보고 로그에 시작, 100장마다, 끝을 남긴다. 그림마다 남기면 다른 줄이 금방 밀려난다.
 * -DFLOAT32, -DINT8, -DINT16 은 이 파일과 nn.c 에만 준다. HAL 과 RTOS 를 쓰지 않아 PC 에서도 돌린다(train/check.py). */
#include <stddef.h>
#include <string.h>
#include "infer.h"
#include "log.h"
#include "nn.h"
#include "update.h"

static uint32_t pending; /* 받았고 아직 결과를 꺼내지 않은 요청 수 */
static uint32_t discard; /* 그중 앞에서부터 결과를 버릴 수 */

#define BATCH_GAP_MS (500) /* 결과를 다 보내고 이만큼 쉬면 묶음이 끝난 것이다 */
#define BATCH_STEP   (100)
static struct {
    bool on;
    uint32_t images, busy;  /* 보낸 결과, 큐가 가득 차 돌려보낸 그림 */
    uint32_t start, last;   /* 첫 그림을 받은 때, 마지막 결과를 보낸 때(ms) */
    uint64_t cycles;
} batch;

static void batch_end(void)
{
    if (!batch.on) return;
    LOGI("infer done: %u images in %u ms, avg %u cycles, queue full %u times", (unsigned)batch.images, (unsigned)(batch.last - batch.start),
         (unsigned)(batch.images ? batch.cycles / batch.images : 0), (unsigned)batch.busy);
    batch.on = false;
}

static void batch_check(void)
{
    if (!pending && io_millis() - batch.last > BATCH_GAP_MS) batch_end();
}

uint8_t app_out_size(void) { return sizeof(nn_t); }

bool app_command(uint8_t type)
{
    static infer_req_t req; /* 크기 때문에 스택에 두지 않는다 */
    uint8_t st;

    if (type != MSG_IMAGE) return false;
    batch_check();
    if (pending >= infer_capacity()) { /* 여기서 자리를 기다리면 결과를 보낼 태스크가 없어 서로 막힌다 */
        st = ST_BUSY;
        batch.busy++;
    } else if ((st = msg_read(&req, sizeof req)) == ST_OK) {
        if (!batch.on) {
            LOGI("infer start");
            memset(&batch, 0, sizeof batch);
            batch.on = true;
            batch.start = batch.last = io_millis();
        }
        if (infer_submit(&req)) pending++;
        else st = ST_QUEUE;
    }
    if (st && st != ST_BUSY) LOGW("image rejected: ST_%u", st);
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
        batch.cycles += res.cycles;
        batch.last = io_millis();
        if (++batch.images % BATCH_STEP == 0) LOGI("infer %u images", (unsigned)batch.images);
        io_send(MSG_RESULT, &m, offsetof(msg_result_t, out) + 10 * sizeof(nn_t));
    }
    batch_check();
}

void app_disconnect(void)
{
    batch_end();
    if (pending > discard) LOGW("%u results dropped", (unsigned)(pending - discard));
    discard = pending;
}
