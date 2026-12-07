#!/usr/bin/env python3
"""Cross-check every constant in lib/imu_core/src/lsm6_regs.h (and the range /
sensitivity settings in imu_config.h) against ST's official drivers.

    python3 -I check_regs.py --project <root> --refs <dir with ST files> --cxx c++ --work <tmpdir>

The ST files (downloaded beforehand, never executed) are parsed as text:
  lsm6ds3tr-c_reg.h / lsm6ds3tr-c_reg.c  (XIAO Sense: LSM6DS3TR-C)
  lsm6dsl_reg.h     / lsm6dsl_reg.c      (course board: LSM6DSL)

The project's values are obtained by compiling a generated program against
lsm6_regs.h / imu_config.h and printing every macro and the constexpr helpers,
so the compiler (not a regex) evaluates them. Every object-like LSM6_* macro in
the header must be mapped to an ST-derived expectation, or the check fails.
"""

import argparse
import os
import re
import subprocess
import sys

CHIPS = [("LSM6DS3TR_C", "lsm6ds3tr_c", "lsm6ds3tr-c"), ("LSM6DSL", "lsm6dsl", "lsm6dsl")]

checks = 0
failures = []


def check(cond, msg):
    global checks
    checks += 1
    if not cond:
        failures.append(msg)
        print("FAIL [regs] " + msg)


# ---------------------------------------------------------------- ST parsing
def parse_st(refs, up, low, stem):
    h = open(os.path.join(refs, stem + "_reg.h"), encoding="utf-8", errors="replace").read()
    c = open(os.path.join(refs, stem + "_reg.c"), encoding="utf-8", errors="replace").read()
    st = {"defines": {}, "structs": {}, "enums": {}, "sens": {}}
    for m in re.finditer(r"#define\s+%s_(\w+)\s+\(?(0x[0-9A-Fa-f]+|\d+)U?\)?" % up, h):
        st["defines"][m.group(1)] = int(m.group(2), 0)
    # Bitfield structs: little-endian branch, fields accumulate from bit 0.
    for m in re.finditer(r"typedef\s+struct\s*\{(.*?)\}\s*(%s_\w+)_t\s*;" % low, h, re.S):
        body, name = m.group(1), m.group(2)
        le = re.search(r"DRV_BYTE_ORDER\s*==\s*DRV_LITTLE_ENDIAN(.*?)#elif", body, re.S)
        if not le:
            continue
        fields, off = {}, 0
        for f in re.finditer(r"uint8_t\s+(\w+)\s*:\s*(\d+)\s*;", le.group(1)):
            w = int(f.group(2))
            fields[f.group(1)] = (off, w)
            off += w
        if off == 8:
            st["structs"][name[len(low) + 1:]] = fields
    for m in re.finditer(r"typedef\s+enum\s*\{(.*?)\}\s*(%s_\w+)_t\s*;" % low, h, re.S):
        vals = {}
        for e in re.finditer(r"(%s_\w+)\s*=\s*(0x[0-9A-Fa-f]+|\d+)" % up, m.group(1)):
            vals[e.group(1)[len(up) + 1:]] = int(e.group(2), 0)
        st["enums"][m.group(2)[len(low) + 1:]] = vals
    for fn in ("from_fs16g_to_mg", "from_fs2000dps_to_mdps"):
        m = re.search(r"%s_%s\s*\([^)]*\)\s*\{\s*return\s*\(\s*\(float_t\)\s*lsb\s*\*\s*([0-9.]+)f\s*\)\s*;" % (low, fn), c)
        if m:
            st["sens"][fn] = float(m.group(1))
    return st


def field(st, reg, name):
    """(offset, width) of a field of an ST register struct."""
    return st["structs"][reg][name]


def enum_value(st, key):
    """The value of an enum member by its name (without the chip prefix), from any enum."""
    for vals in st["enums"].values():
        if key in vals:
            return vals[key]
    raise KeyError(key)


def bit(st, reg, field):
    off, w = st["structs"][reg][field]
    assert w == 1
    return 1 << off


