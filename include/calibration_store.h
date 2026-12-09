// calibration_store.h - the wearer's calibration in flash, in the first 4 KB page at 0xED000
// (the bootloader's app-data area). Refuses to write unless that page is below the bootloader
// (UICR NRFFW[0]). An erase stalls the CPU up to ~85 ms.
#pragma once
#include "rest_calibration.h"

// False (and *v unchanged) if nothing valid is stored.
bool cal_store_load(cal::Values *v);
// Erases and writes; false if the page is not safe or the write failed.
bool cal_store_save(const cal::Values &v);
bool cal_store_clear(void);
// Page address and bootloader start, for the log.
const char *cal_store_where(void);
