/* A stand-in for the STM32F7 HAL, so that the LXR's Oscillator.c and wavetable.c compile
 * on a computer: only what they touch. */
#ifndef SHIM_HAL_H
#define SHIM_HAL_H
#include <stdint.h>
#include <string.h>
#include <math.h>
#define I2S_AUDIOFREQ_44K 44100u
#define __IO volatile
typedef struct { uint32_t w; struct { uint32_t _r:28, V:1, C:1, Z:1, N:1; } b; } APSR_TypeShim;
#define APSR_Type APSR_TypeShim
static inline uint32_t __get_APSR(void) { return 0; }
static inline uint32_t __CLZ(uint32_t v) { return v ? (uint32_t)__builtin_clz(v) : 32u; }
static inline int32_t __SSAT(int32_t v, int b) { int32_t m = (1 << (b - 1)) - 1; return v > m ? m : v < -m - 1 ? -m - 1 : v; }
static inline int16_t sat16(int32_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
static inline uint32_t __QSUB16(uint32_t a, uint32_t b) {
    int16_t lo = sat16((int16_t)a - (int16_t)b), hi = sat16((int16_t)(a >> 16) - (int16_t)(b >> 16));
    return (uint16_t)lo | ((uint32_t)(uint16_t)hi << 16);
}
static inline uint32_t __QADD16(uint32_t a, uint32_t b) {
    int16_t lo = sat16((int16_t)a + (int16_t)b), hi = sat16((int16_t)(a >> 16) + (int16_t)(b >> 16));
    return (uint16_t)lo | ((uint32_t)(uint16_t)hi << 16);
}
typedef int HAL_StatusTypeDef;
typedef struct { int x; } RNG_HandleTypeDef;
#endif
