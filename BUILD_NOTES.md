# Building Android APKs from Termux (no Android Studio, no NDK)

This project builds an SDL3 Android game entirely from Termux on an aarch64
phone — no Android Studio, no working NDK, no x86 emulation. Everything below
was learned the hard way; read this before touching the build.

## Toolchain layout

| Component        | Source                                            | Notes |
|------------------|---------------------------------------------------|-------|
| C/C++ compiler   | Termux `clang` / `clang++`                        | Already targets `aarch64-linux-android24`. Do **not** use the NDK clang — its prebuilts are x86_64 and the sysroot is incompatible with Termux's clang 21. |
| Java compiler    | **JDK 17** (`pkg install openjdk-17`)             | JDK 21 javac output crashes Termux's `d8`. Always compile with `-source 8 -target 8`. |
| DEX              | `build-tools/34.0.0/lib/d8.jar`                   | Run via `java -cp .../d8.jar com.android.tools.r8.D8`. |
| Resource compiler| Termux's native `aapt2` (`pkg install aapt2`)     | **Only works with platform 34 or older.** SDK 35+ resource tables make it bail with "failed to load include path". |
| Signing          | `apksigner` from build-tools                      | Debug keystore checked into project root (`debug.keystore`, pass `android`). |
| Gradle           | Termux `gradle` package                           | AGP 8.7.3, configured to skip NDK entirely. |

`android-sdk` lives at `~/android-sdk/` with `platforms/android-34/` (the only
platform that works) and `build-tools/34.0.0/`.

## Hard rules (each one cost hours to learn)

1. **`compileSdkVersion = 34`, `targetSdkVersion = 34`.** Not 35. Termux's
   aapt2 cannot parse newer resource tables. Same applies to manual `aapt2 link`
   invocations — always pass `-I ~/android-sdk/platforms/android-34/android.jar`.
2. **Set `android.aapt2FromMavenOverride=/data/data/com.termux/files/usr/bin/aapt2`**
   in `gradle.properties` so Gradle uses Termux's native arm64 aapt2 instead of
   downloading the x86_64 binary from Maven (which won't run).
3. **Skip the NDK entirely.** Pre-build all native `.so` files with Termux's
   clang and drop them in `app/libs/arm64-v8a/`. Tell Gradle:
   ```gradle
   sourceSets.main.jniLibs.srcDirs = ['libs']
   ```
   Do **not** configure `externalNativeBuild`/`cmake` blocks — the NDK toolchain
   is broken on this device.
4. **Compile Java with JDK 17, target 8.** Anything newer breaks d8.
5. **Exclude `HIDDeviceBLESteam*` classes from d8.** They crash it. In the
   manual build script we filter the input file list with
   `grep -v HIDDeviceBLESteam`. (Gradle's d8 handles them fine; this only
   matters for the manual `build_apk.sh` path.)
6. **Use `android.useAndroidX=false`** in `gradle.properties` — SDL3's bundled
   `org.libsdl.app` Java classes use the legacy support APIs.

## Native library gotchas (the worst part)

Termux's clang produces `.so` files that **will not load on stock Android**
out of the box, for three independent reasons:

### a) Versioned GL sonames

Termux's `libGLESv2.so` has soname `libGLESv2.so.2` (and `libGLESv1_CM.so` →
`libGLESv1_CM.so.1`). Stock Android only ships unversioned names. After
linking, fix it:

```bash
patchelf --replace-needed libGLESv2.so.2    libGLESv2.so    libSDL3.so
patchelf --replace-needed libGLESv1_CM.so.1 libGLESv1_CM.so libSDL3.so
```

(`pkg install patchelf`.)

### b) `libc++_shared.so`

Termux's clang links C++ code against `libc++_shared.so`, which is **not** on
stock Android. But Termux's copy of `libc++_shared.so` only depends on
`libc/libm/libdl` — all standard Android libs — so we can simply bundle it:

```bash
cp /data/data/com.termux/files/usr/lib/libc++_shared.so app/libs/arm64-v8a/
```

