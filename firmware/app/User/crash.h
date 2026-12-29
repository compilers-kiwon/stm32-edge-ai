/* 크래시 덤프: 폴트가 나면 레지스터와 RAM 을 남긴다. 리눅스의 ramoops, kdump 와 같은 순서다.
 *   1. 폴트 처리기가 리셋해도 남는 RAM 에 복사하고 리셋한다.
 *   2. 다시 뜬 앱이 그것을 플래시에 옮긴다. 아직 읽지 않은 덤프가 있으면 그대로 두어 첫 원인을 남긴다.
 *   3. PC 의 crash.py 가 USB 로 읽어 core 파일로 만들고 지운다.
 * FreeRTOS 의 assert, 힙 부족, 스택 넘침도 configASSERT 가 폴트를 내어 이 길로 온다(FreeRTOSConfig.h).
 * 명령 뒤에는 4바이트(리틀엔디언)가 온다.
 *   X  읽을 자리. OK 뒤에 덤프를 96바이트까지 16진수로 답한다. 덤프가 없으면 ERR none
 *   E  받은 덤프의 CRC. 맞으면 지운다
 *   P  0xDEAD0000 + 종류(crash_test). 일부러 죽는다. 답은 없다 */
#ifndef CRASH_H
#define CRASH_H

#include <stdbool.h>
#include <stdint.h>

#define CRASH_MAGIC (0x31485243u) /* "CRH1" */

/* 덤프의 머리. 바로 뒤에 seg 둘의 메모리가 이어진다.
 * 새 앱이 죽어 이전 앱으로 돌아가면 이전 앱이 저장한다. 그래서 이 구조체와 RAM 자리(crash.c)는 앱 버전 사이의
 * 약속이다. 바꾸면 CRASH_MAGIC 과 crash.py 도 바꾼다. */
typedef struct {
    uint32_t magic;
    uint32_t size; /* 머리까지 합친 바이트 수 */
    uint32_t crc;  /* lost 부터 끝까지의 CRC32 */
    uint32_t lost; /* 자리가 모자라 뒤에서 잘린 바이트 수 */
    uint32_t r[13], sp, lr, pc, xpsr; /* 폴트가 나기 직전의 값 */
    uint32_t exc_return, msp, psp, psplim, basepri;
    uint32_t cfsr, hfsr, mmfar, bfar;
    uint8_t build_id[20]; /* 같은 빌드의 ELF 를 찾는 번호 */
    uint32_t millis;
    struct { uint32_t addr, size; } seg[2]; /* 메인 스택, 변수(태스크 스택 포함) */
} crash_t;
_Static_assert(sizeof(crash_t) == 160, "crash_t");

void crash_store(void); /* 앞 부팅이 남긴 덤프를 플래시에 옮긴다. 켜질 때 한 번 부른다 */
bool crash_command(char cmd); /* X, E, P 가 아니면 false */

/* 1 잘못된 주소 읽기, 2 assert, 3 스택 넘침, 4 힙 부족. PC 시험에서는 test_update.c 가 대신한다 */
void crash_test(uint32_t kind);

#endif
