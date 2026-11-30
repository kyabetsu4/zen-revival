# zen-revival

A native **Steam Deck / Linux** and **Android (ARM64)** runtime and unified collection launcher for **Zenonia 1–4** (bring your own APKs).

Instead of running a heavy Android VM, `zen-revival` runs the original Android `.so` game libraries natively with:
- **Reusable Android Native Runtime (`runtime/`)**: Direct APK VFS, Fake JNI (`JNIEnv`/`JavaVM`), Unicorn ARM32 JIT (for ARM-only APKs and 64-bit-only Android 14+ devices), custom x86 ELF loader + Bionic shims (on Linux/Steam Deck), OpenGL ES 1.1 → Desktop GL 2.1 / GLES 2.0 bridge with Sharp Bilinear scaling, and SDL2 audio (`dr_mp3` + `stb_vorbis`).
- **4-Slice Diagonal Collection Launcher (`launcher/`)**: Controller- and touch-friendly launcher for Zenonia 1–4 with automatic APK discovery, per-game save isolation, and optional touch UI hiding.
- **Separate Releases**: GitHub Releases ship two independent downloads:
  - **`zen-revival-linux-x86-steamdeck.tar.gz`** — for Steam Deck / Linux
  - **`zen-revival-android-arm64.apk`** — for Android 7.0+ (`arm64-v8a`, including modern 64-bit-only Android 14/15/16 phones and handhelds like Odin / Retroid / Backbone)

## Installation

### Steam Deck / Linux
1. Download `zen-revival-linux-x86-steamdeck.tar.gz` from [Releases](https://github.com/kyabetsu4/zen-revival/releases) and extract it.
2. Place your legally obtained APKs in `~/.local/share/zen-revival/apks/`:
   - `Zenonia 1.apk`
   - `Zenonia 2.apk`
   - `Zenonia 3.apk`
   - `Zenonia 4.apk`
3. Run `./launch-zenonia.sh` (or add `launch-zenonia.sh` as a Non-Steam Game for Gaming Mode).

### Android (Phones & Handhelds)
1. Download and install `zen-revival-android-arm64.apk` from [Releases](https://github.com/kyabetsu4/zen-revival/releases).
2. Launch the app once so it creates its data folder, then place your APKs in:
   - `/Android/data/com.zenrevival.app/files/apks/` (`Zenonia 1.apk` – `Zenonia 4.apk`)
3. On phones without a controller, touch controls stay enabled automatically; on Android handhelds/controllers, touch UI hides automatically (toggleable with `X` in the launcher).

## Controls
- **D-Pad / Left Stick:** Move / Navigate launcher
- **A / B / X / Y / LB / RB:** Attack, Skills, Menus, Confirm/Cancel
- **Select + Start** (or Android Back gesture): Return to Collection Launcher

## Legal
This repository contains **no copyrighted game files, APKs, or assets**. You must supply your own legally obtained APK files.
