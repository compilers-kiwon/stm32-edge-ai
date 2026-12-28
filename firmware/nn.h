/* 숫자 손글씨 추론. -DFLOAT32, -DINT8, -DINT16 중 정확히 하나로 빌드한다. */
#ifndef NN_H
#define NN_H

#include <stdint.h>

#if defined(FLOAT32) + defined(INT8) + defined(INT16) != 1
#error "-DFLOAT32, -DINT8, -DINT16 중 정확히 하나를 줘야 한다"
#endif

/* nn_t: 가중치와 중간값, acc_t: 곱을 더해 가는 값과 편향 */
#if defined(FLOAT32)
typedef float nn_t;
typedef float acc_t;
typedef void quant_t; /* 스케일 변환이 없다 */
#elif defined(INT8)
typedef int8_t nn_t;
typedef int32_t acc_t;
typedef struct { int32_t mult, shift; } quant_t; /* 비율 = mult * 2^(shift - 31) */
#else
typedef int16_t nn_t;
typedef int64_t acc_t;               /* 곱 784개의 합이 2^39.6 까지 커진다 */
typedef struct { int32_t shift; } quant_t; /* 비율 = 2^-shift */
#endif

/* px: 28x28 그림(0~255, 검은 바탕에 흰 글씨). out: 숫자 0~9 의 점수.
 * 돌려주는 값은 점수가 가장 큰 숫자. 내부 버퍼가 하나라 동시에 두 번 부르면 안 된다. */
int nn_run(const uint8_t px[28 * 28], nn_t out[10]);

#endif
