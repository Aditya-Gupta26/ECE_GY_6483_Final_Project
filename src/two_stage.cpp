// two_stage.cpp - see two_stage.h.
#include "two_stage.h"

namespace synapsense {

namespace {
unsigned bitsSet(uint32_t v, unsigned n)
{
    unsigned c = 0;
    for (unsigned i = 0; i < n && i < 32u; ++i) c += (v >> i) & 1u;
    return c;
}
}  // namespace

bool TwoStage::promptWindowOpen(uint32_t nowMs) const
{
    if (!prompted_ || cancelled_ || alerted_) return false;
    const uint32_t age = static_cast<uint32_t>(nowMs - promptSince_);
    if (age < cfg_.windowMs) return true;
    // closed, unless a gesture started in time is still under way (or just finished)
    return (underwayInWindow_ && (underway_ || gesturePending_)) && age < cfg_.windowMs + cfg_.graceMs;
}

void TwoStage::setGestureProgress(unsigned progress, uint32_t nowMs)
{
    underway_ = progress >= cfg_.graceProgress;
    if (!underway_) {
        underwayInWindow_ = false;   // stalled, expired or finished: the grace ends with it
    } else if (progress > lastProgress_ && prompted_ &&
               static_cast<uint32_t>(nowMs - promptSince_) < cfg_.windowMs) {
        underwayInWindow_ = true;    // it advanced in answer to the question
    }
    lastProgress_ = progress;
}

bool TwoStage::promptActive(uint32_t nowMs) const { return promptWindowOpen(nowMs); }

void TwoStage::onGesture(uint32_t nowMs)
{
    if (promptWindowOpen(nowMs)) {   // only a gesture made while the prompt shows
        gesturePending_ = true;
        gestureAt_ = nowMs;
    }
}

void TwoStage::startTestPrompt(uint32_t nowMs)
{
    endEpisode();
    inEpisode_ = true;
    prompted_ = true;
    promptSince_ = nowMs;
    test_ = true;
    holding_ = true;     // a test event waits for the end of the window, like an alert
    heldScore_ = 0;
}

void TwoStage::endEpisode()
{
    inEpisode_ = false;
    hitRun_ = 0;
    prompted_ = false;
    test_ = false;
    holding_ = false;
    heldScore_ = 0;
    alerted_ = false;
    cancelled_ = false;
    gesturePending_ = false;
    underwayInWindow_ = false;
    realertBits_ = 0;
    runsSinceCancel_ = 0;
}

StageOut TwoStage::onRun(const Result &r, bool hit, float probability, unsigned path, uint32_t nowMs)
{
    StageOut out;
    if (!inEpisode_ && r.state != State::Monitoring) inEpisode_ = true;
    hitRun_ = hit ? hitRun_ + 1u : 0u;
    const bool direct = r.newEvent && cfg_.modelAlertsDirect && path == 1u;
    const bool earlyPrompt = !cfg_.modelAlertsDirect && hitRun_ >= cfg_.promptAfterHits;

    // Stage 1: the prompt, once per episode: early (the roadmap's design) or when an alert
    // that asks first comes.
    if (inEpisode_ && !prompted_ && !alerted_ && !direct && (earlyPrompt || r.newEvent)) {
        prompted_ = true;
        promptSince_ = nowMs;
        out.prompt = true;
    }

    // The detector's alert: held while the wearer can still respond.
    if (r.newEvent) {
        test_ = false;   // a real alert during a test prompt is a real alert
        if (direct) {
            // the model's alert: at once, whatever was answered before
            holding_ = false;
            alerted_ = true;
            out.alert = true;
            out.score = r.score;
        } else if (cancelled_) {
            // the wearer responded: no alert (the re-alert rule below still watches)
        } else if (promptWindowOpen(nowMs)) {
            holding_ = true;
            heldScore_ = r.score;
        } else {
            holding_ = false;
            alerted_ = true;
            out.alert = true;
            out.score = r.score;
        }
    }

    // A gesture made while the prompt showed, accepted once the rhythmic movement stopped.
    if (gesturePending_) {
        if (static_cast<uint32_t>(nowMs - gestureAt_) > cfg_.gestureFreshMs) {
            gesturePending_ = false;
        } else if (r.valid && r.score < cfg_.quietScore && !alerted_) {
            gesturePending_ = false;
            cancelled_ = true;
            holding_ = false;
            out.cancelled = true;
            realertBits_ = 0;
            runsSinceCancel_ = 0;
        }
    }

    // The end of the window (and of any grace for a gesture under way) with no response: stage 2.
    if (holding_ && !gesturePending_ && !promptWindowOpen(nowMs) &&
        static_cast<uint32_t>(nowMs - promptSince_) >= cfg_.windowMs) {
        holding_ = false;
        alerted_ = true;
        out.alert = true;
        out.test = test_;
        out.score = heldScore_;
    }

    // After a cancel: alert anyway if the model keeps saying "seizure".
    if (cancelled_ && !alerted_) {
        const bool seizureLike = probability >= 0.0f ? probability >= cfg_.realertProbability
                                                     : r.score >= cfg_.realertScore;
        realertBits_ = (realertBits_ << 1) | (r.valid && seizureLike ? 1u : 0u);
        if (runsSinceCancel_ < 32u) ++runsSinceCancel_;
        if (runsSinceCancel_ >= cfg_.realertOf &&
            bitsSet(realertBits_, cfg_.realertOf) >= cfg_.realertNeed) {
            alerted_ = true;
            out.alert = true;
            out.afterCancel = true;
            out.score = r.score;
        }
    }

    // The episode ends when the detector is back to Monitoring and nothing waits.
    if (inEpisode_ && r.state == State::Monitoring && !holding_ && !gesturePending_) {
        endEpisode();
        out.episodeOver = true;
    }
    return out;
}

State TwoStage::reportedState(State detectorState) const
{
    if (!test_ && (holding_ || (cancelled_ && !alerted_))) return State::Candidate;
    return detectorState;
}

}  // namespace synapsense