Static linking (`-static-libstdc++`) is unreliable: SDL3's CMake explicitly
adds `-lc++_shared` to the link line and the flag gets ignored.

### c) `libiconv.so`

SDL3 picks up Termux's libiconv by default, even with `SDL_SYSTEM_ICONV=OFF`
(the dependency comes in transitively somewhere). Same fix — Termux's
`libiconv.so` only depends on libc, so bundle it:

```bash
cp /data/data/com.termux/files/usr/lib/libiconv.so app/libs/arm64-v8a/
```

### Verifying

Always check the final dependency list before packaging:

```bash
readelf -d app/libs/arm64-v8a/libSDL3.so | grep NEEDED
```

Every `NEEDED` entry must be either a stock Android system lib (`libc`, `libm`,
`libdl`, `liblog`, `libandroid`, `libGLESv1_CM`, `libGLESv2`, `libOpenSLES`,
`libEGL`, `libvulkan`) or a `.so` file you've placed next to it in the same
`arm64-v8a/` directory.

## Installing the APK

`pm install` and `termux-open` from `~` both fail because of SELinux: the
system_server has no read access to Termux's app data dir
(`u:object_r:fuse:s0` denied to `u:r:system_server:s0`).

**The only reliable path:** copy the APK to real shared storage and open it
from a file manager.

```bash
termux-setup-storage  # one-time, grants storage permission
cp app/build/outputs/apk/debug/app-debug.apk /storage/emulated/0/Download/artillery-debug.apk
```

Then in the device's Files app: Downloads → tap the APK → install. Do **not**
try `termux-open` on a path under `~/storage/...` — it gives "problem parsing"
even though the APK is fine, because the content URI handoff loses something.

## Build commands

```bash
# 1. Build SDL3 once (slow)
cd ~/artillery-game && mkdir -p build-sdl && cd build-sdl
cmake ../extern/SDL -DCMAKE_BUILD_TYPE=Release \
    -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF \
    -DSDL_SYSTEM_ICONV=OFF -DSDL_LIBICONV=OFF
cmake --build . --target SDL3-shared -j4

# 2. Build the game's native lib + stage native libs
cd ~/artillery-game
mkdir -p android-build/app/libs/arm64-v8a
cp build-sdl/libSDL3.so android-build/app/libs/arm64-v8a/
clang++ -shared -fPIC -O2 \
    -I src -I extern/libraries/src \
    -I extern/SDL/include -I build-sdl/include -I build-sdl/include-config-release \
    -L build-sdl \
    -o android-build/app/libs/arm64-v8a/libmain.so \
    src/game_android.cpp \
    -lSDL3 -lm -llog -Wl,-rpath,'$ORIGIN'

# 3. Patch sonames + bundle runtime libs
cd android-build/app/libs/arm64-v8a
patchelf --replace-needed libGLESv2.so.2    libGLESv2.so    libSDL3.so
patchelf --replace-needed libGLESv1_CM.so.1 libGLESv1_CM.so libSDL3.so
cp /data/data/com.termux/files/usr/lib/libc++_shared.so .
cp /data/data/com.termux/files/usr/lib/libiconv.so .

# 4. Gradle build
cd ~/artillery-game/android-build && gradle assembleDebug

# 5. Deploy
cp app/build/outputs/apk/debug/app-debug.apk \
   /storage/emulated/0/Download/artillery-debug.apk
# Then install from the device file manager.
```

## Project-specific notes

- **`app/build.gradle`** is intentionally minimal: no NDK block, jniLibs from
  `libs/`, SDL Java sources pulled in from `../../extern/SDL/android-project/...`.
- **Manifest:** activity is `org.libsdl.app.SDLActivity`,
  `android:screenOrientation="sensorLandscape"`, `launchMode="singleInstance"`.
- **`build_apk.sh`** at the repo root is a fully manual (no-Gradle) build path
  kept as a backup. It works but you have to filter HIDDeviceBLESteam classes
  out of the d8 input by hand.
