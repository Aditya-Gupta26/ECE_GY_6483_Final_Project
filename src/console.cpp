// console.cpp - see console.h
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "mbed.h"
#include "board.h"
#include "console.h"

static rtos::Mutex s_console_lock;
static char s_line[256];   // used only while holding s_console_lock

#include "app_config.h"
#if SYNAPSENSE_TEST_STALL
// For the stall diagnostic (stall_monitor.cpp): which thread holds the console.
osThreadId_t console_lock_owner(void) { return s_console_lock.get_owner(); }
#endif

bool console_write(const char *buf, size_t len)
{
    if (len == 0) return true;
    s_console_lock.lock();
    bool ok = board_console_write(buf, len) == len;
    s_console_lock.unlock();
    return ok;
}

bool console_printf(const char *fmt, ...)
{
    s_console_lock.lock();
    s_line[0] = '#';
    s_line[1] = ' ';
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(s_line + 2, sizeof(s_line) - 3, fmt, args);   // keep room for '\n'
    va_end(args);
    size_t len = 2;
    if (n > 0) {
        len += ((size_t)n < sizeof(s_line) - 3) ? (size_t)n : sizeof(s_line) - 4;
    }
    // Exactly one line: line breaks inside the message become spaces, otherwise the
    // second line would lack the "# " and corrupt a recording.
    for (size_t i = 2; i + 1 < len; i++) {
        if (s_line[i] == '\n' || s_line[i] == '\r') s_line[i] = ' ';
    }
    if (s_line[len - 1] == '\r') s_line[len - 1] = ' ';
    if (s_line[len - 1] != '\n') s_line[len++] = '\n';
    bool ok = board_console_write(s_line, len) == len;
    s_console_lock.unlock();
    return ok;
}
