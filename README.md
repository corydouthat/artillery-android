# artillery-android

A 2D artillery game for Android, written in C++ with SDL3 — built entirely
**on-device in Termux**, with no Android Studio and no NDK. Two tanks take
turns lobbing weapons at each other across a destructible pixel terrain.

![cluster bomb airburst](docs/cluster_airburst.png)

## Features

- **Destructible pixel terrain** — every pixel is independently solid or empty,
  carved by explosions and tunneled by digger rounds.
- **Rigid-body tanks** — linear + angular state, terrain footprint contact,
  bounce, friction, and impulse-at-point so explosions can send tanks tumbling.
- **Particle physics** — debris settles back into terrain, smoke rises, fire
  applies damage-over-time, sparks and dust react to gravity.
- **Six weapons**, all data-driven from `src/weapons/weapon.hpp`:
  | Weapon  | Style                                            |
  |---------|--------------------------------------------------|
  | Shell   | Standard direct arc                              |
  | Heavy   | Slow high-arc mortar, huge knockback             |
  | Cluster | Airbursts mid-arc into 6 fragments               |
  | Napalm  | Lingering fire, kills via DoT                    |
  | Railgun | Hitscan beam, instant damage                     |
  | Digger  | Drills a vertical tunnel                         |
- **Hot-seat two-player** — touch controls with drag-to-aim, drag-to-power,
  fire button, and weapon-cycle button.
- **PNG test harness** (`artillery_test`) — every weapon and physics scenario
  renders to `output/*.png` with a quantitative summary, so the game can be
  iterated on without rebuilding the APK.

## Repo layout

```
src/
  main.cpp              PNG test harness — runs every scene, writes output/
  game_android.cpp      SDL3 Android entrypoint (touch UI, turn loop)
  game.cpp              Older desktop entrypoint (kept for reference)
  entities/tank.hpp     Rigid-body tank
  physics/
    body.hpp            Velocity-Verlet body
    particles.hpp       Pool-based particle system
    world.hpp           Projectiles, explosions, beams, knockback
  terrain/pixel_map.hpp Destructible pixel grid + terrain generator
  weapons/weapon.hpp    Data-driven weapon definitions
extern/
  SDL/                  SDL3 (git submodule)
  libraries/            Math library — Vec2 etc. (git submodule)
  stb/                  stb_image_write (vendored)
android-build/          Gradle project — pre-built libs go in app/libs/arm64-v8a/
android/                Manifest + Java sources for the manual (no-Gradle) build
build_apk.sh            Manual APK build pipeline (backup, no Gradle)
BUILD_NOTES.md          Everything you need to know about the Termux build
CLAUDE.md               Project notes for the Claude Code agent
```

## Quick start

### Clone

```bash
git clone --recursive https://github.com/corydouthat/artillery-android.git
cd artillery-android
```

(Submodules `extern/SDL` and `extern/libraries` are required.)

### PNG test harness (fast feedback loop)

No SDL needed — pure CPU rendering to PNG.

```bash
mkdir -p build && cd build
cmake ..
make artillery_test
cd .. && ./build/artillery_test
# Renders output/scene_*.png and prints damage / range / knockback stats.
```

### Android APK (Termux build)

```bash
# 1. Build SDL3 once (slow)
mkdir -p build-sdl && cd build-sdl
cmake ../extern/SDL -DCMAKE_BUILD_TYPE=Release \
  -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF \
  -DSDL_SYSTEM_ICONV=OFF -DSDL_LIBICONV=OFF
cmake --build . --target SDL3-shared -j4
cd ..

# 2. Stage native libs
mkdir -p android-build/app/libs/arm64-v8a
cp build-sdl/libSDL3.so android-build/app/libs/arm64-v8a/
clang++ -shared -fPIC -O2 \
  -I src -I extern/libraries/src \
  -I extern/SDL/include -I build-sdl/include -I build-sdl/include-config-release \
  -L build-sdl \
  -o android-build/app/libs/arm64-v8a/libmain.so \
  src/game_android.cpp \
  -lSDL3 -lm -llog -Wl,-rpath,'$ORIGIN'

# 3. Patch sonames + bundle Termux runtime libs
cd android-build/app/libs/arm64-v8a
patchelf --replace-needed libSDL3.so.0       libSDL3.so       libmain.so
patchelf --replace-needed libGLESv2.so.2     libGLESv2.so     libSDL3.so
patchelf --replace-needed libGLESv1_CM.so.1  libGLESv1_CM.so  libSDL3.so
cp /data/data/com.termux/files/usr/lib/libc++_shared.so .
cp /data/data/com.termux/files/usr/lib/libiconv.so .
cd ../../../..

# 4. Gradle
cd android-build && gradle assembleDebug && cd ..

# 5. Install (SELinux blocks pm install / termux-open from app data dir,
#    so copy to shared storage and install via the device's file manager)
cp android-build/app/build/outputs/apk/debug/app-debug.apk \
   /storage/emulated/0/Download/artillery-debug.apk
```

**Read [BUILD_NOTES.md](BUILD_NOTES.md) before changing anything in the build.**
Every step above exists to work around something subtle (Termux soname
versioning, JDK/d8 version mismatch, aapt2 vs SDK 35, SELinux on `pm install`,
etc.).

## Controls

| Action       | Touch                                       |
|--------------|---------------------------------------------|
| Aim          | Drag vertically on the **left** third       |
| Power        | Drag vertically on the **right** third      |
| Fire         | Tap the **FIRE** button (top center)        |
| Cycle weapon | Tap the weapon button (top right)           |
| Reset round  | Tap the small **R** in the top-left corner  |

## Requirements

- Termux on aarch64 Android with `clang`, `cmake`, `patchelf`, `openjdk-17`,
  `aapt2`, `gradle`, `pkg-config`.
- An Android SDK at `~/android-sdk/` with `platforms/android-34/` and
  `build-tools/34.0.0/` installed (SDK 35+ does not work — see BUILD_NOTES).

## License

TBD.
