// test_alerts.cpp - independent tests for src/Alerts.cpp (Task C) on host fakes of
// Arduino.h / ArduinoBLE.h / console.h (tests_independent/fakes/arduino).
//
//   test_alerts <scenario> [dump-file]
//
// Alerts.cpp keeps its state in file-static variables, so each scenario runs in its
// own process. Expectations come from include/Alerts.h, the task brief (status every
// 5 s and on change, 20-byte notifications, LED active low / 220 ms half period /
// 6 s, notifications only when connected and subscribed, score <= 100) and the phone
// dashboard's protocol (web/index.html): "S,<0-4>" and "<E|T>,<seq 0-999>,<uptime ms>,<score 0-100>".
#include "Alerts.h"
#include "ArduinoBLE.h"
#include "arduino_fake.h"
#include "check.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using fake::ble;
using fake::millis_now;

static const char *kServiceUuid = "c6b1d0e0-3c2a-4b7f-92bc-4a5f35d60a11";
static const char *kNotifyUuid = "c6b1d0e1-3c2a-4b7f-92bc-4a5f35d60a11";
static const char *kLiveUuid = "c6b1d0e3-3c2a-4b7f-92bc-4a5f35d60a11";   // ROADMAP appendix A
static const char *kCommandUuid = "c6b1d0e2-3c2a-4b7f-92bc-4a5f35d60a11";   // phone -> watch

static std::vector<std::string> delivered_from(size_t first_write)
{
    std::vector<std::string> out;
    for (size_t i = first_write; i < ble().writes.size(); i++)
        if (ble().writes[i].delivered) out.push_back(ble().writes[i].value);
    return out;
}

static std::string join(const std::vector<std::string> &v)
{
    std::string s;
    for (auto &x : v) s += (s.empty() ? "" : " | ") + x;
    return "[" + s + "]";
}

// LED level as the user sees it: true = lit. Active LOW.
static bool pin_lit_at(int pin, uint32_t t_ms_rel, uint32_t base, bool *known)
{
    bool lit = false;
    *known = false;
    for (auto &w : fake::pin_writes()) {
        if (w.pin != pin) continue;
        if ((int32_t)(w.t_ms - base) > (int32_t)t_ms_rel) break;
        lit = (w.value == LOW);
        *known = true;
    }
    return lit;
}
static bool led_lit_at(uint32_t t_ms_rel, uint32_t base, bool *known)
{
    bool lit = false;
    *known = false;
    for (auto &w : fake::pin_writes()) {
        if (w.pin != LED_BUILTIN) continue;
        if ((int32_t)(w.t_ms - base) > (int32_t)t_ms_rel) break;
        lit = (w.value == LOW);
        *known = true;
    }
    return lit;
}

static void step_until(uint32_t end, uint32_t step)
{
    while ((int32_t)(end - millis_now) > 0) {
        millis_now += step;
        Alerts::update();
    }
}

// Every value written to the characteristic must fit one default-MTU notification
// (23 - 3 = 20 bytes) and be printable ASCII.
static void check_all_writes_well_formed()
{
    SECTION("all writes: <= 20 printable bytes");
    for (auto &w : ble().writes) {
        CHECK_MSG(w.length >= 1 && w.length <= 20, w.value);
        bool printable = true;
        for (char c : w.value) printable = printable && c >= 0x20 && c < 0x7f;
        CHECK_MSG(printable, w.value);
    }
}

static std::string ev(char kind, unsigned seq, unsigned long up, unsigned score)
{
    return std::string(1, kind) + "," + std::to_string(seq) + "," + std::to_string(up) + "," + std::to_string(score);
}

// ------------------------------------------------------------------ scenarios
static void sc_formats()
{
    SECTION("begin: LED, GATT layout, names, initial value");
    ble().connected = true;
    ble().subscribed = true;
    millis_now = 100;
    Alerts::begin();
    bool mode_ok = false;
    for (auto &m : fake::pin_modes()) mode_ok = mode_ok || (m.pin == LED_BUILTIN && m.mode == OUTPUT);
    CHECK(mode_ok);
    CHECK(!fake::pin_writes().empty());
    if (!fake::pin_writes().empty()) {
        CHECK_EQ(fake::pin_writes()[0].pin, LED_BUILTIN);
        CHECK_EQ(fake::pin_writes()[0].value, HIGH);    // active LOW: HIGH = LED off
    }
    CHECK_EQ(ble().begin_calls, 1L);
    CHECK_EQ(ble().advertise_calls, 1L);
    CHECK_EQ(ble().local_name, std::string("SynapSense"));    // dashboard filters namePrefix 'SynapSense'
    CHECK_EQ(ble().device_name, std::string("SynapSense"));
    CHECK_EQ(ble().service_uuids.size(), (size_t)1);
    // three characteristics: the alerts (c6b1d0e1) and, since 2026-12-08, the live values (e3)
    // and the phone's commands (e2, writable)
    CHECK_EQ(ble().characteristics.size(), (size_t)3);
    if (ble().service_uuids.size() == 1) CHECK_EQ(ble().service_uuids[0], std::string(kServiceUuid));
    const char *want_uuids[3] = {kNotifyUuid, kLiveUuid, kCommandUuid};
    for (size_t i = 0; i < 3 && i < ble().characteristics.size(); i++) {
        BLECharacteristic *c = ble().characteristics[i];
        CHECK_EQ(std::string(c->uuid_), std::string(want_uuids[i]));
        if (i < 2) {
            CHECK(c->props_ & BLENotify);
            CHECK(c->props_ & BLERead);
        } else {
            CHECK((c->props_ & BLEWrite) && (c->props_ & BLEWriteWithoutResponse));
            CHECK(!(c->props_ & BLENotify));
        }
        CHECK(c->valueSize_ >= 20);
        CHECK(!c->fixedLength_);                        // fixed length would pad short messages
    }
    CHECK_EQ(ble().attached.size(), (size_t)3);
    for (size_t i = 0; i < 3 && i < ble().attached.size(); i++) {
        CHECK_EQ(ble().attached[i].first, std::string(kServiceUuid));
        CHECK_EQ(ble().attached[i].second, std::string(want_uuids[i]));
    }
    SECTION("begin: all three LED colours off (active LOW)");
    for (int pin : {LED_BUILTIN, LEDG, LEDB}) {
        bool out = false, off = false;
        for (auto &m : fake::pin_modes()) out = out || (m.pin == pin && m.mode == OUTPUT);
        for (auto &w : fake::pin_writes()) if (w.pin == pin) { off = w.value == HIGH; break; }
        CHECK_MSG(out && off, "pin " + std::to_string(pin));
    }
    CHECK_EQ(ble().services_added.size(), (size_t)1);
    // characteristic attached and service added before advertising starts
    size_t i_add = 99, i_adv = 0;
    for (size_t i = 0; i < ble().calls.size(); i++) {
        if (ble().calls[i] == "addService") i_add = i;
        if (ble().calls[i] == "advertise") i_adv = i;
    }
    CHECK(i_add < i_adv);
    CHECK_EQ(ble().value, std::string("S,0"));
    CHECK(Alerts::isConnected());

    SECTION("status codes 0-4 on state change");
    const Alerts::State order[] = {Alerts::State::Candidate, Alerts::State::Alert, Alerts::State::Cooldown,
                                   Alerts::State::Fault, Alerts::State::Monitoring};
    const char *codes[] = {"S,1", "S,2", "S,3", "S,4", "S,0"};
    for (int k = 0; k < 5; k++) {
        size_t w0 = ble().writes.size();
        Alerts::setState(order[k]);
        auto d = delivered_from(w0);
        CHECK_EQ_MSG(d.size(), (size_t)1, join(d));
        if (d.size() == 1) CHECK_EQ(d[0], std::string(codes[k]));
    }
    size_t w0 = ble().writes.size();
    Alerts::setState(Alerts::State::Monitoring);   // unchanged: nothing sent
    CHECK_EQ(ble().writes.size(), w0);

    SECTION("suspected event: E,<seq>,<millis>,<score>");
    millis_now = 12345;
    w0 = ble().writes.size();
    CHECK(Alerts::sendSuspectedEvent(82));
    auto d = delivered_from(w0);
    CHECK(!d.empty());
    if (!d.empty()) CHECK_EQ(d.back(), std::string("E,1,12345,82"));
    for (size_t k = 0; k + 1 < d.size(); k++) CHECK_EQ_MSG(d[k], std::string("S,2"), join(d));   // only an Alert status may precede it
    w0 = ble().writes.size();
    Alerts::setState(Alerts::State::Alert);         // state is now Alert: no change, nothing sent
    CHECK_EQ(ble().writes.size(), w0);
    bool logged = false;
    for (auto &l : fake::console_printf_lines()) logged = logged || l.find("E,1,12345,82") != std::string::npos;
    CHECK(logged);

    SECTION("test event: T, shares the sequence counter, no state change");
    millis_now = 20000;
    w0 = ble().writes.size();
    CHECK(Alerts::sendTestEvent(50));
    d = delivered_from(w0);
    CHECK_EQ_MSG(d.size(), (size_t)1, join(d));
    if (d.size() == 1) CHECK_EQ(d[0], std::string("T,2,20000,50"));
    w0 = ble().writes.size();
    Alerts::setState(Alerts::State::Alert);
    CHECK_EQ(ble().writes.size(), w0);
    check_all_writes_well_formed();
}

