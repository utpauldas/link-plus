# Link+ for VirtualDJ

**For use with Ableton Link.** A free sound effect for VirtualDJ 8 (Windows, 64-bit) that keeps
VirtualDJ's decks in an Ableton Link session: in the tempo and on the beat of Ableton Live, or of
any other app that uses Ableton Link.

Link+ is not made, endorsed or supported by Ableton or by Atomix Productions. Ableton, Ableton
Live and Ableton Link are trademarks of Ableton AG. VirtualDJ is a product of Atomix Productions.

## Why

VirtualDJ's own Ableton Link effect often fails to join a Live session that is already running,
and a deck switched off and on again may not link again. Link+ holds one Ableton Link connection
for as long as VirtualDJ runs: it joins when you first switch it on on a deck, stays, and Live
shows one Ableton Link peer however many decks use it. Starting VirtualDJ never changes Live's
tempo: if Live's Ableton Link is already on, Live leads.

## What it does

- **Put Link+ on a deck's effect slot:** that deck follows the session's tempo. When half or
  double of the session's tempo suits the song better, the deck takes that (a 170 session can
  carry an 85 track). A tempo nothing like the song's (more than 1.5 times off) leaves the deck
  alone rather than pitching it into nonsense.
- **While the deck plays,** Link+ keeps its beat on the session's beat the way two locked
  turntables stay together: it lines the deck up once (when you switch it on, start the deck or
  move the record), and after that it never moves the song. The deck is held by playing a few
  parts in a million faster or slower, which the tempo VirtualDJ shows does not give away: the
  decks and Live read the same tempo. Only an offset you put there yourself (a pitch bend, a
  touch of the jog) is taken out faster, and shows in the deck's tempo for a moment.
- **The tempo can be changed from either side.** Ableton Link has no master: change the tempo in
  Live and the decks follow; move a deck's pitch fader and Live and the other decks follow, all
  at the same moment and to the same tempo (a tempo set on a deck is rounded to 0.02 BPM).
  A new song on a deck does not change the session's tempo.
- **Switch it off** and the deck runs free; **switch it on** again and the deck follows at once.
- **The sound passes through untouched.** Link+ only sets the deck's tempo and nudges its beat.
- A track needs a beat grid (VirtualDJ's analysis) to follow; without one the deck is left alone.
  An empty deck waits, and follows as soon as a track is loaded.

### Settings

| Setting | Default | What it does |
|---|---|---|
| Beat | on | Keep the beat as well as the tempo. Off: the tempo only. |
| Latency | 20 ms | Your output's latency, 0 to 100 ms, so the beat you hear lands on the session's beat. Raise it if VirtualDJ sounds late against Live, lower it if early. |

## Install

1. Get `Link+.dll` from [the latest release](https://github.com/utpauldas/link-plus/releases/latest)
   on GitHub (or from VirtualDJ's add-ons page, once it is listed there). Close VirtualDJ.
2. Copy `Link+.dll` into VirtualDJ's `Plugins64\SoundEffect` folder: `Documents\VirtualDJ\Plugins64\SoundEffect`
   (or `%LOCALAPPDATA%\VirtualDJ\Plugins64\SoundEffect` if your VirtualDJ folder is there).
   Keep the file's name: VirtualDJ lists a plugin by its file name, so `Link+.dll` shows as "Link+".
3. Start VirtualDJ and pick **Link+** on a deck's effect slot.
4. Turn Ableton Link on in Live (or in the other app). VirtualDJ and Live can be on the same
   computer or on the same network.

**To remove it,** close VirtualDJ and delete `Link+.dll` (and `Link+.ini`, its settings) from that folder.

**If the deck does not follow:** Windows Firewall must let VirtualDJ use the local network
(Ableton Link uses it, even on one computer). Link+ writes what it does to `%TEMP%\linkplus.log`,
with a line every half minute on how well the beat was held.

**Two computers on one network** that both run an Ableton Link app are in one session together:
that is how Ableton Link works. If a second computer joins with an older session, the tempo
becomes that session's.

## Build it yourself

On Windows 10 or 11, in PowerShell, with git:

```powershell
dev\fetch.ps1     # compiler, CMake, Ninja, Ableton Link, the VirtualDJ 8 SDK headers
dev\build.ps1     # build\bin\Link+.dll, then runs the tests
dev\package.ps1   # dist\: Link+.dll and the source zip
```

`fetch.ps1` puts everything into this folder only (no admin, no install), checks each download
against its SHA-256 and takes Ableton Link at the commit Link+ was built and tested with.
If Windows says "running scripts is disabled on this system", run each one as
`powershell -ExecutionPolicy Bypass -File dev\fetch.ps1` (for that one run only; nothing is changed).

| Where | What |
|---|---|
| `src/linkplus.cpp` | The plugin: one Ableton Link connection, the deck's tempo and beat |
| `src/tempo_fit.h` | Which tempo a deck should play at (same, half or double), how far off its beat is, and whether its tempo was moved by hand |
| `src/beat_keeper.h` | Holding the beat: one line-up, then small tempo bends, never repeated jumps |
| `src/plugin_info.h` | Its name, description and version, in one place |
| `tests/unit_tests.cpp` | The tempo maths, the beat keeper on a model deck, and the built plugin: its name, what it says, that it needs no compiler DLL |
| `tools/linkprobe.cpp` | One Ableton Link peer for trying Link+ by hand: prints peers and tempo, `--set 125` changes the tempo |
| `dev/` | fetch, build, package |

## Licence

Link+ is free software under the **GNU General Public License version 3** ([LICENSE](LICENSE)),
by Samz Paul. It is built on Ableton Link (GPLv2 or later) and talks to VirtualDJ through the
VirtualDJ 8 plugin SDK headers; see [THIRD-PARTY.md](THIRD-PARTY.md). The source is at
[github.com/utpauldas/link-plus](https://github.com/utpauldas/link-plus); each release there also
has a source zip with the parts of Ableton Link it was built from.

Version 0.2.
