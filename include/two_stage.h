// two_stage.h - the two-stage alert (docs/ROADMAP.md L2-8; team decision 2026-12-07).
//
// Which alerts ask first (TwoStageConfig::modelAlertsDirect, team decision 2026-12-08): the
// model's alerts go to the phone at once; the safety net's (the rule-based backup) ask the
// wearer first, from the moment the net decides. (The roadmap's design, still available:
// every alert asks, the prompt starting after 3 detector runs in a row with a hit.)
// Stage 1: the watch's LED asks the wearer (blue, fast blink) for 15 s. The phone only logs
// it ("P,seq"), with no sound. A wearer who responds with the flip gesture (flip_gesture.h)
// cancels the alert ("C,seq", green LED); someone having a tonic-clonic seizure has lost
// consciousness and cannot.
// Stage 2, when nobody responds: the alert goes out (red LED, "E" to the phone, which also
// emails the family). Nothing ever waits for a button.
//
// With the roadmap's early prompt the window runs alongside the detector's own confirmation,
// so an alert goes out at max(the detector's alert, prompt + window); with the team's choice
// a safety-net alert goes out 15 s after the net decides, if nobody answers. Rules, and why:
//   - (the roadmap's design) the early prompt needs 3 hits in a row, not just the Candidate
//     state: Level 2's Candidate lasts 5 runs after a single hit, so "Candidate for 3 s"
//     (the roadmap's words, written for Level 1, whose Candidate meant 3 s above the
//     threshold) would prompt on one stray
//     second. Every Level 2 alert contains 3 hits in a row (8 of 10, or 16 of 20, cannot be
//     split into runs of 2), so no alert can come without a prompt before it; if it ever
//     did, the prompt starts with the alert;
//   - a gesture counts only if it was made while the prompt was showing, and only if the
//     detector's score is below 35 at the first run after it (within 2 s): the rhythmic
//     movement has stopped. A convulsing arm cannot make the gesture anyway (it needs still
//     holds), so this is a second guard;
//   - a gesture already under way when the window closes (two turns into still holds, at
//     least one of them made while the window was open) may finish within 10 s more; the
//     alert waits. An unresponsive person cannot make two deliberate turns, so their alert
//     is not delayed; a half-made gesture from before the question does not count (it did,
//     on the board on 2026-12-08, and delayed an unanswered alert by 10 s). (On the wrist,
//     2026-12-08, a slow flip sequence started 7 s into the window and finished 1 s after
//     it closed);
//   - stillness is never a response (after a seizure the person lies still);
//   - after a cancel, if the model still says "seizure" in 18 of 20 runs (90%), the alert
//     goes out anyway, without a new prompt: a focal-to-bilateral seizure can start while
//     the person is aware, be cancelled, then spread. (The roadmap wrote "score >= 70"
//     before the Level 2 model existed; vigorous brushing reaches a Level 1 score of 70, so
//     after a cancel during brushing that rule would re-alert the very activity the wearer
//     just cancelled. The model is what recognises clonic jerking. Without a model, Level 1,
//     the score >= 70 rule is used.)
//
// Pure C++14, no Mbed: the firmware's glue (src/main_xiao.cpp) and the host tests use it.
#pragma once
#include <stdint.h>

#include "motion_detector.h"

namespace synapsense {

struct TwoStageConfig {
    unsigned promptAfterHits = 3;     // this many detector runs in a row with a hit show the prompt
    uint32_t windowMs = 15000;        // the response window (roadmap: 5-30 s, default 15 s)
    uint32_t graceMs = 10000;         // more time for a gesture under way when the window closes
    unsigned graceProgress = 3;       // ...under way: this many holds (two turns) counted
    unsigned quietScore = 35;         // a gesture counts only while the score is below this
    uint32_t gestureFreshMs = 2000;   // ...judged at a detector run at most this long after it
    unsigned realertOf = 20;          // after a cancel: alert anyway when the model says
    unsigned realertNeed = 18;        //   "seizure" in 18 of the last 20 runs
    float realertProbability = 0.5f;  // "seizure": the model's probability at least this (its hit level)
    unsigned realertScore = 70;       // the same without a model: score >= 70
    // true (team decision 2026-12-08): the model's alerts (path 1) go out at once and cannot
    // be cancelled; only the safety net's alerts (paths 2-4, and every Level 1 alert) ask
    // first, with the prompt starting when the safety net decides. false (the roadmap's
    // design): a prompt after 3 hits in a row, and every alert waits for its window.
    bool modelAlertsDirect = true;
};

struct StageOut {
    bool prompt = false;       // stage 1 starts now: blue LED, "P,seq"
    bool cancelled = false;    // the wearer responded: no alert; "C,seq", green LED
    bool alert = false;        // stage 2 now: red LED, "E" (or "T" for a test prompt)
    bool test = false;         // ...the alert closes a test prompt (send "T", not "E")
    bool afterCancel = false;  // ...the alert comes after a cancel (the re-alert rule)
    bool episodeOver = false;  // the episode ended: the next one gets a new prompt
    unsigned score = 0;        // the alert's score
};

class TwoStage {
public:
    explicit TwoStage(const TwoStageConfig &config = TwoStageConfig()) : cfg_(config) {}

    // Every detector run, valid or not. hit: this run was a model or safety-net hit.
    // probability < 0: the detector has no model. path: the detector's alertPath()
    // (1 = the model), 0 if unknown.
    StageOut onRun(const Result &r, bool hit, float probability, unsigned path, uint32_t nowMs);
    // The flip gesture was completed at nowMs; judged at the next run.
    void onGesture(uint32_t nowMs);
    // How far a gesture has got now (flip_gesture_progress()). Call it often (every loop
    // pass); it matters only around the window's end.
    void setGestureProgress(unsigned progress, uint32_t nowMs);
    // A test prompt (serial command "P"): stage 1 as for a real episode; with no response
    // the window ends in a test event "T" instead of an alert.
    void startTestPrompt(uint32_t nowMs);

    bool promptActive(uint32_t nowMs) const;   // the blue LED is on and the gesture counts
    bool holding() const { return holding_; }  // an alert waits for the end of the window
    bool cancelled() const { return cancelled_; }
    // What the phone should see: Candidate ("checking movement") while an alert is held or
    // after a cancel, never "Alert" before stage 2.
    State reportedState(State detectorState) const;

private:
    void endEpisode();
    bool promptWindowOpen(uint32_t nowMs) const;

    TwoStageConfig cfg_;
    bool inEpisode_ = false;
    unsigned hitRun_ = 0;           // detector runs in a row with a hit
    bool prompted_ = false;
    uint32_t promptSince_ = 0;
    bool test_ = false;
    bool holding_ = false;
    unsigned heldScore_ = 0;
    bool alerted_ = false;          // stage 2 happened in this episode
    bool cancelled_ = false;
    bool gesturePending_ = false;
    uint32_t gestureAt_ = 0;
    bool underway_ = false;         // a gesture is under way now (graceProgress or more)
    bool underwayInWindow_ = false; // ...and it advanced while the window was open
    unsigned lastProgress_ = 0;
    uint32_t realertBits_ = 0;      // after a cancel: one bit per run, newest lowest
    unsigned runsSinceCancel_ = 0;
};

}  // namespace synapsense