// Sequence range, wrap, worst case length; also dumps every delivered message with the
// interpretation the test intended (for the dashboard parity test).
static void sc_sequence(const char *dump_path)
{
    ble().connected = true;
    ble().subscribed = true;
    millis_now = 0;
    Alerts::begin();
    std::ofstream dump;
    if (dump_path) dump.open(dump_path);
    auto dump_line = [&](const std::string &raw, const std::string &json_rest) {
        if (dump_path) dump << "{\"raw\":\"" << raw << "\"," << json_rest << "}\n";
    };

    SECTION("status codes");
    const Alerts::State st[] = {Alerts::State::Candidate, Alerts::State::Alert, Alerts::State::Cooldown,
                                Alerts::State::Fault, Alerts::State::Monitoring};
    const int code[] = {1, 2, 3, 4, 0};
    for (int k = 0; k < 5; k++) {
        size_t w0 = ble().writes.size();
        Alerts::setState(st[k]);
        auto d = delivered_from(w0);
        CHECK_EQ(d.size(), (size_t)1);
        if (d.size() == 1) dump_line(d[0], "\"type\":\"S\",\"state\":" + std::to_string(code[k]));
    }

    SECTION("sequence 1..999, wrap to 0, all fields, all scores, extreme uptimes");
    const uint32_t uptimes[] = {0u, 1u, 9u, 10u, 99u, 100u, 999u, 1000u, 65535u, 65536u, 999999u,
                                1000000000u, 2147483647u, 2147483648u, 4294967294u, 4294967295u};
    const size_t n_up = sizeof uptimes / sizeof uptimes[0];
    unsigned expected_seq = 0;
    long bad = 0;
    for (int k = 1; k <= 3000; k++) {   // 3000: every seq 0..999 occurs as both E and T
        expected_seq = (expected_seq + 1) % 1000;
        char kind = (k % 3 == 0) ? 'T' : 'E';
        uint32_t up = (k % 7 == 0) ? uptimes[(k / 7) % n_up] : (uint32_t)(1000u + 37u * (uint32_t)k);
        unsigned score_in = (unsigned)(k % 256);
        if (expected_seq == 999) { up = 4294967295u; score_in = 255; }   // longest possible message
        millis_now = up;
        size_t w0 = ble().writes.size();
        bool ok = (kind == 'E') ? Alerts::sendSuspectedEvent((uint8_t)score_in) : Alerts::sendTestEvent((uint8_t)score_in);
        unsigned score = score_in > 100 ? 100 : score_in;
        std::string want = ev(kind, expected_seq, up, score);
        auto d = delivered_from(w0);
        bool good = ok && !d.empty() && d.back() == want;
        if (!good) {
            bad++;
            CHECK_MSG(good, "k=" + std::to_string(k) + " want " + want + " got " + join(d));
        }
        if (!d.empty()) {   // in delivery order: an optional "S,2" first, then the event
            for (size_t j = 0; j + 1 < d.size(); j++) dump_line(d[j], "\"type\":\"S\",\"state\":2");
            dump_line(d.back(), std::string("\"type\":\"") + kind + "\",\"seq\":" + std::to_string(expected_seq) +
                                    ",\"uptime\":" + std::to_string(up) + ",\"score\":" + std::to_string(score));
        }
        if (expected_seq == 999) CHECK_EQ(want.size(), (size_t)20);   // worst case is exactly 20 bytes
    }
    CHECK_EQ(bad, 0L);

    SECTION("two-stage messages: P,seq and C,seq; an alert after the cancel keeps the seq");
    for (int ep = 0; ep < 3; ep++) {
        Alerts::endEpisode();
        expected_seq = (expected_seq + 1) % 1000;
        millis_now += 1000;
        size_t w0 = ble().writes.size();
        Alerts::sendPrompt();
        auto d = delivered_from(w0);
        CHECK_MSG(d.size() == 1 && d[0] == "P," + std::to_string(expected_seq), join(d));
        if (d.size() == 1) dump_line(d[0], "\"type\":\"P\",\"seq\":" + std::to_string(expected_seq));
        if (ep == 0) continue;   // the first prompt: no response, no alert (detector gave up)
        w0 = ble().writes.size();
        Alerts::sendCancelled();
        d = delivered_from(w0);
        CHECK_MSG(d.size() == 1 && d[0] == "C," + std::to_string(expected_seq), join(d));
        if (d.size() == 1) dump_line(d[0], "\"type\":\"C\",\"seq\":" + std::to_string(expected_seq));
        if (ep == 1) continue;
        w0 = ble().writes.size();
        Alerts::sendSuspectedEvent(97);   // the re-alert after a cancel: same seq
        d = delivered_from(w0);
        const std::string want = ev('E', expected_seq, millis_now, 97);
        CHECK_MSG(d.size() == 2 && d[1] == want, join(d));
        if (d.size() == 2) {
            dump_line(d[0], "\"type\":\"S\",\"state\":2");
            dump_line(d[1], "\"type\":\"E\",\"seq\":" + std::to_string(expected_seq) + ",\"uptime\":" +
                                std::to_string(millis_now) + ",\"score\":97,\"afterCancel\":true");
        }
    }
    Alerts::endEpisode();

    SECTION("calibration replies (K), as the dashboard must read them");
    for (const char *k : {"K,run,15", "K,ok,1024,120,1", "K,ok,950,200,0", "K,now,1000,80,0", "K,now,1050,80,1",
                          "K,fail,moved", "K,fail,range", "K,fail,few", "K,busy"}) {
        const size_t w0 = ble().writes.size();
        CHECK(Alerts::sendText(k));
        auto d = delivered_from(w0);
        CHECK_MSG(d.size() == 1 && d[0] == k, join(d));
        if (d.size() == 1) dump_line(d[0], "\"type\":\"K\"");
    }

    SECTION("live values (own characteristic), as the dashboard must read them");
    ble().live_subscribed = true;
    const char *lines[][6] = {
        {"D,1,87,87,74,9", "M,1235,321,43,32", "H,1,0,2,5263", "U,1,3,18,8", "G,2,19,1", "B,3987,77,1"},
        {"D,9,100,100,100,63", "M,99999,9999,999,63", "H,1,99999,99999,9999", "U,999,999,9999,65535", "G,99999,99999,9", "B,9999,100,1"},
        {"D,0,0,-1,0,0", "M,0,0,0,0", "H,0,0,0,0", "U,0,0,0,0", "G,0,0,0", "B,0,0,0"},
    };
    for (auto &set : lines) {
        const size_t l0 = ble().live_writes.size();
        Alerts::setLive(set, 6);
        step_until(millis_now + 70, 10);
        CHECK_EQ(ble().live_writes.size() - l0, (size_t)6);
        for (size_t i = l0; i < ble().live_writes.size(); i++) {
            CHECK(ble().live_writes[i].delivered);
            dump_line(ble().live_writes[i].value, "\"type\":\"live\"");
        }
    }
    check_all_writes_well_formed();
}

