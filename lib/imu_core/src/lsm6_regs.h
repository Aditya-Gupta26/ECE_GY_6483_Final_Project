// lsm6_regs.h - register map for the IMU on both boards.
//
//   XIAO nRF52840 Sense : LSM6DS3TR-C
//   Course board (B-L475E-IOT01A) : LSM6DSL
//
// Every address, bit and field code below was checked against ST's official
// drivers (STMicroelectronics/lsm6ds3tr-c-pid and lsm6dsl-pid on GitHub). The two
// chips are identical for everything used here. Names follow the datasheet, as in
// Recitation 6, with an LSM6_ prefix so they can't clash with other headers.
//
// Pure C++14, no Mbed: also compiled into the host unit tests.
#pragma once
#include <stdint.h>

// ---- I2C address ------------------------------------------------------------
// 7-bit address 0x6A when the SA0 pin is low (XIAO Sense: confirmed by Seeed's
// example `LSM6DS3 myIMU(I2C_MODE, 0x6A)`; course board: Recitation 6), 0x6B when
// SA0 is high. Mbed's I2C functions take the 8-bit form (address << 1).
#define LSM6_ADDR7_SA0_LOW   0x6A
#define LSM6_ADDR7_SA0_HIGH  0x6B
#define LSM6_WHO_AM_I_VALUE  0x6A   // same on LSM6DS3TR-C and LSM6DSL

// ---- Register addresses ------------------------------------------------------
#define LSM6_DRDY_PULSE_CFG_G 0x0B  // Recitation 6 calls it DRDY_PULSE_CFG
#define LSM6_INT1_CTRL        0x0D
#define LSM6_WHO_AM_I         0x0F
#define LSM6_CTRL1_XL         0x10  // accelerometer: output data rate + full scale
#define LSM6_CTRL2_G          0x11  // gyroscope: output data rate + full scale
#define LSM6_CTRL3_C          0x12  // BDU, auto-increment, software reset
#define LSM6_STATUS_REG       0x1E  // new-data flags
#define LSM6_OUTX_L_G         0x22  // first of 12 output bytes: gyro X,Y,Z then accel X,Y,Z
#define LSM6_OUTX_L_XL        0x28

#define LSM6_BURST_LEN        12    // 0x22..0x2D in one I2C transaction

// ---- Bits ----------------------------------------------------------------------
#define LSM6_CTRL3_C_SW_RESET (1u << 0)  // software reset, clears itself when done
#define LSM6_CTRL3_C_IF_INC   (1u << 2)  // register address auto-increment (burst reads)
#define LSM6_CTRL3_C_BDU      (1u << 6)  // block data update: low/high bytes from one sample

#define LSM6_INT1_DRDY_XL     (1u << 0)  // INT1_CTRL: accel data-ready on the INT1 pin
#define LSM6_INT1_DRDY_G      (1u << 1)  // INT1_CTRL: gyro data-ready on the INT1 pin

#define LSM6_DRDY_PULSED      (1u << 7)  // DRDY_PULSE_CFG_G: short pulse instead of latched level
#define LSM6_DRDY_LATCHED     0x00       // DRDY_PULSE_CFG_G: data-ready stays high until the data is read

#define LSM6_STATUS_XLDA      (1u << 0)  // STATUS_REG: new accel data
#define LSM6_STATUS_GDA       (1u << 1)  // STATUS_REG: new gyro data

// ---- Field codes (values from ST's driver enums) ---------------------------------
#define LSM6_ODR_OFF     0
#define LSM6_ODR_12HZ5   1
#define LSM6_ODR_26HZ    2
#define LSM6_ODR_52HZ    3
#define LSM6_ODR_104HZ   4
#define LSM6_ODR_208HZ   5

#define LSM6_FS_XL_2G    0   // note the order: 2 g, 16 g, 4 g, 8 g
#define LSM6_FS_XL_16G   1
#define LSM6_FS_XL_4G    2
#define LSM6_FS_XL_8G    3

#define LSM6_FS_G_250DPS   0  // 3-bit field (FS_G + FS_125) at bits [3:1] of CTRL2_G
#define LSM6_FS_G_125DPS   1
#define LSM6_FS_G_500DPS   2
#define LSM6_FS_G_1000DPS  4
#define LSM6_FS_G_2000DPS  6

