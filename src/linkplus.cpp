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
std::atomic<int> g_instances{0};

ableton::Link* OpenLink(double tempo, bool& opened) {
    std::lock_guard<std::mutex> lock(g_linkMutex);
    ableton::Link* link = g_link.load();
    opened = false;
    if (!link) {
        link = new ableton::Link(tempo);
        link->enable(true);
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
    long long samplesSinceNudge = 0;
    float latencyMs = 20.0f;  // the output's latency, for the beat
    int beatSync = 1;         // a switch: also keep the beat, not only the tempo
    char status[96] = "";
    int deck = 0;             // the deck this effect sits on (asked once)
    double factor = -1.0;     // deck beats per Link beat (FitFactor), -1 before the first
    double lastSent = 0.0;    // the tempo last sent to the deck (ShouldSendTempo)
    long long samplesSinceSent = 0;
    bool empty = false;       // no track on the deck: nothing to follow
    bool askedLoaded = false; // the first answer to "loaded" is logged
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

HRESULT __stdcall OnLoad(Plugin* p) {
    if (p->cb) {
        p->cb->DeclareParameter(&p->beatSync, VDJPARAM_SWITCH, kParamBeat, "Keep the beat", "Beat", 1.0f);
        p->cb->DeclareParameter(&p->latencyMs, VDJPARAM_SLIDER, kParamLatency, "Output latency", "Latency", 0.2f);
    }
    Log("loaded (instance %d)", g_instances.load());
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
    p->samplesSinceNudge = 0;
    p->factor = -1.0;
    p->lastSent = 0.0;  // the session's tempo goes to the deck at once
    p->empty = false;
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
    Log("deck runs free");
    return S_OK;
}

// Every buffer: the sound passes untouched. A few times a second the deck's
// tempo is set to the session's, and while it plays its beat is pulled in.
HRESULT __stdcall OnProcessSamples(Plugin* p, float*, int nb) {
    if (!p->following || p->SampleRate <= 0) return S_OK;
    p->samplesSinceTempo += nb;
    p->samplesSinceNudge += nb;
    p->samplesSinceSent += nb;
    ableton::Link* link = g_link.load(std::memory_order_acquire);  // opened by OnStart
    if (!link) return S_OK;
    const auto state = link->captureAudioSessionState();
    const double tempo = state.tempo();

    if (p->deck <= 0) {
        p->deck = static_cast<int>(Info(p, "get_deck") + 0.5);
        Log("effect sits on deck %d", p->deck);
    }
    if (p->SongBpm <= 0 || p->deck <= 0) return S_OK;  // no beat grid: nothing to follow
    if (p->samplesSinceTempo >= p->SampleRate / 8) {  // 8 times a second
        p->samplesSinceTempo = 0;
        // An empty deck has nothing to follow: it waits for a track.
        if (!Loaded(p)) {
            if (!p->empty) {
                p->empty = true;
                p->factor = -1.0;
                Log("deck %d is empty: waiting for a track", p->deck);
            }
            return S_OK;
        }
        if (p->empty) {
            p->empty = false;
            p->lastSent = 0.0;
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
        // Link's tempo, or half / double of it when that suits the song better;
        // a tempo that suits it in no way leaves the deck alone.
        const double factor = linkplus::FitFactor(tempo, songTempo);
        if (factor != p->factor) {
            Log("deck %d: session %.2f, song %.2f (now %.2f, pitch %.2f%%) -> %s", p->deck, tempo, songTempo, now,
                pitch,
                factor == 0.0 ? "too far, deck left alone" : factor == 1.0 ? "same tempo"
                              : factor == 0.5 ? "half tempo" : "double tempo");
            p->factor = factor;
        }
        const double target = tempo * factor;
        if (factor > 0.0 &&
            linkplus::ShouldSendTempo(now, target, p->lastSent, static_cast<double>(p->samplesSinceSent) / p->SampleRate)) {
            char cmd[64];
            std::snprintf(cmd, sizeof cmd, "deck %d pitch %.3f bpm", p->deck, target);
            Send(p, cmd);
            // A new tempo is logged; the same one asked again (the deck did not move) is not.
            if (std::fabs(target - p->lastSent) > 0.0005) Log("deck %d tempo %.3f -> %.3f: %s", p->deck, now, target, cmd);
            p->lastSent = target;
            p->samplesSinceSent = 0;
        }
    }
    if (p->empty || p->factor <= 0.0) return S_OK;
    const double target = tempo * p->factor;
    char playQ[32];
    std::snprintf(playQ, sizeof playQ, "deck %d play", p->deck);
    if (p->beatSync && p->samplesSinceNudge >= p->SampleRate / 2 && Info(p, playQ) > 0.5) {
        p->samplesSinceNudge = 0;
        // Where Link's beat is when this buffer is heard, against the deck's beat.
        const auto heardAt = link->clock().micros() +
                             std::chrono::microseconds(static_cast<long long>(p->latencyMs * 100.0f * 1000.0f));
        const double shouldBe = linkplus::DeckPhase(state.beatAtTime(heardAt, 4.0), p->factor);
        const double err = linkplus::PhaseError(shouldBe, p->SongPosBeats);  // deck beats behind
        const double ms = err * 60000.0 / target;
        if (std::fabs(ms) > 4.0) {
            const double step = ms > 40.0 ? 40.0 : (ms < -40.0 ? -40.0 : ms);
            char cmd[64];
            std::snprintf(cmd, sizeof cmd, "deck %d nudge %+.0fms", p->deck, step);
            Send(p, cmd);
            Log("deck %d beat off by %+.1f ms: %s", p->deck, ms, cmd);
        }
    }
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
