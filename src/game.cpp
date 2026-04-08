// game.cpp
// SDL3 + OpenGL ES interactive artillery test
// Controls:
//   Left/Right arrows: adjust aim angle
//   Up/Down arrows: adjust power
//   Space: fire
//   R: reset terrain
//   Q/Escape: quit

#include <cstdio>
#include <cmath>
#include <cstring>
#include <vector>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "vec.hpp"
#include "terrain/pixel_map.hpp"
#include "physics/body.hpp"
#include "physics/world.hpp"

static const int WINDOW_WIDTH = 800;
static const int WINDOW_HEIGHT = 500;
static const int TERRAIN_WIDTH = 800;
static const int TERRAIN_HEIGHT = 500;
static const float DT = 1.0f / 60.0f;

struct GameState
{
    PixelMap terrain;
    World world;

    // Player
    Vec2f playerPos;
    float aimAngle;  // radians
    float power;

    // Trail history
    std::vector<Vec2f> trails;

    // SDL rendering
    SDL_Window* window;
    SDL_Renderer* renderer;
    SDL_Texture* terrainTex;
    SDL_Texture* frameTex;

    bool running;
    bool needsTerrainUpdate;
};

void resetGame(GameState& gs)
{
    gs.terrain = PixelMap(TERRAIN_WIDTH, TERRAIN_HEIGHT);
    gs.terrain.generateTerrain(TERRAIN_HEIGHT / 3, 50, 5);

    gs.world = World();
    gs.world.setTerrain(&gs.terrain);
    gs.world.gravity = Vec2f(0.0f, -200.0f);
    gs.world.drag = 0.008f;
    gs.world.explosionRadius = 22.0f;

    // Place player on left side of terrain
    int px = 60;
    gs.playerPos = Vec2f((float)px, (float)gs.terrain.surfaceY(px) + 1.0f);
    gs.aimAngle = 60.0f * M_PI / 180.0f;
    gs.power = 220.0f;

    gs.trails.clear();
    gs.needsTerrainUpdate = true;
}

