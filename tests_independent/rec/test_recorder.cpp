// test_recorder.cpp - src/recorder.cpp on the host.
//
// recorder.cpp is #included; imu_acquisition's reader API is faked with a real
// SampleRing (lib/imu_core) filled by a 52 Hz producer in simulated time, and
// board_console_write() is a fake serial port that can be closed, slow or partial.
//
//   test_recorder --list | test_recorder <scenario> [output-file]
#include "../../src/recorder.cpp"

#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "check.h"
#include "sample_ring.h"
#include "sim.h"

static const uint64_t MS = 1000, S = 1000000;

// ---------------------------------------------------------------- fake acquisition
static ImuSample g_mem[imu::kRingLen];
static SampleRing g_ring;
static ImuStatus g_status;

struct CopyCall { uint64_t t; uint32_t first, total, count, actual, got; };
static std::vector<CopyCall> g_copy_calls;

uint32_t imu_total_samples(void) { return g_ring.total; }
uint32_t imu_copy_from(uint32_t first_index, ImuSample *dst, uint32_t max, uint32_t *actual_first)
{
    if (sim::in_isr) sim::violation("imu_copy_from in ISR");
    uint32_t got = ring_copy_from(&g_ring, first_index, dst, max, actual_first);
    g_copy_calls.push_back({sim::now_us, first_index, g_ring.total, g_ring.count, *actual_first, got});
    return got;
}
ImuStatus imu_get_status(void)
{
    ImuStatus s = g_status;
    s.samples_total = g_ring.total;
    ImuSample o, n;
    if (ring_oldest_newest(&g_ring, &o, &n)) s.last_sample_ms = n.t_ms;
    return s;
}
uint32_t imu_get_latest(ImuSample *dst, uint32_t n) { return ring_copy_latest(&g_ring, dst, n); }
bool imu_start(void) { return true; }
// Same clock as the samples' t_ms (ms since "imu_start" + 1000, see make_sample).
uint32_t imu_now_ms(void) { return (uint32_t)(sim::now_us / 1000) + 1000; }

// Sample k encodes k in its values so every printed line maps back to its index.
static std::vector<ImuSample> g_pushed;   // every sample produced, by index k
static ImuSample make_sample(uint64_t k, uint64_t t_us)
{
    ImuSample s;
    s.t_ms = (uint32_t)(t_us / 1000) + 1000;
    s.acc[0] = (int16_t)(uint16_t)(k & 0xFFFF);
    s.acc[1] = (int16_t)(uint16_t)((k >> 16) & 0xFFFF);
    s.acc[2] = (int16_t)(2048 + (int)(k % 7));
    s.gyro[0] = (int16_t)(uint16_t)((k * 3) & 0xFFFF);
    s.gyro[1] = (int16_t)-(int)(k % 100);
    s.gyro[2] = (int16_t)((k % 97 == 0) ? -32768 : (k % 89 == 0) ? 32767 : (int)(k % 50));
    return s;
}
static ImuSample sample_k(uint64_t k)
{
    if (k < g_pushed.size()) return g_pushed[k];
    return make_sample(k, (k * 1000000ull + 51) / 52);
}
static uint64_t index_of(const int v[7])
{
    return (uint64_t)(uint16_t)(int16_t)v[1] | ((uint64_t)(uint16_t)(int16_t)v[2] << 16);
}

struct Producer : sim::EventSource {
    uint64_t k = 0;       // samples produced
    uint64_t n = 0;       // ticks
    uint64_t t0 = 0;
    std::function<bool(uint64_t)> paused;   // no samples while true (sensor outage)
    uint64_t next_event_us() override { return t0 + (n * 1000000ull + 51) / 52; }
    void run_event() override
    {
        uint64_t t = next_event_us();
        n++;
        if (paused && paused(t)) return;
        ImuSample s = make_sample(k, t);
        g_pushed.push_back(s);
        ring_push(&g_ring, &s);
        k++;
    }
};
static Producer *g_prod = nullptr;

// ---------------------------------------------------------------- fake board
const BoardPins kBoard = {"fake-board", 1, 2, 3};

static bool g_detects_connection = true;
struct Console {
    std::function<bool(uint64_t)> connected = [](uint64_t) { return true; };
    std::function<size_t(uint64_t, size_t)> accept;       // optional: bytes accepted (partial writes)
    std::function<uint64_t(uint64_t)> block_us;            // optional: write blocks this long
    std::string out;
    struct W { uint64_t t; size_t off, len; uint32_t ring_total; uint32_t now_ms; };
    std::vector<W> writes;
    long refused = 0;
};
static Console *C = nullptr;

