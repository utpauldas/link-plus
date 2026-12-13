// Link+ for VirtualDJ - keeping a deck's beat on the session's beat without
// audible jumps.
// Copyright (C) 2026 Samz Paul. Licensed under the GNU GPL version 3.
//
// Live plays where Ableton Link's clock says, so it never has to correct
// itself. A VirtualDJ deck plays by itself; Link+ can only tell it a tempo and
// move it. So the deck is lined up ONCE (one jump, when it is out of step:
// switched on, started, moved by the DJ) and from then on it is held like two
// locked turntables: a small offset is taken out by playing a hair faster or
// slower, never by moving the song.
//
// "A hair" is meant: VirtualDJ shows each deck's tempo to a hundredth of a BPM,
// and the DJ reads it. In step, the deck is held by a few parts in a million,
// which the display does not show: the decks and Live read the same tempo.
// (Before, 2026-12-13: every offset from 3 ms on was pulled in within three
// seconds by 0.1 % and more. After each tempo change the decks showed 115.03
// and 115.14 and crept together: "it comes slowly, it should go together".)
// Only an offset that can be heard (kPullMs and more: after a pitch bend, a
// touch of the jog) is pulled in fast, and that shows in the tempo for a moment.
//
// Before (0.1, heard by a user 2026-12-13 as "skipping or jumping every
// beat"): every offset over 4 ms was answered with a jump of up to 40 ms,
// twice a second. The measurement itself wavered by about 4 ms and a jump
// lands a little off, so the deck was moved back and forth for ever.
#pragma once

#include <cmath>

namespace linkplus {

// A time offset on a circle of one beat: into -period/2 .. +period/2.
inline double WrapMs(double ms, double periodMs) {
    if (!(periodMs > 0)) return ms;
    ms = std::fmod(ms, periodMs);
    if (ms > periodMs / 2) ms -= periodMs;
    if (ms < -periodMs / 2) ms += periodMs;
    return ms;
}

// The mean of the beat offsets of several buffers. Half a beat behind is half
// a beat ahead, so they are averaged around the first one.
class PhaseAverager {
public:
    void Add(double errMs, double beatMs) {
        if (n_ == 0) ref_ = errMs;
        const double d = WrapMs(errMs - ref_, beatMs);
        sum_ += d;
        if (n_ == 0 || d < min_) min_ = d;
        if (n_ == 0 || d > max_) max_ = d;
        ++n_;
    }
    int Count() const { return n_; }
    double Mean(double beatMs) const { return n_ ? WrapMs(ref_ + sum_ / n_, beatMs) : 0.0; }
    double Spread() const { return n_ ? max_ - min_ : 0.0; }  // how much the single looks differ
    void Clear() { n_ = 0; sum_ = 0.0; min_ = max_ = ref_ = 0.0; }

private:
    int n_ = 0;
    double ref_ = 0.0, sum_ = 0.0, min_ = 0.0, max_ = 0.0;
};

// What to do with the deck now.
struct BeatStep {
    double bend = 0.0;        // play at the session's tempo x (1 + bend)
    double jumpMs = 0.0;      // not 0: move the deck by this much, once (+ is forward)
    bool noJumpsLeft = false; // out of step, but it was lined up too often lately: pulled in slowly
    bool held = false;        // in step (within kJumpMs) and held by the tempo: what the log's summary counts
    bool pulling = false;     // an offset is being pulled in fast: the tempo shown is off for a moment
    double drift = 0.0;       // how far the sound card's clock runs from the session's, as learnt so far
};

class BeatKeeper {
public:
    static constexpr double kJumpMs = 35.0;       // further off than this is out of step: lined up by one jump
    static constexpr double kSteadyMs = 5.0;      // looks this close to each other: the deck plays evenly at that offset
    static constexpr int kSteadyLooks = 3;        // so many looks in a row agree before the deck is moved
    static constexpr double kPullMs = 6.0;        // an offset from here on is pulled in fast...
    static constexpr double kStopMs = 2.0;        // ...until it is this small
    static constexpr double kPullSeconds = 3.0;   // ...over about this long
    static constexpr double kMaxBend = 0.01;      // never more than 1 % away from the session's tempo
    static constexpr double kBendStep = 0.0002;   // a pull moves the tempo in steps of 0.02 %
    // In step: held without it showing. Per ms of offset the tempo is 30 parts
    // in a million off (3 ms: 0.009 %, about 0.01 BPM), and what the two clocks
    // differ by is learnt and played against for good.
    static constexpr double kHoldPerMs = 0.00003;
    static constexpr double kDriftPerMsSecond = 2e-7;  // learnt over a few minutes
    static constexpr double kMaxDrift = 0.0003;   // sound cards are not further off than 300 parts in a million
    static constexpr double kHoldStep = 0.000005; // the hold moves the tempo in steps of 5 parts in a million
    // The hold stays inside what the caller says does not show (quietLo..
    // quietHi: the tempo VirtualDJ displays stays the session's, to the last
    // digit), also while a few ms left by a tempo change are taken out, which
    // then takes a minute or two and is not heard. It goes past that only for
    // a sound card so far off the clock that the deck keeps falling behind
    // (or running ahead) with the hold at its limit: kEdgeSeconds at the
    // limit, kQuietOutMs off and not getting better. Then the decks may show
    // tempos a hundredth apart, because they do play that far apart.
    static constexpr double kQuietInMs = 1.5;
    static constexpr double kQuietOutMs = 3.5;
    static constexpr double kEdgeSeconds = 15.0;
    // Switched on, started, a new song: the first line-up is by a jump from
    // kPullMs on (nothing to spoil yet, and no seconds of a tempo that is seen
    // to be off: 2026-12-13, 17 and 24 ms at the start were pulled in over 7 s).
    static constexpr double kFreshSeconds = 2.0;
    static constexpr double kSettleSeconds = 0.5; // after a jump: look anew first
    static constexpr int kJumpsAllowed = 3;       // jumps in kJumpWindowSeconds, then only pulling
    static constexpr double kJumpWindowSeconds = 20.0;

