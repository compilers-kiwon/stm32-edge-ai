/* USB 로 새 앱을 받아 슬롯 1 에 넣고 MCUboot 에 교체를 맡긴다.
 * 메시지의 종류와 값은 msg.h 에 있다. INFO, UPDATE, DATA, CONFIRM 은 여기서, CRASH_* 는 crash.c 가, LOG 는 log.c 가,
 * 나머지는 app_command 가 받는다. */
#ifndef UPDATE_H
#define UPDATE_H

#include <stdbool.h>
#include <stdint.h>
#include "msg.h"

/* 메시지 하나를 기다려(최대 1초) 처리한다. 계속 부른다.
 * 새 앱을 확정한 부팅에서는 부트로더가 켠 워치독이 계속 돌므로 60초 안에 다시 불러야 한다. */
void update_poll(void);

uint32_t crc32(uint32_t crc, const uint8_t *p, uint32_t len);

/* 지금 메시지의 값에서 len 바이트를 읽는다. ST_OK, 값이 짧으면 ST_LENGTH, 오다가 끊기면 ST_TIMEOUT.
 * 읽지 않고 남긴 값은 update_poll 이 버린다. */
uint8_t msg_read(void *dst, uint32_t len);

/* 업데이트에 쓰지 않는 메시지. 앱의 기능은 여기에 넣는다(infer.c). 모르는 종류면 false */
bool app_command(uint8_t type);
uint8_t app_out_size(void); /* msg_info_t.out_size */

/* 생존 확인(alive.c): 태스크마다 자기 자리로 5초 안에 한 번씩 task_alive 를 부른다. 한 번도 부르지 않아도 멈춤이다.
 * 하나라도 멈추면 워치독을 초기화하지 않고 확정을 거부한다. 태스크를 더하면 여기와 alive.c 의 names 에 한 줄씩 넣는다. */
enum { ALIVE_INFER, ALIVE_LED, ALIVE_COUNT };
void task_alive(int who);
bool tasks_ok(void);

/* 아래는 usb.c 가 구현한다. PC 시험에서는 test_update.c 가 대신한다. */
#define EVT_USB    (1u << 0) /* 입력 이벤트: USB 인터럽트가 보낸다 */
#define EVT_RESULT (1u << 1) /* 결과 이벤트: 숫자 인식 태스크가 보낸다 */
#define EVT_LOG    (1u << 2) /* 로그 이벤트: log_put 이 보낸다 */
void io_wake(uint32_t event); /* USB 태스크를 깨운다. 인터럽트에서 불러도 된다 */
bool io_command(uint8_t *type); /* 메시지의 첫 바이트. 추론 결과나 로그가 생기거나 1초가 지나면 false */
bool io_read(void *dst, uint32_t len); /* 정확히 len 바이트. 2초 동안 아무것도 안 오거나 PC 가 포트를 닫으면 false */
void io_send(uint8_t type, const void *value, uint32_t len); /* 메시지 하나를 보낸다 */
uint32_t io_room(void); /* 기다리지 않고 보낼 수 있는 바이트 수 */
static inline void io_status(uint8_t type, uint8_t status) { io_send(type | MSG_REPLY, &status, 1); } /* 상태만 있는 답 */
void io_poll(void);
void io_feed(void); /* 워치독 초기화 */
uint32_t io_cycles(void); /* CPU 사이클 수. 32비트라 250 MHz 에서 약 17초마다 넘친다 */
uint32_t io_millis(void); /* 켜진 뒤 지난 시간(ms). 49.7일마다 0 으로 돌아간다 */
void io_reset(void); /* 보낸 답이 나갈 시간을 준 뒤 리셋한다 */

#endif
