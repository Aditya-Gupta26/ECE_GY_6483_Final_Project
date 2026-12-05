#include "motion_detector.h"
#include "imu_config.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

int main(int argc, char** argv) {
    assert(argc > 1);
    bool passed = true;
    for (int arg = 1; arg < argc; ++arg) {
        auto* file = std::fopen(argv[arg], "r");
        if (!file) return 2;
        std::vector<ImuSample> samples;
        char line[256];
        while (std::fgets(line, sizeof(line), file)) {
            ImuSample s{};
            unsigned timestamp;
            if (std::sscanf(line, "%u,%hd,%hd,%hd,%hd,%hd,%hd", &timestamp,
                            &s.acc[0], &s.acc[1], &s.acc[2],
                            &s.gyro[0], &s.gyro[1], &s.gyro[2]) == 7) {
                s.t_ms = timestamp;
                samples.push_back(s);
            }
        }
        std::fclose(file);
        synapsense::Detector detector;
        unsigned events = 0;
        unsigned peak = 0;
        auto previous = synapsense::State::Monitoring;
        bool valid = samples.size() >= imu::kWindowLen;
        for (size_t n = imu::kWindowLen; n <= samples.size(); n += imu::kOdrHz) {
            const auto result = detector.update(&samples[n - imu::kWindowLen],
                                                imu::kWindowLen, samples[n - 1].t_ms);
            valid &= result.valid && result.score <= 100 &&
                (result.newEvent == (result.state == synapsense::State::Alert &&
                                     previous != synapsense::State::Alert));
            events += result.newEvent;
            if (result.score > peak) peak = result.score;
            previous = result.state;
        }
        const unsigned expected = std::strstr(argv[arg], "synthetic_seizure") ? 1 : 0;
        const bool ok = valid && events == expected;
        passed &= ok;
        std::printf("%s: %s (%u events, peak %u)\n", argv[arg], ok ? "PASS" : "FAIL", events, peak);
    }
    return passed ? 0 : 1;
}
