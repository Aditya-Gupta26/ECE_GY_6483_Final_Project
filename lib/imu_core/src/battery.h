// battery.h - the XIAO's LiPo battery: from the ADC reading to millivolts and a percentage
// (docs/ROADMAP.md L2-7). The pins and their rules are in src/board_xiao.cpp.
//
// The battery reaches the ADC (P0.31) through a divider, 1 MOhm over 510 kOhm (the XIAO's
// usual values; check: a battery charging at constant voltage reads about 4.2 V), measured
// against the chip's internal 2.4 V reference at 12 bits, so the result does not depend on
// the 3.3 V supply.
// The percentage follows a typical single-cell LiPo discharge curve at light load; it is
// approximate (+/- 10%), and reads high while charging (the charger raises the voltage).
//
// Pure C++14, no Mbed: firmware and host tests.
#pragma once
#include <stdint.h>

namespace battery {
constexpr uint32_t kAdcFullScaleMv = 2400;    // internal 0.6 V reference, gain 1/4
constexpr uint32_t kAdcMax = 4095;            // 12 bits
constexpr uint32_t kDividerTopKohm = 1000;
constexpr uint32_t kDividerBottomKohm = 510;

// The battery voltage for a 12-bit ADC reading of P0.31.
uint32_t millivolts_from_adc(uint32_t raw12);
// 0-100 for a resting LiPo voltage (100 at 4.20 V and above, 0 at 3.30 V and below).
unsigned percent_from_millivolts(uint32_t mv);
}  // namespace battery