void board_imu_power_on(void) {}
void board_imu_power_set(bool) {}
bool board_console_detects_connection(void) { return g_detects_connection; }
void board_system_reset(void) { sim::violation("board_system_reset from the recorder test"); }
void board_console_init(void) {}
size_t board_console_write(const char *buf, size_t len)
{
    // Spec: all recorder output goes through console_write(), i.e. under the console mutex.
    if (sim::mutex_depth < 1) sim::violation("board_console_write called without the console mutex");
    if (!C->connected(sim::now_us)) { C->refused++; return 0; }
    size_t n = C->accept ? C->accept(sim::now_us, len) : len;
    C->writes.push_back({sim::now_us, C->out.size(), n, g_ring.total, imu_now_ms()});
    C->out.append(buf, n);
    if (C->block_us) {
        uint64_t b = C->block_us(sim::now_us);
        if (b) sim::advance_to(sim::now_us + b);   // the write took this long; samples keep coming
    }
    return n;
}
void board_watchdog_start(uint32_t) {}
void board_watchdog_kick(void) {}
const char *board_reset_cause(void) { return "power-on"; }

// ---------------------------------------------------------------- output parsing
struct Line { std::string text; size_t off; };
static std::vector<Line> split_lines(const std::string &s)
{
    std::vector<Line> v;
    size_t p = 0;
    while (p < s.size()) {
        size_t e = s.find('\n', p);
        if (e == std::string::npos) { v.push_back({s.substr(p), p}); break; }
        v.push_back({s.substr(p, e - p), p});
        p = e + 1;
    }
    return v;
}

static bool parse_csv(const std::string &l, int v[7])
{
    std::stringstream ss(l);
    std::string tok;
    int n = 0;
    while (std::getline(ss, tok, ',')) {
        if (n >= 7 || tok.empty()) return false;
        char *end = nullptr;
        long x = std::strtol(tok.c_str(), &end, 10);
        if (*end != '\0') return false;
        v[n++] = (int)x;
    }
    return n == 7;
}

static std::map<std::string, std::string> kv(const std::string &l)
{
    std::map<std::string, std::string> m;
    std::stringstream ss(l);
    std::string tok;
    while (ss >> tok) {
        size_t eq = tok.find('=');
        if (eq != std::string::npos) m[tok.substr(0, eq)] = tok.substr(eq + 1);
    }
    return m;
}

static std::string csv_of(const ImuSample &s)
{
    return std::to_string(s.t_ms) + "," + std::to_string(s.acc[0]) + "," + std::to_string(s.acc[1]) + "," +
           std::to_string(s.acc[2]) + "," + std::to_string(s.gyro[0]) + "," + std::to_string(s.gyro[1]) + "," +
           std::to_string(s.gyro[2]);
}

struct Segment {
    uint64_t header_off;
    std::vector<uint64_t> idx;           // printed sample indices, in order
    std::vector<std::string> status;     // status lines
    std::vector<std::pair<size_t, uint64_t>> skips;   // (position in idx, N)
};

static std::string expected_header(const char *cause, int ok)
{
    return std::string("# synapsense-imu-csv v1\n# board=fake-board odr_hz=") + std::to_string(imu::kOdrHz) +
           " acc_ug_per_lsb=488 gyro_mdps_per_lsb=70 reset_cause=" + cause + " imu_ok=" + std::to_string(ok) +
           "\n# columns=t_ms,ax,ay,az,gx,gy,gz\n";
}

// Parse CSV output into segments; every check of line syntax is counted.
static std::vector<Segment> parse_output(const std::string &out, const char *cause, int ok, long &bad_lines)
{
    std::vector<Segment> segs;
    auto lines = split_lines(out);
    const std::string hdr = expected_header(cause, ok);
    bad_lines = 0;
    for (size_t i = 0; i < lines.size(); i++) {
        const std::string &l = lines[i].text;
        if (l == "# synapsense-imu-csv v1") {
            CHECK_MSG(out.compare(lines[i].off, hdr.size(), hdr) == 0, "header block at offset " + std::to_string(lines[i].off));
            segs.push_back(Segment{lines[i].off, {}, {}, {}});
            i += 2;
            continue;
        }
        if (l.compare(0, 9, "# status ") == 0) {
            if (segs.empty()) bad_lines++; else segs.back().status.push_back(l);
            continue;
        }
        if (l.compare(0, 10, "# skipped=") == 0) {
            if (segs.empty()) { bad_lines++; continue; }
            segs.back().skips.push_back({segs.back().idx.size(), std::strtoull(l.c_str() + 10, nullptr, 10)});
            continue;
        }
        int v[7];
        if (!parse_csv(l, v) || segs.empty()) { bad_lines++; continue; }
        uint64_t k = index_of(v);
        if (csv_of(sample_k(k)) != l) bad_lines++;
        segs.back().idx.push_back(k);
    }
    return segs;
}