static void sc_status()
{
    ble().connected = true;
    ble().subscribed = true;
    millis_now = 0;
    Alerts::begin();
    size_t w0 = ble().writes.size();
    long polls0 = ble().poll_calls;

    SECTION("periodic status every 5 s (10 ms loop)");
    long updates = 0;
    for (uint32_t t = 10; t <= 60000; t += 10) {
        millis_now = t;
        Alerts::update();
        updates++;
    }
    std::vector<uint32_t> times;
    for (size_t i = w0; i < ble().writes.size(); i++) {
        CHECK_EQ(ble().writes[i].value, std::string("S,0"));
        times.push_back(ble().writes[i].t_ms);
    }
    CHECK_EQ(times.size(), (size_t)12);
    for (size_t i = 0; i < times.size(); i++) CHECK_EQ(times[i], (uint32_t)(5000 * (i + 1)));
    CHECK_EQ(ble().poll_calls - polls0, updates);      // BLE serviced on every update()

    SECTION("state change: immediate status; repeats of the same state: nothing extra");
    w0 = ble().writes.size();
    millis_now = 62345;
    Alerts::setState(Alerts::State::Candidate);
    CHECK_EQ(ble().writes.size(), w0 + 1);
    if (ble().writes.size() == w0 + 1) {
        CHECK_EQ(ble().writes.back().value, std::string("S,1"));
        CHECK_EQ(ble().writes.back().t_ms, 62345u);
    }
    w0 = ble().writes.size();
    for (uint32_t t = 62350; t <= 90000; t += 10) {
        millis_now = t;
        Alerts::update();
        if (t % 1000 == 0) Alerts::setState(Alerts::State::Candidate);   // glue re-reports the same state each second
    }
    times.clear();
    for (size_t i = w0; i < ble().writes.size(); i++) {
        CHECK_EQ(ble().writes[i].value, std::string("S,1"));         // periodic status carries the current state
        times.push_back(ble().writes[i].t_ms);
    }
    // 62350..90000 holds the periodic instants 65000, 70000, ..., 90000
    CHECK_EQ(times.size(), (size_t)6);
    for (size_t i = 1; i < times.size(); i++) CHECK_EQ(times[i] - times[i - 1], 5000u);

    SECTION("irregular loop timing: interval 5000 <= dt < 5000 + longest pass");
    w0 = ble().writes.size();
    uint32_t lcg = 12345;
    uint32_t maxstep = 0;
    for (int k = 0; k < 20000; k++) {
        lcg = lcg * 1103515245u + 12345u;
        uint32_t step = 1 + (lcg >> 16) % 37;
        if (step > maxstep) maxstep = step;
        millis_now += step;
        Alerts::update();
    }
    times.clear();
    for (size_t i = w0; i < ble().writes.size(); i++) times.push_back(ble().writes[i].t_ms);
    CHECK(times.size() > 50);
    for (size_t i = 1; i < times.size(); i++) {
        uint32_t dt = times[i] - times[i - 1];
        CHECK_MSG(dt >= 5000 && dt < 5000 + maxstep, std::to_string(dt));
    }

    SECTION("periodic status across the 49.7-day millis() wrap");
    millis_now = 4294967295u - 12000u;
    Alerts::update();   // may or may not send; establishes a reference
    w0 = ble().writes.size();
    for (int k = 0; k < 3000; k++) { millis_now += 10; Alerts::update(); }   // 30 s, crosses the wrap
    times.clear();
    for (size_t i = w0; i < ble().writes.size(); i++) times.push_back(ble().writes[i].t_ms);
    CHECK(times.size() >= 5 && times.size() <= 6);
    for (size_t i = 1; i < times.size(); i++) CHECK_EQ(times[i] - times[i - 1], 5000u);
    check_all_writes_well_formed();
}

