// Link+ for VirtualDJ - what the plugin says about itself, in one place.
// Copyright (C) 2026 Samz Paul. Licensed under the GNU GPL version 3.
//
// VirtualDJ lists a plugin by its FILE name, not by the name it gives itself,
// so the file must be "<kName>.dll" (Link+.dll); the tests check that both say
// the same. Ableton asked (2026-12-11) that Ableton Link is always called by
// its full name, never only "Link": the description says "Ableton Link".
#pragma once

namespace linkplus {

constexpr const char* kName = "Link+";
constexpr const wchar_t* kFileName = L"Link+.dll";
constexpr const char* kAuthor = "Samz Paul";
constexpr const char* kDescription = "For use with Ableton Link: the deck follows Live's tempo and beat.";
constexpr const char* kVersion = "0.2";

}  // namespace linkplus
