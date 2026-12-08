// calibration_store.cpp - see calibration_store.h. XIAO (nRF52840) only.
#if defined(SYNAPSENSE_BLE)
#include "calibration_store.h"

#include <cstdio>
#include <cstring>

#include "mbed.h"
#include "nrf.h"

namespace {
constexpr uint32_t kPage = 0xED000u;          // first page of the application-data area
constexpr uint32_t kPageSize = 4096u;
constexpr uint32_t kFirmwareEnd = 0xED000u;   // end of the firmware area (core's linker script)
char g_where[64];

// Use the page only if it lies above the firmware and below the bootloader.
bool page_safe(void)
{
    const uint32_t boot = NRF_UICR->NRFFW[0];  // bootloader start (0xFFFFFFFF: none recorded)
    if (boot == 0xFFFFFFFFu) return false;
    return kPage >= kFirmwareEnd && kPage + kPageSize <= boot;
}
}  // namespace

const char *cal_store_where(void)
{
    std::snprintf(g_where, sizeof g_where, "flash page 0x%05lX, bootloader at 0x%05lX%s",
                  static_cast<unsigned long>(kPage), static_cast<unsigned long>(NRF_UICR->NRFFW[0]),
                  page_safe() ? "" : " (not safe: not used)");
    return g_where;
}

bool cal_store_load(cal::Values *v)
{
    if (!page_safe()) return false;
    cal::Record r;
    std::memcpy(&r, reinterpret_cast<const void *>(kPage), sizeof r);   // flash is memory-mapped
    return cal::record_unpack(&r, v);
}

static bool write_page(const cal::Record *r)
{
    if (!page_safe()) return false;
    mbed::FlashIAP flash;
    if (flash.init() != 0) return false;
    bool ok = flash.get_sector_size(kPage) == kPageSize && flash.erase(kPage, kPageSize) == 0;
    if (ok && r != nullptr) {
        // program() needs a multiple of the page (word) size
        uint8_t buf[(sizeof(cal::Record) + 3u) & ~3u];
        std::memset(buf, 0xFF, sizeof buf);
        std::memcpy(buf, r, sizeof *r);
        ok = flash.program(buf, kPage, sizeof buf) == 0;
    }
    flash.deinit();
    return ok;
}

bool cal_store_save(const cal::Values &v)
{
    cal::Record r;
    cal::record_pack(v, &r);
    if (!write_page(&r)) return false;
    cal::Values back;
    return cal_store_load(&back);   // read back and check
}

bool cal_store_clear(void) { return write_page(nullptr); }
#endif  // SYNAPSENSE_BLE