static void sc_gating()
{
    ble().connected = false;
    ble().subscribed = false;
    millis_now = 50;
    Alerts::begin();
    const size_t after_begin = ble().writes.size();

    // Updated 2026-12-05 for the revised Alerts.cpp: the characteristic's value is always
    // kept current (a phone that READS it sees the state), notifications go out only to a
    // connected, subscribed phone, and E events that could not be notified are kept and
    // delivered once a phone subscribes.
    SECTION("not connected, not subscribed: nothing notified, value current; LED still blinks");
    CHECK(!Alerts::isConnected());
    Alerts::setState(Alerts::State::Candidate);
    millis_now = 1000;
    CHECK(!Alerts::sendSuspectedEvent(90));          // E,1,1000,90 kept
    CHECK(!Alerts::sendTestEvent(90));               // T,2: not kept
    step_until(12000, 10);   // includes two periodic status instants
    CHECK_EQ(delivered_from(after_begin).size(), (size_t)0);
    CHECK_EQ(ble().value, std::string("S,2"));
    bool known = false;
    CHECK(led_lit_at(100, 1000, &known));
    CHECK(known);
    bool kept_msg = false;
    for (auto &l : fake::console_printf_lines()) kept_msg = kept_msg || l.find("kept for later") != std::string::npos;
    CHECK(kept_msg);

    SECTION("connected but not subscribed: nothing notified, a READ sees the current state");
    ble().connected = true;
    CHECK(Alerts::isConnected());
    Alerts::setState(Alerts::State::Fault);
    CHECK_EQ(ble().value, std::string("S,4"));
    CHECK(!Alerts::sendSuspectedEvent(70));          // E,3,12000,70 kept
    step_until(24000, 10);
    CHECK_EQ(delivered_from(after_begin).size(), (size_t)0);
    CHECK_EQ(ble().value, std::string("S,2"));

    SECTION("subscribed but not connected: nothing notified");
    ble().connected = false;
    ble().subscribed = true;
    Alerts::setState(Alerts::State::Cooldown);
    CHECK(!Alerts::sendTestEvent(10));               // T,4: not kept
    step_until(36000, 10);
    CHECK_EQ(delivered_from(after_begin).size(), (size_t)0);
    CHECK_EQ(ble().value, std::string("S,3"));

    SECTION("connected and subscribed: status, events, kept events once (oldest first), then the state");
    ble().connected = true;
    size_t w0 = ble().writes.size();
    Alerts::setState(Alerts::State::Monitoring);
    millis_now = 36100;
    CHECK(Alerts::sendTestEvent(10));
    step_until(46000, 10);
    auto d = delivered_from(w0);
    CHECK_MSG(d.size() >= 5, join(d));
    if (d.size() >= 5) {
        CHECK_EQ(d[0], std::string("S,0"));
        // sequence numbers were consumed by the undelivered events (the counter does not
        // depend on delivery): 4 events were attempted before this one
        CHECK_EQ(d[1], std::string("T,5,36100,10"));
        CHECK_EQ(d[2], std::string("E,1,1000,90"));    // kept, original seq and uptime
        CHECK_EQ(d[3], std::string("E,3,12000,70"));
        CHECK_EQ(d[4], std::string("S,0"));            // then the current state (5 s later)
    }
    for (size_t i = 4; i < d.size(); i++) CHECK_EQ(d[i], std::string("S,0"));
    int e1 = 0;
    for (auto &x : d) e1 += x == "E,1,1000,90";
    CHECK_EQ(e1, 1);                                   // delivered once

    SECTION("notification refused by the stack: send reports false, the event is kept");
    ble().notify_fails = true;
    millis_now = 46500;
    CHECK(!Alerts::sendSuspectedEvent(88));            // E,6,46500,88 kept
    ble().notify_fails = false;

    SECTION("disconnect again: nothing more is notified");
    ble().connected = false;
    w0 = ble().writes.size();
    Alerts::setState(Alerts::State::Fault);
    step_until(60000, 10);
    CHECK_EQ(delivered_from(w0).size(), (size_t)0);
    CHECK_EQ(ble().value, std::string("S,4"));

    SECTION("reconnect: the kept event goes out once, then the state");
    ble().connected = true;
    w0 = ble().writes.size();
    step_until(70000, 10);
    d = delivered_from(w0);
    CHECK_MSG(d.size() >= 2 && d[0] == "E,6,46500,88" && d[1] == "S,4", join(d));
    int e6 = 0;
    for (auto &x : d) e6 += x == "E,6,46500,88";
    CHECK_EQ(e6, 1);
    check_all_writes_well_formed();
}

static void sc_pending()
{
    ble().connected = false;
    ble().subscribed = false;
    millis_now = 100;
    Alerts::begin();

    SECTION("kept events: at most 8, the oldest dropped, delivered in order after subscribing");
    for (unsigned i = 1; i <= 11; i++) {
        millis_now = 1000u * i;
        CHECK(!Alerts::sendSuspectedEvent((uint8_t)(50 + i)));
    }
    step_until(20000, 10);
    ble().connected = true;
    ble().subscribed = true;
    const size_t w0 = ble().writes.size();
    step_until(20500, 10);
    // all kept events are out, and the value (what nRF Connect shows) is still the last one
    CHECK_EQ(ble().value, std::string("E,11,11000,61"));
    step_until(30000, 10);
    auto d = delivered_from(w0);
    std::vector<std::string> events;
    for (auto &x : d) if (x[0] == 'E') events.push_back(x);
    CHECK_EQ_MSG(events.size(), (size_t)8, join(d));
    for (size_t k = 0; k < events.size(); k++) {
        const unsigned i = 4 + (unsigned)k;            // events 1-3 were dropped
        CHECK_EQ(events[k], "E," + std::to_string(i) + "," + std::to_string(1000u * i) + "," + std::to_string(50 + i));
    }
    CHECK_MSG(d.size() > 8 && d[8] == "S,2", join(d));   // the state follows the kept events
    // ... with the next regular status, 5 s after the last kept event, not at once: an
    // immediate status replaced the event on nRF Connect's screen (iPhone, 2026-12-06)
    uint32_t last_event_t = 0;
    size_t state_at = 0;
    for (size_t k = w0; k < ble().writes.size(); k++) {
        const auto &w = ble().writes[k];
        if (!w.delivered) continue;
        if (w.value[0] == 'E') last_event_t = w.t_ms;
        else if (last_event_t && !state_at) state_at = k;
    }
    CHECK_MSG(state_at != 0, join(d));
    if (state_at) {
        const uint32_t gap = ble().writes[state_at].t_ms - last_event_t;
        CHECK_MSG(gap >= 4990 && gap <= 5010, "state " + std::to_string(gap) + " ms after the last kept event");
    }

    SECTION("a phone that unsubscribes and subscribes again gets nothing twice");
    ble().subscribed = false;
    step_until(32000, 10);
    ble().subscribed = true;
    const size_t w1 = ble().writes.size();
    step_until(40000, 10);
    for (auto &x : delivered_from(w1)) CHECK_MSG(x[0] == 'S', x);
    check_all_writes_well_formed();
}