static void setup_world(uint64_t end_us)
{
    sim::reset_all();
    ring_init(&g_ring, g_mem, imu::kRingLen);
    std::memset(&g_status, 0, sizeof g_status);
    g_status.sensor_ok = true; g_status.i2c_addr7 = 0x6A; g_status.who_am_i = 0x6A; g_status.rate_millihz = 52000;
    g_copy_calls.clear();
    g_pushed.clear();
    g_detects_connection = true;
    static Producer prod;
    prod = Producer();
    prod.t0 = 0;
    g_prod = &prod;
    sim::add_source(&prod);
    sim::end_us = end_us;
    delete C;
    C = new Console();
}

// Total pushed before simulated time t (producer schedule).
static uint64_t pushed_before(uint64_t t_us)
{
    uint64_t k = 0;
    while ((k * 1000000ull + 51) / 52 < t_us) k++;
    return k;
}

static void check_contiguous(const Segment &s, const std::string &ctx)
{
    long gaps = 0;
    size_t sk = 0;
    for (size_t i = 1; i < s.idx.size(); i++) {
        uint64_t expect = s.idx[i - 1] + 1;
        while (sk < s.skips.size() && s.skips[sk].first == i) { expect += s.skips[sk].second; sk++; }
        if (s.idx[i] != expect) gaps++;
    }
    CHECK_MSG(gaps == 0, ctx + ": " + std::to_string(gaps) + " places where samples are missing, repeated or out of order");
}

// Spec: a status line's t_ms is imu_now_ms() when it is written (current time).
static void check_status_times(const std::string &ctx)
{
    long n = 0, bad = 0;
    std::string first_bad;
    for (auto &w : C->writes) {
        if (C->out.compare(w.off, 9, "# status ") != 0) continue;
        n++;
        auto m = kv(C->out.substr(w.off, C->out.find('\n', w.off) - w.off));
        if (m["t_ms"] != std::to_string(w.now_ms)) {
            if (bad == 0) first_bad = "t_ms=" + m["t_ms"] + " written at imu_now_ms()=" + std::to_string(w.now_ms);
            bad++;
        }
    }
    CHECK_MSG(n > 0, ctx + ": no status lines");
    CHECK_MSG(bad == 0, ctx + ": " + std::to_string(bad) + " status lines whose t_ms is not the current time (" + first_bad + ")");
}

static void common_checks()
{
    for (auto &v : sim::violations) std::printf("  violation: %s\n", v.c_str());
    CHECK(sim::violations.empty());
}

static void write_file(const char *path)
{
    if (!path) return;
    std::ofstream f(path, std::ios::binary);
    f << C->out;
}

