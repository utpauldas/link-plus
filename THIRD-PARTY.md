# Third-party code, tools and licences

## Inside Link+.dll

| What | Licence | How Link+ uses it |
|---|---|---|
| [Ableton Link](https://github.com/Ableton/link), commit `a8486ac` | Dual: GPLv2 or later, or Ableton's proprietary licence. Link+ takes the GPL (v2 or later, so it can be part of a GPLv3 program). | The Ableton Link session: tempo, beat, peers. Compiled in from its headers. Not kept in git; `dev\fetch.ps1` takes it at that commit, and the source zip of every release carries the parts Link+ is built from with their licences. |
| asio (standalone), inside Ableton Link's `modules/asio-standalone` | Boost Software License 1.0 | Ableton Link's networking. Compiled in, with Ableton Link. |
| libc++, libunwind and the mingw-w64 runtime, from llvm-mingw | Apache-2.0 with LLVM exception; the mingw-w64 runtime under permissive licences | The C++ library, linked in statically so that Link+ needs no DLL of the compiler's. |

## Not inside, needed to build

| What | Licence | Use |
|---|---|---|
| VirtualDJ 8 plugin SDK (`VirtualDJ8_SDK_20211003.zip`, [virtualdj.com/developers](https://www.virtualdj.com/wiki/Developers.html)) | The headers say "(c) Atomix Productions"; the zip has no licence text. Published by Atomix for anyone who makes VirtualDJ plugins. | `vdjPlugin8.h`, `vdjDsp8.h`: the plugin interface Link+ implements. Never kept in git, never copied into Link+'s files or its source zip; `dev\fetch.ps1` downloads it from virtualdj.com. |

## Build tools (not shipped)

| What | Licence |
|---|---|
| [llvm-mingw](https://github.com/mstorsjo/llvm-mingw) 20261202 (clang, lld, libc++, mingw-w64 headers and runtime) | Apache-2.0 with LLVM exception; mingw-w64 under permissive licences |
| [CMake](https://cmake.org) 4.5.1 | BSD-3-Clause |
| [Ninja](https://ninja-build.org) 1.13.2 | Apache-2.0 |

Ableton, Ableton Live and Ableton Link are trademarks of Ableton AG. Link+ is not made, endorsed
or supported by Ableton or by Atomix Productions.
