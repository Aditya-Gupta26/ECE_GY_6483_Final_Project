// replay_detector.cpp - run a recording through the detector exactly as the firmware does.
//
// Reads a recording in the firmware's CSV format (the rows t_ms,ax,ay,az,gx,gy,gz; every
// other line is ignored except the detector's JSON status lines), and replays it through
// src/motion_detector.cpp the way loop() in src/main_xiao.cpp runs it: loop() wakes every
// 10 ms, and when at least 1000 ms have passed on the IMU clock since the last run it copies
// the newest 208 samples and calls Detector::update() with the clock read after the copy.
//
// With a label file it also scores the run: which seizure labels were detected and how
// fast, and how many alerts fell outside them (false alarms per hour).
//
//   replay_detector REC.csv [--labels REC.labels.csv] [--per-second OUT.csv]
//                   [--loop-ms 10] [--times-from-board] [--compare-board] [--quiet]
//                   [--features OUT.csv] [--level 1|2] [--no-model] [--hil]
//
// --level picks the detector: 1 = Level 1 (synapsense::Detector), 2 = Level 2
// (synapsense::DetectorL2, the default on this branch). --no-model runs Level 2 with its
// model switched off (the safety net alone; ablations/explore_sequence.py checks it).
// --hil injects the hardware self-test's motion (lib/imu_core/src/hil_motion.h) into each
// window copy, as the xiao_hil firmware does: with --times-from-board --compare-board on a
// xiao_hil recording it checks the board's self-test decisions one by one.
//
// --features writes, for every detector run, the run time, the detector's state and score,
// the label at that time, and every feature of lib/imu_core/src/features.h computed on the
// same window (the dataset for the ablations and the ML experiments).
//
// Output: one JSON summary line on stdout (see print_summary) and, with --compare-board,
// how closely the replay matches the detector's own output stored in the recording.
//
// Label file: "start_ms,end_ms,label[,notes]" per line; '#' lines and a header are skipped.
// A label whose name contains "seizure" is a positive (the whole sequence, including any
// stillness afterwards). A label named "clonic_start" marks the start of the jerking inside
// a seizure (start_ms == end_ms is fine); latency is measured from it when present,
// otherwise from the seizure label's start ("clonic_end", where the jerking stops, is a
// point label too, used by the ablation tools). A label whose name starts with "check" (for
// example the team's hand-shake tests) is neither: alerts inside it, or up to 40 s after it
// (Level 2's safety net can alert once the wrist has lain still for 20 s after the motion),
// are counted as check_alerts, not as detections or false alarms, and its time is not
// negative time.
#include "features.h"
#include "hil_motion.h"
#include "imu_config.h"
#include "motion_detector.h"

#include <cmath>
#include <cstdint>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct Label {
    uint32_t start;
    uint32_t end;
    std::string name;
};

struct BoardLine {          // a {"newEvent":..} line the firmware printed
    size_t samples_before;  // number of sample rows above it in the file
    bool newEvent;
    std::string state;
    unsigned score;
    bool valid;
    long t_ms;              // "t" field if present (newer firmware), else -1
};

struct Update {             // one replayed detector run
    uint32_t now;
    synapsense::Result r;
    synapsense::WindowFeatures f;
    float prob;             // Level 2: the model's probability (Level 1: 0)
    unsigned l1;            // Level 2: the Level 1 score it computed (Level 1: the score)
    unsigned path;          // Level 2: which evidence raised the last alert (Level 1: 0)
};

// What a Level 2 detector exposes beyond Result; Level 1 has none of it.
void extras(const synapsense::Detector &, const synapsense::Result &r, float *prob, unsigned *l1, unsigned *path)
{
    *prob = 0;
    *l1 = r.score;
    *path = 0;
}
void extras(const synapsense::DetectorL2 &d, const synapsense::Result &, float *prob, unsigned *l1, unsigned *path)
{
    *prob = d.probability();
    *l1 = d.level1Score();
    *path = d.alertPath();
}

bool starts_with_digit(const char *s) { return *s >= '0' && *s <= '9'; }