// ================================================================ scenarios
static void sc_normal(const char *outpath)
{
    SECTION("recorder normal (USB: detects connection, no periodic header)");
    setup_world(70 * S);
    CHECK(recorder_start("power-on", true));
    CHECK_EQ(sim::threads.size(), (size_t)1);
    CHECK(!sim::thread_prios.empty() && sim::thread_prios[0] == osPriorityBelowNormal);
    CHECK(sim::run_thread(0));
    write_file(outpath);
    long bad = 0;
    auto segs = parse_output(C->out, "power-on", 1, bad);
    CHECK_EQ(bad, 0L);
    CHECK_EQ(segs.size(), (size_t)1);
    if (segs.size() != 1) return;
    const Segment &s = segs[0];
    CHECK_EQ(s.header_off, (uint64_t)0);
    auto lines = split_lines(C->out);
    CHECK(lines.size() > 4 && lines[3].text.compare(0, 9, "# status ") == 0);   // status right after the header
    // Starts from the newest sample at header time, then every sample exactly once.
    uint32_t total_at_header = C->writes.empty() ? 0 : C->writes[0].ring_total;
    CHECK(!s.idx.empty() && (s.idx[0] == total_at_header || s.idx[0] + 1 == total_at_header));
    check_contiguous(s, "normal");
    CHECK(s.skips.empty());
    uint64_t pushed = pushed_before(70 * S);
    CHECK_MSG(!s.idx.empty() && s.idx.back() + 4 >= pushed, "recorder lags: last printed " +
              std::to_string(s.idx.empty() ? 0 : s.idx.back()) + " of " + std::to_string(pushed));
    // Status lines every 5 s (t = 0.05, 5.05, ... 65.05 s).
    CHECK_EQ(s.status.size(), (size_t)14);
    for (auto &st : s.status) {
        auto m = kv(st);
        CHECK(m.count("ok") && m["ok"] == "1");
        CHECK(m.count("recorder_skipped") && m["recorder_skipped"] == "0");
        CHECK(m.count("total") && m.count("rate_mhz") && m.count("missed"));
    }
    std::vector<uint64_t> status_times;
    for (auto &w : C->writes)
        if (C->out.compare(w.off, 9, "# status ") == 0) status_times.push_back(w.t);
    long bad_period = 0;
    for (size_t i = 1; i < status_times.size(); i++) {
        uint64_t d = status_times[i] - status_times[i - 1];
        if (d < 5 * S || d > 5 * S + 60 * MS) bad_period++;
    }
    CHECK_EQ(bad_period, 0L);
    check_status_times("normal");
    common_checks();
}

static void sc_reconnect(const char *outpath)
{
    SECTION("recorder disconnect / reconnect");
    setup_world(25 * S);
    C->connected = [](uint64_t t) { return (t >= 3 * S && t < 10 * S) || t >= 14 * S; };
    CHECK(recorder_start("watchdog", false));
    CHECK(sim::run_thread(0));
    write_file(outpath);
    long bad = 0;
    auto segs = parse_output(C->out, "watchdog", 0, bad);
    CHECK_EQ(bad, 0L);
    CHECK_EQ(segs.size(), (size_t)2);   // header re-sent after the reconnect
    for (auto &w : C->writes) {
        bool conn = (w.t >= 3 * S && w.t < 10 * S) || w.t >= 14 * S;
        CHECK_MSG(conn, "wrote while disconnected at " + std::to_string(w.t));
    }
    if (segs.size() == 2) {
        for (int i = 0; i < 2; i++) {
            check_contiguous(segs[i], "segment " + std::to_string(i + 1));
            CHECK(segs[i].skips.empty());
            CHECK(!segs[i].status.empty());
        }
        // Segment 1 starts at ~3 s, segment 2 at ~14 s: each from the newest sample then.
        uint64_t s1 = pushed_before(3 * S), s2 = pushed_before(14 * S);
        CHECK_MSG(!segs[0].idx.empty() && segs[0].idx[0] + 2 >= s1 && segs[0].idx[0] <= s1 + 4, "segment 1 start");
        CHECK_MSG(!segs[1].idx.empty() && segs[1].idx[0] + 2 >= s2 && segs[1].idx[0] <= s2 + 4, "segment 2 start");
        // Segment 1 covers everything until the port closed (only the last pass can be lost).
        uint64_t s1_end = pushed_before(10 * S);
        CHECK_MSG(!segs[0].idx.empty() && segs[0].idx.back() + 5 >= s1_end, "segment 1 ends early");
        CHECK_MSG(!segs[1].idx.empty() && segs[1].idx.back() + 4 >= pushed_before(25 * S), "segment 2 lags");
    }
    check_status_times("reconnect");
    common_checks();
}

