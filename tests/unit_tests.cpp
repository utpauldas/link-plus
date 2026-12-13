// Link+ for VirtualDJ - unit tests: the tempo maths, and the built plugin
// (Link+.dll next to this program): its name, what it says about itself, and
// that it needs no DLL of the compiler's. The plugin is loaded but never
// started, so no Ableton Link session is joined and nothing goes on the network.
// Copyright (C) 2026 Samz Paul. Licensed under the GNU GPL version 3.
#include <windows.h>

#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "beat_keeper.h"
#include "plugin_info.h"
#include "tempo_fit.h"

static int g_failed = 0, g_passed = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (cond) {                                                     \
            ++g_passed;                                                 \
        } else {                                                        \
            ++g_failed;                                                 \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
        }                                                               \
    } while (0)

namespace {

// The names of the DLLs a loaded module imports, in lower case.
std::vector<std::string> Imports(HMODULE m) {
    std::vector<std::string> names;
    auto* base = reinterpret_cast<const unsigned char*>(m);
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return names;
    for (auto* d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name; ++d) {
        std::string n = reinterpret_cast<const char*>(base + d->Name);
        for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        names.push_back(n);
    }
    return names;
}

}  // namespace

// A deck in a session, for trying a way of keeping its beat: the deck's true
// offset (ms behind), a clock that runs a little apart (drift), a measure that
// wavers (noise), and jumps that land a little off (as VirtualDJ's do).
struct DeckModel {
    double offsetMs;         // the deck is this far behind the session
    double driftMsPerSecond; // sound card against the clock
    double noiseMs;          // each look is off by up to this much
    double jumpGain;         // a jump of x moves the deck by x * this
    unsigned seed = 12345;
    double Noise() {  // -noiseMs .. +noiseMs, the same every run
        seed = seed * 1664525u + 1013904223u;
        return (static_cast<double>(seed >> 8) / 8388608.0 - 1.0) * noiseMs;
    }
};

struct RunResult {
    int jumps = 0;          // times the song was moved
    int jumpsAfterStart = 0; // ...after the first 5 seconds
    double worstLateMs = 0; // largest true offset after the first 30 seconds
    double maxBend = 0;
    double maxBendHeld = 0; // furthest the tempo was from the session's after the first 30 seconds
    double pulledSeconds = 0; // ...and how long an offset was pulled in fast in that time
    int tempoChanges = 0;   // times a new tempo was sent
};

// The way of 0.1: twice a second, an offset over 4 ms is answered by a jump of at most 40 ms.
RunResult RunOldRule(DeckModel deck, double seconds) {
    RunResult r;
    const double beatMs = 500.0;
    for (double t = 0.0; t < seconds; t += 0.5) {
        deck.offsetMs += deck.driftMsPerSecond * 0.5;
        const double seen = linkplus::WrapMs(deck.offsetMs + deck.Noise(), beatMs);
        if (std::fabs(seen) > 4.0) {
            const double step = seen > 40.0 ? 40.0 : (seen < -40.0 ? -40.0 : seen);
            deck.offsetMs -= step * deck.jumpGain;
            ++r.jumps;
            if (t > 5.0) ++r.jumpsAfterStart;
        }
        if (t > 30.0 && std::fabs(deck.offsetMs) > r.worstLateMs) r.worstLateMs = std::fabs(deck.offsetMs);
    }
    return r;
}