// Expected LED (lit = LOW) for an event at time 0: lit in [440k, 440k + 220) while < 6000.
static bool expect_lit(uint32_t rel)
{
    if (rel >= 6000) return false;
    return (rel / 220) % 2 == 0;
}

static void check_blink(uint32_t base, const char *what)
{
    long mism = 0;
    for (uint32_t rel = 0; rel < 7000; rel++) {
        bool known = false;
        bool lit = led_lit_at(rel, base, &known);
        if (lit != expect_lit(rel)) {
            if (mism < 5) CHECK_MSG(lit == expect_lit(rel), std::string(what) + " rel=" + std::to_string(rel));
            mism++;
        }
    }
    CHECK_EQ_MSG(mism, 0L, what);
}

static void sc_led()
{
    ble().connected = true;
    ble().subscribed = true;
    millis_now = 1000;
    Alerts::begin();

    SECTION("blink: active low, 220 ms half period, 6 s, 1 ms updates");
    millis_now = 2000;
    Alerts::sendTestEvent(80);
    Alerts::update();
    step_until(9000, 1);
    check_blink(2000, "1ms loop");
    // pulses and redundant writes
    int pulses = 0, prev = HIGH;
    bool redundant = false;
    uint32_t last_t = 0;
    for (auto &w : fake::pin_writes()) {
        if (w.pin != LED_BUILTIN || w.t_ms < 2000) continue;
        if (w.value == prev) redundant = true;
        if (w.value == LOW) pulses++;
        prev = w.value;
        last_t = w.t_ms;
    }
    CHECK_EQ(pulses, 14);          // 6000 ms / 440 ms = 13.6 -> on-phases start at 0, 440, ..., 5720
    CHECK(!redundant);
    CHECK_EQ(prev, HIGH);          // ends dark
    CHECK_EQ(last_t, 7940u);       // last falling edge: 2000 + 5940

    SECTION("blink with the integrated loop's 10 ms passes");
    fake::pin_writes().clear();
    millis_now = 20000;
    Alerts::sendSuspectedEvent(90);
    step_until(28000, 10);
    pulses = 0;
    for (auto &w : fake::pin_writes())
        if (w.pin == LED_BUILTIN && w.value == LOW) pulses++;
    CHECK_EQ(pulses, 14);
    bool known = false;
    CHECK(!led_lit_at(6010, 20000, &known));
    CHECK(led_lit_at(15, 20000, &known));

    SECTION("a second event restarts the 6 s pattern");
    fake::pin_writes().clear();
    millis_now = 30000;
    Alerts::sendTestEvent(80);
    step_until(33000, 1);
    Alerts::sendTestEvent(81);
    Alerts::update();
    step_until(41000, 1);
    check_blink(33000, "retrigger");

    SECTION("blink across the millis() wrap");
    fake::pin_writes().clear();
    millis_now = 4294967295u - 2999u;
    uint32_t base = millis_now;
    Alerts::sendTestEvent(80);
    Alerts::update();
    step_until(base + 7000u, 1);
    check_blink(base, "wrap");
}

static void sc_init_fail()
{
    ble().begin_result = 0;
    ble().connected = true;     // even if the fake claims a peer, nothing may be sent
    ble().subscribed = true;
    millis_now = 10;
    Alerts::begin();

    SECTION("BLE.begin() fails: LED configured, nothing sent");
    bool mode_ok = false;
    for (auto &m : fake::pin_modes()) mode_ok = mode_ok || (m.pin == LED_BUILTIN && m.mode == OUTPUT);
    CHECK(mode_ok);
    CHECK(!fake::pin_writes().empty() && fake::pin_writes()[0].value == HIGH);
    CHECK_EQ(ble().advertise_calls, 0L);
    CHECK(ble().services_added.empty());
    CHECK(ble().writes.empty());
    bool msg = false;
    for (auto &l : fake::console_printf_lines()) msg = msg || l.find("fail") != std::string::npos;
    CHECK(msg);
    CHECK(!Alerts::isConnected());

    SECTION("events and states after the failure; BLE.begin() retried every 5 s");
    Alerts::setState(Alerts::State::Fault);
    millis_now = 100;
    CHECK(!Alerts::sendSuspectedEvent(90));            // E,1,100,90 kept
    Alerts::update();
    step_until(12000, 1);
    CHECK(ble().writes.empty());
    CHECK_EQ(ble().poll_calls, 0L);
    CHECK_EQ(ble().begin_calls, 3L);                   // at 10, 5010, 10010 ms
    CHECK(ble().services_added.empty());
    check_blink(100, "LED without BLE");

    SECTION("BLE comes up on a retry: one service, advertising, kept event delivered, then the state");
    ble().begin_result = 1;
    step_until(21000, 1);   // up at 15010; the state follows 5 s after the kept event
    CHECK_EQ(ble().begin_calls, 4L);
    CHECK_EQ(ble().services_added.size(), (size_t)1);
    CHECK_EQ(ble().advertise_calls, 1L);
    CHECK(Alerts::isConnected());
    // (the fake counts the initial value write as delivered because it claims a
    // subscribed peer even before BLE is up; a real phone can only subscribe later)
    auto d = delivered_from(0);
    size_t at = d.size();
    for (size_t i = 0; i < d.size(); i++) if (d[i] == "E,1,100,90") { at = i; break; }
    CHECK_MSG(at + 1 < d.size() && d[at + 1] == "S,2", join(d));
    step_until(30000, 1);
    CHECK_EQ(ble().begin_calls, 4L);                   // no more retries once up
}

