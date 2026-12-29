/* PC 시험: 그림을 받고 결과를 보내는 규칙(infer.c). 큐와 추론은 가짜다. 실제 추론은 train/check.py 가 본다.
 * build.py 가 -DINT8 로 빌드해서 돌린다. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../app/User/infer.h"
#include "../app/User/update.h"
#include "../nn.h"

#define CHECK(x) do { if (!(x)) { printf("%d행 실패: %s (답: %s)\n", __LINE__, #x, replies); exit(1); } } while (0)
#define SIZE  (16)
#define OK    "OK|"
#define BUSY  "ERR 4|" /* ST_BUSY */

static char replies[1024];
static uint32_t in_left; /* 메시지의 값에서 아직 읽지 않은 바이트 수 */
static uint8_t image[28 * 28];

/* ---- 가짜 USB, 추론, 큐 ---- */
uint8_t msg_read(void *dst, uint32_t len)
{
    if (len > in_left) return ST_LENGTH;
    memcpy(dst, image, len);
    in_left -= len;
    return ST_OK;
}
void io_send(uint8_t type, const void *value, uint32_t len)
{
    const uint8_t *p = value;
    char *s = replies + strlen(replies);
    if (type == MSG_RESULT) {
        msg_result_t m;
        CHECK(len == 1 + 4 + 10); /* INT8 */
        memcpy(&m, value, len);
        s += sprintf(s, "결과 %u %u ", m.digit, (unsigned)m.cycles);
        for (int i = 0; i < 10; i++) s += sprintf(s, "%02x", m.out[i]);
        strcpy(s, "|");
    } else {
        CHECK(type == (MSG_IMAGE | MSG_REPLY) && len == 1);
        if (p[0] == ST_OK) strcpy(s, OK);
        else sprintf(s, "ERR %u|", p[0]);
    }
}
uint32_t io_cycles(void) { static uint32_t t; return t += 1000; }
int nn_run(const uint8_t px[28 * 28], nn_t out[10]) { memset(out, px[0], 10 * sizeof *out); return px[0]; }

static infer_req_t queue[SIZE];
static unsigned put, taken, finished; /* 넣은 요청, 꺼낸 결과, 추론이 끝난 요청의 수 */
uint32_t infer_capacity(void) { return SIZE; }
bool infer_submit(const infer_req_t *req)
{
    CHECK(put - taken < SIZE); /* 넘치게 넣으면 안 된다 */
    queue[put++ % SIZE] = *req;
    return true;
}
bool infer_take(infer_res_t *res)
{
    if (taken == finished) return false;
    infer_run(&queue[taken++ % SIZE], res);
    return true;
}

/* ---- 시험 ---- */
static const char *request(int digit, uint32_t len)
{
    replies[0] = 0;
    image[0] = (uint8_t)digit;
    in_left = len;
    CHECK(app_command(MSG_IMAGE));
    return replies;
}

/* 추론이 n개 더 끝났을 때, 결과가 digits 의 순서로 그것만 오는가 */
static bool results(unsigned n, const char *digits)
{
    char want[sizeof replies] = "";
    replies[0] = 0;
    finished += n;
    CHECK(finished <= put);
    app_results();
    for (; *digits; digits++) {
        sprintf(want + strlen(want), "결과 %c 1000 ", *digits);
        for (int i = 0; i < 10; i++) sprintf(want + strlen(want), "%02x", *digits - '0');
        strcat(want, "|");
    }
    return !strcmp(replies, want);
}

int main(void)
{
    CHECK(app_out_size() == 1);
    CHECK(!app_command(0x77) && !replies[0]); /* 모르는 종류는 건드리지 않는다 */

    /* 결과는 보낸 순서대로 온다. 끝나지 않은 것은 기다리지 않는다 */
    for (int i = 1; i <= 3; i++) CHECK(!strcmp(request(i, 784), OK));
    CHECK(results(0, ""));
    CHECK(results(3, "123"));

    /* 가득 차면 그림을 읽지 않는다. 결과 하나를 보내면 다시 받는다 */
    for (int i = 0; i < SIZE; i++) CHECK(!strcmp(request(i % 10, 784), OK));
    CHECK(!strcmp(request(7, 784), BUSY) && in_left == 784);
    CHECK(results(1, "0"));
    /* 덜 온 그림은 요청으로 치지 않는다: 그 뒤에도 정확히 하나를 더 받는다 */
    CHECK(!strcmp(request(7, 783), "ERR 2|")); /* ST_LENGTH */
    CHECK(!strcmp(request(8, 784), OK));
    CHECK(!strcmp(request(7, 784), BUSY));
    CHECK(results(SIZE, "1234567890123458"));

    /* PC 가 포트를 닫으면 그때 남은 요청의 결과만 버린다. 두 번 닫아도 같다 */
    for (int i = 1; i <= 3; i++) request(i, 784);
    app_disconnect();
    CHECK(!strcmp(request(4, 784), OK));
    app_disconnect();
    CHECK(!strcmp(request(9, 784), OK));
    CHECK(results(5, "9"));
    /* 버릴 요청도 큐의 자리는 차지한다 */
    for (int i = 0; i < SIZE; i++) request(1, 784);
    app_disconnect();
    CHECK(!strcmp(request(9, 784), BUSY));
    CHECK(results(SIZE, ""));
    CHECK(!strcmp(request(9, 784), OK) && results(1, "9"));

    printf("그림과 결과 PC 시험 통과\n");
    return 0;
}