// The beat keeper, 8 steps a second, each look the mean of several buffers.
RunResult RunKeeper(DeckModel deck, double seconds, double kickAtSeconds = -1.0, double kickMs = 0.0,
                    double quiet = 1.0) {
    RunResult r;
    linkplus::BeatKeeper keeper;
    const double beatMs = 500.0, dt = 0.125;
    double bend = 0.0, lastBend = 0.0;
    bool kicked = false;
    for (double t = 0.0; t < seconds; t += dt) {
        if (!kicked && kickAtSeconds >= 0.0 && t >= kickAtSeconds) {  // the DJ moves the record
            deck.offsetMs += kickMs;
            kicked = true;
        }
        deck.offsetMs += (deck.driftMsPerSecond - bend * 1000.0) * dt;  // a bent tempo catches up
        const double seen = linkplus::WrapMs(deck.offsetMs + deck.Noise(), beatMs);
        const linkplus::BeatStep step = keeper.Step(seen, beatMs, dt, -quiet, quiet);
        if (step.jumpMs != 0.0) {
            deck.offsetMs -= step.jumpMs * deck.jumpGain;
            ++r.jumps;
            if (t > 5.0) ++r.jumpsAfterStart;
        }
        bend = step.bend;
        if (bend != lastBend) ++r.tempoChanges;
        lastBend = bend;
        if (std::fabs(bend) > r.maxBend) r.maxBend = std::fabs(bend);
        if (t > 30.0 && (kickAtSeconds < 0.0 || t < kickAtSeconds || t > kickAtSeconds + 30.0)) {
            if (std::fabs(deck.offsetMs) > r.worstLateMs) r.worstLateMs = std::fabs(deck.offsetMs);
            if (std::fabs(bend) > r.maxBendHeld) r.maxBendHeld = std::fabs(bend);
            if (step.pulling) r.pulledSeconds += dt;
        }
    }
    return r;
}