// Render the scene into an RGBA pixel buffer, then upload to texture
void renderScene(GameState& gs)
{
    int W = TERRAIN_WIDTH;
    int H = TERRAIN_HEIGHT;

    // We'll draw into the frameTex pixel by pixel
    void* texPixels;
    int pitch;
    SDL_LockTexture(gs.frameTex, nullptr, &texPixels, &pitch);
    uint8_t* pixels = (uint8_t*)texPixels;

    // Sky gradient
    for (int y = 0; y < H; y++)
    {
        int imgY = H - 1 - y; // flip: our y=0 is bottom, texture y=0 is top
        float t = (float)y / H;
        uint8_t skyR = (uint8_t)(30 + 50 * t);
        uint8_t skyG = (uint8_t)(60 + 100 * t);
        uint8_t skyB = (uint8_t)(120 + 135 * t);

        uint8_t* row = pixels + imgY * pitch;
        for (int x = 0; x < W; x++)
        {
            int idx = x * 4;
            row[idx + 0] = skyR;
            row[idx + 1] = skyG;
            row[idx + 2] = skyB;
            row[idx + 3] = 255;
        }
    }

    // Terrain
    for (int y = 0; y < H; y++)
    {
        int imgY = H - 1 - y;
        uint8_t* row = pixels + imgY * pitch;
        for (int x = 0; x < W; x++)
        {
            if (gs.terrain.isSolid(x, y))
            {
                const Pixel& p = gs.terrain.at(x, y);
                int idx = x * 4;
                row[idx + 0] = p.r;
                row[idx + 1] = p.g;
                row[idx + 2] = p.b;
                row[idx + 3] = 255;
            }
        }
    }

    // Helper to plot a pixel (with y-flip and bounds check)
    auto plot = [&](int x, int y, uint8_t r, uint8_t g, uint8_t b)
    {
        if (x < 0 || x >= W || y < 0 || y >= H) return;
        int imgY = H - 1 - y;
        uint8_t* row = pixels + imgY * pitch;
        int idx = x * 4;
        row[idx + 0] = r;
        row[idx + 1] = g;
        row[idx + 2] = b;
        row[idx + 3] = 255;
    };

    auto plotBlend = [&](int x, int y, uint8_t r, uint8_t g, uint8_t b, float alpha)
    {
        if (x < 0 || x >= W || y < 0 || y >= H) return;
        int imgY = H - 1 - y;
        uint8_t* row = pixels + imgY * pitch;
        int idx = x * 4;
        row[idx + 0] = (uint8_t)(r * alpha + row[idx + 0] * (1 - alpha));
        row[idx + 1] = (uint8_t)(g * alpha + row[idx + 1] * (1 - alpha));
        row[idx + 2] = (uint8_t)(b * alpha + row[idx + 2] * (1 - alpha));
        row[idx + 3] = 255;
    };

    // Trails
    for (const auto& tp : gs.trails)
    {
        plot((int)roundf(tp.x), (int)roundf(tp.y), 255, 255, 200);
    }

    // Active projectiles
    for (const auto& proj : gs.world.projectiles)
    {
        int cx = (int)roundf(proj.pos.x);
        int cy = (int)roundf(proj.pos.y);
        int r = 3;
        for (int dy = -r; dy <= r; dy++)
            for (int dx = -r; dx <= r; dx++)
                if (dx * dx + dy * dy <= r * r)
                    plot(cx + dx, cy + dy, 255, 220, 50);
    }

    // Explosions
    for (const auto& exp : gs.world.explosions)
    {
        int cx = (int)roundf(exp.pos.x);
        int cy = (int)roundf(exp.pos.y);
        int r = (int)ceilf(exp.radius);
        float r2 = exp.radius * exp.radius;
        for (int dy = -r; dy <= r; dy++)
            for (int dx = -r; dx <= r; dx++)
            {
                float d2 = (float)(dx * dx + dy * dy);
                if (d2 <= r2)
                {
                    float t = 1.0f - sqrtf(d2 / r2);
                    plotBlend(cx + dx, cy + dy, 255, 160, 30, t * 0.8f);
                }
            }
    }

    // Player tank (simple triangle)
    {
        int tx = (int)roundf(gs.playerPos.x);
        int ty = (int)roundf(gs.playerPos.y);

        // Tank body
        for (int dy = 0; dy < 6; dy++)
            for (int dx = -6; dx <= 6; dx++)
                plot(tx + dx, ty + dy, 80, 80, 200);

        // Barrel (aim line)
        float barrelLen = 18.0f;
        for (float t = 0; t < barrelLen; t += 0.5f)
        {
            int bx = tx + (int)roundf(cosf(gs.aimAngle) * t);
            int by = ty + 4 + (int)roundf(sinf(gs.aimAngle) * t);
            plot(bx, by, 200, 200, 220);
            plot(bx + 1, by, 200, 200, 220);
        }
    }

    // HUD: aim angle and power (draw as text-like blocks at top-left)
    // Simple approach: just draw colored bars
    {
        // Power bar background
        for (int y = H - 20; y < H - 10; y++)
            for (int x = 10; x < 10 + 200; x++)
                plot(x, H - 1 - (H - 1 - y), 40, 40, 40); // dark bg

        // Power bar fill
        int fillW = (int)(gs.power / 400.0f * 200.0f);
        for (int y = H - 20; y < H - 10; y++)
            for (int x = 10; x < 10 + fillW; x++)
                plot(x, H - 1 - (H - 1 - y), 220, 60, 60);

        // Angle indicator arc
        int arcCx = 60, arcCy = H - 40;
        int arcR = 20;
        for (float a = 0; a < M_PI; a += 0.02f)
        {
            int ax = arcCx + (int)roundf(cosf(a) * arcR);
            int ay = arcCy + (int)roundf(sinf(a) * arcR);
            plot(ax, H - 1 - (H - 1 - ay), 80, 80, 80);
        }
        // Angle needle
        for (float t = 0; t < (float)arcR; t += 0.5f)
        {
            int ax = arcCx + (int)roundf(cosf(gs.aimAngle) * t);
            int ay = arcCy + (int)roundf(sinf(gs.aimAngle) * t);
            plot(ax, H - 1 - (H - 1 - ay), 255, 255, 100);
        }
    }

    SDL_UnlockTexture(gs.frameTex);

    // Render texture to screen
    SDL_RenderClear(gs.renderer);
    SDL_RenderTexture(gs.renderer, gs.frameTex, nullptr, nullptr);
    SDL_RenderPresent(gs.renderer);
}

