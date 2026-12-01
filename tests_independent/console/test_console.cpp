// test_console.cpp - src/console.cpp (console_write / console_printf) on the host.
//
// Spec: console_write() writes all of buf as one piece under one mutex, false if nobody
// listens. console_printf() writes exactly one line "# " + formatted text, adds '\n' if
// missing, keeps at most 252 characters of formatted text (256-byte buffer), all under
// the console mutex; false if nobody is listening.
#include <string>
#include <vector>

#include "board.h"
#include "check.h"
#include "console.h"
#include "sim.h"

struct Write { std::string data; int lock_depth; };
static std::vector<Write> g_writes;
static bool g_listening = true;

size_t board_console_write(const char *buf, size_t len)
{
    g_writes.push_back({std::string(buf, len), sim::mutex_depth});
    return g_listening ? len : 0;
}
// Unused by console.cpp but declared in board.h.
void board_imu_power_on(void) {}
void board_imu_power_set(bool) {}
void board_console_init(void) {}
bool board_console_detects_connection(void) { return true; }
void board_watchdog_start(uint32_t) {}
void board_watchdog_kick(void) {}
void board_system_reset(void) {}
const char *board_reset_cause(void) { return "power-on"; }

static std::string last() { return g_writes.empty() ? std::string("<none>") : g_writes.back().data; }

static void expect_printf_output(const std::string &text, const std::string &expected, const char *what)
{
    g_writes.clear();
    bool ok = console_printf("%s", text.c_str());
    CHECK_MSG(ok, what);
    CHECK_EQ_MSG(g_writes.size(), (size_t)1, what);
    CHECK_EQ_MSG(last(), expected, what);
    CHECK_MSG(!g_writes.empty() && g_writes.back().lock_depth >= 1, std::string(what) + ": written without the console mutex");
    CHECK_EQ_MSG(sim::mutex_depth, 0, std::string(what) + ": mutex not released");
}

int main()
{
    SECTION("console_printf");
    sim::reset_all();
    g_writes.clear();
    CHECK(console_printf("hello %d", 5));
    CHECK_EQ(last(), std::string("# hello 5\n"));
    CHECK(console_printf("%s %u %ld 0x%x", "x", 7u, -5L, 0x6a));
    CHECK_EQ(last(), std::string("# x 7 -5 0x6a\n"));
    expect_printf_output("x\n", "# x\n", "trailing newline kept, not doubled");
    expect_printf_output("", "# \n", "empty text");
    expect_printf_output(std::string(300, 'a'), "# " + std::string(252, 'a') + "\n", "300 chars cut to 252");
    expect_printf_output(std::string(252, 'b'), "# " + std::string(252, 'b') + "\n", "exactly 252 chars");
    expect_printf_output(std::string(251, 'c') + "\n", "# " + std::string(251, 'c') + "\n", "251 chars + newline");
    expect_printf_output(std::string(252, 'd') + "\n", "# " + std::string(252, 'd') + "\n", "252 chars + newline (253 total)");
    expect_printf_output(std::string(253, 'e'), "# " + std::string(252, 'e') + "\n", "253 chars");
    expect_printf_output(std::string(251, 'f') + "\n" + std::string(8, 'g'), "# " + std::string(251, 'f') + "\n",
                         "newline at position 252 then more text");
    expect_printf_output(std::string(5000, 'h'), "# " + std::string(252, 'h') + "\n", "very long");
    for (size_t n = 0; n < 400; n++) {
        g_writes.clear();
        console_printf("%s", std::string(n, 'z').c_str());
        size_t keep = n < 252 ? n : 252;
        CHECK_EQ_MSG(last(), "# " + std::string(keep, 'z') + "\n", "length " + std::to_string(n));
        CHECK_MSG(last().size() <= 256, "line longer than the 256-byte buffer at length " + std::to_string(n));
    }
    // Nobody listening -> false, and the mutex is still released.
    g_listening = false;
    CHECK(!console_printf("lost %d", 1));
    CHECK_EQ(sim::mutex_depth, 0);
    g_listening = true;
    // Embedded newline: the spec says "exactly one line"; record what happens.
    g_writes.clear();
    console_printf("a\nb");
    {
        const std::string o = last();
        size_t nl = 0;
        for (char ch : o) nl += ch == '\n';
        if (nl != 1) chk::note("console_printf(\"a\\nb\") writes " + std::to_string(nl) + " lines (" +
                               "second one without '# '): the 'exactly one line' contract only holds for text without '\\n'");
    }

    SECTION("console_write");
    g_writes.clear();
    CHECK(console_write("abc,1\n", 6));
    CHECK_EQ(g_writes.size(), (size_t)1);
    CHECK_EQ(last(), std::string("abc,1\n"));
    CHECK(!g_writes.empty() && g_writes.back().lock_depth >= 1);
    CHECK_EQ(sim::mutex_depth, 0);
    std::string big(3000, 'q');
    g_writes.clear();
    CHECK(console_write(big.data(), big.size()));
    CHECK_EQ(g_writes.size(), (size_t)1);   // one piece
    CHECK_EQ(last().size(), (size_t)3000);
    g_listening = false;
    CHECK(!console_write("x\n", 2));
    CHECK_EQ(sim::mutex_depth, 0);
    g_listening = true;

    for (auto &v : sim::violations) std::printf("  violation: %s\n", v.c_str());
    CHECK(sim::violations.empty());
    return chk::report("console");
}
