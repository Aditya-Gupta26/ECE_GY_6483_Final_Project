// stall_monitor.h - debug-only diagnostic for "the board froze and the watchdog reset
// it" (env xiao_stall, SYNAPSENSE_TEST_STALL=1; not part of any normal build).
//
// A top-priority thread watches loop()'s progress. If loop() stops for 600 ms, it takes
// up to 6 snapshots of every thread (state, priority, the code address it is at) before
// the 2 s watchdog fires, and keeps them in RAM that a watchdog reset does not clear
// (.noinit). After the reset, stall_monitor_print() writes that report to the console.
#pragma once
#include <stdint.h>

void stall_monitor_start(void);          // in setup(), after the console is up
void stall_monitor_mark(uint32_t where); // loop(): where it is (progress + breadcrumb)
void stall_monitor_deliberate(void);     // the stall that follows is on purpose
void stall_monitor_print(void);          // loop(): prints the report now and then
