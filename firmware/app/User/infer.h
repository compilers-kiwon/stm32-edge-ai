/* 숫자 인식의 요청과 결과. USB 태스크가 요청을 넣고, 숫자 인식 태스크가 추론해 결과를 돌려준다.
 * 큐 둘은 CubeMX(app.ioc)가 이 구조체의 크기로 만든다. 큐의 길이도 거기서 바꾼다. */
#ifndef INFER_H
#define INFER_H

#include <stdbool.h>
#include <stdint.h>

typedef struct { uint8_t px[28 * 28]; } infer_req_t;
typedef struct { int32_t digit; uint32_t cycles; uint8_t out[40]; } infer_res_t; /* out: nn_t 10개. 가장 큰 FLOAT32 에 맞춘 크기 */

/* infer.c. infer_run 은 숫자 인식 태스크만, 나머지 둘은 USB 태스크만 부른다 */
void infer_run(const infer_req_t *req, infer_res_t *res); /* 추론 한 번 */
void app_results(void);    /* 끝난 결과를 PC 로 보낸다. 메시지와 메시지 사이에만 부른다 */
void app_disconnect(void); /* 지금 남은 요청의 결과를 버린다. PC 가 포트를 닫으면 부른다 */

/* infer_task.c 가 구현한다. PC 시험에서는 test_infer.c 와 host_infer.c 가 대신한다. 셋 다 기다리지 않는다 */
uint32_t infer_capacity(void); /* 받아 둘 수 있는 요청 수 */
bool infer_submit(const infer_req_t *req);
bool infer_take(infer_res_t *res); /* 끝난 결과가 없으면 false. 결과는 요청한 순서대로 나온다 */

#endif