static void sc_fall_behind(const char *outpath)
{
    SECTION("recorder falls behind (one write blocks for 12 s)");
    setup_world(30 * S);
    static bool done = false;
    done = false;
    C->block_us = [](uint64_t t) -> uint64_t {
        if (!done && t >= 6 * S) { done = true; return 12 * S; }
        return 0;
    };
    CHECK(recorder_start("power-on", true));
    CHECK(sim::run_thread(0));
    write_file(outpath);
    long bad = 0;
    auto segs = parse_output(C->out, "power-on", 1, bad);
    CHECK_EQ(bad, 0L);
    CHECK_EQ(segs.size(), (size_t)1);
    if (segs.size() != 1) return;
    const Segment &s = segs[0];
    CHECK_EQ(s.skips.size(), (size_t)1);
    check_contiguous(s, "fall behind");   // printed + skipped cover every index exactly once
    uint64_t sum = 0;
    for (auto &sk : s.skips) sum += sk.second;
    // 12 s at 52 Hz = 624 new samples, the ring keeps 520: ~104 lost.
    CHECK_MSG(sum >= 100 && sum <= 110, "skipped " + std::to_string(sum));
    // The resumed output starts at the oldest sample still stored at that moment.
    bool start_ok = false;
    for (auto &c : g_copy_calls)
        if (c.actual != c.first) { start_ok = c.actual == c.total - c.count && (uint64_t)(c.actual - c.first) == sum; break; }
    CHECK(start_ok);
    auto last = kv(s.status.back());
    CHECK_EQ(last["recorder_skipped"], std::to_string(sum));
    check_status_times("fall_behind");
    common_checks();
}

static void sc_teleplot(const char *)
{
    SECTION("recorder teleplot format");
#if SYNAPSENSE_RECORDER_FORMAT == 1
    setup_world(8 * S);
    CHECK(recorder_start("power-on", true));
    CHECK(sim::run_thread(0));
    auto lines = split_lines(C->out);
    CHECK(lines.size() > 4 && lines[0].text == "# synapsense-imu-csv v1");
    // Data lines come in groups of 6: ax_mg, ay_mg, az_mg, gx_mdps, gy_mdps, gz_mdps.
    std::vector<long> vals;
    std::vector<std::string> names;
    long bad = 0;
    for (auto &l : lines) {
        if (l.text.empty() || l.text[0] == '#') continue;
        size_t c = l.text.find(':');
        if (l.text[0] != '>' || c == std::string::npos) { bad++; continue; }
        names.push_back(l.text.substr(1, c - 1));
        vals.push_back(std::strtol(l.text.c_str() + c + 1, nullptr, 10));
    }
    CHECK_EQ(bad, 0L);
    CHECK(names.size() % 6 == 0 && names.size() > 6 * 300);
    const char *nm[6] = {"ax_mg", "ay_mg", "az_mg", "gx_mdps", "gy_mdps", "gz_mdps"};
    // Map back to sample indices via the az/gy values is ambiguous; instead check the
    // sequence against consecutive samples from the first one that matches.
    long name_bad = 0;
    for (size_t i = 0; i < names.size(); i++) if (names[i] != nm[i % 6]) name_bad++;
    CHECK_EQ(name_bad, 0L);
    // Find k0 such that sample k0 matches the first group.
    auto mg = [](int c) { long ug = (long)c * 488; long a = ug < 0 ? -ug : ug; long q = (a + 500) / 1000; return ug < 0 ? -q : q; };
    uint64_t k0 = 0;
    bool found = false;
    for (uint64_t k = 0; k < 2000 && !found; k++) {
        ImuSample s = sample_k(k);
        if (vals.size() >= 6 && vals[0] == mg(s.acc[0]) && vals[1] == mg(s.acc[1]) && vals[3] == (long)s.gyro[0] * 70 &&
            vals[5] == (long)s.gyro[2] * 70) { k0 = k; found = true; }
    }
    CHECK(found);
    long val_bad = 0;
    for (size_t g = 0; found && g + 6 <= vals.size(); g += 6) {
        ImuSample s = sample_k(k0 + g / 6);
        long e[6] = {mg(s.acc[0]), mg(s.acc[1]), mg(s.acc[2]), (long)s.gyro[0] * 70, (long)s.gyro[1] * 70, (long)s.gyro[2] * 70};
        for (int i = 0; i < 6; i++) if (vals[g + i] != e[i]) val_bad++;
    }
    CHECK_EQ(val_bad, 0L);
    common_checks();
#else
    CHECK_MSG(false, "build with -DSYNAPSENSE_RECORDER_FORMAT=1");
#endif
}

// Informational: a partial write (board.h allows "number of bytes accepted"). Neither
// board's console returns a partial count in practice (Arduino USB CDC write() is
// all-or-nothing, BufferedSerial blocks), so this only prints what would happen.
static void sc_partial_info(const char *outpath)
{
    SECTION("recorder partial write (informational)");
    setup_world(4 * S);
    static int n = 0;
    n = 0;
    C->accept = [](uint64_t t, size_t len) -> size_t { return (t > 2 * S && len > 10 && n++ == 0) ? len - 7 : len; };
    recorder_start("power-on", true);
    sim::run_thread(0);
    write_file(outpath);
    auto lines = split_lines(C->out);
    long glued = 0;
    for (auto &l : lines) {
        size_t h = l.text.find("# synapsense-imu-csv");
        if (h != std::string::npos && h != 0) glued++;
    }
    if (glued) chk::note("after a partial write the re-sent header is appended to the half-written line "
                         "(no newline first), so a parser loses that header line");
    else chk::note("partial write handled without corrupting the header");
}

