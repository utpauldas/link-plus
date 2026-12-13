// Link+ for VirtualDJ - a sound effect for use with Ableton Link, built on the
// official Ableton Link library, so VirtualDJ joins and stays in Live's
// Ableton Link session.
// Copyright (C) 2026 Samz Paul. Licensed under the GNU GPL version 3.
// Uses Ableton Link (GPLv2 or later). Talks to VirtualDJ through the
// VirtualDJ 8 plugin SDK headers (Atomix Productions), fetched at build time.
//
// One Ableton Link connection for the whole of VirtualDJ: it is made when Link+
// is first switched on on a deck (not when VirtualDJ loads it) and is never
// closed while VirtualDJ runs. Putting the effect on a deck makes that deck
// follow the session's tempo (and, while it plays, its beat); taking it off
// lets the deck run free. Because the connection stays, a deck that is
// switched back on follows again at once.
//
// The SDK's plugin class has a virtual destructor, which MinGW lays out in
// the vtable differently from Microsoft's compiler that VirtualDJ is built
// with. So the plugin object below is laid out by hand in Microsoft's order.
// Link (asio) must come before windows.h: it needs winsock2, not the old winsock.
#include <ableton/Link.hpp>
#include <ableton/link/HostTimeFilter.hpp>

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <new>
#include <string>

#define NODLLEXPORT
#include "vdjPlugin8.h"
#include "vdjDsp8.h"

#include "beat_keeper.h"
#include "plugin_info.h"
#include "tempo_fit.h"