static void sc_adv_fail()
{
    ble().advertise_result = 0;
    ble().connected = true;
    ble().subscribed = true;
    millis_now = 10;
    Alerts::begin();
    const size_t w_begin = ble().writes.size();

    SECTION("advertise() fails: BLE treated as unavailable, advertising retried every 5 s");
    CHECK(!Alerts::isConnected());
    bool msg = false;
    for (auto &l : fake::console_printf_lines()) msg = msg || l.find("advertis") != std::string::npos;
    CHECK(msg);
    Alerts::setState(Alerts::State::Candidate);
    millis_now = 200;
    CHECK(!Alerts::sendSuspectedEvent(95));            // E,1,200,95 kept
    Alerts::update();
    step_until(12000, 1);
    CHECK_EQ(ble().writes.size(), w_begin);
    CHECK_EQ(ble().poll_calls, 0L);
    CHECK_EQ(ble().advertise_calls, 3L);               // at 10, 5010, 10010 ms
    CHECK_EQ(ble().begin_calls, 1L);                   // BLE itself started once
    CHECK_EQ(ble().services_added.size(), (size_t)1);  // service not added twice
    check_blink(200, "LED after advertising failure");

    SECTION("advertising works on a retry: kept event delivered, then the state");
    ble().advertise_result = 1;
    step_until(21000, 1);   // up at 15010; the state follows 5 s after the kept event
    CHECK_EQ(ble().advertise_calls, 4L);
    CHECK(Alerts::isConnected());
    auto d = delivered_from(w_begin);
    CHECK_MSG(d.size() >= 2 && d[0] == "E,1,200,95" && d[1] == "S,2", join(d));
}

static void sc_clamp()
{
    ble().connected = true;
    ble().subscribed = true;
    millis_now = 5;
    Alerts::begin();
    SECTION("score clamped to 0..100 in E and T");
    const unsigned scores[] = {0, 1, 50, 99, 100, 101, 150, 200, 254, 255};
    unsigned seq = 0;
    for (unsigned s : scores) {
        for (char kind : {'E', 'T'}) {
            seq++;
            millis_now += 1000;
            size_t w0 = ble().writes.size();
            if (kind == 'E') Alerts::sendSuspectedEvent((uint8_t)s); else Alerts::sendTestEvent((uint8_t)s);
            auto d = delivered_from(w0);
            CHECK(!d.empty());
            if (!d.empty()) CHECK_EQ(d.back(), ev(kind, seq, millis_now, s > 100 ? 100 : s));
        }
    }
    check_all_writes_well_formed();
}

// ArduinoBLE's HCI flow control (include/ble_hci_peek.h). On the board, a notification
// with every controller buffer in flight waits forever on a dead link (2026-12-06: loop()
// hung in HCIClass::sendAclPkt, watchdog reset), and a disconnect leaves the count stuck.
static bool console_has(const std::string &needle)
{
    for (auto &l : fake::console_printf_lines())
        if (l.find(needle) != std::string::npos) return true;
    return false;
}

static void sc_hci()
{
    ble().connected = true;
    ble().subscribed = true;
    millis_now = 10;
    Alerts::begin();
    step_until(1000, 10);

    SECTION("every buffer in flight: no notification attempted (it would never return); the event is kept");
    const size_t w0 = ble().writes.size();
    ble().hci_in_flight = 4;
    millis_now = 1000;
    CHECK(!Alerts::sendSuspectedEvent(90));            // E,1,1000,90
    step_until(2500, 10);
    CHECK_EQ(ble().writes_while_full, 0L);
    CHECK_EQ(ble().writes.size(), w0);                 // statuses are held too
    CHECK_EQ(ble().disconnect_calls, 0L);              // not yet: under 3 s
    CHECK(console_has("E,1,1000,90 -> BLE busy, kept for later"));

    SECTION("a buffer frees up: the kept event goes out");
    ble().hci_in_flight = 3;
    step_until(3000, 10);
    auto d = delivered_from(w0);
    CHECK_MSG(!d.empty() && d[0] == "E,1,1000,90", join(d));
    CHECK_EQ(ble().disconnect_calls, 0L);

    SECTION("buffers full for 3 s on a live link: the link is dropped and the count cleared");
    ble().hci_in_flight = 4;                           // seen full from the update at 3010
    step_until(5990, 10);
    CHECK_EQ(ble().disconnect_calls, 0L);
    step_until(6100, 10);
    CHECK_EQ(ble().disconnect_calls, 1L);
    CHECK_EQ(ble().hci_in_flight, 0);
    CHECK(console_has("no BLE buffer freed for 3000 ms; dropping the link"));
    CHECK(console_has("4 BLE packet(s) still counted in flight after the disconnect; cleared"));
    CHECK_EQ(ble().writes_while_full, 0L);

    SECTION("the phone reconnects: normal delivery again");
    ble().connected = true;
    const size_t w1 = ble().writes.size();
    millis_now = 7000;
    CHECK(Alerts::sendSuspectedEvent(80));
    d = delivered_from(w1);
    CHECK_MSG(d.size() == 2 && d[0] == "S,2" && d[1] == "E,2,7000,80", join(d));

    SECTION("disconnected with packets counted in flight: cleared");
    ble().connected = false;
    ble().hci_in_flight = 2;
    step_until(7100, 10);
    CHECK_EQ(ble().hci_in_flight, 0);

    SECTION("connected with some (not all) buffers in flight: left alone");
    ble().connected = true;
    ble().hci_in_flight = 2;
    step_until(12000, 10);
    CHECK_EQ(ble().hci_in_flight, 2);
    CHECK_EQ(ble().disconnect_calls, 1L);

    SECTION("buffer count not reported (0): sends normally");
    ble().hci_buffers = 0;
    ble().hci_in_flight = 0;
    const size_t w2 = ble().writes.size();
    millis_now = 12500;
    CHECK(Alerts::sendTestEvent(5));
    CHECK_EQ(delivered_from(w2).size(), (size_t)1);
    check_all_writes_well_formed();
}