static void sc_status_outage(const char *outpath)
{
    SECTION("status t_ms keeps advancing while no samples arrive");
    setup_world(30 * S);
    g_prod->paused = [](uint64_t t) { return t >= 6 * S && t < 22 * S; };
    CHECK(recorder_start("power-on", true));
    CHECK(sim::run_thread(0));
    write_file(outpath);
    check_status_times("outage");
    std::vector<long> ts;
    for (auto &w : C->writes)
        if (C->out.compare(w.off, 9, "# status ") == 0) ts.push_back(std::stol(kv(C->out.substr(w.off, C->out.find('\n', w.off) - w.off))["t_ms"]));
    long stuck = 0;
    for (size_t i = 1; i < ts.size(); i++) if (ts[i] - ts[i - 1] < 4900) stuck++;
    CHECK(ts.size() >= 6);
    CHECK_EQ(stuck, 0L);
    long bad = 0;
    auto segs = parse_output(C->out, "power-on", 1, bad);
    CHECK_EQ(bad, 0L);
    CHECK_EQ(segs.size(), (size_t)1);
    if (segs.size() == 1) { check_contiguous(segs[0], "outage"); CHECK(segs[0].skips.empty()); }
    common_checks();
}

static void sc_uart_header_repeat(const char *outpath)
{
    SECTION("UART (no connection detection): header every 60 s, cursor unchanged");
    setup_world(130 * S);
    g_detects_connection = false;
    CHECK(recorder_start("reset-pin", true));
    CHECK(sim::run_thread(0));
    write_file(outpath);
    long bad = 0;
    auto segs = parse_output(C->out, "reset-pin", 1, bad);
    CHECK_EQ(bad, 0L);
    CHECK_EQ(segs.size(), (size_t)3);   // headers at ~0, ~60 and ~120 s
    std::vector<uint64_t> hdr_t;
    for (auto &w : C->writes) if (C->out.compare(w.off, 23, "# synapsense-imu-csv v1") == 0) hdr_t.push_back(w.t);
    CHECK_EQ(hdr_t.size(), (size_t)3);
    for (size_t i = 1; i < hdr_t.size(); i++)
        CHECK_MSG(hdr_t[i] - hdr_t[i - 1] >= 60 * S && hdr_t[i] - hdr_t[i - 1] <= 60 * S + 60 * MS,
                  "header interval " + std::to_string((hdr_t[i] - hdr_t[i - 1]) / 1000) + " ms");
    // Across the repeated headers: no sample skipped or repeated.
    Segment all{0, {}, {}, {}};
    for (auto &sg : segs) {
        for (auto &sk : sg.skips) all.skips.push_back({all.idx.size() + sk.first, sk.second});
        all.idx.insert(all.idx.end(), sg.idx.begin(), sg.idx.end());
    }
    CHECK(all.skips.empty());
    check_contiguous(all, "across repeated headers");
    CHECK_MSG(!all.idx.empty() && all.idx.back() + 4 >= pushed_before(130 * S), "recorder lags");
    check_status_times("uart");
    common_checks();
}

struct Scenario { const char *name; void (*fn)(const char *); };
static const Scenario kScenarios[] = {
    {"normal", sc_normal}, {"reconnect", sc_reconnect}, {"fall_behind", sc_fall_behind},
    {"teleplot", sc_teleplot}, {"partial_info", sc_partial_info},
    {"status_outage", sc_status_outage}, {"uart_header_repeat", sc_uart_header_repeat},
};

int main(int argc, char **argv)
{
    if (argc < 2 || std::string(argv[1]) == "--list") {
        for (auto &s : kScenarios) std::printf("%s\n", s.name);
        return 0;
    }
    for (auto &s : kScenarios)
        if (argv[1] == std::string(s.name)) {
            s.fn(argc > 2 ? argv[2] : nullptr);
            return chk::report((std::string("recorder/") + s.name).c_str());
        }
    std::printf("unknown scenario %s\n", argv[1]);
    return 2;
}