bool json_bool(const char *line, const char *key, bool *out)
{
    const char *p = std::strstr(line, key);
    if (!p) return false;
    p += std::strlen(key);
    if (std::strncmp(p, "true", 4) == 0) { *out = true; return true; }
    if (std::strncmp(p, "false", 5) == 0) { *out = false; return true; }
    return false;
}

bool json_long(const char *line, const char *key, long *out)
{
    const char *p = std::strstr(line, key);
    if (!p) return false;
    char *end = nullptr;
    const long v = std::strtol(p + std::strlen(key), &end, 10);
    if (end == p + std::strlen(key)) return false;
    *out = v;
    return true;
}

bool json_string(const char *line, const char *key, std::string *out)
{
    const char *p = std::strstr(line, key);
    if (!p) return false;
    p += std::strlen(key);
    if (*p != '"') return false;
    const char *q = std::strchr(p + 1, '"');
    if (!q) return false;
    out->assign(p + 1, q);
    return true;
}

bool load_recording(const char *path, std::vector<ImuSample> *samples, std::vector<BoardLine> *board)
{
    FILE *f = std::fopen(path, "r");
    if (!f) return false;
    char line[512];
    while (std::fgets(line, sizeof(line), f)) {
        if (starts_with_digit(line)) {
            unsigned t;
            ImuSample s{};
            if (std::sscanf(line, "%u,%hd,%hd,%hd,%hd,%hd,%hd", &t, &s.acc[0], &s.acc[1], &s.acc[2],
                            &s.gyro[0], &s.gyro[1], &s.gyro[2]) == 7) {
                s.t_ms = t;
                samples->push_back(s);
            }
        } else if (line[0] == '{') {
            BoardLine b{samples->size(), false, "", 0, false, -1};
            long score = 0;
            if (json_bool(line, "\"newEvent\":", &b.newEvent) && json_string(line, "\"state\":", &b.state) &&
                json_long(line, "\"score\":", &score) && json_bool(line, "\"valid\":", &b.valid)) {
                b.score = static_cast<unsigned>(score);
                json_long(line, "\"t\":", &b.t_ms);
                board->push_back(b);
            }
        }
    }
    std::fclose(f);
    return true;
}

bool load_labels(const char *path, std::vector<Label> *labels)
{
    FILE *f = std::fopen(path, "r");
    if (!f) return false;
    char line[512];
    while (std::fgets(line, sizeof(line), f)) {
        if (!starts_with_digit(line)) continue;   // header, comments
        unsigned a, b;
        char name[128];
        if (std::sscanf(line, "%u,%u,%127[^,\r\n]", &a, &b, name) == 3) labels->push_back({a, b, name});
    }
    std::fclose(f);
    return true;
}

bool is_seizure(const Label &l) { return l.name.find("seizure") != std::string::npos; }
bool is_check(const Label &l) { return l.name.compare(0, 5, "check") == 0; }
constexpr uint32_t kCheckGraceMs = 40000;   // an alert this soon after a check episode is its result

const Label *label_at(const std::vector<Label> &labels, uint32_t t, bool seizure_only)
{
    const Label *best = nullptr;
    for (const auto &l : labels) {
        if (l.name == "clonic_start" || l.name == "clonic_end") continue;   // points, not spans
        if (seizure_only && !is_seizure(l)) continue;
        if (t >= l.start && t <= l.end) {
            if (!best || is_seizure(l)) best = &l;   // a seizure label wins over activity labels
        }
    }
    return best;
}

