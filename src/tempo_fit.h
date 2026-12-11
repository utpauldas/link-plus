// Link+ for VirtualDJ - which tempo a deck should play at in a Link session.
// Copyright (C) 2026 Samz Paul. Licensed under the GNU GPL version 3.
#pragma once

#include <cmath>

namespace linkplus {

// How many of the deck's beats make one Link beat: 1, or 0.5 / 2 when half or
// double of Link's tempo is nearer the song's own tempo (a 170 session can
// carry an 85 track). 0 when even that is more than 1.5 times off: then the
// deck is left alone rather than pitched into nonsense (a 999 session).
inline double FitFactor(double linkTempo, double songTempo) {
    if (!(linkTempo > 0) || !(songTempo > 0)) return 0.0;
    double best = 0.0, bestDist = 1e9;
    for (double f : {0.5, 1.0, 2.0}) {
        const double dist = std::fabs(std::log(linkTempo * f / songTempo));
        if (dist < bestDist - 1e-9) { best = f; bestDist = dist; }
    }
    return bestDist <= std::log(1.5) ? best : 0.0;
}

// Where in its beat the deck should be (0..1), from Link's beat count and the
// factor above.
inline double DeckPhase(double linkBeats, double factor) {
    const double b = linkBeats * factor;
    return b - std::floor(b);
}

// The tempo the Ableton Link session starts at when the first deck is switched
// on: that deck's own (so nothing jumps), or 120 when it tells none that Link
// can take (Ableton Link's range is 20 to 999 BPM).
inline double FirstSessionTempo(double deckTempo) {
    return (deckTempo >= 20.0 && deckTempo <= 999.0) ? deckTempo : 120.0;
}

// Whether to tell the deck its tempo (now): only when it is more than 0.005 BPM
// off, a new tempo at once, the same one again only after a second. A deck that
// does not move when told (an empty deck, or a tempo past its pitch range) was
// sent the same command 8 times a second and filled the log (2026-12-11).
inline bool ShouldSendTempo(double deckTempo, double target, double lastSent, double secondsSinceSent) {
    if (!(deckTempo > 0) || !(target > 0)) return false;
    if (std::fabs(deckTempo - target) <= 0.005) return false;
    return std::fabs(target - lastSent) > 0.0005 || secondsSinceSent >= 1.0;
}

// Beats the deck is behind (+) or ahead (-) of where it should be, in -0.5..0.5.
inline double PhaseError(double shouldBe, double deckPos) {
    double err = shouldBe - (deckPos - std::floor(deckPos));
    if (err > 0.5) err -= 1.0;
    if (err < -0.5) err += 1.0;
    return err;
}

}  // namespace linkplus
