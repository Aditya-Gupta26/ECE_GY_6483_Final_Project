// calibration_store.h - keeps the wearer's calibration (rest_calibration.h) in the XIAO's
// internal flash, so it survives power-off.
//
// Where: the first 4 KB page of 0xED000-0xF4000, the 28 KB the XIAO's bootloader keeps for
// application data (the core's linker script ends the firmware at 0xED000; firmware updates
// over the bootloader leave this area alone). Before any write the firmware reads the
// bootloader's start address from the chip (UICR NRFFW[0]) and refuses if the page is not
// below it, so a wrong address cannot damage the bootloader.
// Cost: erasing a page stops the CPU for up to about 85 ms (nRF52840 datasheet), once per
// calibration; a few samples are counted as missed.
#pragma once
#include "rest_calibration.h"

// Reads the stored values; false (and *v unchanged) if there are none, or they are corrupt.
bool cal_store_load(cal::Values *v);
// Erases the page and writes the values; false if the page is not safe or the write failed.
bool cal_store_save(const cal::Values &v);
// Erases the page (back to the defaults at the next boot).
bool cal_store_clear(void);
// A short description for the log: the page address and the bootloader's start.
const char *cal_store_where(void);