# ---------------------------------------------------------------- project values
def project_values(root, cxx, work):
    hdr = os.path.join(root, "lib", "imu_core", "src", "lsm6_regs.h")
    text = open(hdr, encoding="utf-8").read()
    names = re.findall(r"^\s*#define\s+(LSM6_\w+)(?!\()\s", text, re.M)
    lines = ['#include <stdio.h>', '#include "lsm6_regs.h"', '#include "imu_config.h"', 'int main() {']
    for n in names:
        lines.append('  printf("%s=%%ld\\n", (long)(%s));' % (n, n))
    for o in range(16):
        for f in range(4):
            lines.append('  printf("ctrl1_xl(%d,%d)=%%d\\n", (int)lsm6_ctrl1_xl(%d,%d));' % (o, f, o, f))
        for f in (0, 1, 2, 4, 6):
            lines.append('  printf("ctrl2_g(%d,%d)=%%d\\n", (int)lsm6_ctrl2_g(%d,%d));' % (o, f, o, f))
    for hz in (0, 1, 12, 13, 26, 52, 104, 208, 416, 833, 1660, 6660):
        lines.append('  printf("odr_code(%d)=%%d\\n", (int)lsm6_odr_code(%d));' % (hz, hz))
    lines += [
        '  printf("kFsXl=%d\\n", (int)imu::kFsXl);',
        '  printf("kFsG=%d\\n", (int)imu::kFsG);',
        '  printf("kOdrHz=%ld\\n", (long)imu::kOdrHz);',
        '  printf("kAccMicroGPerLsb=%ld\\n", (long)imu::kAccMicroGPerLsb);',
        '  printf("kGyroMilliDpsPerLsb=%ld\\n", (long)imu::kGyroMilliDpsPerLsb);',
        '  printf("kAccGPerLsb=%.9g\\n", (double)imu::kAccGPerLsb);',
        '  printf("kGyroDpsPerLsb=%.9g\\n", (double)imu::kGyroDpsPerLsb);',
        '  return 0;', '}']
    src = os.path.join(work, "regs_dump.cpp")
    exe = os.path.join(work, "regs_dump")
    with open(src, "w") as f:
        f.write("\n".join(lines) + "\n")
    subprocess.run([cxx, "-std=c++14", "-Wall", "-Wextra", "-Werror", "-I",
                    os.path.join(root, "lib", "imu_core", "src"), src, "-o", exe], check=True)
    out = subprocess.run([exe], check=True, capture_output=True, text=True).stdout
    vals = {}
    for line in out.splitlines():
        k, v = line.split("=", 1)
        vals[k] = float(v) if "." in v or "e" in v else int(v)
    return names, vals


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--project", required=True)
    ap.add_argument("--refs", required=True)
    ap.add_argument("--cxx", default="c++")
    ap.add_argument("--work", required=True)
    a = ap.parse_args()

    names, pv = project_values(a.project, a.cxx, a.work)
    check(len(names) >= 30, "found %d LSM6_ macros in lsm6_regs.h (parser sanity)" % len(names))

    sts = {}
    for up, low, stem in CHIPS:
        st = parse_st(a.refs, up, low, stem)
        sts[up] = st
        # parser sanity: the things we need were found
        for reg in ("CTRL1_XL", "CTRL2_G", "CTRL3_C", "INT1_CTRL", "DRDY_PULSE_CFG_G", "STATUS_REG",
                    "WHO_AM_I", "OUTX_L_G", "OUTX_L_XL", "OUTZ_H_XL", "I2C_ADD_L", "I2C_ADD_H", "ID"):
            check(reg in st["defines"], "%s: #define %s_%s not found in ST header" % (up, up, reg))
        for s in ("ctrl1_xl", "ctrl2_g", "ctrl3_c", "int1_ctrl", "drdy_pulse_cfg_g", "status_reg"):
            check(s in st["structs"], "%s: bitfield struct %s not found" % (up, s))
        for e in ("fs_xl", "odr_xl", "fs_g", "odr_g"):
            check(e in st["enums"], "%s: enum %s not found" % (up, e))
        for s in ("from_fs16g_to_mg", "from_fs2000dps_to_mdps"):
            check(s in st["sens"], "%s: sensitivity function %s not found" % (up, s))
    if failures:
        print("regs: %d checks, %d failures (ST files could not be parsed)" % (checks, len(failures)))
        return 1

    def expectations(st):
        d, en = st["defines"], st["enums"]
        e = {
            "LSM6_ADDR7_SA0_LOW": d["I2C_ADD_L"] >> 1,      # ST gives the 8-bit read address
            "LSM6_ADDR7_SA0_HIGH": d["I2C_ADD_H"] >> 1,
            "LSM6_WHO_AM_I_VALUE": d["ID"],
            "LSM6_DRDY_PULSE_CFG_G": d["DRDY_PULSE_CFG_G"],
            "LSM6_INT1_CTRL": d["INT1_CTRL"],
            "LSM6_WHO_AM_I": d["WHO_AM_I"],
            "LSM6_CTRL1_XL": d["CTRL1_XL"],
            "LSM6_CTRL2_G": d["CTRL2_G"],
            "LSM6_CTRL3_C": d["CTRL3_C"],
            "LSM6_STATUS_REG": d["STATUS_REG"],
            "LSM6_OUTX_L_G": d["OUTX_L_G"],
            "LSM6_OUTX_L_XL": d["OUTX_L_XL"],
            "LSM6_BURST_LEN": d["OUTZ_H_XL"] - d["OUTX_L_G"] + 1,
            "LSM6_CTRL3_C_SW_RESET": bit(st, "ctrl3_c", "sw_reset"),
            "LSM6_CTRL3_C_IF_INC": bit(st, "ctrl3_c", "if_inc"),
            "LSM6_CTRL3_C_BDU": bit(st, "ctrl3_c", "bdu"),
            "LSM6_INT1_DRDY_XL": bit(st, "int1_ctrl", "int1_drdy_xl"),
            "LSM6_INT1_DRDY_G": bit(st, "int1_ctrl", "int1_drdy_g"),
            "LSM6_DRDY_PULSED": bit(st, "drdy_pulse_cfg_g", "drdy_pulsed"),
            # Latched data-ready = DRDY_PULSE_CFG_G with drdy_pulsed (and every other field) 0.
            "LSM6_DRDY_LATCHED": 0,
            "LSM6_STATUS_XLDA": bit(st, "status_reg", "xlda"),
            "LSM6_STATUS_GDA": bit(st, "status_reg", "gda"),
            # built-in functions and filters (docs/SENSOR_NATIVE.md)
            "LSM6_CTRL7_G": d["CTRL7_G"],
            "LSM6_CTRL10_C": d["CTRL10_C"],
            "LSM6_WAKE_UP_SRC": d["WAKE_UP_SRC"],
            "LSM6_D6D_SRC": d["D6D_SRC"],
            "LSM6_SRC_BURST_LEN": d["STATUS_REG"] - d["WAKE_UP_SRC"] + 1,
            "LSM6_STEP_COUNTER_L": d["STEP_COUNTER_L"],
            "LSM6_FUNC_SRC1": d["FUNC_SRC1"],
            "LSM6_TAP_CFG": d["TAP_CFG"],
            "LSM6_TAP_THS_6D": d["TAP_THS_6D"],
            "LSM6_WAKE_UP_THS": d["WAKE_UP_THS"],
            "LSM6_WAKE_UP_DUR": d["WAKE_UP_DUR"],
            "LSM6_FREE_FALL": d["FREE_FALL"],
            "LSM6_CTRL7_G_HP_EN_G": bit(st, "ctrl7_g", "hp_en_g"),
            "LSM6_CTRL7_G_HPM_SHIFT": field(st, "ctrl7_g", "hpm_g")[0],
            # ST's HP_16mHz_LP2 = hp_en_g (bit 7 of the code) + hpm_g in bits 5:4
            "LSM6_CTRL7_G_HPM_16MHZ": (enum_value(st, "HP_16mHz_LP2") & 0x30) >> 4,
            "LSM6_CTRL10_C_FUNC_EN": bit(st, "ctrl10_c", "func_en"),
            "LSM6_CTRL10_C_TILT_EN": bit(st, "ctrl10_c", "tilt_en"),
            "LSM6_CTRL10_C_PEDO_EN": bit(st, "ctrl10_c", "pedo_en"),
            "LSM6_TAP_CFG_LIR": bit(st, "tap_cfg", "lir"),
            "LSM6_TAP_CFG_INTERRUPTS_EN": bit(st, "tap_cfg", "interrupts_enable"),
            "LSM6_SIXD_THS_SHIFT": field(st, "tap_ths_6d", "sixd_ths")[0],
            "LSM6_SIXD_THS_60DEG": enum_value(st, "DEG_60"),
            "LSM6_WK_THS_MASK": (1 << field(st, "wake_up_ths", "wk_ths")[1]) - 1,
            "LSM6_FF_DUR_SHIFT": field(st, "free_fall", "ff_dur")[0],
            "LSM6_FF_THS_312MG": enum_value(st, "FF_TSH_312mg"),
            "LSM6_WAKE_UP_SRC_WU_IA": bit(st, "wake_up_src", "wu_ia"),
            "LSM6_WAKE_UP_SRC_FF_IA": bit(st, "wake_up_src", "ff_ia"),
            "LSM6_D6D_SRC_D6D_IA": bit(st, "d6d_src", "d6d_ia"),
            "LSM6_D6D_SRC_ORIENT_MASK": sum(bit(st, "d6d_src", f) for f in ("xl", "xh", "yl", "yh", "zl", "zh")),
            "LSM6_FUNC_SRC1_STEP_DET": bit(st, "func_src1", "step_detected"),
            "LSM6_FUNC_SRC1_TILT_IA": bit(st, "func_src1", "tilt_ia"),
            "LSM6_FS_XL_2G": en["fs_xl"]["2g"],
            "LSM6_FS_XL_16G": en["fs_xl"]["16g"],
            "LSM6_FS_XL_4G": en["fs_xl"]["4g"],
            "LSM6_FS_XL_8G": en["fs_xl"]["8g"],
            "LSM6_FS_G_250DPS": en["fs_g"]["250dps"],
            "LSM6_FS_G_125DPS": en["fs_g"]["125dps"],
            "LSM6_FS_G_500DPS": en["fs_g"]["500dps"],
            "LSM6_FS_G_1000DPS": en["fs_g"]["1000dps"],
            "LSM6_FS_G_2000DPS": en["fs_g"]["2000dps"],
        }
        # One ODR code is used for both sensors: ST's accel and gyro enums must agree.
        for ours, theirs in (("OFF", "ODR_OFF"), ("12HZ5", "ODR_12Hz5"), ("26HZ", "ODR_26Hz"),
                             ("52HZ", "ODR_52Hz"), ("104HZ", "ODR_104Hz"), ("208HZ", "ODR_208Hz")):
            xl, gy = en["odr_xl"]["XL_" + theirs], en["odr_g"]["GY_" + theirs]
            check(xl == gy, "ST %s: XL_%s (%d) != GY_%s (%d)" % ("?", theirs, xl, theirs, gy))
            e["LSM6_ODR_" + ours] = xl
        return e

    for up, st in sts.items():
        exp = expectations(st)
        for n in names:
            check(n in exp, "%s: no ST reference mapping for project constant %s (unchecked)" % (up, n))
            if n in exp:
                check(pv[n] == exp[n], "%s: %s = 0x%X, ST says 0x%X" % (up, n, pv[n], exp[n]))
        # Register field layout used by the packing helpers.
        c1, c2 = st["structs"]["ctrl1_xl"], st["structs"]["ctrl2_g"]
        check(c1["odr_xl"] == (4, 4), "%s: CTRL1_XL.odr_xl at %s, project assumes bits [7:4]" % (up, c1["odr_xl"]))
        check(c1["fs_xl"] == (2, 2), "%s: CTRL1_XL.fs_xl at %s, project assumes bits [3:2]" % (up, c1["fs_xl"]))
        check(c2["odr_g"] == (4, 4), "%s: CTRL2_G.odr_g at %s, project assumes bits [7:4]" % (up, c2["odr_g"]))
        check(c2["fs_g"] == (1, 3), "%s: CTRL2_G.fs_g at %s, project assumes 3-bit field at [3:1]" % (up, c2["fs_g"]))
        for o in range(16):
            for f in range(4):
                want = (o << c1["odr_xl"][0]) | (f << c1["fs_xl"][0])
                got = pv["ctrl1_xl(%d,%d)" % (o, f)]
                check(got == want, "%s: lsm6_ctrl1_xl(%d,%d) = 0x%02X, ST layout gives 0x%02X" % (up, o, f, got, want))
            for f in (0, 1, 2, 4, 6):
                want = (o << c2["odr_g"][0]) | (f << c2["fs_g"][0])
                got = pv["ctrl2_g(%d,%d)" % (o, f)]
                check(got == want, "%s: lsm6_ctrl2_g(%d,%d) = 0x%02X, ST layout gives 0x%02X" % (up, o, f, got, want))
        en = st["enums"]
        # lsm6_odr_code: Hz -> ST code for the four supported rates, 0 otherwise.
        hz_map = {26: en["odr_xl"]["XL_ODR_26Hz"], 52: en["odr_xl"]["XL_ODR_52Hz"],
                  104: en["odr_xl"]["XL_ODR_104Hz"], 208: en["odr_xl"]["XL_ODR_208Hz"]}
        for hz in (0, 1, 12, 13, 26, 52, 104, 208, 416, 833, 1660, 6660):
            check(pv["odr_code(%d)" % hz] == hz_map.get(hz, 0),
                  "%s: lsm6_odr_code(%d) = %d, expected %d" % (up, hz, pv["odr_code(%d)" % hz], hz_map.get(hz, 0)))
        # The intended configuration: 52 Hz, +/-16 g, +/-2000 dps, BDU + IF_INC, pulsed DRDY on INT1.
        check(pv["kFsXl"] == en["fs_xl"]["16g"], "%s: imu::kFsXl is not ST's 16g code" % up)
        check(pv["kFsG"] == en["fs_g"]["2000dps"], "%s: imu::kFsG is not ST's 2000dps code" % up)
        want_c1 = (en["odr_xl"]["XL_ODR_52Hz"] << 4) | (en["fs_xl"]["16g"] << 2)
        want_c2 = (en["odr_g"]["GY_ODR_52Hz"] << 4) | (en["fs_g"]["2000dps"] << 1)
        check(want_c1 == 0x34 and pv["ctrl1_xl(3,1)"] == want_c1, "%s: CTRL1_XL for 52 Hz/16 g should be 0x%02X" % (up, want_c1))
        check(want_c2 == 0x3C and pv["ctrl2_g(3,6)"] == want_c2, "%s: CTRL2_G for 52 Hz/2000 dps should be 0x%02X" % (up, want_c2))
        want_c3 = bit(st, "ctrl3_c", "bdu") | bit(st, "ctrl3_c", "if_inc")
        check(want_c3 == 0x44 and (pv["LSM6_CTRL3_C_BDU"] | pv["LSM6_CTRL3_C_IF_INC"]) == want_c3,
              "%s: CTRL3_C BDU|IF_INC should be 0x%02X" % (up, want_c3))
        check(bit(st, "drdy_pulse_cfg_g", "drdy_pulsed") == 0x80, "%s: DRDY_PULSED should be 0x80" % up)
        check(pv.get("LSM6_DRDY_LATCHED", -1) & bit(st, "drdy_pulse_cfg_g", "drdy_pulsed") == 0,
              "%s: LSM6_DRDY_LATCHED must clear drdy_pulsed" % up)
        check(bit(st, "int1_ctrl", "int1_drdy_xl") == 0x01, "%s: INT1_DRDY_XL should be 0x01" % up)
        # Sensitivities from ST's conversion functions.
        mg = st["sens"]["from_fs16g_to_mg"]
        mdps = st["sens"]["from_fs2000dps_to_mdps"]
        check(abs(mg - 0.488) < 1e-12, "%s: ST 16 g sensitivity is %g mg/LSB" % (up, mg))
        check(abs(mdps - 70.0) < 1e-12, "%s: ST 2000 dps sensitivity is %g mdps/LSB" % (up, mdps))
        check(pv["kAccMicroGPerLsb"] == round(mg * 1000), "%s: kAccMicroGPerLsb %d vs ST %g mg" % (up, pv["kAccMicroGPerLsb"], mg))
        check(pv["kGyroMilliDpsPerLsb"] == round(mdps), "%s: kGyroMilliDpsPerLsb %d vs ST %g mdps" % (up, pv["kGyroMilliDpsPerLsb"], mdps))
        check(abs(pv["kAccGPerLsb"] - mg / 1000) < 1e-9, "%s: kAccGPerLsb %g vs ST %g g" % (up, pv["kAccGPerLsb"], mg / 1000))
        check(abs(pv["kGyroDpsPerLsb"] - mdps / 1000) < 1e-7, "%s: kGyroDpsPerLsb %g vs ST %g dps" % (up, pv["kGyroDpsPerLsb"], mdps / 1000))

    # "The two chips are identical for everything used here."
    e1, e2 = expectations(sts["LSM6DS3TR_C"]), expectations(sts["LSM6DSL"])
    for n in names:
        if n in e1 and n in e2:
            check(e1[n] == e2[n], "chips differ on %s: LSM6DS3TR-C 0x%X vs LSM6DSL 0x%X" % (n, e1[n], e2[n]))

    print("regs: %d checks, %d failures" % (checks, len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
