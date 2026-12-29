/* 로그: 한 줄씩 RAM 에 모으고, 요청한 PC 에 메시지로 보낸다(MSG_LOG, log.py). 가득 차면 오래된 줄부터 지운다.
 * 크래시 덤프에도 들어가, crash.py 가 죽기 직전의 줄을 보여 준다. 리셋하면 사라진다.
 *   LOGI("update started: %u B", (unsigned)size);
 * 어느 태스크에서나, 스케줄러가 뜨기 전에도 부를 수 있다. 글은 영어로 쓴다(한글은 한 자에 3바이트다). 96바이트까지이고 뒤는 버린다. %f 는 쓰지 않는다.
 * 부른 쪽의 스택을 수백 바이트 쓴다. 인터럽트에서는 부르지 않는다.
 * 상태(ST_*)는 "ST_%u" 로 적는다. PC 가 이름으로 바꿔 보여 준다. */
#ifndef LOG_H
#define LOG_H

#include <stdbool.h>
#include <stdint.h>

#define LOGI(...) log_put('I', __VA_ARGS__)
#define LOGW(...) log_put('W', __VA_ARGS__)
#define LOGE(...) log_put('E', __VA_ARGS__)
__attribute__((format(printf, 2, 3))) void log_put(char level, const char *fmt, ...);

void log_boot(void); /* 버전, 자료형, 확정 여부, 리셋 원인을 적는다. 켜질 때 한 번 부른다 */

/* 아래는 USB 태스크에서만 부른다 */
void log_rx(uint8_t type);      /* 받은 메시지의 종류를 적는다. 같은 종류가 이어지면 첫 번째만 적는다 */
bool log_command(uint8_t type); /* MSG_LOG 가 아니면 false */
void log_send(void);            /* 요청한 PC 에 새 줄을 보낸다. 보낼 자리가 없으면 기다리지 않고 돌아온다. 메시지 사이에서만 부른다 */
void log_stop(void);            /* PC 가 포트를 닫았다. 다시 요청할 때까지 보내지 않는다 */

#endif
