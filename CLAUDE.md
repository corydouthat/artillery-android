# Artillery game — Claude context

A turn-based artillery game (Scorched Earth / Gorillas style) in C++ with
SDL3, built and deployed entirely from Termux on an aarch64 Android phone.
Long-term goal: small-planet combat with jump-between-planets mechanics and
destructible voxel/pixel terrain.

## Project docs

Organized as separate markdown files so each topic stays focused. Read the
relevant ones before working in that area.

- **[BUILD_NOTES.md](BUILD_NOTES.md)** — Termux Android APK build pipeline.
  **Read this before touching anything build-related.** Covers the SDK 34
  requirement, no-NDK strategy, the three `patchelf` fixes for Termux-built
  `.so` files, JDK 17 / d8 quirks, and the install-from-shared-storage
  workaround for SELinux.

(Add new topic docs here as the project grows.)

## Conventions

- **Math:** uses the user's own header-only library at `extern/libraries/`
  (https://github.com/corydouthat/libraries). `Vec2f` uses `*` for dot
  product, `%` for cross product, and `norm()` returns a normalized copy
  (does not mutate). Match these conventions in new code.
- **Physics:** Velocity Verlet integration with quadratic air drag. Pixel
  collision against the terrain bitmap, not analytical shapes.
- **Rendering:** SDL3 software renderer (streaming texture) for now; OpenGL
  ES path may come later.
- **Platform targets:** Android (primary, landscape only) via
  `src/game_android.cpp`; desktop/X11 (`src/game.cpp`) and a headless PNG
  test harness (`src/main.cpp`) are kept for development.

## Layout

```
src/
  physics/        # body.hpp, world.hpp — Verlet, gravity, drag, collision
  terrain/        # pixel_map.hpp — RGBA grid, destroyCircle, surfaceY
  game_android.cpp  # SDL3 Android entry point with touch controls
  game.cpp          # SDL3 desktop version (keyboard)
  main.cpp          # PNG test harness, no SDL
extern/
  libraries/      # submodule: user's math library
  SDL/            # submodule: SDL3 release-3.4.4
  stb/            # stb_image_write.h
android-build/    # Gradle project (see BUILD_NOTES.md)
build_apk.sh      # manual no-Gradle build path (backup)
build-sdl/        # SDL3 build output (libSDL3.so lives here)
```
