/* PC 시험: 앱의 추론 명령(infer.c)을 USB 없이 돌린다. train/check.py 가 DLL 로 빌드해 부른다. */
#include <string.h>
#include "../app/User/infer.h"
#include "../app/User/log.h"
#include "../app/User/update.h"

static const uint8_t *in;
static uint32_t in_left;
static uint8_t replies[256]; /* 보드가 보낸 메시지들 */
static uint32_t replies_len;

uint8_t msg_read(void *dst, uint32_t len)
{
    if (len > in_left) return ST_LENGTH;
    memcpy(dst, in, len);
    in += len;
    in_left -= len;
    return ST_OK;
}
void io_send(uint8_t type, const void *value, uint32_t len)
{
    const uint8_t head[] = { type, (uint8_t)len, (uint8_t)(len >> 8) };
    memcpy(replies + replies_len, head, sizeof head);
    memcpy(replies + replies_len + sizeof head, value, len);
    replies_len += sizeof head + len;
}
uint32_t io_cycles(void) { static uint32_t t; return t += 1000; }
uint32_t io_millis(void) { return 0; }
void log_put(char level, const char *fmt, ...) { (void)level; (void)fmt; }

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

/* 그림을 보내고 받은 메시지들의 길이를 돌려준다 */
uint32_t host_infer(const uint8_t *px, uint32_t len, const uint8_t **out)
{
    replies_len = 0;
    *out = replies;
    in = px;
    in_left = len;
    app_command(MSG_IMAGE);
    app_results();
    return replies_len;
}
