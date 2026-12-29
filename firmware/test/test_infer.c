/* PC 시험: 명령 D 의 규칙(infer.c). 큐와 추론은 가짜다. 실제 추론은 train/check.py 가 본다.
 * build.py 가 -DINT8 로 빌드해서 돌린다. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../app/User/infer.h"
#include "../app/User/update.h"
#include "../nn.h"

#define CHECK(x) do { if (!(x)) { printf("%d행 실패: %s (답: %s)\n", __LINE__, #x, replies); exit(1); } } while (0)
#define SIZE  (16)
#define READY "OK ready INT8|"

static char replies[1024];
static uint32_t in_left; /* PC 가 보냈고 아직 읽지 않은 바이트 수 */
static uint8_t image[28 * 28];

/* ---- 가짜 USB, 추론, 큐 ---- */
bool io_read(void *dst, uint32_t len)
{
    if (len > in_left) return false;
    memcpy(dst, image, len);
    in_left -= len;
    return true;
}
void io_reply(const char *line) { strcat(strcat(replies, line), "|"); }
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
    app_command('D');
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
        sprintf(want + strlen(want), "OK %c 1000 ", *digits);
        for (int i = 0; i < 10; i++) sprintf(want + strlen(want), "%02x", *digits - '0');
        strcat(want, "|");
    }
    return !strcmp(replies, want);
}

int main(void)
{
    /* 결과는 보낸 순서대로 온다. 끝나지 않은 것은 기다리지 않는다 */
    for (int i = 1; i <= 3; i++) CHECK(!strcmp(request(i, 784), READY));
    CHECK(results(0, ""));
    CHECK(results(3, "123"));

    /* 가득 차면 그림을 읽지 않는다. 결과 하나를 보내면 다시 받는다 */
    for (int i = 0; i < SIZE; i++) CHECK(!strcmp(request(i % 10, 784), READY));
    CHECK(!strcmp(request(7, 784), "ERR busy|") && in_left == 784);
    CHECK(results(1, "0"));
    /* 덜 온 그림은 요청으로 치지 않는다: 그 뒤에도 정확히 하나를 더 받는다 */
    CHECK(!strcmp(request(7, 783), READY "ERR timeout|"));
    CHECK(!strcmp(request(8, 784), READY));
    CHECK(!strcmp(request(7, 784), "ERR busy|"));
    CHECK(results(SIZE, "1234567890123458"));

    /* PC 가 포트를 닫으면 그때 남은 요청의 결과만 버린다. 두 번 닫아도 같다 */
    for (int i = 1; i <= 3; i++) request(i, 784);
    app_disconnect();
    CHECK(!strcmp(request(4, 784), READY));
    app_disconnect();
    CHECK(!strcmp(request(9, 784), READY));
    CHECK(results(5, "9"));
    /* 버릴 요청도 큐의 자리는 차지한다 */
    for (int i = 0; i < SIZE; i++) request(1, 784);
    app_disconnect();
    CHECK(!strcmp(request(9, 784), "ERR busy|"));
    CHECK(results(SIZE, ""));
    CHECK(!strcmp(request(9, 784), READY) && results(1, "9"));

    printf("명령 D PC 시험 통과\n");
    return 0;
}