// Replay loop(): ticks every loop_ms; runs the detector when >= 1000 ms passed since the
// last run. Samples become visible at their own timestamps (t_ms is taken right after the
// data-ready interrupt). Optionally the run times come from the board's "t" fields.
template <class DetectorT>
std::vector<Update> replay(DetectorT detector, const std::vector<ImuSample> &s, unsigned loop_ms,
                           const std::vector<uint32_t> *times, bool hil = false)
{
    std::vector<Update> out;
    if (s.empty()) return out;
    std::vector<ImuSample> copy(imu::kWindowLen);   // --hil: the window copy loop() injects into
    size_t visible = 0;   // samples with t_ms <= now
    auto run = [&](uint32_t now) {
        while (visible < s.size() && static_cast<int32_t>(s[visible].t_ms - now) <= 0) visible++;
        const unsigned count = static_cast<unsigned>(visible < imu::kWindowLen ? visible : imu::kWindowLen);
        const ImuSample *window = count ? &s[visible - count] : nullptr;
        if (hil && count) {
            std::copy(window, window + count, copy.begin());
            hil_motion_inject(copy.data(), count);
            window = copy.data();
        }
        synapsense::WindowFeatures f;
        if (count == imu::kWindowLen) synapsense::compute_features(window, count, &f);
        const synapsense::Result r = detector.update(window, count, now);
        float prob;
        unsigned l1, path;
        extras(detector, r, &prob, &l1, &path);
        out.push_back({now, r, f, prob, l1, path});
    };
    if (times) {
        for (uint32_t t : *times) run(t);
        return out;
    }
    uint32_t last = s.front().t_ms;   // first run 1 s after the recording starts
    for (uint32_t now = s.front().t_ms; static_cast<int32_t>(now - s.back().t_ms) <= 0; now += loop_ms) {
        if (static_cast<uint32_t>(now - last) >= 1000u) {
            last = now;
            run(now);
        }
    }
    return out;
}

void json_escape_print(const std::string &s)
{
    for (char c : s) {
        if (c == '"' || c == '\\') std::putchar('\\');
        std::putchar(c);
    }
}

}  // namespace

