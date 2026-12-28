/* 숫자 인식 명령 D: 자료형을 먼저 답하고, 그림 784바이트를 받아 결과를 답한다.
 *   OK ready <자료형>
 *   OK <숫자> <사이클 수> <출력 10개>   출력은 메모리의 바이트를 그대로 16진수로 적는다(리틀엔디언)
 * 자료형을 먼저 답하므로, 이 명령이 없는 옛 앱에 그림을 보내 명령으로 잘못 읽히는 일을 PC 가 막을 수 있다.
 * -DFLOAT32, -DINT8, -DINT16 은 이 파일과 nn.c 에만 준다. HAL 을 쓰지 않아 PC 에서도 돌린다(train/check.py). */
#include <stdio.h>
#include "nn.h"
#include "update.h"

#if defined(FLOAT32)
#define TYPE "FLOAT32"
#elif defined(INT8)
#define TYPE "INT8"
#else
#define TYPE "INT16"
#endif

void app_command(char cmd)
{
    static uint8_t px[28 * 28];
    nn_t out[10];
    char line[32 + 2 * sizeof out];

    if (cmd != 'D') return;
    io_reply("OK ready " TYPE);
    if (!io_read(px, sizeof px)) {
        io_reply("ERR timeout");
        return;
    }

    uint32_t start = io_cycles();
    int digit = nn_run(px, out);
    uint32_t cycles = io_cycles() - start;

    int n = snprintf(line, sizeof line, "OK %d %lu ", digit, (unsigned long)cycles);
    for (uint32_t i = 0; i < sizeof out; i++)
        n += snprintf(line + n, sizeof line - (uint32_t)n, "%02x", ((const uint8_t *)out)[i]);
    io_reply(line);
}
