// console.h - the one safe way to print to the serial console.
//
// Every write happens under one mutex, so lines from different threads never get
// mixed together (Lecture 11). That matters because the recorder streams CSV over
// the same port: a debug line landing inside a CSV line would corrupt B's recording.
//
// On the XIAO, plain printf() does NOT go to the USB port. Use console_printf().
// Both functions may wait while a computer is connected but slow to read (on the XIAO:
// at most ~20 ms without progress, then the rest is dropped and they return false; see
// board_xiao.cpp), so don't call them from time-critical code, and never from an ISR.
#pragma once
#include <stddef.h>

// Write all of buf as one piece. False if nobody is listening (XIAO USB port closed).
bool console_write(const char *buf, size_t len);

// For debug messages from any thread: writes one line starting with "# " (so the
// recording tools skip it), adding the newline if missing. Longer than ~250
// characters gets cut off. Returns false if nobody is listening.
bool console_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
