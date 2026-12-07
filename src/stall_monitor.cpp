// stall_monitor.cpp - see stall_monitor.h. Debug-only (SYNAPSENSE_TEST_STALL).
#include "app_config.h"
#if SYNAPSENSE_TEST_STALL
#include <string.h>
#include "mbed.h"
#include "rtx_os.h"
#include "console.h"
#include "imu_acquisition.h"
#include "stall_monitor.h"
#include "Alerts.h"
#include "ble_hci_peek.h"

osThreadId_t console_lock_owner(void);   // console.cpp (debug builds only)

using namespace std::chrono_literals;

namespace {
constexpr uint32_t kMagic = 0x57A11ED5u;
constexpr uint32_t kStallMs = 600;      // loop() silent this long: take snapshots
constexpr unsigned kSnaps = 6;          // every 150 ms: 600 .. 1350 ms (watchdog at 2 s)
constexpr unsigned kThreads = 10;

struct Snap {
    char name[12];
    uint8_t state;     // RTX state: 0x01 ready, 0x02 running, 0x13 delay, 0x33 thread flags,
                       // 0x43 event flags, 0x53 mutex, 0x63 semaphore, 0x83 message get
    int8_t prio;
    uint32_t pc, lr;
};
struct Report {
    uint32_t magic;
    uint32_t boots;          // boots since the RAM was last initialised (power-on)
    uint32_t valid;          // kMagic: a stall was captured before the last reset
    uint32_t deliberate;
    uint32_t stall_at_ms;    // IMU clock when loop() was last seen
    uint32_t mark;           // loop()'s last breadcrumb
    uint32_t passes;
    uint32_t wdt_req[kSnaps];   // NRF_WDT->REQSTATUS per snapshot: bit n = RR[n] not yet fed
    uint8_t ble_pending[kSnaps], ble_max[kSnaps];
    uint32_t nsnaps;
    char lock_owner[kSnaps][12];
    uint32_t nthreads[kSnaps];
    Snap snap[kSnaps][kThreads];
};
Report s_rep __attribute__((section(".noinit")));
Report s_prev;                       // copy of the report from before this boot
uint32_t s_resetreas;

volatile uint32_t s_passes;
volatile uint32_t s_mark;
volatile bool s_deliberate;

MBED_ALIGN(8) unsigned char s_stack[2048];
rtos::Thread s_thread(osPriorityRealtime, sizeof(s_stack), s_stack, "stallmon");

void copy_name(char *dst, const char *src)
{
    if (!src) src = "?";
    strncpy(dst, src, 11);
    dst[11] = '\0';
}

// RTX keeps a switched-out thread's registers on its own stack: [S16-S31 if it used
// the FPU] [R4-R11] then the hardware frame [R0 R1 R2 R3 R12 LR PC xPSR].
void saved_pc(const osRtxThread_t *t, uint32_t *pc, uint32_t *lr)
{
    *pc = *lr = 0;
    const bool fp = (t->stack_frame & 0x10u) == 0u;
    const uint32_t frame = t->sp + (fp ? 64u : 0u) + 32u;
    const uint32_t lo = (uint32_t)t->stack_mem, hi = lo + t->stack_size;
    if (t->stack_mem == nullptr || frame < lo || frame + 32u > hi) return;
    const uint32_t *f = (const uint32_t *)frame;
    *lr = f[5];
    *pc = f[6];
}

void snapshot(unsigned k)
{
    osThreadId_t ids[kThreads];
    const int32_t lock = osKernelLock();
    const uint32_t n = osThreadEnumerate(ids, kThreads);
    const osThreadId_t self = osThreadGetId();
    s_rep.nthreads[k] = n;
    s_rep.wdt_req[k] = NRF_WDT->REQSTATUS;
    s_rep.ble_pending[k] = ble_hci_in_flight();
    s_rep.ble_max[k] = ble_hci_buffers();
    for (uint32_t i = 0; i < n; i++) {
        const osRtxThread_t *t = (const osRtxThread_t *)ids[i];
        Snap &s = s_rep.snap[k][i];
        copy_name(s.name, t->name);
        s.state = t->state;
        s.prio = t->priority;
        if (ids[i] == self) s.pc = s.lr = 0;
        else saved_pc(t, &s.pc, &s.lr);
    }
    osKernelRestoreLock(lock);
    // Mutex::get_owner() is a normal RTOS call: outside the kernel lock.
    const osThreadId_t owner = console_lock_owner();
    copy_name(s_rep.lock_owner[k], owner ? osThreadGetName(owner) : "(free)");
}

void monitor(void)
{
    uint32_t last_passes = s_passes;
    uint32_t last_change = imu_now_ms();
    unsigned taken = 0;
    for (;;) {
        rtos::ThisThread::sleep_for(50ms);
        const uint32_t now = imu_now_ms();
        const uint32_t p = s_passes;
        if (p != last_passes) {
            last_passes = p;
            last_change = now;
            taken = 0;
            continue;
        }
        const uint32_t silent = now - last_change;
        if (taken < kSnaps && silent >= kStallMs + 150u * taken) {
            if (taken == 0) {
                s_rep.valid = 0;   // a new stall replaces the old one
                s_rep.deliberate = s_deliberate ? 1u : 0u;
                s_rep.stall_at_ms = last_change;
                s_rep.mark = s_mark;
                s_rep.passes = p;
            }
            snapshot(taken);
            s_rep.nsnaps = ++taken;
            s_rep.valid = kMagic;
        }
    }
}
}  // namespace

