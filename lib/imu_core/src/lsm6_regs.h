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

// ---- Built-in functions and filters (docs/SENSOR_NATIVE.md) -----------------------
// What the chip does natively we use, instead of coding it again: the gyroscope's own
// high-pass filter (removes the zero-rate offset), free-fall, wake-up (used for impacts),
// 6D orientation, tilt and the pedometer. The free-fall, wake-up and 6D flags sit next to
// STATUS_REG, so one 4-byte read (WAKE_UP_SRC..STATUS_REG) per sample replaces the 1-byte
// STATUS_REG read; the tilt flag (FUNC_SRC1) is one more 1-byte read. The flags are not
// latched (nothing is routed to a pin): each is up while its event lasts, and the firmware
// counts its rising edges. INT1 stays data-ready only.
#define LSM6_CTRL7_G          0x16  // gyroscope high-pass filter
#define LSM6_CTRL10_C         0x19  // embedded functions: pedometer, tilt
#define LSM6_WAKE_UP_SRC      0x1B  // free-fall / wake-up flags (up while the event lasts)
#define LSM6_D6D_SRC          0x1D  // 6D orientation
#define LSM6_SRC_BURST_LEN    4     // WAKE_UP_SRC, TAP_SRC, D6D_SRC, STATUS_REG
#define LSM6_STEP_COUNTER_L   0x4B  // 16-bit step count, low byte first
#define LSM6_FUNC_SRC1        0x53  // step / tilt flags (read with every sample: tilt is a 1/26 s pulse)
#define LSM6_TAP_CFG          0x58  // enables the basic interrupts (6D, free-fall, wake-up)
#define LSM6_TAP_THS_6D       0x59  // 6D threshold
#define LSM6_WAKE_UP_THS      0x5B  // wake-up threshold
#define LSM6_WAKE_UP_DUR      0x5C
#define LSM6_FREE_FALL        0x5D  // free-fall threshold and duration

#define LSM6_CTRL7_G_HP_EN_G        (1u << 6)  // gyro digital high-pass filter on
#define LSM6_CTRL7_G_HPM_SHIFT      4          // HPM_G: 2-bit cut-off field
#define LSM6_CTRL7_G_HPM_16MHZ      0          // cut-off 16 mHz (time constant ~10 s)
#define LSM6_CTRL10_C_FUNC_EN       (1u << 2)  // embedded functions on
#define LSM6_CTRL10_C_TILT_EN       (1u << 3)
#define LSM6_CTRL10_C_PEDO_EN       (1u << 4)
#define LSM6_TAP_CFG_LIR            (1u << 0)  // latch flags until read; only for events routed to a pin (unused)
#define LSM6_TAP_CFG_INTERRUPTS_EN  (1u << 7)  // 6D, free-fall, wake-up, tap on
#define LSM6_SIXD_THS_SHIFT         5          // TAP_THS_6D: 2-bit threshold field
#define LSM6_SIXD_THS_60DEG         2
#define LSM6_WK_THS_MASK            0x3F       // WAKE_UP_THS: 1 LSB = full scale / 64
#define LSM6_FF_DUR_SHIFT           3          // FREE_FALL: duration (1 LSB = 1 sample)
#define LSM6_FF_THS_312MG           3          // FREE_FALL: threshold code for 312 mg
#define LSM6_WAKE_UP_SRC_WU_IA      (1u << 3)  // wake-up (here: impact) happened
#define LSM6_WAKE_UP_SRC_FF_IA      (1u << 5)  // free-fall happened
#define LSM6_D6D_SRC_D6D_IA         (1u << 6)  // orientation changed
#define LSM6_D6D_SRC_ORIENT_MASK    0x3F       // XL XH YL YH ZL ZH
#define LSM6_FUNC_SRC1_STEP_DET     (1u << 4)
#define LSM6_FUNC_SRC1_TILT_IA      (1u << 5)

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

// CTRL7_G value: gyro high-pass filter on, 16 mHz cut-off (ST's LSM6DS3TR_C_HP_16mHz_LP2).
constexpr uint8_t lsm6_ctrl7_g_hpf_16mhz()
{
    return static_cast<uint8_t>(LSM6_CTRL7_G_HP_EN_G | (LSM6_CTRL7_G_HPM_16MHZ << LSM6_CTRL7_G_HPM_SHIFT));
}
static_assert(lsm6_ctrl7_g_hpf_16mhz() == 0x40, "CTRL7_G: HP_EN_G, HPM_G = 16 mHz");