int main() {
    // Which tempo a deck plays at. A tempo nothing like the song's (a 999
    // session, seen in testing 2026-12-10) must leave the deck alone.
    using linkplus::FitFactor;
    CHECK(FitFactor(125, 118) == 1.0);
    CHECK(FitFactor(170, 85) == 0.5);
    CHECK(FitFactor(85, 170) == 2.0);
    CHECK(FitFactor(999, 118) == 0.0);
    CHECK(FitFactor(20, 118) == 0.0);
    CHECK(FitFactor(0, 118) == 0.0 && FitFactor(125, 0) == 0.0);
    CHECK(FitFactor(160, 118) == 1.0);  // 1.36 x: pitched, not halved
    auto nearly = [](double a, double b) { return a > b - 1e-9 && a < b + 1e-9; };
    CHECK(nearly(linkplus::DeckPhase(5.25, 1.0), 0.25));
    CHECK(nearly(linkplus::DeckPhase(5.0, 0.5), 0.5));  // half tempo: one deck beat per two Ableton Link beats
    CHECK(nearly(linkplus::DeckPhase(5.25, 2.0), 0.5));
    CHECK(nearly(linkplus::PhaseError(0.1, 12.9), 0.2));   // deck behind across the beat line
    CHECK(nearly(linkplus::PhaseError(0.9, 12.1), -0.2));  // deck ahead
    CHECK(nearly(linkplus::PhaseError(0.5, 3.25), 0.25));

    // A deck that does not move when told (an empty deck, or a tempo past its
    // pitch range) is asked again only once a second, not 8 times (2026-12-11:
    // an empty deck 2 wrote 129 log lines in 17 seconds).
    using linkplus::ShouldSendTempo;
    CHECK(ShouldSendTempo(120, 125, 0, 0));         // a new tempo goes at once
    CHECK(ShouldSendTempo(120, 125, 120, 0));
    CHECK(!ShouldSendTempo(120, 125, 125, 0.125));  // the deck did not move: not again yet
    CHECK(!ShouldSendTempo(120, 125, 125, 0.2));
    CHECK(ShouldSendTempo(120, 125, 125, 0.25));    // a quarter of a second later, asked again
    CHECK(ShouldSendTempo(124.209, 124.20, 124.20, 0.3));  // a fader still held put it back beside the round tempo
    CHECK(ShouldSendTempo(125, 128, 125, 0.125));   // the session moved on: at once
    CHECK(!ShouldSendTempo(125.0001, 125, 120, 5)); // already there
    CHECK(ShouldSendTempo(125.0, 125.0025, 125.0, 0.125));   // the beat is held by steps this small: they must go
    CHECK(!ShouldSendTempo(125.003, 125.0, 125.0, 0.5));     // the same tempo asked, the deck a hair off: leave it
    CHECK(!ShouldSendTempo(0, 125, 0, 5));          // the deck tells no tempo
    CHECK(!ShouldSendTempo(120, 0, 0, 5));

    // The session starts at the first deck's own tempo, or 120 when it has none.
    using linkplus::FirstSessionTempo;
    CHECK(FirstSessionTempo(118.0) == 118.0);
    CHECK(FirstSessionTempo(0.0) == 120.0);    // an empty deck
    CHECK(FirstSessionTempo(1500.0) == 120.0); // more than Ableton Link takes
    CHECK(FirstSessionTempo(20.0) == 20.0 && FirstSessionTempo(999.0) == 999.0);
    // A tempo Link+ gives the session is a round one, so that every deck and Live show the same number.
    CHECK(nearly(FirstSessionTempo(117.999), 118.0) && nearly(linkplus::RoundTempo(117.8049), 117.80));
    CHECK(nearly(linkplus::RoundTempo(117.811), 117.82) && nearly(linkplus::RoundTempo(180.37) / 2.0, 90.19));
    {
        double lo = 0.0, hi = 0.0;
        CHECK(linkplus::ShownAs(117.80, lo, hi));  // 117.7955 .. 117.8045 are all shown as 117.80
        CHECK(std::round(117.80 * (1.0 + lo) * 100.0) == 11780.0 && std::round(117.80 * (1.0 + hi) * 100.0) == 11780.0);
        CHECK(lo < -0.00003 && hi > 0.00003);
        CHECK(!linkplus::ShownAs(117.8049, lo, hi) && lo == -1.0 && hi == 1.0);  // on the edge: no room, no limit
        // In step, the hold stays inside it, however the offset pushes.
        linkplus::BeatKeeper k;
        linkplus::ShownAs(117.80, lo, hi);
        bool inside = true;
        for (int i = 0; i < 400; ++i) {
            const linkplus::BeatStep s = k.Step(i < 200 ? 3.0 : -3.0, 509.0, 0.125, lo, hi);
            if (s.bend < lo || s.bend > hi || s.pulling) inside = false;
        }
        CHECK(inside);
    }

    // ---- The tempo can be changed from VirtualDJ too (Ableton Link has no master) ----
    {
        linkplus::TempoWatch w;
        CHECK(!w.MovedByHand(118.0));     // nothing asked yet: whatever the deck plays is nobody's wish
        w.Sent(122.0);
        CHECK(!w.MovedByHand(118.0));     // still on its way to what Link+ asked
        CHECK(!w.MovedByHand(121.2));
        CHECK(!w.MovedByHand(122.001));   // arrived
        CHECK(!w.MovedByHand(122.012));   // a rounding away: not a hand
        CHECK(w.MovedByHand(123.5));      // the DJ moved the pitch: the session is to follow
        w.Adopt(123.5);
        CHECK(!w.MovedByHand(123.5) && w.MovedByHand(124.2));  // and again, while the fader moves
        w.Adopt(124.2);
        w.Sent(126.0);                    // Live changed the tempo: the deck is asked for it
        CHECK(!w.MovedByHand(124.2));     // ...and its old tempo is not taken for a move by hand
        CHECK(!w.MovedByHand(126.0) && w.MovedByHand(125.0));
        w.Forget();                       // a new song
        CHECK(!w.MovedByHand(120.0));
        // The deck's tempo is bent a little (to pull the beat in) and in that moment the DJ moves
        // the pitch fader. VirtualDJ sets a tempo at once, which the read-back tells (Echo): so the
        // fader is the DJ's hand at the very next look. Without the read-back the deck counted as
        // "on its way", the session did not follow and the deck was put back (2026-12-13).
        linkplus::TempoWatch b;
        b.Sent(120.0, 118.0);
        b.Echo(120.0);                    // set at once
        CHECK(!b.MovedByHand(120.0));
        b.Sent(120.024, 120.0);           // a bend
        b.Echo(120.024);
        CHECK(b.MovedByHand(121.0));      // the fader, before another look came
        // A deck that sets the tempo only later is on its way until it is seen there.
        linkplus::TempoWatch late;
        late.Sent(125.0, 120.0);
        late.Echo(120.0);
        CHECK(!late.MovedByHand(120.0) && !late.MovedByHand(123.0) && !late.MovedByHand(125.0) && late.MovedByHand(126.0));
        // A deck that cannot play what was asked (past its pitch range) stops somewhere else: that is
        // not the DJ's hand, and the session must not be dragged to it; a move from there is.
        linkplus::TempoWatch stuck;
        stuck.Sent(150.0, 120.0);
        stuck.Echo(129.6);
        CHECK(!stuck.MovedByHand(129.6) && stuck.MovedByHand(131.0));
        stuck.Sent(150.0, 129.6);         // asked again a second later: it does not move
        stuck.Echo(129.6);
        CHECK(!stuck.MovedByHand(129.6));
        // A new song is told by its file or by its own tempo; the pitch alone is not a new song.
        CHECK(linkplus::SongChanged(1, 2, 120.0, 120.0));    // another file, the same tempo (pitch reset on load)
        CHECK(linkplus::SongChanged(7, 7, 124.0, 120.0));    // the same file, its beat grid changed
        CHECK(!linkplus::SongChanged(7, 7, 120.004, 120.0)); // the same song, pitch moved
    }

    // ---- The beat is held without moving the song (beat_keeper.h) ----
    // A user heard 0.1 "skipping or jumping every beat" (2026-12-13): it moved
    // the song for every offset over 4 ms, twice a second, for ever.
    using linkplus::BeatKeeper;
    using linkplus::BeatStep;
    using linkplus::WrapMs;
    CHECK(nearly(WrapMs(260.0, 500.0), -240.0) && nearly(WrapMs(-260.0, 500.0), 240.0) && nearly(WrapMs(30.0, 500.0), 30.0));
    {
        // Offsets either side of half a beat average to half a beat, not to nothing.
        linkplus::PhaseAverager a;
        a.Add(248.0, 500.0);
        a.Add(-248.0, 500.0);  // = 252
        CHECK(a.Count() == 2 && nearly(std::fabs(a.Mean(500.0)), 250.0) && nearly(a.Spread(), 4.0));
        a.Clear();
        a.Add(3.0, 500.0);
        a.Add(5.0, 500.0);
        CHECK(nearly(a.Mean(500.0), 4.0) && nearly(a.Spread(), 2.0));
    }
    {
        // In step, or off by less than can be heard: the song is not moved, nothing is pulled, and the
        // tempo stays where VirtualDJ's display shows the session's (0.02 % is 0.02 BPM at 125).
        BeatKeeper k;
        bool quiet = true;
        for (int i = 0; i < 80; ++i) {
            const BeatStep s = k.Step(i % 2 ? 2.5 : -2.5, 500.0, 0.125);
            if (s.jumpMs != 0.0 || s.pulling || std::fabs(s.bend) > 0.0002) quiet = false;
        }
        CHECK(quiet);
    }
    {
        // 3 ms behind, as after a tempo change that came a moment late. Before (2026-12-13) that was
        // pulled in by 0.1 % and the decks showed 115.03 and 115.14 for seconds. Now: by 0.01 %.
        BeatKeeper k;
        double most = 0.0;
        bool pulled = false;
        for (int i = 0; i < 80; ++i) {
            const BeatStep s = k.Step(3.0, 500.0, 0.125);
            if (std::fabs(s.bend) > most) most = std::fabs(s.bend);
            if (s.pulling || s.jumpMs != 0.0) pulled = true;
        }
        CHECK(!pulled && most > 0.0 && most <= 0.00012);
    }
    {
        // Once lined up, a small offset is never answered by moving the song: the tempo is bent a
        // little, the right way.
        BeatKeeper k;
        BeatStep s{};
        for (int i = 0; i < 4; ++i) k.Step(0.5, 500.0, 0.125);  // plays in step
        for (int i = 0; i < 8; ++i) {
            s = k.Step(12.0, 500.0, 0.125);
            CHECK(s.jumpMs == 0.0);
        }
        CHECK(s.pulling && s.bend > 0.0 && s.bend <= 0.0041);  // behind: a little faster (12 ms over 3 s = 0.4 %)
        CHECK(s.held);  // this is what the log's summary counts
        for (int i = 0; i < 8; ++i) s = k.Step(-12.0, 500.0, 0.125);
        CHECK(s.jumpMs == 0.0 && s.pulling && s.bend < 0.0);  // ahead: a little slower
        for (int i = 0; i < 40; ++i) s = k.Step(0.2, 500.0, 0.125);
        CHECK(!s.pulling && std::fabs(s.bend) < 0.00005);  // in step again: the session's own tempo
    }
    {
        // Out of step (just switched on): seen three times at the same place, then lined up by ONE jump of it all.
        BeatKeeper k;
        BeatStep s = k.Step(236.0, 500.0, 0.125);
        CHECK(s.jumpMs == 0.0);  // one look is not enough
        s = k.Step(236.3, 500.0, 0.125);
        CHECK(s.jumpMs == 0.0);  // nor two
        s = k.Step(236.4, 500.0, 0.125);
        CHECK(nearly(s.jumpMs, 236.4) && !s.held);  // not 40 ms six times
        // Right after it, nothing more: the looks still hold sound from before.
        s = k.Step(236.0, 500.0, 0.125);
        CHECK(s.jumpMs == 0.0 && s.bend == 0.0);
    }
    {
        // A deck getting up to speed after a scratch or a pitch bend: the offset still moves by 7 ms
        // a look. It is not moved yet (2026-12-13: moved too early, it landed wrong and was moved again)...
        BeatKeeper k2;
        int early = 0;
        for (int i = 0; i < 12; ++i)
            if (k2.Step(-166.0 - 7.0 * i, 484.0, 0.125).jumpMs != 0.0) ++early;
        CHECK(early == 0);
        // ...and once it plays evenly, it is moved once, by where it then is.
        BeatStep s2{};
        for (int i = 0; i < 3 && s2.jumpMs == 0.0; ++i) s2 = k2.Step(-239.0, 484.0, 0.125);
        CHECK(nearly(s2.jumpMs, -239.0));
    }
    {
        // A hand on the record: the offset is all over the place. The song is not moved while it is.
        BeatKeeper k;
        int jumps = 0;
        const double wild[] = {180, -90, 40, 220, -200, 120, -60, 240, -140, 70};
        for (double e : wild)
            if (k.Step(e, 500.0, 0.125).jumpMs != 0.0) ++jumps;
        CHECK(jumps == 0);
    }
    {
        // Something else keeps moving the deck: after 3 jumps in 20 s it is no longer moved, only pulled (1 % at most).
        BeatKeeper k;
        int jumps = 0;
        bool said = false;
        double maxBend = 0.0;
        for (int i = 0; i < 8 * 15; ++i) {
            const BeatStep s = k.Step(120.0, 500.0, 0.125);  // it never gets better
            if (s.jumpMs != 0.0) ++jumps;
            if (s.noJumpsLeft) said = true;
            if (std::fabs(s.bend) > maxBend) maxBend = std::fabs(s.bend);
        }
        CHECK(jumps == BeatKeeper::kJumpsAllowed && said && nearly(maxBend, BeatKeeper::kMaxBend));
    }
    {
        // VirtualDJ's nudge counts ms of the song, not of the time it plays in. At half tempo a 118
        // song plays at 90: 285.2 ms as heard are 217.5 ms of song (2026-12-13: sent as 285 it went
        // 89 ms too far, and the deck was lined up again, and again).
        using linkplus::NudgeForJump;
        CHECK(std::fabs(NudgeForJump(-285.2, 90.0, 118.0) - -217.5) < 0.05);
        CHECK(nearly(NudgeForJump(141.0, 120.0, 120.0), 141.0));  // at the song's own tempo: as it is
        CHECK(NudgeForJump(50.0, 0.0, 118.0) == 50.0 && NudgeForJump(50.0, 90.0, 0.0) == 50.0);  // a tempo not known
        // On the model deck: sent as heard, each jump moves the deck 31 % too far and one is not enough...
        const double tooFar = 118.0 / 90.0;
        CHECK(RunKeeper(DeckModel{-285.0, 0.05, 1.0, tooFar}, 60.0).jumps > 1);
        // ...sent in the song's ms it lands where it should, once. Double tempo (118 at 160) the same.
        CHECK(RunKeeper(DeckModel{-285.0, 0.05, 1.0, tooFar * NudgeForJump(1.0, 90.0, 118.0)}, 60.0).jumps == 1);
        CHECK(RunKeeper(DeckModel{250.0, 0.05, 1.0, 118.0 / 160.0}, 60.0).jumps > 1);
        CHECK(RunKeeper(DeckModel{250.0, 0.05, 1.0, 118.0 / 160.0 * NudgeForJump(1.0, 160.0, 118.0)}, 60.0).jumps == 1);
    }
    {
        // Just switched on or started, 17 ms off (2026-12-13: pulled in over 7 seconds, the tempo
        // shown 0.8 % off meanwhile): lined up by one jump, as a deck far out of step is.
        BeatKeeper k;
        BeatStep s{};
        int jumps = 0;
        for (int i = 0; i < 24; ++i) {
            s = k.Step(jumps ? 0.4 : 17.0, 500.0, 0.125);
            if (s.jumpMs != 0.0) {
                ++jumps;
                CHECK(nearly(s.jumpMs, 17.0));
            }
            CHECK(!s.pulling);
        }
        CHECK(jumps == 1);
        // The same 17 ms later in the song (a touch of the jog) do not move it: pulled in by the tempo.
        for (int i = 0; i < 8; ++i) s = k.Step(17.0, 500.0, 0.125);
        CHECK(s.jumpMs == 0.0 && s.pulling);
    }
    {
        // A few ms left by a tempo change are taken out inside what the display shows (a minute or
        // two, not heard), and the hold does not take that for the clocks being apart.
        BeatKeeper k;
        double off = 4.5, most = 0.0, drift = 0.0;
        bool pulled = false;
        for (int i = 0; i < 8 * 240; ++i) {
            const BeatStep s = k.Step(off, 500.0, 0.125, -0.0000375, 0.0000375);
            off -= s.bend * 1000.0 * 0.125;
            if (std::fabs(s.bend) > most) most = std::fabs(s.bend);
            if (s.pulling || s.jumpMs != 0.0) pulled = true;
            drift = s.drift;
        }
        CHECK(!pulled && most <= 0.0000375 + 1e-12 && std::fabs(off) < 1.0 && std::fabs(drift) < 0.00001);
    }
    {
        // A whole set, tried on a model of a deck. The way of 0.1 moves the song again and again...
        const RunResult old = RunOldRule(DeckModel{200.0, 0.05, 4.5, 1.1}, 120.0);
        CHECK(old.jumpsAfterStart > 20);
        // ...the beat keeper lines it up once and then never moves it: the same deck for 10 minutes.
        const RunResult now = RunKeeper(DeckModel{200.0, 0.05, 1.0, 1.1}, 600.0);
        CHECK(now.jumps == 1 && now.jumpsAfterStart == 0);
        CHECK(now.worstLateMs < 6.0 && now.maxBend <= BeatKeeper::kMaxBend + BeatKeeper::kMaxDrift + 1e-9);
        // ...and holds it without the tempo showing it: after the start nothing is pulled in fast,
        // and the deck's tempo is never more than 0.015 % from the session's (0.02 BPM at 125).
        CHECK(now.pulledSeconds == 0.0 && now.maxBendHeld <= 0.00015);
        // A measure that wavers as badly as 0.1's (+-4.5 ms): still no jump, still in step.
        const RunResult rough = RunKeeper(DeckModel{200.0, 0.05, 4.5, 1.1}, 600.0);
        CHECK(rough.jumps == 1 && rough.jumpsAfterStart == 0 && rough.worstLateMs < 9.0);
        // Clocks far apart (200 parts in a million) and jumps that land 25 % off: the same.
        const RunResult apart = RunKeeper(DeckModel{-180.0, -0.2, 1.0, 1.25}, 600.0);
        CHECK(apart.jumpsAfterStart == 0 && apart.worstLateMs < 6.0);
        // The DJ moves the record by 150 ms after 5 minutes: lined up once more, then held again.
        const RunResult kicked = RunKeeper(DeckModel{10.0, 0.05, 1.0, 1.1}, 600.0, 300.0, 150.0);
        CHECK(kicked.jumps == 2 && kicked.worstLateMs < 6.0);  // at the start (10 ms) and after the kick
        // What the DJ sees. VirtualDJ shows a tempo to a hundredth of a BPM: at 120 a deck may be 37
        // parts in a million off and still show 120.00. A deck whose sound card is 30 off the clock
        // is held inside that for the whole set, 2 ms from the beat at most: both decks and Live
        // show the same number (2026-12-13: they showed 117.80 and 117.81).
        const RunResult shown = RunKeeper(DeckModel{200.0, 0.03, 1.0, 1.0}, 600.0, -1.0, 0.0, 0.0000375);
        CHECK(shown.jumps == 1 && shown.maxBendHeld <= 0.0000375 + 1e-12 && shown.worstLateMs < 2.5);
        // A sound card 120 off cannot be held inside it: it is let out from 3.5 ms on, and still held.
        const RunResult farOff = RunKeeper(DeckModel{200.0, 0.12, 1.0, 1.0}, 600.0, -1.0, 0.0, 0.0000375);
        CHECK(farOff.jumps == 1 && farOff.worstLateMs < 6.0 && farOff.maxBendHeld > 0.0000375);
        std::printf("  shown tempo: 30 ppm card: worst %.1f ms, off %.4f %%, %d changes; 120 ppm card: worst %.1f ms, off %.4f %%, pulled %.0f s\n",
                    shown.worstLateMs, 100.0 * shown.maxBendHeld, shown.tempoChanges, farOff.worstLateMs, 100.0 * farOff.maxBendHeld, farOff.pulledSeconds);
        // And it does not flood VirtualDJ with tempo changes: far under one a second, and even with
        // a measure as rough as 0.1's (the hold now moves in steps of 5 parts in a million) under 3.
        CHECK(now.tempoChanges < 600 && shown.tempoChanges < 600 && rough.tempoChanges < 1800);
        std::printf("  beat keeper on a model deck, 10 min: %d jump, worst %.1f ms, tempo off by %.4f %% at most, %d tempo changes\n"
                    "    rough measure: worst %.1f ms, off %.4f %%, %d changes, pulled %.0f s; clocks 200 ppm apart: worst %.1f ms, off %.4f %%, pulled %.0f s; "
                    "kicked: worst %.1f ms, off %.4f %%; 0.1's way: %d jumps in 2 min\n",
                    now.jumps, now.worstLateMs, 100.0 * now.maxBendHeld, now.tempoChanges, rough.worstLateMs,
                    100.0 * rough.maxBendHeld, rough.tempoChanges, rough.pulledSeconds, apart.worstLateMs,
                    100.0 * apart.maxBendHeld, apart.pulledSeconds, kicked.worstLateMs, 100.0 * kicked.maxBendHeld, old.jumps);
    }

    // VirtualDJ lists a plugin by its FILE name ("LinkPlus.dll" showed as
    // "LinkPlus" and was not found, 2026-12-11): the file is the plugin's name.
    CHECK(std::filesystem::path(linkplus::kFileName).stem().string() == linkplus::kName);
    // Ableton asked that Ableton Link is always called by its full name.
    CHECK(std::strncmp(linkplus::kDescription, "For use with Ableton Link", 25) == 0);

    // What the plugin logs goes to a folder of the tests' own, not the user's %TEMP%.
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    const std::filesystem::path testTemp = std::filesystem::path(tmp) / (L"linkplus-tests-" + std::to_wstring(GetCurrentProcessId()));
    {
        // The plugin keeps its log open until the program ends, so each run
        // clears the folders earlier runs left.
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator(tmp, ec))
            if (e.is_directory(ec) && e.path().filename().wstring().rfind(L"linkplus-tests-", 0) == 0) std::filesystem::remove_all(e.path(), ec);
    }
    std::filesystem::create_directories(testTemp);
    SetEnvironmentVariableW(L"TMP", testTemp.c_str());
    SetEnvironmentVariableW(L"TEMP", testTemp.c_str());

    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const std::filesystem::path dll = std::filesystem::path(exe).parent_path() / linkplus::kFileName;
    HMODULE m = LoadLibraryW(dll.c_str());
    CHECK(m != nullptr);
    if (m) {
        // 64-bit, as 64-bit VirtualDJ loads from Plugins64.
        auto* base = reinterpret_cast<const unsigned char*>(m);
        auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
        CHECK(nt->FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64);
        // Only Windows' own DLLs: none of the compiler's (libc++, libunwind,
        // libwinpthread), which a VirtualDJ user would not have.
        const auto imports = Imports(m);
        CHECK(!imports.empty());
        for (const auto& name : imports) {
            const bool windows = name.rfind("api-ms-win-", 0) == 0 || name == "kernel32.dll" || name == "ws2_32.dll" ||
                                 name == "iphlpapi.dll" || name == "winmm.dll" || name == "mswsock.dll" ||
                                 name == "advapi32.dll" || name == "user32.dll" || name == "bcrypt.dll" ||
                                 name == "ntdll.dll" || name == "ucrtbase.dll";
            if (!windows) std::printf("  imports %s\n", name.c_str());
            CHECK(windows);
        }

        using GetClassObj = HRESULT(__stdcall*)(const GUID&, const GUID&, void**);
        auto get = reinterpret_cast<GetClassObj>(reinterpret_cast<void*>(GetProcAddress(m, "DllGetClassObject")));
        CHECK(get != nullptr);
        // From the VirtualDJ 8 SDK: CLSID_VdjPlugin8 (vdjPlugin8.h), IID_IVdjPluginDsp8 (vdjDsp8.h).
        const GUID clsid = {0xED8A8D87, 0xF4F9, 0x4DCD, {0xBD, 0x24, 0x29, 0x14, 0x12, 0xE9, 0x3B, 0x60}};
        const GUID iid = {0x7cfcf3f5, 0x6fb9, 0x434c, {0xb6, 0x03, 0xd7, 0x3a, 0x88, 0xf6, 0x72, 0x26}};
        const GUID other = {0x12345678, 0x1234, 0x1234, {0, 1, 2, 3, 4, 5, 6, 7}};
        struct Info {  // TVdjPluginInfo8 (vdjPlugin8.h)
            const char *name, *author, *description, *version;
            void* bitmap;
            DWORD flags;
        } info{};
        if (get) {
            void* none = nullptr;
            CHECK(get(other, iid, &none) == CLASS_E_CLASSNOTAVAILABLE && !none);  // not a plugin kind it is
            CHECK(get(clsid, other, &none) == CLASS_E_CLASSNOTAVAILABLE && !none);
            // Loading the plugin opens no Ableton Link session: VirtualDJ loads it at
            // start, the older session wins when sessions meet, and Live switching
            // Link on later took Link+'s 120 (studio PC, 2026-12-11: 124 -> 120).
            auto sessionOpen = reinterpret_cast<int(__stdcall*)()>(reinterpret_cast<void*>(GetProcAddress(m, "LinkPlusSessionOpen")));
            CHECK(sessionOpen != nullptr);
            void* obj = nullptr;
            CHECK(get(clsid, iid, &obj) == S_OK && obj);
            if (obj) {
                void** vt = *static_cast<void***>(obj);  // OnLoad, OnGetPluginInfo, Release, ...
                CHECK(reinterpret_cast<HRESULT(__stdcall*)(void*)>(vt[0])(obj) == S_OK);  // OnLoad, as VirtualDJ does
                CHECK(sessionOpen && sessionOpen() == 0);
                CHECK(reinterpret_cast<HRESULT(__stdcall*)(void*, Info*)>(vt[1])(obj, &info) == S_OK);
                CHECK(info.name && std::string(info.name) == linkplus::kName);  // the 0.2.1 build said "Link+ (dev)"
                CHECK(info.author && std::string(info.author) == linkplus::kAuthor);
                CHECK(info.description && std::string(info.description) == linkplus::kDescription);
                CHECK(info.version && std::string(info.version) == linkplus::kVersion);
                reinterpret_cast<ULONG(__stdcall*)(void*)>(vt[2])(obj);
            }
        }
    }

    if (m) FreeLibrary(m);
    std::error_code ec;
    std::filesystem::remove_all(testTemp, ec);

    std::printf("%d passed, %d failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
