// battery.cpp - see battery.h.
#include "battery.h"

namespace battery {

uint32_t millivolts_from_adc(uint32_t raw12)
{
    if (raw12 > kAdcMax) raw12 = kAdcMax;
    const uint32_t pin_mv = (raw12 * kAdcFullScaleMv + kAdcMax / 2) / kAdcMax;
    return (pin_mv * (kDividerTopKohm + kDividerBottomKohm) + kDividerBottomKohm / 2) / kDividerBottomKohm;
}

unsigned percent_from_millivolts(uint32_t mv)
{
    // A typical LiPo cell at light load (voltage, percent), linear in between.
    static const uint16_t kMv[] = {3300, 3500, 3600, 3650, 3700, 3750, 3800, 3900, 4000, 4100, 4200};
    static const uint8_t kPct[] = {0, 5, 12, 20, 30, 40, 50, 65, 80, 90, 100};
    const unsigned n = sizeof kMv / sizeof kMv[0];
    if (mv <= kMv[0]) return 0;
    if (mv >= kMv[n - 1]) return 100;
    unsigned i = 1;
    while (mv > kMv[i]) i++;
    const uint32_t span = static_cast<uint32_t>(kMv[i] - kMv[i - 1]);
    const uint32_t into = mv - kMv[i - 1];
    return kPct[i - 1] + static_cast<unsigned>((into * static_cast<uint32_t>(kPct[i] - kPct[i - 1]) + span / 2) / span);
}

}  // namespace battery
