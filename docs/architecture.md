# zen-revival Architecture

`zen-revival` is a native Linux / Steam Deck runtime and launcher for classic Android games (starting with **Zenonia 1–4**).

## Design Goals
1. **No Android VM required:** Load Android native `.so` libraries directly on Linux/SteamOS with native SDL2 + OpenGL rendering and native Steam Deck gamepad support.
2. **Reusable Core Runtime (`runtime/`):** Keep all Android-generic pieces (ELF loading, Bionic ABI shims, Fake JNI, GLES bridge, APK VFS, symbol hooks, SDL2 host loop) decoupled from game-specific code so new games only need a thin plugin.
3. **Pluggable CPU Backends:**
   - **x86 Native Backend (`ElfLoader`):** Directly maps and relocates 32-bit `x86` Android `.so` libraries (e.g., Zenonia 3's `lib/x86/libgameDSO.so`) at native speed.
   - **ARM32 Backend (Planned):** Runs ARM-only Android `.so` libraries (Zenonia 1, 2, 4, and other classic Android titles) against the exact same host runtime.
4. **Clean Handheld UX:** Runtime symbol hooking disables on-screen touch controls (such as `GVUIController::Draw()` in Zenonia 3) while preserving HUD elements (HP/SP bars, minimap, quickslots) and crisp aspect-corrected scaling (5:3 pillarbox on the Steam Deck's 1280×800 display).

## Modules
- `runtime/src/elf_loader.cpp` — 32-bit x86 `ET_DYN` ELF mapper, relocator, constructor runner, and runtime function patcher.
- `runtime/src/bionic_shim.cpp` — Bionic-to-glibc ABI translation (`__errno`, `__android_log_print`, Bionic `struct stat`, `/data/data/` save redirection, offline-safe socket stubs).
- `runtime/src/jni_env.cpp` — Self-contained `JNIEnv` and `JavaVM` implementation with dynamic method dispatch.
- `runtime/src/gles1_bridge.cpp` — OpenGL ES 1.1 → Desktop OpenGL Compatibility bridge with host-managed pillarbox viewport.
- `runtime/src/apk_vfs.cpp` — Zero-dependency ZIP/APK asset reader (using `zlib`) + isolated per-game save storage (`~/.local/share/zen-revival/saves/<game_id>/`).
- `runtime/src/host_app.cpp` — SDL2 window, OpenGL context, aspect-ratio viewport, mouse/touch/keyboard/Steam Deck controller loop.
- `games/zenonia3/` — Zenonia 3 plugin (`com/gamevil/nexus2/Natives` JNI callbacks, gamepad → `handleCletEvent`, `GVUIController::Draw` patch).
