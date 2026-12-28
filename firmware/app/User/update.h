/* USB 로 새 앱을 받아 슬롯 1 에 넣고 MCUboot 에 교체를 맡긴다.
 * 명령은 1바이트, 답은 OK 또는 ERR 로 시작하는 한 줄이다.
 *   I  실행 중인 버전과 확정 여부
 *   U  크기(4바이트)와 CRC32(4바이트)를 받고, OK ready 를 답한 뒤 이미지를 받는다
 *   C  실행 중인 앱을 확정한다
 * 나머지는 app_command 로 넘긴다. */
#ifndef UPDATE_H
#define UPDATE_H

#include <stdbool.h>
#include <stdint.h>

/* 명령 하나를 기다려(최대 2초) 처리한다. 계속 부른다.
 * 새 앱을 확정한 부팅에서는 부트로더가 켠 워치독이 계속 돌므로 60초 안에 다시 불러야 한다. */
void update_poll(void);

/* 업데이트에 쓰지 않는 명령. 앱의 기능은 여기에 넣는다(infer.c). 모르는 명령은 무시한다. */
void app_command(char cmd);

/* 아래는 usb.c 가 구현한다. PC 시험에서는 test_update.c 가 대신한다. */
bool io_read(void *dst, uint32_t len); /* 정확히 len 바이트. 2초 동안 아무것도 안 오면 false */
void io_reply(const char *line);
void io_poll(void);
void io_feed(void); /* 워치독 초기화 */
uint32_t io_cycles(void); /* CPU 사이클 수. 32비트라 250 MHz 에서 약 17초마다 넘친다 */
void io_reset(void); /* 보낸 답이 나갈 시간을 준 뒤 리셋한다 */

#endif
