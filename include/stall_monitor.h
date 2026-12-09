// stall_monitor.h - debug-only freeze diagnostic (env xiao_stall): if loop() stalls for 600 ms,
// thread snapshots are kept in .noinit RAM through the watchdog reset and printed after it.
#pragma once
#include <stdint.h>

void stall_monitor_start(void);          // in setup(), after the console is up
void stall_monitor_mark(uint32_t where); // loop(): where it is (progress + breadcrumb)
void stall_monitor_deliberate(void);     // the stall that follows is on purpose
void stall_monitor_print(void);