namespace {

// ---------------------------------------------------------------------------
// The one Link connection, and a small log for tests.
//
// It is opened when Link+ is first switched on on a deck, at that deck's tempo.
// When two Ableton Link sessions meet, the older one wins: a session opened
// when VirtualDJ loaded the plugin (at 120) made Live take 120 when Live
// switched Link on later (studio PC, 2026-12-11: 124 -> 120). Opened late, it is
// the younger one, so a Live that already has Link on stays the leader.
// Never deleted: Link's shutdown can hang at exit.

std::mutex g_linkMutex;
std::atomic<ableton::Link*> g_link{nullptr};
std::atomic<long long> g_linkOpenedAt{0};  // Link's clock when the session was opened
std::atomic<int> g_instances{0};

// A session just opened first finds the others (Live) and takes their tempo
// and beat, within a second or so. The beat is lined up after that, not twice.
constexpr long long kFindOthersMicros = 1500000;

ableton::Link* OpenLink(double tempo, bool& opened) {
    std::lock_guard<std::mutex> lock(g_linkMutex);
    ableton::Link* link = g_link.load();
    opened = false;
    if (!link) {
        link = new ableton::Link(tempo);
        link->enable(true);
        g_linkOpenedAt.store(link->clock().micros().count());
        g_link.store(link);
        opened = true;
    }
    return link;
}

std::mutex g_logMutex;
void Log(const char* fmt, ...) {
    static FILE* f = nullptr;
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (!f) {
        char path[MAX_PATH];
        GetTempPathA(MAX_PATH, path);
        std::strcat(path, "linkplus.log");
        f = std::fopen(path, "a");
        if (!f) return;
        // It is only for finding problems: started anew once it is over 1 MB.
        std::fseek(f, 0, SEEK_END);
        if (std::ftell(f) > (1L << 20)) {
            std::fclose(f);
            f = std::fopen(path, "w");
            if (!f) return;
        }
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::fprintf(f, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(f, fmt, ap);
    va_end(ap);
    std::fputc('\n', f);
    std::fflush(f);
}

// ---------------------------------------------------------------------------
// The plugin object, laid out like IVdjPluginDsp8 as Microsoft's compiler does.

struct Plugin;

struct VTable {
    HRESULT(__stdcall* OnLoad)(Plugin*);
    HRESULT(__stdcall* OnGetPluginInfo)(Plugin*, TVdjPluginInfo8*);
    ULONG(__stdcall* Release)(Plugin*);
    void*(__thiscall* ScalarDeletingDtor)(Plugin*, unsigned int);  // the one destructor slot MSVC makes
    HRESULT(__stdcall* OnParameter)(Plugin*, int);
    HRESULT(__stdcall* OnGetParameterString)(Plugin*, int, char*, int);
    HRESULT(__stdcall* OnGetUserInterface)(Plugin*, TVdjPluginInterface8*);
    HRESULT(__stdcall* OnStart)(Plugin*);
    HRESULT(__stdcall* OnStop)(Plugin*);
    HRESULT(__stdcall* OnProcessSamples)(Plugin*, float*, int);
};

struct Plugin {
    // --- the part VirtualDJ sees (same offsets as IVdjPluginDsp8)
    const VTable* vt;
    HINSTANCE hInstance;
    IVdjCallbacks8* cb;
    int SampleRate;
    int SongBpm;          // samples between two beats of this song (0: no beat grid)
    double SongPosBeats;  // beats from the song's first beat
    // --- ours
    bool following = false;
    long long samplesSinceTempo = 0;
    long long samplesSinceLook = 0;  // since the tempo was last looked at (QuickLook)
    bool stepNow = false;            // a quick look saw something for the full step: do it at the next buffer
    float latencyMs = 20.0f;  // the output's latency, for the beat
    int beatSync = 1;         // a switch: also keep the beat, not only the tempo
    char status[96] = "";
    int deck = 0;             // the deck this effect sits on (asked once)
    double factor = -1.0;     // deck beats per Link beat (FitFactor), -1 before the first
    double lastSent = 0.0;    // the tempo last sent to the deck (ShouldSendTempo)
    long long samplesSinceSent = 0;
    bool empty = false;       // no track on the deck: nothing to follow
    bool askedLoaded = false; // the first answer to "loaded" is logged
    // --- the beat (beat_keeper.h)
    ableton::link::HostTimeFilter<ableton::Link::Clock> hostTimes;  // sample count -> clock, as Ableton does it
    double sampleTime = 0.0;       // samples since the timing last started anew
    long long lastCallMicros = 0;  // the clock at the last buffer (0: start anew)
    linkplus::PhaseAverager phase; // the beat offsets of the buffers since the last step
    linkplus::BeatKeeper keeper;
    linkplus::TempoWatch watch;    // was the deck's tempo moved by hand?
    unsigned long long song = 0;   // which song is on the deck (a number made from its path, never logged)
    double songTempoSeen = 0.0;    // its own tempo
    long long lastHandLog = 0;
    bool wasPlaying = false;
    double bend = 0.0;             // how far the tempo is bent now
    double lastBase = 0.0;         // the session's tempo for this deck, as last sent (unbent)
    double loggedBase = 0.0;       // ...as last written to the log
    bool saidEcho = false;         // the log tells once whether the deck takes a tempo at once
    bool saidNoJumps = false;
    // what the log tells every half minute
    double sumSeconds = 0.0, sumEvery = 10.0, sumWorst = 0.0, sumSpread = 0.0, sumBent = 0.0, sumMaxBend = 0.0;
    int sumJumps = 0;
};

static_assert(offsetof(Plugin, hInstance) == 8, "layout");
static_assert(offsetof(Plugin, cb) == 16, "layout");
static_assert(offsetof(Plugin, SampleRate) == 24, "layout");
static_assert(offsetof(Plugin, SongPosBeats) == 32, "layout");

constexpr int kParamBeat = 1;
constexpr int kParamLatency = 2;

HRESULT Send(Plugin* p, const char* cmd) { return p->cb ? p->cb->SendCommand(cmd) : E_FAIL; }

double Info(Plugin* p, const char* q) {
    double v = 0.0;
    if (p->cb) p->cb->GetInfo(q, &v);
    return v;
}

// A track is on the deck. If VirtualDJ cannot answer, the deck counts as
// loaded (as before), and only ShouldSendTempo keeps it from being asked too often.
bool Loaded(Plugin* p) {
    if (!p->cb) return true;
    char q[32];
    std::snprintf(q, sizeof q, "deck %d loaded", p->deck);
    double v = 0.0;
    const HRESULT hr = p->cb->GetInfo(q, &v);
    if (!p->askedLoaded) {
        p->askedLoaded = true;
        Log("deck %d: \"loaded\" answers 0x%08lx, %.0f", p->deck, static_cast<unsigned long>(hr), v);
    }
    return FAILED(hr) || v > 0.5;
}

// Which song is on the deck, as a number (0: VirtualDJ does not tell).
unsigned long long SongId(Plugin* p) {
    if (!p->cb) return 0;
    char q[40];
    std::snprintf(q, sizeof q, "deck %d get_filepath", p->deck);
    char path[1024] = "";
    if (FAILED(p->cb->GetStringInfo(q, path, sizeof path)) || !path[0]) return 0;
    unsigned long long h = 1469598103934665603ull;
    for (const char* c = path; *c; ++c) {
        h ^= static_cast<unsigned char>(*c);
        h *= 1099511628211ull;
    }
    return h;
}

HRESULT __stdcall OnLoad(Plugin* p) {
    if (p->cb) {
        p->cb->DeclareParameter(&p->beatSync, VDJPARAM_SWITCH, kParamBeat, "Keep the beat", "Beat", 1.0f);
        p->cb->DeclareParameter(&p->latencyMs, VDJPARAM_SLIDER, kParamLatency, "Output latency", "Latency", 0.2f);
    }
    Log("Link+ %s loaded (instance %d)", linkplus::kVersion, g_instances.load());
    return S_OK;
}

HRESULT __stdcall OnGetPluginInfo(Plugin*, TVdjPluginInfo8* info) {
    // The name is the same as the file's (Link+.dll), which is what VirtualDJ
    // lists: plugin_info.h, checked by tests\unit_tests.cpp.
    info->PluginName = linkplus::kName;
    info->Author = linkplus::kAuthor;
    info->Description = linkplus::kDescription;
    info->Version = linkplus::kVersion;
    info->Bitmap = nullptr;
    info->Flags = 0;
    return S_OK;
}

ULONG __stdcall Release(Plugin* p) {
    --g_instances;
    p->~Plugin();
    ::operator delete(p);
    return 0;
}

void* __thiscall ScalarDeletingDtor(Plugin* p, unsigned int flags) {
    --g_instances;
    p->~Plugin();
    if (flags & 1) ::operator delete(p);
    return p;
}

HRESULT __stdcall OnParameter(Plugin*, int) { return S_OK; }

HRESULT __stdcall OnGetParameterString(Plugin* p, int id, char* out, int size) {
    if (id == kParamLatency) {
        std::snprintf(out, static_cast<size_t>(size), "%.0f ms", p->latencyMs * 100.0f);
        return S_OK;
    }
    return E_NOTIMPL;
}

HRESULT __stdcall OnGetUserInterface(Plugin*, TVdjPluginInterface8*) { return E_NOTIMPL; }

HRESULT __stdcall OnStart(Plugin* p) {
    p->following = true;
    p->samplesSinceTempo = 1 << 30;  // set the tempo at the first buffer
    p->factor = -1.0;
    p->lastSent = 0.0;  // the session's tempo goes to the deck at once
    p->empty = false;
    p->lastCallMicros = 0;  // the beat's timing starts anew
    p->watch.Forget();
    p->song = 0;
    p->songTempoSeen = 0.0;
    p->wasPlaying = false;
    p->bend = 0.0;
    p->lastBase = 0.0;
    p->loggedBase = 0.0;
    p->samplesSinceLook = 0;
    p->stepNow = false;
    p->saidEcho = false;
    p->saidNoJumps = false;
    p->sumSeconds = p->sumWorst = p->sumSpread = p->sumBent = p->sumMaxBend = 0.0;
    p->sumEvery = 10.0;
    p->sumJumps = 0;
    p->keeper = linkplus::BeatKeeper();  // what the clocks differ by is learnt anew
    // The first deck switched on opens the session, at its own tempo.
    bool opened = false;
    const double deckTempo = Info(p, "get_bpm");
    ableton::Link* link = OpenLink(linkplus::FirstSessionTempo(deckTempo), opened);
    if (opened) Log("Ableton Link session opened at %.2f (deck tempo %.2f)", linkplus::FirstSessionTempo(deckTempo), deckTempo);
    Log("deck follows Link (peers %zu, tempo %.2f)", link->numPeers(), link->captureAppSessionState().tempo());
    return S_OK;
}

HRESULT __stdcall OnStop(Plugin* p) {
    p->following = false;
    // Left at the session's own tempo, not at a bent one.
    if (p->bend != 0.0 && p->lastBase > 0.0 && p->deck > 0) {
        char cmd[64];
        std::snprintf(cmd, sizeof cmd, "deck %d pitch %.4f bpm", p->deck, p->lastBase);
        Send(p, cmd);
    }
    p->bend = 0.0;
    Log("deck runs free");
    return S_OK;
}

// Every half minute (first after 10 s) the log tells how well the beat was held:
// how far off it was, how often an offset had to be pulled in fast (which the
// tempo VirtualDJ shows gives away), how far the tempo was from the session's
// at most, and what the sound card's clock differs from the session's.
void Summarise(Plugin* p, double errMs, double spreadMs, const linkplus::BeatStep& step, double dt) {
    p->sumSeconds += dt;
    if (std::fabs(errMs) > p->sumWorst) p->sumWorst = std::fabs(errMs);
    if (spreadMs > p->sumSpread) p->sumSpread = spreadMs;
    if (step.pulling) p->sumBent += dt;
    if (std::fabs(step.bend) > p->sumMaxBend) p->sumMaxBend = std::fabs(step.bend);
    if (p->sumSeconds < p->sumEvery) return;
    Log("deck %d beat: %+.1f ms now, %.1f ms at most, single looks within %.1f ms; pulled in fast %.0f %% of the time, "
        "tempo off by %.3f %% at most, clocks %+.0f parts in a million apart, %d jump(s) in %.0f s",
        p->deck, errMs, p->sumWorst, p->sumSpread, 100.0 * p->sumBent / p->sumSeconds, 100.0 * p->sumMaxBend,
        step.drift * 1e6, p->sumJumps, p->sumSeconds);
    p->sumSeconds = p->sumWorst = p->sumSpread = p->sumBent = p->sumMaxBend = 0.0;
    p->sumEvery = 30.0;
    p->sumJumps = 0;
}

// The DJ moved this deck's tempo (the pitch fader): the session follows, as it
// does for any Ableton Link app. Live and the other decks go with it. Returns
// the session's tempo from now on.
double FollowHand(Plugin* p, ableton::Link* link, double now, double tempo, long long nowMicros) {
    const double asked = linkplus::RoundTempo(now / p->factor / (1.0 + p->bend));
    if (!(asked >= 20.0 && asked <= 999.0)) return tempo;
    auto change = link->captureAudioSessionState();
    change.setTempo(asked, link->clock().micros());
    link->commitAudioSessionState(change);
    if (nowMicros - p->lastHandLog > 500000) {
        Log("deck %d: tempo moved by hand to %.3f: the session follows (%.3f -> %.2f)", p->deck, now, tempo, asked);
        p->lastHandLog = nowMicros;
    }
    p->watch.Adopt(now);
    p->lastSent = now;
    p->lastBase = p->loggedBase = asked * p->factor;
    return asked;
}

// The deck is told its tempo: the session's (base), bent a little while the
// beat is pulled in. Only when it plays another one (ShouldSendTempo).
void GiveTempo(Plugin* p, double now, double base, double bend) {
    const double target = base * (1.0 + bend);
    if (!linkplus::ShouldSendTempo(now, target, p->lastSent, static_cast<double>(p->samplesSinceSent) / p->SampleRate))
        return;
    char cmd[64];
    std::snprintf(cmd, sizeof cmd, "deck %d pitch %.4f bpm", p->deck, target);
    Send(p, cmd);
    p->lastBase = base;
    p->lastSent = target;
    p->samplesSinceSent = 0;
    // What it plays now tells whether it took the tempo (TempoWatch::Echo).
    std::snprintf(cmd, sizeof cmd, "deck %d get_bpm", p->deck);
    const double echo = Info(p, cmd);
    p->watch.Sent(target, now);
    p->watch.Echo(echo);
    if (!p->saidEcho) {
        p->saidEcho = true;
        Log("deck %d: asked for %.3f while playing %.3f, plays %.3f right after", p->deck, target, now, echo);
    }
}

// Between the steps, at about every buffer, only the tempo is looked at: has
// the session's moved (Live, another deck), or this deck's (the DJ's hand)?
// Then the deck, or the session, goes with it now and not at the next step.
// At 8 looks a second a deck followed up to an eighth of a second late, was
// out of step by that, and its tempo was bent for seconds to pull it in: the
// DJ saw the other deck creep to the new tempo (2026-12-13).
void QuickLook(Plugin* p, ableton::Link* link, double tempo, long long nowMicros) {
    char q[48];
    std::snprintf(q, sizeof q, "deck %d get_bpm", p->deck);
    const double now = Info(p, q);
    if (!(now > 0)) return;
    if (p->watch.MovedByHand(now)) {
        // A new song comes with another tempo too: that is for the full step.
        std::snprintf(q, sizeof q, "deck %d get_pitch", p->deck);
        const double pitch = Info(p, q);
        const double songTempo = pitch > -90.0 ? now / (1.0 + pitch / 100.0) : p->songTempoSeen;
        if (linkplus::SongChanged(SongId(p), p->song, songTempo, p->songTempoSeen)) {
            p->stepNow = true;
            return;
        }
        tempo = FollowHand(p, link, now, tempo, nowMicros);
    }
    if (linkplus::FitFactor(tempo, p->songTempoSeen) != p->factor) {  // to half or double tempo, or back: the full step
        p->stepNow = true;
        return;
    }
    GiveTempo(p, now, tempo * p->factor, p->bend);
}

// Every buffer: the sound passes untouched, and the deck's beat is measured
// against the session's the way Ableton's own Link examples do it: the sound
// card's sample count against the clock, smoothed (HostTimeFilter), so the
// measure does not waver with the moment the buffer happens to be asked for.
// Eight times a second comes the full step: the deck's tempo is the session's,
// bent by at most 1 % while a small offset is pulled in, and the song is moved
// only to line it up once when it is out of step (beat_keeper.h). In between
// the tempo alone is looked at far more often (QuickLook).
HRESULT __stdcall OnProcessSamples(Plugin* p, float*, int nb) {
    if (!p->following || p->SampleRate <= 0 || nb <= 0) return S_OK;
    p->samplesSinceTempo += nb;
    p->samplesSinceLook += nb;
    p->samplesSinceSent += nb;
    ableton::Link* link = g_link.load(std::memory_order_acquire);  // opened by OnStart
    if (!link) return S_OK;
    const auto state = link->captureAudioSessionState();
    double tempo = state.tempo();

    // When this buffer's first sample is played, by the clock. After a pause
    // (the deck or the effect stood still) the count starts anew.
    const long long nowMicros = link->clock().micros().count();
    const double bufferSeconds = static_cast<double>(nb) / p->SampleRate;
    const double gapSeconds = bufferSeconds * 4 > 0.25 ? bufferSeconds * 4 : 0.25;
    if (p->lastCallMicros == 0 || nowMicros - p->lastCallMicros > static_cast<long long>(gapSeconds * 1e6) ||
        p->sampleTime > 4e9) {
        p->hostTimes.reset();
        p->sampleTime = 0.0;
        p->phase.Clear();
        p->keeper.Reset();
    }
    p->lastCallMicros = nowMicros;
    const std::chrono::microseconds bufferAt = p->hostTimes.sampleTimeToHostTime(p->sampleTime);
    p->sampleTime += nb;

    if (p->deck <= 0) {
        p->deck = static_cast<int>(Info(p, "get_deck") + 0.5);
        Log("effect sits on deck %d", p->deck);
    }
    if (p->SongBpm <= 0 || p->deck <= 0) return S_OK;  // no beat grid: nothing to follow

    // This buffer's beat against the session's beat at the moment it is heard.
    const bool sessionSettled = nowMicros - g_linkOpenedAt.load() > kFindOthersMicros;
    if (p->beatSync && sessionSettled && !p->empty && p->factor > 0.0 && tempo > 0.0) {
        const double beatMs = 60000.0 / (tempo * p->factor);
        const auto heardAt =
            bufferAt + std::chrono::microseconds(static_cast<long long>(p->latencyMs * 100.0f * 1000.0f));
        const double shouldBe = linkplus::DeckPhase(state.beatAtTime(heardAt, 4.0), p->factor);
        p->phase.Add(linkplus::PhaseError(shouldBe, p->SongPosBeats) * beatMs, beatMs);  // + : the deck is behind
    }

    if (!p->stepNow && p->samplesSinceTempo < p->SampleRate / 8) {  // the rest: 8 times a second
        if (sessionSettled && !p->empty && p->factor > 0.0 && p->songTempoSeen > 0.0 &&
            p->samplesSinceLook >= p->SampleRate / 128) {
            p->samplesSinceLook = 0;
            QuickLook(p, link, tempo, nowMicros);
        }
        return S_OK;
    }
    p->stepNow = false;
    p->samplesSinceLook = 0;
    double dt = static_cast<double>(p->samplesSinceTempo) / p->SampleRate;
    if (dt > 0.5) dt = 0.5;
    p->samplesSinceTempo = 0;
    // A session just opened may be about to take another's tempo (Live's): no
    // deck is given a tempo until that is known, or a second deck went to the
    // first deck's tempo for half a second and then on to Live's (2026-12-13).
    if (!sessionSettled) {
        p->phase.Clear();
        return S_OK;
    }

    // An empty deck has nothing to follow: it waits for a track.
    if (!Loaded(p)) {
        if (!p->empty) {
            p->empty = true;
            p->factor = -1.0;
            Log("deck %d is empty: waiting for a track", p->deck);
        }
        p->phase.Clear();
        p->keeper.Reset();
        p->wasPlaying = false;
        return S_OK;
    }
    if (p->empty) {
        p->empty = false;
        p->lastSent = 0.0;
        p->watch.Forget();
        Log("deck %d has a track", p->deck);
    }
    // get_bpm is the deck's tempo as it plays now (pitch included), get_pitch
    // how far the pitch is moved, in percent (+5.93 plays a 118 song at
    // 125); together they give the song's own tempo. SongBpm moves with
    // the pitch too, so it is only the fallback.
    char q[48];
    std::snprintf(q, sizeof q, "deck %d get_bpm", p->deck);
    const double now = Info(p, q);
    std::snprintf(q, sizeof q, "deck %d get_pitch", p->deck);
    const double pitch = Info(p, q);
    const double songTempo = (now > 0 && pitch > -90.0) ? now / (1.0 + pitch / 100.0)
                                                        : 60.0 * p->SampleRate / p->SongBpm;
    // A new song comes with a tempo of its own: that is not the DJ's wish for
    // the session, the deck is given the session's tempo again.
    const unsigned long long song = SongId(p);
    const bool newSong = linkplus::SongChanged(song, p->song, songTempo, p->songTempoSeen);
    p->song = song;
    p->songTempoSeen = songTempo;
    if (newSong) {
        p->watch.Forget();
        p->lastSent = 0.0;
        p->keeper.Reset();
    }
    if (!newSong && p->factor > 0.0 && p->watch.MovedByHand(now)) tempo = FollowHand(p, link, now, tempo, nowMicros);
    // Link's tempo, or half / double of it when that suits the song better;
    // a tempo that suits it in no way leaves the deck alone.
    const double factor = linkplus::FitFactor(tempo, songTempo);
    if (factor != p->factor) {
        Log("deck %d: session %.2f, song %.2f (now %.2f, pitch %.2f%%) -> %s", p->deck, tempo, songTempo, now, pitch,
            factor == 0.0 ? "too far, deck left alone" : factor == 1.0 ? "same tempo"
                          : factor == 0.5 ? "half tempo" : "double tempo");
        p->factor = factor;
        p->phase.Clear();  // measured with the factor before
        p->keeper.Reset();
    }
    if (factor <= 0.0) {
        p->phase.Clear();
        return S_OK;
    }

    // The beat: lined up once when out of step, then held by the tempo alone.
    double bend = 0.0;
    if (p->beatSync) {
        std::snprintf(q, sizeof q, "deck %d play", p->deck);
        const bool playing = Info(p, q) > 0.5;
        if (!playing || !p->wasPlaying) p->keeper.Reset();
        if (playing && p->wasPlaying && p->phase.Count() > 0) {
            const double beatMs = 60000.0 / (tempo * factor);
            const double errMs = p->phase.Mean(beatMs);
            double quietLo, quietHi;  // how far the tempo may be bent and still be shown as the session's
            linkplus::ShownAs(tempo * factor, quietLo, quietHi);
            const linkplus::BeatStep step = p->keeper.Step(errMs, beatMs, dt, quietLo, quietHi);
            if (step.jumpMs != 0.0) {
                char cmd[64];
                std::snprintf(cmd, sizeof cmd, "deck %d nudge %+.0fms", p->deck,
                              linkplus::NudgeForJump(step.jumpMs, now, songTempo));
                Send(p, cmd);
                ++p->sumJumps;
                Log("deck %d beat: %+.1f ms out of step, lined up once: %s", p->deck, errMs, cmd);
            }
            if (step.noJumpsLeft && !p->saidNoJumps)
                Log("deck %d beat: %+.1f ms out of step again after %d jumps in %.0f s: no more jumps for now, pulled in "
                    "by the tempo (something else moves this deck?)",
                    p->deck, errMs, linkplus::BeatKeeper::kJumpsAllowed, linkplus::BeatKeeper::kJumpWindowSeconds);
            p->saidNoJumps = step.noJumpsLeft;
            bend = step.bend;
            if (step.held) Summarise(p, errMs, p->phase.Spread(), step, dt);
        }
        p->wasPlaying = playing;
    } else {
        p->keeper.Reset();
        p->wasPlaying = false;
    }
    p->phase.Clear();
    p->bend = bend;

    // A new session tempo is logged (here, so at most 8 lines a second); bends,
    // and the same tempo asked again, are not.
    const double base = tempo * factor;
    if (std::fabs(base - p->loggedBase) > 0.0005) {
        const double from = p->loggedBase > 0.0 ? p->loggedBase : now;
        if (std::fabs(from - base) > 0.005) Log("deck %d tempo %.3f -> %.3f", p->deck, from, base);
        p->loggedBase = base;
    }
    GiveTempo(p, now, base, bend);
    return S_OK;
}

const VTable kVTable = {OnLoad,       OnGetPluginInfo,    Release, ScalarDeletingDtor, OnParameter,
                        OnGetParameterString, OnGetUserInterface, OnStart, OnStop, OnProcessSamples};

}  // namespace

// For the tests: whether the Ableton Link session is open. Loading the plugin
// must not open it (see OpenLink).
extern "C" int __stdcall LinkPlusSessionOpen() { return g_link.load() ? 1 : 0; }

extern "C" HRESULT __stdcall DllGetClassObject(const GUID& rclsid, const GUID& riid, void** ppObject) {
    if (std::memcmp(&rclsid, &CLSID_VdjPlugin8, sizeof(GUID)) != 0) return CLASS_E_CLASSNOTAVAILABLE;
    if (std::memcmp(&riid, &IID_IVdjPluginDsp8, sizeof(GUID)) != 0) return CLASS_E_CLASSNOTAVAILABLE;
    void* mem = ::operator new(sizeof(Plugin), std::nothrow);
    if (!mem) return E_OUTOFMEMORY;
    Plugin* p = new (mem) Plugin;
    p->vt = &kVTable;
    p->hInstance = nullptr;
    p->cb = nullptr;
    p->SampleRate = 0;
    p->SongBpm = 0;
    p->SongPosBeats = 0.0;
    ++g_instances;
    *ppObject = p;
    return S_OK;
}