    // The deck was switched on, started or stood still: what was seen before no
    // longer counts. What the clocks differ by stays: that is the sound card's.
    void Reset() {
        haveLast_ = haveSmooth_ = pulling_ = false;
        quiet_ = true;
        edgeSeconds_ = 0.0;
        fresh_ = kFreshSeconds;
        steady_ = 0;
        settle_ = 0.0;
        hold_ = drift_;
    }

    // errMs: how far the deck's beat is behind (+) or ahead (-) of the
    // session's, the mean since the last step; beatMs: one deck beat;
    // dt: seconds since the last step; quietLo..quietHi: how far the tempo
    // may be bent without it showing (tempo_fit.h, ShownAs).
    BeatStep Step(double errMs, double beatMs, double dt, double quietLo = -1.0, double quietHi = 1.0) {
        BeatStep out;
        out.bend = hold_;  // while nothing else is decided: as held so far
        out.drift = drift_;
        clock_ += dt;
        while (jumps_ > 0 && clock_ - jumpAt_[0] > kJumpWindowSeconds) {
            for (int i = 1; i < jumps_; ++i) jumpAt_[i - 1] = jumpAt_[i];
            --jumps_;
        }
        if (settle_ > 0.0) {  // just moved: this look still holds sound from before
            settle_ -= dt;
            return out;
        }
        const bool sameAsLast = haveLast_ && std::fabs(WrapMs(errMs - last_, beatMs)) <= kSteadyMs;
        steady_ = sameAsLast ? steady_ + 1 : 0;
        last_ = errMs;
        haveLast_ = true;
        smooth_ = haveSmooth_ ? WrapMs(smooth_ + 0.4 * WrapMs(errMs - smooth_, beatMs), beatMs) : errMs;
        slow_ = haveSmooth_ ? WrapMs(slow_ + 0.05 * WrapMs(errMs - slow_, beatMs), beatMs) : errMs;
        haveSmooth_ = true;

        const bool fresh = fresh_ > 0.0;
        if (fresh) fresh_ -= dt;
        if (std::fabs(errMs) > (fresh ? kPullMs : kJumpMs)) {
            // Moving about (a hand on the record, a deck still getting up to
            // speed after a scratch or a pitch bend, a tempo on its way): wait.
            // A jump made too early landed wrong and had to be made again (2026-12-13).
            if (steady_ < kSteadyLooks - 1) return out;
            if (jumps_ < kJumpsAllowed) {
                out.jumpMs = errMs;
                jumpAt_[jumps_++] = clock_;
                Reset();
                fresh_ = 0.0;  // lined up: from here on only an offset of kJumpMs moves the song
                settle_ = kSettleSeconds;
                out.bend = hold_;
                return out;
            }
            if (std::fabs(errMs) > kJumpMs) out.noJumpsLeft = true;  // something keeps moving the deck: no more jumps, pull it in
        } else if (fresh && steady_ >= kSteadyLooks - 1) {
            fresh_ = 0.0;  // plays evenly and in step: nothing to line up
        }
        out.held = !out.noJumpsLeft;
        if (!pulling_ && std::fabs(smooth_) >= kPullMs) pulling_ = true;
        if (pulling_ && std::fabs(smooth_) <= kStopMs) {
            pulling_ = false;
            slow_ = smooth_;  // the hold goes on from where the pull left it
        }
        out.pulling = pulling_;
        if (pulling_) {
            double bend = smooth_ / 1000.0 / kPullSeconds;
            if (bend > kMaxBend) bend = kMaxBend;
            if (bend < -kMaxBend) bend = -kMaxBend;
            hold_ = drift_;
            edgeSeconds_ = 0.0;
            out.bend = std::round(bend / kBendStep) * kBendStep + drift_;
            return out;
        }
        if (!quiet_ && std::fabs(slow_) <= kQuietInMs) quiet_ = true;
        double want = kHoldPerMs * slow_ + drift_;
        bool atEdge = false;
        if (quiet_ && (want < quietLo || want > quietHi)) {
            want = want < quietLo ? quietLo : quietHi;
            atEdge = true;
        }
        if (atEdge) {
            if (edgeSeconds_ == 0.0) edgeFromMs_ = std::fabs(slow_);
            edgeSeconds_ += dt;
            if (edgeSeconds_ >= kEdgeSeconds && std::fabs(slow_) >= kQuietOutMs && std::fabs(slow_) >= edgeFromMs_)
                quiet_ = false;  // from the next step on
        } else {
            edgeSeconds_ = 0.0;
            // What the clocks differ by is learnt only while the hold is free
            // to follow it: at its limit the offset tells nothing about them.
            drift_ += kDriftPerMsSecond * slow_ * dt;
            if (drift_ > kMaxDrift) drift_ = kMaxDrift;
            if (drift_ < -kMaxDrift) drift_ = -kMaxDrift;
        }
        out.drift = drift_;
        if (std::fabs(want - hold_) >= kHoldStep) hold_ = std::round(want / kHoldStep) * kHoldStep;
        if (quiet_) hold_ = hold_ < quietLo ? quietLo : (hold_ > quietHi ? quietHi : hold_);
        out.bend = hold_;
        return out;
    }

private:
    double clock_ = 0.0;
    double jumpAt_[kJumpsAllowed] = {};
    int jumps_ = 0;
    double settle_ = 0.0;
    double last_ = 0.0, smooth_ = 0.0, slow_ = 0.0;
    double drift_ = 0.0, hold_ = 0.0;
    double edgeSeconds_ = 0.0, edgeFromMs_ = 0.0, fresh_ = kFreshSeconds;
    bool haveLast_ = false, haveSmooth_ = false, pulling_ = false, quiet_ = true;
    int steady_ = 0;
};

}  // namespace linkplus