void stall_monitor_start(void)
{
    s_resetreas = NRF_POWER->RESETREAS;
    if (s_rep.magic != kMagic) {
        memset(&s_rep, 0, sizeof s_rep);
        s_rep.magic = kMagic;
    }
    s_rep.boots++;
    s_prev = s_rep;
    s_rep.valid = 0;
    s_thread.start(mbed::callback(monitor));
}

void stall_monitor_mark(uint32_t where)
{
    s_mark = where;
    s_passes = s_passes + 1u;
}

void stall_monitor_deliberate(void) { s_deliberate = true; }

void stall_monitor_print(void)
{
    static uint32_t last = 0;
    static bool first = true;
    const uint32_t now = imu_now_ms();
    // BLE: print whenever the in-flight count or the connection changes.
    static int last_pending = -1, last_conn = -1;
    const int pending = ble_hci_in_flight();
    const int conn = Alerts::isConnected() ? 1 : 0;
    if (pending != last_pending || conn != last_conn) {
        last_pending = pending;
        last_conn = conn;
        console_printf("stall: ble t=%lu connected=%d pending=%d max=%u", (unsigned long)now,
                       conn, pending, ble_hci_buffers());
    }
    if (!first && now - last < 15000u) return;
    first = false;
    last = now;
    console_printf("stall: boot %lu since power-on, resetreas=0x%lx, uptime %lu ms",
                   (unsigned long)s_prev.boots, (unsigned long)s_resetreas, (unsigned long)now);
    if (s_prev.valid != kMagic) {
        console_printf("stall: no stall recorded before this boot");
        return;
    }
    console_printf("stall: BEFORE THIS BOOT loop() stopped at %lu ms (mark %lu, %lu passes)%s; %lu snapshots",
                   (unsigned long)s_prev.stall_at_ms, (unsigned long)s_prev.mark,
                   (unsigned long)s_prev.passes, s_prev.deliberate ? " ON PURPOSE" : "",
                   (unsigned long)s_prev.nsnaps);
    for (uint32_t k = 0; k < s_prev.nsnaps && k < kSnaps; k++) {
        console_printf("stall: snap %lu (+%lu ms) wdt_req=0x%lx console_lock=%s ble_pending=%u/%u",
                       (unsigned long)k, (unsigned long)(kStallMs + 150u * k),
                       (unsigned long)s_prev.wdt_req[k], s_prev.lock_owner[k],
                       s_prev.ble_pending[k], s_prev.ble_max[k]);
        for (uint32_t i = 0; i < s_prev.nthreads[k] && i < kThreads; i++) {
            const Snap &s = s_prev.snap[k][i];
            console_printf("stall:   %-11s state=0x%02x prio=%d pc=0x%08lx lr=0x%08lx", s.name,
                           s.state, s.prio, (unsigned long)s.pc, (unsigned long)s.lr);
        }
    }
}
#endif