int main(int argc, char* argv[])
{
    (void)argc; (void)argv;

    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    SDL_Window* window = SDL_CreateWindow(
        "Artillery Test",
        WINDOW_WIDTH, WINDOW_HEIGHT,
        0
    );
    if (!window)
    {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer)
    {
        fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    // Create streaming texture for software rendering
    SDL_Texture* frameTex = SDL_CreateTexture(
        renderer,
        SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_STREAMING,
        TERRAIN_WIDTH, TERRAIN_HEIGHT
    );
    if (!frameTex)
    {
        fprintf(stderr, "SDL_CreateTexture failed: %s\n", SDL_GetError());
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    GameState gs;
    gs.window = window;
    gs.renderer = renderer;
    gs.frameTex = frameTex;
    gs.running = true;

    resetGame(gs);

    printf("Controls:\n");
    printf("  Left/Right: adjust aim angle\n");
    printf("  Up/Down: adjust power\n");
    printf("  Space: fire\n");
    printf("  R: reset terrain\n");
    printf("  Q/Escape: quit\n");

    Uint64 lastTime = SDL_GetTicksNS();

    while (gs.running)
    {
        // Handle events
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            if (event.type == SDL_EVENT_QUIT)
            {
                gs.running = false;
            }
            else if (event.type == SDL_EVENT_KEY_DOWN)
            {
                switch (event.key.scancode)
                {
                    case SDL_SCANCODE_ESCAPE:
                    case SDL_SCANCODE_Q:
                        gs.running = false;
                        break;

                    case SDL_SCANCODE_SPACE:
                    {
                        // Fire projectile
                        Vec2f muzzle(
                            gs.playerPos.x + cosf(gs.aimAngle) * 20.0f,
                            gs.playerPos.y + 4.0f + sinf(gs.aimAngle) * 20.0f
                        );
                        Vec2f vel(
                            cosf(gs.aimAngle) * gs.power,
                            sinf(gs.aimAngle) * gs.power
                        );
                        gs.world.launch(muzzle, vel);
                        break;
                    }

                    case SDL_SCANCODE_R:
                        resetGame(gs);
                        break;

                    default:
                        break;
                }
            }
        }

        // Continuous key state for smooth aiming
        const bool* keys = SDL_GetKeyboardState(nullptr);
        if (keys[SDL_SCANCODE_LEFT])
            gs.aimAngle += 1.5f * DT;
        if (keys[SDL_SCANCODE_RIGHT])
            gs.aimAngle -= 1.5f * DT;
        if (keys[SDL_SCANCODE_UP])
            gs.power += 150.0f * DT;
        if (keys[SDL_SCANCODE_DOWN])
            gs.power -= 150.0f * DT;

        // Clamp
        if (gs.aimAngle < 0.05f) gs.aimAngle = 0.05f;
        if (gs.aimAngle > M_PI - 0.05f) gs.aimAngle = M_PI - 0.05f;
        if (gs.power < 50.0f) gs.power = 50.0f;
        if (gs.power > 400.0f) gs.power = 400.0f;

        // Record trails
        for (const auto& p : gs.world.projectiles)
            gs.trails.push_back(p.pos);

        // Physics step
        gs.world.step(DT);

        // Render
        renderScene(gs);

        // Frame timing (~60 FPS)
        Uint64 now = SDL_GetTicksNS();
        Uint64 elapsed = now - lastTime;
        Uint64 targetNS = (Uint64)(DT * 1e9f);
        if (elapsed < targetNS)
            SDL_DelayNS(targetNS - elapsed);
        lastTime = SDL_GetTicksNS();
    }

    SDL_DestroyTexture(frameTex);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();

    return 0;
}
