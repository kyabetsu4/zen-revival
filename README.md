# zen-revival

A native **Steam Deck / Linux** runtime and launcher for classic Android games, starting with **Zenonia 1–4** (bring your own APKs).

Instead of running a heavy Android VM, `zen-revival` loads the original Android `.so` game libraries directly on Linux with:
- **Reusable Android Native Runtime (`runtime/`)**: Custom ELF loader + Bionic-to-glibc ABI shims, Fake JNI (`JNIEnv`/`JavaVM`), OpenGL ES 1.1 → Desktop OpenGL bridge, direct APK asset VFS, isolated per-game save directories, and symbol-level hooking.
- **Native Steam Deck Experience**: SDL2 + OpenGL windowing, crisp pixel-art aspect ratio scaling (e.g. 5:3 pillarbox), native Steam Deck gamepad support, and runtime hooks to **hide on-screen touch controls** (`GVUIController`).
- **Modular Game Plugins (`games/`)**: Clean per-game JNI/input/hook bindings—starting with **Zenonia 3** (`x86` native backend), then expanding to **Zenonia 1, 2, and 4** (with an `arm32` backend for ARM-only APKs) and other classic Android titles.

## Roadmap
1. **Milestone 1 (In Progress):** Zenonia 3 native x86 bring-up on Steam Deck (graphics, assets, saves, gamepad, touch-UI removal, audio).
2. **Milestone 2:** Controller-friendly Steam Deck launcher for Zenonia 1–4 (BYO APK import, display/UI toggles, save management).
3. **Milestone 3:** ARM32 backend for Zenonia 1, 2, and 4 (and general classic Android `.so` games).

## Legal
This repository contains **no copyrighted game files, APKs, or assets**. You must supply your own legally obtained APK files.
