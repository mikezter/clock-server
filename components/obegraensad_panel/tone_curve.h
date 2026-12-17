#pragma once

// Panel-level perceptual (0..255) -> N-bit linear BCM duty transfer curves.
//
// Animations always draw in perceptual brightness 0..255; the panel owns the
// curve that converts perceptual input to physical LED duty cycle:
//   OBEGRAENSAD_TONE_CURVE == 0 (LINEAR):  identity (debugging / pre-corrected input)
//   OBEGRAENSAD_TONE_CURVE == 1 (QUAD):    division-free exact x^2 (default prep curve)
//   OBEGRAENSAD_TONE_CURVE == 2 (CIE1931): 16-bit CIE 1931 lightness L* -> Y LUT
//
// The CIE 1931 table lives in PROGMEM on ESP8266 (0 bytes DRAM, dead-stripped
// unless CIE1931 or Canvas::set_cie() is referenced). Safe from main-loop
// rendering code; never call from the Timer1 NMI ISR.

#include <cstdint>

#ifdef USE_ESP8266
#include <pgmspace.h>
#define OBEGRAENSAD_PROGMEM PROGMEM
#else
#define OBEGRAENSAD_PROGMEM
#endif

#ifndef OBEGRAENSAD_TONE_CURVE
#define OBEGRAENSAD_TONE_CURVE 1
#endif