int main(int argc, char **argv)
{
    const char *rec = nullptr, *labels_path = nullptr, *per_second = nullptr, *features_path = nullptr;
    unsigned loop_ms = 10, level = 2;
    bool from_board = false, compare = false, quiet = false, use_model = true, hil = false;
    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "--labels") && i + 1 < argc) labels_path = argv[++i];
        else if (!std::strcmp(argv[i], "--per-second") && i + 1 < argc) per_second = argv[++i];
        else if (!std::strcmp(argv[i], "--features") && i + 1 < argc) features_path = argv[++i];
        else if (!std::strcmp(argv[i], "--loop-ms") && i + 1 < argc) loop_ms = static_cast<unsigned>(std::atoi(argv[++i]));
        else if (!std::strcmp(argv[i], "--times-from-board")) from_board = true;
        else if (!std::strcmp(argv[i], "--compare-board")) compare = true;
        else if (!std::strcmp(argv[i], "--quiet")) quiet = true;
        else if (!std::strcmp(argv[i], "--no-model")) use_model = false;
        else if (!std::strcmp(argv[i], "--hil")) hil = true;
        else if (!std::strcmp(argv[i], "--level") && i + 1 < argc) level = static_cast<unsigned>(std::atoi(argv[++i]));
        else if (argv[i][0] != '-' && !rec) rec = argv[i];
        else { std::fprintf(stderr, "unknown argument: %s\n", argv[i]); return 2; }
    }
    if (!rec || loop_ms == 0) {
        std::fprintf(stderr, "usage: replay_detector REC.csv [--labels L.csv] [--per-second OUT.csv] "
                             "[--loop-ms 10] [--times-from-board] [--compare-board] [--quiet]\n");
        return 2;
    }
    std::vector<ImuSample> samples;
    std::vector<BoardLine> board;
    if (!load_recording(rec, &samples, &board)) { std::fprintf(stderr, "cannot read %s\n", rec); return 2; }
    std::vector<Label> labels;
    if (labels_path && !load_labels(labels_path, &labels)) { std::fprintf(stderr, "cannot read %s\n", labels_path); return 2; }

    std::vector<uint32_t> times;
    if (from_board) {
        for (const auto &b : board) if (b.t_ms >= 0) times.push_back(static_cast<uint32_t>(b.t_ms));
        if (times.empty()) { std::fprintf(stderr, "--times-from-board: no \"t\" fields in %s\n", rec); return 2; }
    }
    if (level != 1 && level != 2) { std::fprintf(stderr, "--level must be 1 or 2\n"); return 2; }
    const auto updates = level == 1 ? replay(synapsense::Detector(), samples, loop_ms, from_board ? &times : nullptr, hil)
                                    : replay(synapsense::DetectorL2(use_model), samples, loop_ms,
                                             from_board ? &times : nullptr, hil);

    if (per_second) {
        FILE *f = std::fopen(per_second, "w");
        if (!f) { std::fprintf(stderr, "cannot write %s\n", per_second); return 2; }
        std::fprintf(f, "t_ms,state,score,valid,newEvent,label\n");
        for (const auto &u : updates) {
            const Label *l = label_at(labels, u.now, false);
            std::fprintf(f, "%u,%s,%u,%d,%d,%s\n", u.now, synapsense::stateName(u.r.state), u.r.score,
                         u.r.valid ? 1 : 0, u.r.newEvent ? 1 : 0, l ? l->name.c_str() : "");
        }
        std::fclose(f);
    }

    if (features_path) {
        FILE *f = std::fopen(features_path, "w");
        if (!f) { std::fprintf(stderr, "cannot write %s\n", features_path); return 2; }
        std::fprintf(f, "t_ms,label,state,score,valid,ok,hz,acc_rms,gyro_rms,acc_rms_1s,gyro_rms_1s,"
                        "acc_p2p,gyro_p2p,acc_var_x,acc_var_y,acc_var_z,rhythm,f_dom,jerk_rms,jerk_peak,"
                        "axis_share,axis_x,axis_y,axis_z,coupling,grav_x,grav_y,grav_z,acc_mag_mean,"
                        "still,clipped,rhythm_mag,f_mag,onsets,onset_rate,onset_regularity,onset_slope,prob,l1,new_event,path\n");
        for (const auto &u : updates) {
            const Label *l = label_at(labels, u.now, false);
            const auto &x = u.f;
            std::fprintf(f, "%u,%s,%s,%u,%d,%d,%.3f,%.5f,%.3f,%.5f,%.3f,%.5f,%.3f,%.6f,%.6f,%.6f,%.4f,%.4f,"
                            "%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%u,%.4f,%.4f,%u,%.4f,%.4f,%.4f,%.4f,%u,%d,%u\n",
                         u.now, l ? l->name.c_str() : "", synapsense::stateName(u.r.state), u.r.score,
                         u.r.valid ? 1 : 0, x.ok ? 1 : 0, static_cast<double>(x.hz),
                         static_cast<double>(x.acc_rms), static_cast<double>(x.gyro_rms),
                         static_cast<double>(x.acc_rms_1s), static_cast<double>(x.gyro_rms_1s),
                         static_cast<double>(x.acc_p2p), static_cast<double>(x.gyro_p2p),
                         static_cast<double>(x.acc_var[0]), static_cast<double>(x.acc_var[1]),
                         static_cast<double>(x.acc_var[2]), static_cast<double>(x.rhythm),
                         static_cast<double>(x.f_dom), static_cast<double>(x.jerk_rms),
                         static_cast<double>(x.jerk_peak), static_cast<double>(x.axis_share),
                         static_cast<double>(x.axis_dir[0]), static_cast<double>(x.axis_dir[1]),
                         static_cast<double>(x.axis_dir[2]), static_cast<double>(x.acc_gyro_coupling),
                         static_cast<double>(x.gravity[0]), static_cast<double>(x.gravity[1]),
                         static_cast<double>(x.gravity[2]), static_cast<double>(x.acc_mag_mean),
                         x.still ? 1 : 0, x.clipped, static_cast<double>(x.rhythm_mag),
                         static_cast<double>(x.f_mag), x.onsets, static_cast<double>(x.onset_rate),
                         static_cast<double>(x.onset_regularity), static_cast<double>(x.onset_slope),
                         static_cast<double>(u.prob), u.l1, u.r.newEvent ? 1 : 0, u.path);
        }
        std::fclose(f);
    }

    // ---- scoring against labels ----
    struct Seizure { const Label *label; uint32_t onset; long first_alert; unsigned alerts; };
    std::vector<Seizure> seizures;
    for (const auto &l : labels) {
        if (!is_seizure(l)) continue;
        uint32_t onset = l.start;
        for (const auto &m : labels)
            if (m.name == "clonic_start" && m.start >= l.start && m.start <= l.end) onset = m.start;
        seizures.push_back({&l, onset, -1, 0});
    }
    unsigned alerts = 0, false_alarms = 0, check_alerts = 0;
    std::string fa_where;
    for (const auto &u : updates) {
        if (!u.r.newEvent) continue;
        alerts++;
        bool inside = false;
        for (auto &z : seizures) {
            if (u.now >= z.label->start && u.now <= z.label->end) {
                inside = true;
                z.alerts++;
                if (z.first_alert < 0) z.first_alert = static_cast<long>(u.now);
            }
        }
        bool in_check = false;
        for (const auto &l : labels)
            if (is_check(l) && u.now >= l.start && u.now <= l.end + kCheckGraceMs) in_check = true;
        if (!inside && in_check) check_alerts++;
        if (!inside && !in_check) {
            false_alarms++;
            const Label *l = label_at(labels, u.now, false);
            if (!fa_where.empty()) fa_where += ";";
            fa_where += std::to_string(u.now) + ":" + (l ? l->name : std::string("unlabelled")) +
                        ":path" + std::to_string(u.path);
        }
    }
    double seconds = samples.empty() ? 0.0 : (samples.back().t_ms - samples.front().t_ms) / 1000.0;
    double seizure_s = 0.0;
    for (const auto &z : seizures) seizure_s += (z.label->end - z.label->start) / 1000.0;
    for (const auto &l : labels) if (is_check(l)) seizure_s += (l.end - l.start) / 1000.0;
    const double negative_h = (seconds - seizure_s) / 3600.0;

    // ---- the JSON summary ----
    std::printf("{\"level\":%u,\"file\":\"", level);
    json_escape_print(rec);
    std::printf("\",\"samples\":%zu,\"seconds\":%.1f,\"updates\":%zu,\"alerts\":%u,"
                "\"false_alarms\":%u,\"check_alerts\":%u,\"negative_hours\":%.4f,\"false_alarm_times\":\"",
                samples.size(), seconds, updates.size(), alerts, false_alarms, check_alerts, negative_h);
    json_escape_print(fa_where);
    std::printf("\",\"seizures\":[");
    for (size_t i = 0; i < seizures.size(); i++) {
        const auto &z = seizures[i];
        std::printf("%s{\"label\":\"", i ? "," : "");
        json_escape_print(z.label->name);
        if (z.first_alert >= 0)
            std::printf("\",\"detected\":true,\"latency_s\":%.2f,\"alerts\":%u}",
                        (static_cast<double>(z.first_alert) - z.onset) / 1000.0, z.alerts);
        else
            std::printf("\",\"detected\":false,\"latency_s\":null,\"alerts\":0}");
    }
    std::printf("]");

    // ---- comparison with the detector output stored in the recording ----
    if (compare) {
        // Each board line belongs to the run whose time is closest to the newest sample
        // row printed above it (rows are printed by a lower-priority thread, so a line can
        // appear a little before rows the detector already had).
        unsigned compared = 0, same_state = 0, score_within_5 = 0, same_event = 0, max_diff = 0;
        size_t j = 0;
        for (const auto &b : board) {
            if (b.samples_before == 0) continue;
            const uint32_t t = samples[b.samples_before - 1].t_ms;
            while (j + 1 < updates.size() &&
                   std::labs(static_cast<long>(updates[j + 1].now) - static_cast<long>(t)) <=
                   std::labs(static_cast<long>(updates[j].now) - static_cast<long>(t))) j++;
            if (j >= updates.size() || std::labs(static_cast<long>(updates[j].now) - static_cast<long>(t)) > 600) continue;
            const auto &r = updates[j].r;
            compared++;
            same_state += (b.state == synapsense::stateName(r.state));
            same_event += (b.newEvent == r.newEvent);
            const unsigned d = b.score > r.score ? b.score - r.score : r.score - b.score;
            score_within_5 += (d <= 5);
            if (d > max_diff) max_diff = d;
        }
        std::printf(",\"board_lines\":%zu,\"compared\":%u,\"same_state\":%u,\"same_event\":%u,"
                    "\"score_within_5\":%u,\"max_score_diff\":%u",
                    board.size(), compared, same_state, same_event, score_within_5, max_diff);
        if (!quiet && compared)
            std::fprintf(stderr, "board vs replay: %u lines compared, state %.1f%%, newEvent %.1f%%, "
                                 "score within 5: %.1f%%, max score diff %u\n",
                         compared, 100.0 * same_state / compared, 100.0 * same_event / compared,
                         100.0 * score_within_5 / compared, max_diff);
    }
    std::printf("}\n");
    return 0;
}
