// battery.h - the XIAO's LiPo: ADC reading to millivolts and an approximate percentage.
#pragma once
#include <stdint.h>

namespace battery {
constexpr uint32_t kAdcFullScaleMv = 2400;    // internal 0.6 V reference, gain 1/4
constexpr uint32_t kAdcMax = 4095;            // 12 bits
constexpr uint32_t kDividerTopKohm = 1000;
constexpr uint32_t kDividerBottomKohm = 510;

// The battery voltage for a 12-bit ADC reading of P0.31.
uint32_t millivolts_from_adc(uint32_t raw12);
// 0-100 on a typical LiPo curve (3.30-4.20 V), +/- 10%; reads high while charging.
unsigned percent_from_millivolts(uint32_t mv);
}  // namespace battery
