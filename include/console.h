// console.h - the safe way to print: one mutex keeps lines from different threads, and the
// recorder's CSV, from mixing (Lecture 11). On the XIAO plain printf() does not reach USB.
// May wait up to ~20 ms for a slow reader, then drops the rest; never call from an ISR.
#pragma once
#include <stddef.h>

// Write all of buf as one piece. False if nobody is listening.
bool console_write(const char *buf, size_t len);

// One debug line, prefixed "# " so recording tools skip it; newline added, cut at ~250 chars.
bool console_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
