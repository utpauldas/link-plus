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

// A tempo Link+ gives the session (the first deck's, or one set by hand on a
// deck) is a round one: a multiple of 0.02 BPM. VirtualDJ and Live show a
// tempo to a hundredth; a tempo like 117.8049 sits on the edge between two
// of them, and the hair by which a deck is held on the beat then makes one
// deck show 117.80 and the other 117.81 (seen 2026-12-13). 0.02 and not 0.01,
// so that a deck at half the session's tempo gets a round one as well.
inline double RoundTempo(double tempo) { return std::round(tempo * 50.0) / 50.0; }

// The tempo the Ableton Link session starts at when the first deck is switched
// on: that deck's own (so nothing jumps), or 120 when it tells none that Link
// can take (Ableton Link's range is 20 to 999 BPM).
inline double FirstSessionTempo(double deckTempo) {
    return (deckTempo >= 20.0 && deckTempo <= 999.0) ? RoundTempo(deckTempo) : 120.0;
}

// How far a deck's tempo may be from `base` (as a part of it, lo..hi) and still
// be SHOWN as base is, to a hundredth of a BPM. False when base sits too near
// the edge of its hundredth for there to be room both ways (another app set a
// tempo that is not round).
inline bool ShownAs(double base, double& lo, double& hi) {
    lo = -1.0;
    hi = 1.0;
    if (!(base > 0)) return false;
    const double shown = std::round(base * 100.0) / 100.0;
    const double l = (shown - 0.0045) / base - 1.0, h = (shown + 0.0045) / base - 1.0;
    if (l > -0.000015 || h < 0.000015) return false;
    lo = l;
    hi = h;
    return true;
}

// Whether to tell the deck its tempo (now). A new tempo at once, also when it
// is only a few parts in a million from the last (the beat is held by such
// steps, beat_keeper.h). The same one again only when the deck is more than
// 0.005 BPM off, and only after a quarter of a second: a deck that does not
// move when told (an empty deck, or a tempo past its pitch range) is not asked
// at every look (2026-12-11: 8 times a second, and each was logged). A quarter
// and not a whole second, because a pitch fader still held puts the deck back
// to where the hand is, a hundredth beside the session's round tempo.
inline bool ShouldSendTempo(double deckTempo, double target, double lastSent, double secondsSinceSent) {
    if (!(deckTempo > 0) || !(target > 0)) return false;
    if (std::fabs(target - lastSent) > 0.0002) return std::fabs(deckTempo - target) > 0.0002;
    return std::fabs(deckTempo - target) > 0.005 && secondsSinceSent >= 0.25;
}

// Ableton Link has no master: whoever changes the tempo changes it for all.
// So when the DJ moves this deck's tempo (the pitch fader) the session follows,
// as it follows Live's tempo. TempoWatch tells a move by hand from the deck
// still being on its way to a tempo Link+ asked for.
class TempoWatch {
public:
    static constexpr double kSame = 0.006;  // BPM: the deck plays what was asked
    static constexpr double kMoved = 0.02;  // BPM: further off than this, after it had arrived: moved by hand

    // Link+ asked the deck for this tempo; the deck played deckBefore then.
    void Sent(double tempo, double deckBefore = 0.0) {
        asked_ = tempo;
        before_ = deckBefore;
        arrived_ = false;
    }
    // What the deck plays right after it was asked. VirtualDJ sets a tempo at
    // once, so the deck is there already, and a move by hand is told from the
    // very next look on. Without this a deck was "on its way" after every
    // small bend of its tempo: a pitch fader moved in that moment was not
    // taken for the DJ's hand, the session did not follow, and a second later
    // the deck was put back (2026-12-13).
    void Echo(double deckTempo) {
        if (!(asked_ > 0) || !(deckTempo > 0)) return;
        if (std::fabs(deckTempo - asked_) <= kSame) {
            arrived_ = true;
        } else if (!(before_ > 0) || std::fabs(deckTempo - before_) > kSame) {
            // Neither what was asked nor what it played before: the deck made
            // something else of it (a tempo past its pitch range). That is
            // its answer; only a move away from there is the DJ's.
            asked_ = deckTempo;
            arrived_ = true;
        }  // else: not set yet, it is on its way
    }
    void Forget() {  // switched on, a new song: whatever the deck plays now is nobody's wish
        asked_ = 0.0;
        arrived_ = false;
    }
    bool MovedByHand(double deckTempo) {
        if (!(asked_ > 0) || !(deckTempo > 0)) return false;
        const double off = std::fabs(deckTempo - asked_);
        if (off <= kSame) {
            arrived_ = true;
            return false;
        }
        return arrived_ && off > kMoved;
    }
    void Adopt(double deckTempo) {  // the session took the deck's tempo
        asked_ = deckTempo;
        arrived_ = true;
    }

private:
    double asked_ = 0.0;
    double before_ = 0.0;
    bool arrived_ = false;
};

// A new song on the deck (another file, or another tempo of its own): the
// tempo it comes with is not a move by hand, the session keeps its tempo.
inline bool SongChanged(unsigned long long id, unsigned long long lastId, double songTempo, double lastSongTempo) {
    return id != lastId || std::fabs(songTempo - lastSongTempo) > 0.05;
}

// VirtualDJ's "nudge" moves the deck by so many ms of the SONG, not of the time
// it plays in: a 118 song slowed to 90 plays 100 ms of itself in 131 ms. So a
// jump of jumpMs as heard is sent as jumpMs * deck tempo / song tempo. Sent as
// it was, a line-up at half tempo went 31 % too far and was made two more
// times; at +-8 % pitch it landed 8 % off (2026-12-13).
inline double NudgeForJump(double jumpMs, double deckTempo, double songTempo) {
    if (!(deckTempo > 0) || !(songTempo > 0)) return jumpMs;
    return jumpMs * deckTempo / songTempo;
}

// Beats the deck is behind (+) or ahead (-) of where it should be, in -0.5..0.5.
inline double PhaseError(double shouldBe, double deckPos) {
    double err = shouldBe - (deckPos - std::floor(deckPos));
    if (err > 0.5) err -= 1.0;
    if (err < -0.5) err += 1.0;
    return err;
}

}  // namespace linkplus