namespace esphome {
namespace obegraensad_panel {

enum class ToneCurve : uint8_t {
  LINEAR = 0,
  QUAD = 1,
  CIE1931 = 2,
};

inline const uint16_t CIE1931_LUT[256] OBEGRAENSAD_PROGMEM = {
        0u,    28u,    57u,    85u,   114u,   142u,   171u,   199u,
      228u,   256u,   285u,   313u,   341u,   370u,   398u,   427u,
      455u,   484u,   512u,   541u,   569u,   598u,   627u,   658u,
      689u,   721u,   755u,   789u,   825u,   861u,   899u,   937u,
      977u,  1018u,  1060u,  1103u,  1147u,  1192u,  1239u,  1287u,
     1336u,  1386u,  1437u,  1490u,  1544u,  1599u,  1656u,  1714u,
     1773u,  1834u,  1896u,  1959u,  2024u,  2090u,  2157u,  2226u,
     2297u,  2369u,  2442u,  2517u,  2593u,  2671u,  2751u,  2832u,
     2914u,  2999u,  3085u,  3172u,  3261u,  3352u,  3444u,  3538u,
     3634u,  3732u,  3831u,  3932u,  4035u,  4139u,  4245u,  4354u,
     4464u,  4575u,  4689u,  4804u,  4922u,  5041u,  5162u,  5285u,
     5410u,  5537u,  5666u,  5797u,  5930u,  6065u,  6202u,  6341u,
     6482u,  6626u,  6771u,  6918u,  7068u,  7220u,  7373u,  7529u,
     7687u,  7848u,  8010u,  8175u,  8342u,  8512u,  8683u,  8857u,
     9033u,  9212u,  9393u,  9576u,  9762u,  9949u, 10140u, 10333u,
    10528u, 10725u, 10926u, 11128u, 11333u, 11541u, 11751u, 11963u,
    12179u, 12396u, 12617u, 12840u, 13065u, 13293u, 13524u, 13757u,
    13993u, 14232u, 14474u, 14718u, 14965u, 15215u, 15467u, 15722u,
    15980u, 16241u, 16505u, 16771u, 17041u, 17313u, 17588u, 17866u,
    18147u, 18431u, 18717u, 19007u, 19300u, 19596u, 19894u, 20196u,
    20501u, 20809u, 21119u, 21433u, 21750u, 22071u, 22394u, 22720u,
    23050u, 23383u, 23719u, 24058u, 24400u, 24746u, 25095u, 25447u,
    25802u, 26161u, 26523u, 26888u, 27257u, 27629u, 28004u, 28383u,
    28765u, 29151u, 29540u, 29932u, 30328u, 30728u, 31131u, 31537u,
    31947u, 32360u, 32777u, 33198u, 33622u, 34050u, 34481u, 34916u,
    35355u, 35797u, 36243u, 36693u, 37146u, 37603u, 38064u, 38529u,
    38997u, 39469u, 39945u, 40425u, 40908u, 41396u, 41887u, 42382u,
    42881u, 43384u, 43891u, 44401u, 44916u, 45435u, 45957u, 46484u,
    47015u, 47549u, 48088u, 48631u, 49178u, 49728u, 50283u, 50843u,
    51406u, 51973u, 52545u, 53120u, 53700u, 54284u, 54873u, 55465u,
    56062u, 56663u, 57269u, 57878u, 58492u, 59111u, 59733u, 60360u,
    60992u, 61627u, 62268u, 62912u, 63561u, 64215u, 64873u, 65535u,
};

static inline uint16_t cie1931_raw(uint8_t perceptual) {
#ifdef USE_ESP8266
  return pgm_read_word(&CIE1931_LUT[perceptual]);
#else
  return CIE1931_LUT[perceptual];
#endif
}

// Scale a 16-bit linear value (0..65535) to N-bit linear BCM duty (0..(2^N-1))
// with exact shift-add division by 65535 (no integer divide).
template<int PLANES>
static inline uint16_t scale_u16_to_linear(uint32_t raw16) {
  static_assert(PLANES >= 1 && PLANES <= 16, "PLANES must be in 1..16");
  constexpr uint32_t MAX_LIN = (1u << PLANES) - 1u;
  const uint32_t scaled = raw16 * MAX_LIN + 32768u;
  return static_cast<uint16_t>((scaled + (scaled >> 16)) >> 16);
}

template<int PLANES>
static inline uint16_t cie1931_to_linear(uint8_t perceptual) {
  return scale_u16_to_linear<PLANES>(cie1931_raw(perceptual));
}

template<int PLANES>
static inline uint16_t quad_to_linear(uint8_t perceptual) {
  const uint32_t sq = static_cast<uint32_t>(perceptual) * static_cast<uint32_t>(perceptual);
  const uint32_t raw16 = (sq * 66050u + 32768u) >> 16;  // exact 0..65535 (65025 * 66050 / 65536 == 65535)
  return scale_u16_to_linear<PLANES>(raw16);
}

template<int PLANES, ToneCurve CURVE>
static inline uint16_t tone_encode(uint8_t perceptual) {
  if constexpr (CURVE == ToneCurve::CIE1931) {
    return cie1931_to_linear<PLANES>(perceptual);
  } else if constexpr (CURVE == ToneCurve::QUAD) {
    return quad_to_linear<PLANES>(perceptual);
  } else {
    if constexpr (PLANES <= 8) {
      return static_cast<uint16_t>(perceptual >> (8 - PLANES));
    } else {
      return static_cast<uint16_t>((static_cast<uint16_t>(perceptual) << (PLANES - 8)) |
                                   (perceptual >> (16 - PLANES)));
    }
  }
}

// Monotonic inverse of tone_encode(): recover perceptual 0..255 from N-bit
// linear duty via shift (LINEAR) or 8-step binary search (QUAD / CIE1931).
template<int PLANES, ToneCurve CURVE>
static inline uint8_t tone_decode(uint16_t linear) {
  if constexpr (CURVE == ToneCurve::LINEAR) {
    if constexpr (PLANES <= 8) {
      return static_cast<uint8_t>(linear << (8 - PLANES));
    } else {
      return static_cast<uint8_t>(linear >> (PLANES - 8));
    }
  } else {
    if (linear == 0u)
      return 0u;
    constexpr uint16_t MAX_LIN = static_cast<uint16_t>((1u << PLANES) - 1u);
    if (linear >= MAX_LIN)
      return 255u;
    uint8_t lo = 0u;
    uint8_t hi = 255u;
    while (lo < hi) {
      uint8_t mid = static_cast<uint8_t>((static_cast<uint16_t>(lo) + hi + 1u) >> 1);
      if (tone_encode<PLANES, CURVE>(mid) <= linear) {
        lo = mid;
      } else {
        hi = static_cast<uint8_t>(mid - 1u);
      }
    }
    return lo;
  }
}

static inline const char *tone_curve_name(ToneCurve curve) {
  switch (curve) {
    case ToneCurve::LINEAR:
      return "linear";
    case ToneCurve::QUAD:
      return "quad";
    case ToneCurve::CIE1931:
      return "cie1931";
  }
  return "unknown";
}

}  // namespace obegraensad_panel
}  // namespace esphome