// The live values (lib/imu_core/src/live_values.h) on their own characteristic.
static void sc_live()
{
    ble().connected = true;
    ble().subscribed = true;
    ble().live_subscribed = true;
    millis_now = 0;
    Alerts::begin();
    const char *set1[5] = {"D,0,0,1,0,1", "M,12,3,0,32", "H,1,0,0,5263", "U,0,0,0,0", "G,0,0,0"};
    const char *set2[5] = {"D,1,90,90,80,9", "M,999,300,43,32", "H,1,0,0,5263", "U,0,0,1,0", "G,0,1,2"};

    SECTION("one line per update() pass, in order, only on the live characteristic");
    const size_t w0 = ble().writes.size();
    millis_now = 1000;
    Alerts::setLive(set1, 5);
    for (int i = 0; i < 5; i++) {
        const size_t l0 = ble().live_writes.size();
        millis_now += 10;
        Alerts::update();
        CHECK_EQ(ble().live_writes.size() - l0, (size_t)1);
        if (ble().live_writes.size() > l0) CHECK_EQ(ble().live_writes.back().value, std::string(set1[i]));
    }
    millis_now += 10;
    Alerts::update();
    CHECK_EQ(ble().live_writes.size(), (size_t)5);          // nothing more until the next set
    for (size_t i = w0; i < ble().writes.size(); i++)
        CHECK_MSG(ble().writes[i].value.compare(0, 2, "S,") == 0, ble().writes[i].value);   // alert char: status only
    CHECK_EQ(ble().value.substr(0, 2), std::string("S,"));  // a GATT read of the alert char never shows a live line

    SECTION("a new set replaces what is unsent");
    Alerts::setLive(set1, 5);
    millis_now += 10;
    Alerts::update();                                       // set1[0] out
    Alerts::setLive(set2, 5);
    step_until(millis_now + 100, 10);
    const auto &lw = ble().live_writes;
    CHECK_EQ(lw.size(), (size_t)11);
    if (lw.size() == 11) {
        CHECK_EQ(lw[5].value, std::string(set1[0]));
        for (int i = 0; i < 5; i++) CHECK_EQ(lw[6 + (size_t)i].value, std::string(set2[i]));
    }

    SECTION("fewer than 2 free controller buffers: the live line waits (an alert keeps its buffer)");
    ble().hci_buffers = 4;
    ble().hci_in_flight = 3;
    const size_t l1 = ble().live_writes.size();
    Alerts::setLive(set1, 5);
    step_until(millis_now + 100, 10);
    CHECK_EQ(ble().live_writes.size(), l1);                 // nothing while busy
    CHECK_EQ(ble().writes_while_full, 0L);
    ble().hci_in_flight = 2;                                // room again: the same set goes out
    step_until(millis_now + 100, 10);
    CHECK_EQ(ble().live_writes.size(), l1 + 5);
    if (ble().live_writes.size() == l1 + 5) CHECK_EQ(ble().live_writes[l1].value, std::string(set1[0]));
    SECTION("busy, then a new set: only the new set goes out");
    ble().hci_in_flight = 3;
    Alerts::setLive(set1, 5);
    step_until(millis_now + 50, 10);
    Alerts::setLive(set2, 5);
    ble().hci_in_flight = 0;
    const size_t l1b = ble().live_writes.size();
    step_until(millis_now + 100, 10);
    CHECK_EQ(ble().live_writes.size(), l1b + 5);
    if (ble().live_writes.size() == l1b + 5) CHECK_EQ(ble().live_writes[l1b].value, std::string(set2[0]));

    SECTION("buffer count not reported yet (0): no live line");
    ble().hci_buffers = 0;
    const size_t l2 = ble().live_writes.size();
    Alerts::setLive(set1, 5);
    step_until(millis_now + 100, 10);
    CHECK_EQ(ble().live_writes.size(), l2);
    ble().hci_buffers = 4;

    SECTION("not subscribed to live values, or not connected: nothing sent");
    ble().live_subscribed = false;
    const size_t l3 = ble().live_writes.size();
    Alerts::setLive(set1, 5);
    step_until(millis_now + 100, 10);
    CHECK_EQ(ble().live_writes.size(), l3);
    ble().live_subscribed = true;
    ble().connected = false;
    Alerts::setLive(set1, 5);
    step_until(millis_now + 100, 10);
    CHECK_EQ(ble().live_writes.size(), l3);
    ble().connected = true;

    SECTION("an alert while live lines are queued: the alert goes out at once");
    Alerts::setLive(set2, 5);
    const size_t w1 = ble().writes.size();
    millis_now += 10;
    CHECK(Alerts::sendSuspectedEvent(88));
    auto d = delivered_from(w1);
    CHECK_MSG(d.size() == 2 && d[1].compare(0, 2, "E,") == 0, join(d));
    step_until(millis_now + 100, 10);

    SECTION("lines longer than 20 bytes are cut to 20");
    const char *longline[1] = {"D,1234567890123456789012345"};
    const size_t l4 = ble().live_writes.size();
    Alerts::setLive(longline, 1);
    step_until(millis_now + 30, 10);
    CHECK_EQ(ble().live_writes.size(), l4 + 1);
    if (ble().live_writes.size() == l4 + 1) CHECK_EQ(ble().live_writes.back().length, 20);
}

// Commands from the phone (characteristic c6b1d0e2): held until taken, once; the newest wins.
static void sc_command()
{
    ble().connected = true;
    ble().subscribed = true;
    millis_now = 0;
    Alerts::begin();
    char out[21];
    SECTION("nothing written: nothing to take");
    step_until(100, 10);
    CHECK(!Alerts::takeCommand(out, sizeof out));
    SECTION("a written command is taken once");
    ble().command_value = "K,start";
    ble().command_written = true;
    step_until(200, 10);
    CHECK(Alerts::takeCommand(out, sizeof out));
    CHECK_EQ(std::string(out), std::string("K,start"));
    CHECK(!Alerts::takeCommand(out, sizeof out));
    SECTION("two writes before loop() takes one: the newest wins");
    ble().command_value = "K,get";
    ble().command_written = true;
    step_until(300, 10);
    ble().command_value = "K,clear";
    ble().command_written = true;
    step_until(400, 10);
    CHECK(Alerts::takeCommand(out, sizeof out));
    CHECK_EQ(std::string(out), std::string("K,clear"));
    SECTION("longer than 20 bytes: cut to 20; a small buffer: cut to fit");
    ble().command_value = "K,start,0123456789abcdef";
    ble().command_written = true;
    step_until(500, 10);
    CHECK(Alerts::takeCommand(out, sizeof out));
    CHECK_EQ(std::string(out), std::string("K,start,0123456789ab"));
    ble().command_value = "K,start";
    ble().command_written = true;
    step_until(600, 10);
    char small[4];
    CHECK(Alerts::takeCommand(small, sizeof small));
    CHECK_EQ(std::string(small), std::string("K,s"));
    SECTION("an empty write: no command");
    ble().command_value = "";
    ble().command_written = true;
    step_until(700, 10);
    CHECK(!Alerts::takeCommand(out, sizeof out));
    SECTION("a reply goes out as text on the alert characteristic");
    const size_t w0 = ble().writes.size();
    CHECK(Alerts::sendText("K,run,15"));
    auto d = delivered_from(w0);
    CHECK_MSG(d.size() == 1 && d[0] == "K,run,15", join(d));
    check_all_writes_well_formed();
}

