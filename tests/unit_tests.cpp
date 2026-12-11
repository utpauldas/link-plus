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
    CHECK(!ShouldSendTempo(120, 125, 125, 0.875));
    CHECK(ShouldSendTempo(120, 125, 125, 1.0));     // a second later, asked again
    CHECK(ShouldSendTempo(125, 128, 125, 0.125));   // the session moved on: at once
    CHECK(!ShouldSendTempo(125.003, 125, 120, 5));  // already there
    CHECK(!ShouldSendTempo(0, 125, 0, 5));          // the deck tells no tempo
    CHECK(!ShouldSendTempo(120, 0, 0, 5));

    // The session starts at the first deck's own tempo, or 120 when it has none.
    using linkplus::FirstSessionTempo;
    CHECK(FirstSessionTempo(118.0) == 118.0);
    CHECK(FirstSessionTempo(0.0) == 120.0);    // an empty deck
    CHECK(FirstSessionTempo(1500.0) == 120.0); // more than Ableton Link takes
    CHECK(FirstSessionTempo(20.0) == 20.0 && FirstSessionTempo(999.0) == 999.0);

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
