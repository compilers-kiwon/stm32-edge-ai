#include <string.h>
#include "nn.h"
#include "model.h"

/* 정수 빌드는 곱셈 두 개를 한 번에 더하는 SIMD 명령을 쓴다. PC 에는 이 명령이 없어 같은 계산을 C 로 흉내 낸다.
 * 그래서 PC 대조(train/check.py)도 보드와 같은 dot 을 지난다. */
#if defined(__ARM_FEATURE_SIMD32)
#include <arm_acle.h>
#elif !defined(FLOAT32)
static inline int32_t __sxtb16(int32_t x) /* 0번, 2번 바이트를 각각 16비트로 늘린다 */
{
    return (int32_t)((uint32_t)(uint16_t)(int8_t)(x >> 16) << 16 | (uint16_t)(int8_t)x);
}
static inline int32_t __smlad(int32_t a, int32_t b, int32_t acc)
{
    return acc + (int16_t)a * (int16_t)b + (a >> 16) * (b >> 16);
}
static inline int64_t __smlald(int32_t a, int32_t b, int64_t acc)
{
    return acc + (int64_t)((int16_t)a * (int16_t)b) + (int64_t)(a >> 16) * (b >> 16);
}
#endif

/* 층의 입력과 출력이 두 버퍼를 번갈아 쓴다. 합쳐서 nn_t 7,840개. */
static nn_t buf_a[28 * 28 * 8]; /* 합성곱 출력 */
static nn_t buf_b[14 * 14 * 8]; /* 입력 그림, 풀링 출력 */

static nn_t input(uint8_t px)
{
#if defined(FLOAT32)
    return (float)px / 255.0f;
#elif defined(INT8)
    return (nn_t)(px >> 1);
#else
    return (nn_t)(px << 7);
#endif
}

/* 누적값을 다음 층의 스케일로 바꾼다. q[ch] 는 정수 빌드에서만 쓴다. */
static nn_t rescale(acc_t acc, const quant_t *q, int ch)
{
#if defined(FLOAT32)
    (void)q;
    (void)ch;
    return acc;
#elif defined(INT8)
    /* CMSIS-NN arm_nn_requantize 의 CMSIS_NN_USE_SINGLE_ROUNDING 과 같은 식 */
    int64_t r = ((int64_t)acc * q[ch].mult) >> (30 - q[ch].shift);
    r = (r + 1) >> 1;
    return (nn_t)(r > INT8_MAX ? INT8_MAX : r < INT8_MIN ? INT8_MIN : r);
#else
    int64_t r = (acc + ((int64_t)1 << (q[ch].shift - 1))) >> q[ch].shift;
    return (nn_t)(r > INT16_MAX ? INT16_MAX : r < INT16_MIN ? INT16_MIN : r);
#endif
}

#if !defined(FLOAT32)
static inline int32_t load4(const nn_t *p) /* 주소가 4의 배수가 아닐 수 있다 */
{
    int32_t v;
    memcpy(&v, p, 4);
    return v;
}
#endif

/* acc 에 a[i] * b[i] 를 n 개 더한다. */
static inline acc_t dot(acc_t acc, const nn_t *a, const nn_t *b, int n)
{
#if defined(INT8)
    for (; n >= 4; n -= 4, a += 4, b += 4) {
        int32_t x = load4(a), y = load4(b);
        int32_t x8 = (int32_t)((uint32_t)x >> 8 | (uint32_t)x << 24), y8 = (int32_t)((uint32_t)y >> 8 | (uint32_t)y << 24);
        acc = __smlad(__sxtb16(x), __sxtb16(y), acc);   /* 0번, 2번 */
        acc = __smlad(__sxtb16(x8), __sxtb16(y8), acc); /* 1번, 3번 */
    }
#elif defined(INT16)
    for (; n >= 2; n -= 2, a += 2, b += 2) acc = __smlald(load4(a), load4(b), acc);
#endif
    for (; n > 0; n--) acc += (acc_t)*a++ * *b++;
    return acc;
}

/* 3x3 합성곱(가장자리는 0으로 채움) + ReLU. 순서는 그림 [높이][폭][채널], 가중치 [출력][3][3][입력]. */
static void conv3x3_relu(const nn_t *in, int size, int ci,
                         const nn_t *w, const acc_t *bias, const quant_t *q, int co, nn_t *out)
{
    for (int y = 0; y < size; y++) {
        int y0 = y == 0, y1 = y == size - 1 ? 2 : 3; /* 그림 안에 드는 가중치의 줄과 칸 */
        for (int x = 0; x < size; x++) {
            int x0 = x == 0, x1 = x == size - 1 ? 2 : 3;
            for (int o = 0; o < co; o++) {
                acc_t acc = bias[o];
                for (int ky = y0; ky < y1; ky++) /* 한 줄의 칸과 채널은 메모리에서 이어져 있다 */
                    acc = dot(acc, &in[((y + ky - 1) * size + x + x0 - 1) * ci],
                              &w[((o * 3 + ky) * 3 + x0) * ci], (x1 - x0) * ci);
                nn_t v = rescale(acc, q, o);
                *out++ = v > 0 ? v : 0;
            }
        }
    }
}

/* 2x2 칸마다 최댓값만 남긴다. size 는 입력 한 변. */
static void maxpool2(const nn_t *in, int size, int ch, nn_t *out)
{
    for (int y = 0; y < size; y += 2) {
        for (int x = 0; x < size; x += 2) {
            const nn_t *p = &in[(y * size + x) * ch];
            for (int c = 0; c < ch; c++) {
                nn_t m = p[c];
                if (p[c + ch] > m) m = p[c + ch];
                if (p[c + size * ch] > m) m = p[c + size * ch];
                if (p[c + size * ch + ch] > m) m = p[c + size * ch + ch];
                *out++ = m;
            }
        }
    }
}

static void dense(const nn_t *in, int ci, const nn_t *w, const acc_t *bias, const quant_t *q, int co, nn_t *out)
{
    for (int o = 0; o < co; o++) {
        out[o] = rescale(dot(bias[o], in, &w[o * ci], ci), q, 0);
    }
}

int nn_run(const uint8_t px[28 * 28], nn_t out[10])
{
    for (int i = 0; i < 28 * 28; i++) buf_b[i] = input(px[i]);

    conv3x3_relu(buf_b, 28, 1, W1, B1, Q1, 8, buf_a);
    maxpool2(buf_a, 28, 8, buf_b);
    conv3x3_relu(buf_b, 14, 8, W2, B2, Q2, 16, buf_a);
    maxpool2(buf_a, 14, 16, buf_b);
    dense(buf_b, 7 * 7 * 16, W3, B3, Q3, 10, out);

    int best = 0;
    for (int i = 1; i < 10; i++)
        if (out[i] > out[best]) best = i;
    return best;
}
