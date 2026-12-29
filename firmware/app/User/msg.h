/* PC 와 주고받는 메시지(TLV): 종류 1바이트, 길이 2바이트, 값. 여러 바이트 수는 리틀엔디언이다.
 * 아래 주석은 "값 -> 답의 값"이다. 답의 종류는 요청에 0x80 을 더한 것이고, 답의 값은 상태(ST_*) 1바이트로 시작한다.
 * 종류를 더하거나 값의 끝에 항목을 더할 수 있다. 받는 쪽은 모르는 종류를 건너뛰고, 아는 것보다 긴 값은 뒤를 버린다.
 * 번호는 firmware/msg.py 와 같아야 한다(build.py 가 본다).
 * C D E I P U X 의 글자 번호는 종류로 쓰지 않는다. 0.8.1 까지의 앱이 명령으로 읽는다. */
#ifndef MSG_H
#define MSG_H

#include <stdint.h>

#define MSG_REPLY (0x80)

enum {
    MSG_INFO        = 0x01, /* 없음 -> msg_info_t */
    MSG_UPDATE      = 0x02, /* 크기(4), CRC32(4) -> 상태. 슬롯 1 을 지운 뒤에 답한다 */
    MSG_DATA        = 0x03, /* 이미지 조각. 1024바이트까지, 마지막이 아니면 16의 배수 -> 상태. 다 받았거나 실패했을 때 한 번만 답한다 */
    MSG_CONFIRM     = 0x04, /* 없음 -> 상태. 실행 중인 앱을 확정한다. 멈춘 태스크가 있으면 거부한다 */
    MSG_IMAGE       = 0x05, /* 그림(784) -> 상태. ST_BUSY 면 잠시 뒤 다시 보낸다 */
    MSG_RESULT      = 0x86, /* 보드가 보낸다: msg_result_t. 답이 아니라서 상태가 없다. 0x06 은 요청으로 쓰지 않는다 */
    MSG_CRASH_READ  = 0x07, /* 읽을 자리(4) -> 상태, 덤프(240바이트까지). 끝이면 비어 있다 */
    MSG_CRASH_ERASE = 0x08, /* 받은 덤프의 CRC(4) -> 상태. 맞으면 지운다 */
    MSG_CRASH_TEST  = 0x09, /* 0xDEAD0000 + 종류(4). 일부러 죽는다(crash_test) -> 상태. 죽지 않았을 때만 답한다 */
    MSG_LOG         = 0x0A, /* 없음 -> 상태. 포트를 닫을 때까지 MSG_LOG_LINE 을 보낸다. 남아 있는 가장 오래된 줄부터 */
    MSG_LOG_LINE    = 0x8B, /* 보드가 보낸다: msg_log_t 와 글(UTF-8, 96바이트까지). 답이 아니라서 상태가 없다. 0x0B 는 요청으로 쓰지 않는다 */
};

enum {
    ST_OK            = 0,
    ST_UNKNOWN       = 1,  /* 모르는 종류 */
    ST_LENGTH        = 2,  /* 값이 짧다. MSG_DATA 는 길거나, 16의 배수가 아니거나, 다른 종류가 끼어들어도 */
    ST_TIMEOUT       = 3,  /* 값이 오다가 2초 동안 끊겼다 */
    ST_BUSY          = 4,  /* 추론 요청이 가득 찼다 */
    ST_QUEUE         = 5,  /* 두 큐의 길이가 다를 때만 생긴다 */
    ST_STALLED       = 6,  /* 멈춘 태스크가 있다 */
    ST_NOT_CONFIRMED = 7,  /* 확정 전이라 새 앱을 받지 않는다 */
    ST_SIZE          = 8,  /* 이미지가 비었거나 너무 크다 */
    ST_CRC           = 9,
    ST_OPEN          = 10, /* 여기부터 ST_CONFIRM 까지는 플래시 오류 */
    ST_ERASE         = 11,
    ST_WRITE         = 12,
    ST_READ          = 13,
    ST_PENDING       = 14, /* 교체 요청을 쓰지 못했다 */
    ST_CONFIRM       = 15, /* 확정을 쓰지 못했다 */
    ST_NO_DUMP       = 16,
    ST_KIND          = 17, /* 모르는 크래시 시험 */
};

typedef struct __attribute__((packed)) {
    uint8_t status, major, minor;
    uint16_t revision;
    uint8_t flags;    /* 비트 0 확정, 비트 1 멈춘 태스크가 있음 */
    uint8_t out_size; /* 추론 출력 하나의 바이트 수: 1 INT8, 2 INT16, 4 FLOAT32 */
} msg_info_t;

typedef struct __attribute__((packed)) {
    uint8_t digit;
    uint32_t cycles;
    uint8_t out[40]; /* 출력 10개. 자료형의 크기만큼만 보낸다. 가장 큰 FLOAT32 에 맞춘 크기 */
} msg_result_t;

typedef struct __attribute__((packed)) {
    uint16_t seq;  /* 줄마다 1씩 는다. 건너뛰었으면 그만큼 지워진 것이다 */
    uint32_t ms;   /* 켜진 뒤 지난 시간 */
    uint8_t level; /* 'I' 정보, 'W' 주의, 'E' 오류 */
} msg_log_t;

#endif