// CTRL1_XL = ODR_XL[7:4] | FS_XL[3:2]. Bits [1:0] stay 0: default (anti-aliasing) filtering.
constexpr uint8_t lsm6_ctrl1_xl(uint8_t odr_code, uint8_t fs_xl)
{
    return (uint8_t)((odr_code << 4) | (fs_xl << 2));
}

// CTRL2_G = ODR_G[7:4] | (FS_G + FS_125)[3:1]. Bit 0 must stay 0.
constexpr uint8_t lsm6_ctrl2_g(uint8_t odr_code, uint8_t fs_g)
{
    return (uint8_t)((odr_code << 4) | (fs_g << 1));
}

// Output data rate in Hz -> field code. 0 means "not supported here".
constexpr uint8_t lsm6_odr_code(uint32_t hz)
{
    return hz == 26  ? LSM6_ODR_26HZ
         : hz == 52  ? LSM6_ODR_52HZ
         : hz == 104 ? LSM6_ODR_104HZ
         : hz == 208 ? LSM6_ODR_208HZ
         : 0;
}

// ---- Compile-time cross-checks ----------------------------------------------------
// Recitation 6's tables (all at 104 Hz):
static_assert(lsm6_ctrl1_xl(LSM6_ODR_104HZ, LSM6_FS_XL_2G)  == 0x40, "Rec 6: 104 Hz, +/-2 g");
static_assert(lsm6_ctrl1_xl(LSM6_ODR_104HZ, LSM6_FS_XL_4G)  == 0x48, "Rec 6: 104 Hz, +/-4 g");
static_assert(lsm6_ctrl1_xl(LSM6_ODR_104HZ, LSM6_FS_XL_8G)  == 0x4C, "Rec 6: 104 Hz, +/-8 g");
static_assert(lsm6_ctrl1_xl(LSM6_ODR_104HZ, LSM6_FS_XL_16G) == 0x44, "Rec 6: 104 Hz, +/-16 g");
static_assert(lsm6_ctrl2_g(LSM6_ODR_104HZ, LSM6_FS_G_125DPS)  == 0x42, "Rec 6: 125 dps");
static_assert(lsm6_ctrl2_g(LSM6_ODR_104HZ, LSM6_FS_G_250DPS)  == 0x40, "Rec 6: 250 dps");
static_assert(lsm6_ctrl2_g(LSM6_ODR_104HZ, LSM6_FS_G_500DPS)  == 0x44, "Rec 6: 500 dps");
static_assert(lsm6_ctrl2_g(LSM6_ODR_104HZ, LSM6_FS_G_1000DPS) == 0x48, "Rec 6: 1000 dps");
static_assert(lsm6_ctrl2_g(LSM6_ODR_104HZ, LSM6_FS_G_2000DPS) == 0x4C, "Rec 6: 2000 dps");
static_assert((LSM6_CTRL3_C_BDU | LSM6_CTRL3_C_IF_INC) == 0x44, "Rec 6: CTRL3_C = 0x44");
static_assert((LSM6_INT1_DRDY_XL | LSM6_INT1_DRDY_G) == 0x03, "Rec 6: INT1_CTRL = 0x03");
static_assert(LSM6_DRDY_PULSED == 0x80, "Rec 6: DRDY_PULSE_CFG = 0x80");
// SynapSense settings (52 Hz, +/-16 g, +/-2000 dps):
static_assert(lsm6_ctrl1_xl(LSM6_ODR_52HZ, LSM6_FS_XL_16G)   == 0x34, "52 Hz, +/-16 g");
static_assert(lsm6_ctrl2_g(LSM6_ODR_52HZ, LSM6_FS_G_2000DPS) == 0x3C, "52 Hz, +/-2000 dps");
// Output layout: accel registers follow the 6 gyro bytes; the burst covers both.
static_assert(LSM6_OUTX_L_XL - LSM6_OUTX_L_G == 6, "accel output follows gyro output");
static_assert(LSM6_OUTX_L_G + LSM6_BURST_LEN - 1 == 0x2D, "burst ends at OUTZ_H_XL (0x2D)");
