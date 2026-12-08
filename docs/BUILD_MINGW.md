# Windows exe cross-built on Linux (MinGW-w64, Clang)

A fork-only way to make `SpeedBreaker.exe` without Windows or the Visual Studio tools: Clang's
GNU driver against MinGW-w64, linked with lld, every library static (the exe needs only the
system's `vulkan-1.dll`, which the GPU driver installs). The official Windows build stays
clang-cl's (README, CMakePresets.json); this one differs from it in:

- the C runtime is `msvcrt.dll` (Ubuntu's MinGW-w64 default) instead of the UCRT, and the C++
  runtime GCC's libstdc++ with winpthreads, statically linked; the runtime is compiled with
  `-femulated-tls`, as that libstdc++ was (else `std::call_once` doesn't link);
- the crash report's stack walk is not guarded by `__try` (MinGW's Clang has no SEH blocks), and
  abort() keeps msvcrt's own behaviour (no `_set_abort_behavior`);
- no debug information (Clang 18 crashes writing CodeView for emulated TLS): the PDB lld writes
  holds the function names only, enough for crash reports' stacks.

Ubuntu 24.04:

```sh
sudo apt install clang lld llvm-18 cmake ninja-build nasm mingw-w64 g++-mingw-w64-x86-64-posix
scripts/setup_tools.sh                     # or only XenonRecomp, as in the README
mkdir -p ppc && tools/XenonRecomp/build/XenonRecomp/XenonRecomp config/nfsmw.toml tools/XenonRecomp/XenonUtils/ppc_context.h
scripts/windows/cross_build_mingw.sh ../sb-deps build/mingw -DSB_EXE_NAME=SpeedBreaker
```

The exe and its PDB land in `build/mingw/runtime/`. `-DSB_EXE_NAME=<name>` names both, so a
test build can sit beside a player's own `SpeedBreaker.exe` and share its portable folder.