// The two-stage alert's messages and LED patterns (include/two_stage.h decides when).
static void sc_two_stage()
{
    ble().connected = true;
    ble().subscribed = true;
    millis_now = 0;
    Alerts::begin();

    SECTION("prompt: P,seq, blue LED blinking 100 ms on / 100 ms off; red and green off");
    millis_now = 1000;
    size_t w0 = ble().writes.size();
    Alerts::sendPrompt();
    auto d = delivered_from(w0);
    CHECK_MSG(d.size() == 1 && d[0] == "P,1", join(d));
    step_until(3000, 10);
    bool known = false;
    int blue_on = 0, blue_off = 0;
    for (uint32_t t = 10; t < 2000; t += 50) {   // from the first update() after the prompt
        const bool lit = pin_lit_at(LEDB, t, 1000, &known);
        const bool want = ((t / 100) % 2) == 0;
        CHECK_MSG(known && lit == want, "blue at +" + std::to_string(t));
        (lit ? blue_on : blue_off)++;
        CHECK(!pin_lit_at(LED_BUILTIN, t, 1000, &known));
        CHECK(!pin_lit_at(LEDG, t, 1000, &known));
    }
    CHECK(blue_on > 10 && blue_off > 10);
    CHECK_EQ(Alerts::state(), Alerts::State::Monitoring);   // the phone is not alarmed

    SECTION("no response: the alert carries the prompt's number; red takes over, blue stops");
    w0 = ble().writes.size();
    CHECK(Alerts::sendSuspectedEvent(91));
    d = delivered_from(w0);
    CHECK_MSG(d.size() == 2 && d[0] == "S,2" && d[1] == ev('E', 1, 3000, 91), join(d));
    step_until(3500, 10);
    CHECK(!pin_lit_at(LEDB, 450, 3000, &known));
    CHECK(pin_lit_at(LED_BUILTIN, 100, 3000, &known));
    step_until(10000, 10);
    Alerts::endEpisode();

    SECTION("the next prompt takes a new number; a cancel: C,seq, green for 1 s, blue off");
    w0 = ble().writes.size();
    millis_now = 10000;
    Alerts::sendPrompt();
    step_until(12000, 10);
    millis_now = 12000;
    Alerts::sendCancelled();
    d = delivered_from(w0);
    CHECK_MSG(d.size() >= 2 && d[0] == "P,2" && d.back() == "C,2", join(d));
    step_until(14000, 10);
    for (uint32_t t = 10; t < 1000; t += 100) CHECK_MSG(pin_lit_at(LEDG, t, 12000, &known), "green at +" + std::to_string(t));
    CHECK(!pin_lit_at(LEDG, 1100, 12000, &known));
    for (uint32_t t = 10; t < 2000; t += 50) CHECK(!pin_lit_at(LEDB, t, 12000, &known));

    SECTION("an alert after the cancel (the re-alert rule) keeps the episode's number");
    w0 = ble().writes.size();
    millis_now = 20000;
    CHECK(Alerts::sendSuspectedEvent(97));
    d = delivered_from(w0);
    CHECK_MSG(!d.empty() && d.back() == ev('E', 2, 20000, 97), join(d));
    step_until(27000, 10);
    Alerts::endEpisode();

    SECTION("a test event and an alert outside any episode take new numbers");
    w0 = ble().writes.size();
    millis_now = 30000;
    CHECK(Alerts::sendTestEvent(80));
    CHECK(Alerts::sendSuspectedEvent(80));
    d = delivered_from(w0);
    CHECK_MSG(d.size() == 3 && d[0] == ev('T', 3, 30000, 80) && d[2] == ev('E', 4, 30000, 80), join(d));
    step_until(37000, 10);

    SECTION("setPrompt(false) stops the blue LED; setPrompt(true) restarts it");
    millis_now = 40000;
    Alerts::sendPrompt();
    step_until(40500, 10);
    Alerts::setPrompt(false);
    step_until(41500, 10);
    for (uint32_t t = 10; t < 900; t += 50) CHECK(!pin_lit_at(LEDB, t, 40500, &known));
    Alerts::setPrompt(true);
    step_until(42000, 10);
    CHECK(pin_lit_at(LEDB, 20, 41500, &known));
    Alerts::endEpisode();
    step_until(42500, 10);
    CHECK(!pin_lit_at(LEDB, 450, 42000, &known));

    SECTION("prompt with nobody listening: not kept (a log line), the LED still shows");
    ble().subscribed = false;
    millis_now = 50000;
    w0 = ble().writes.size();
    Alerts::sendPrompt();
    step_until(50500, 10);
    CHECK(delivered_from(w0).empty());
    CHECK(pin_lit_at(LEDB, 20, 50000, &known));
    ble().subscribed = true;
    const size_t w1 = ble().writes.size();
    step_until(56000, 10);
    for (auto &x : delivered_from(w1)) CHECK_MSG(x[0] != 'P', x);
    check_all_writes_well_formed();
}

int main(int argc, char **argv)
{
    const std::string sc = argc > 1 ? argv[1] : "";
    if (sc == "formats") sc_formats();
    else if (sc == "sequence") sc_sequence(argc > 2 ? argv[2] : nullptr);
    else if (sc == "status") sc_status();
    else if (sc == "gating") sc_gating();
    else if (sc == "led") sc_led();
    else if (sc == "init_fail") sc_init_fail();
    else if (sc == "adv_fail") sc_adv_fail();
    else if (sc == "clamp") sc_clamp();
    else if (sc == "pending") sc_pending();
    else if (sc == "hci") sc_hci();
    else if (sc == "live") sc_live();
    else if (sc == "two_stage") sc_two_stage();
    else if (sc == "command") sc_command();
    else if (sc == "--list") {
        std::printf("formats sequence status gating led init_fail adv_fail clamp pending hci live two_stage command\n");
        return 0;
    } else {
        std::printf("unknown scenario '%s'\n", sc.c_str());
        return 2;
    }
    return chk::report(("alerts:" + sc).c_str());
}
