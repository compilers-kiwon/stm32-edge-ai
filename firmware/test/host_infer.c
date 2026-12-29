/* PC 시험: 앱의 추론 명령(infer.c)을 USB 없이 돌린다. train/check.py 가 DLL 로 빌드해 부른다. */
#include <string.h>
#include "../app/User/infer.h"
#include "../app/User/update.h"

static const uint8_t *in;
static uint32_t in_left;
static char replies[256];

bool io_read(void *dst, uint32_t len)
{
    if (len > in_left) return false;
    memcpy(dst, in, len);
    in += len;
    in_left -= len;
    return true;
}
void io_reply(const char *line) { strcat(strcat(replies, line), "|"); }
uint32_t io_cycles(void) { static uint32_t t; return t += 1000; }

/* 큐 대신 하나만 담는 자리. 요청을 넣으면 바로 추론한다 */
static infer_res_t result;
static bool have;
uint32_t infer_capacity(void) { return 1; }
bool infer_submit(const infer_req_t *req) { infer_run(req, &result); return have = true; }
bool infer_take(infer_res_t *res)
{
    if (!have) return false;
    *res = result;
    have = false;
    return true;
}

const char *host_infer(const uint8_t *px, uint32_t len)
{
    replies[0] = 0;
    in = px;
    in_left = len;
    app_command('D');
    app_results();
    return replies;
}
