// game_android.cpp
// SDL3 Android artillery game — two-tank hot-seat with touch controls.
//
// Touch layout (landscape):
//   - Left third (drag vertical):  aim angle
//   - Right third (drag vertical): power
//   - Bottom-center button:        FIRE
//   - Top-right button:            cycle weapon
//   - Top-left button (small):     reset round
//
// Turn flow: TS_AIM -> (fire) TS_FIRING -> (world settles) -> switch player.

#include <cstdio>
#include <cmath>
#include <cstring>
#include <vector>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "vec.hpp"
#include "terrain/pixel_map.hpp"
#include "physics/body.hpp"
#include "physics/particles.hpp"
#include "physics/world.hpp"
#include "weapons/weapon.hpp"
#include "entities/tank.hpp"

static const float DT = 1.0f / 120.0f;

// Fixed game-world resolution — SDL upscales this to the screen.
static const int GAME_W = 960;
static const int GAME_H = 540;

enum TurnState { TS_AIM, TS_FIRING, TS_GAMEOVER };

struct ButtonRect { int x, y, w, h; };

struct GameState
{
    // SDL
    SDL_Window*   window;
    SDL_Renderer* renderer;
    SDL_Texture*  frameTex;
    int screenW, screenH;

    // World
    PixelMap terrain;
    World    world;
    Tank     tanks[2];

    // Turn logic
    int        currentPlayer;   // 0 or 1
    TurnState  turnState;
    float      resolveTimer;    // time since projectile fired
    int        winner;          // -1 none, 0 or 1 when decided

    // Touch tracking
    SDL_FingerID aimFinger;
    SDL_FingerID powerFinger;
    float aimStartY, powerStartY;
    float aimStartAngle, powerStartVal;

    // UI
    ButtonRect fireBtn;
    ButtonRect weaponBtn;
    ButtonRect resetBtn;

    // Trails (cleared each turn)
    std::vector<Vec2f> trails;

    bool running;
};

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------

static void layoutUI(GameState& gs)
{
    int btnH = GAME_H / 10;
    int btnW = GAME_W / 9;
    gs.fireBtn   = { GAME_W/2 - btnW/2, 8,        btnW, btnH };
    gs.weaponBtn = { GAME_W - btnW - 8, 8,        btnW, btnH };
    gs.resetBtn  = { 8,                 8,        btnW/2, btnH/2 };
}

static void resetRound(GameState& gs)
{
    gs.terrain = PixelMap(GAME_W, GAME_H);
    gs.terrain.generateTerrain(GAME_H / 3, 18, 4);

    gs.world = World();
    gs.world.setTerrain(&gs.terrain);

    // Tank 0 (left, blue)
    gs.tanks[0] = Tank();
    gs.tanks[0].colorR = 80; gs.tanks[0].colorG = 140; gs.tanks[0].colorB = 220;
    int x0 = GAME_W / 8;
    gs.tanks[0].pos = Vec2f((float)x0,
                            (float)gs.terrain.surfaceY(x0) + gs.tanks[0].halfHeight + 1);
    gs.tanks[0].aimAngle = 60.0f * (float)M_PI / 180.0f;
    gs.tanks[0].power = 460.0f;
    gs.tanks[0].weaponIdx = WK_SHELL;
    gs.tanks[0].recomputeInertia();

    // Tank 1 (right, red)
    gs.tanks[1] = Tank();
    gs.tanks[1].colorR = 220; gs.tanks[1].colorG = 80; gs.tanks[1].colorB = 80;
    int x1 = GAME_W - GAME_W / 8;
    gs.tanks[1].pos = Vec2f((float)x1,
                            (float)gs.terrain.surfaceY(x1) + gs.tanks[1].halfHeight + 1);
    gs.tanks[1].aimAngle = (float)M_PI - 60.0f * (float)M_PI / 180.0f;
    gs.tanks[1].power = 460.0f;
    gs.tanks[1].weaponIdx = WK_SHELL;
    gs.tanks[1].recomputeInertia();

    gs.world.addTank(&gs.tanks[0]);
    gs.world.addTank(&gs.tanks[1]);

    gs.currentPlayer = 0;
    gs.turnState = TS_AIM;
    gs.resolveTimer = 0;
    gs.winner = -1;
    gs.trails.clear();

    gs.aimFinger = 0;
    gs.powerFinger = 0;
}

// ---------------------------------------------------------------------------
// Turn logic
// ---------------------------------------------------------------------------

static void fire(GameState& gs)
{
    if (gs.turnState != TS_AIM) return;
    Tank& t = gs.tanks[gs.currentPlayer];
    if (!t.alive) return;

    Vec2f muzzle = t.muzzleWorld();
    Vec2f vel;
    const WeaponDef& def = weaponDef(t.weaponIdx);
    if (def.isInstant)
    {
        // For hitscan we pass direction; speed is ignored.
        vel = Vec2f(cosf(t.aimAngle), sinf(t.aimAngle));
    }
    else
    {
        vel = Vec2f(cosf(t.aimAngle) * t.power, sinf(t.aimAngle) * t.power);
    }
    gs.world.launchWeapon(t.weaponIdx, gs.currentPlayer, muzzle, vel);
    gs.turnState = TS_FIRING;
    gs.resolveTimer = 0.0f;
    gs.trails.clear();
}

static void cycleWeapon(GameState& gs)
{
    if (gs.turnState != TS_AIM) return;
    Tank& t = gs.tanks[gs.currentPlayer];
    t.weaponIdx = (t.weaponIdx + 1) % NUM_SELECTABLE_WEAPONS;
}

static void advanceTurn(GameState& gs)
{
    // Check for winner first
    if (!gs.tanks[0].alive || !gs.tanks[1].alive)
    {
        if (gs.tanks[0].alive)       gs.winner = 0;
        else if (gs.tanks[1].alive)  gs.winner = 1;
        else                         gs.winner = -1; // mutual
        gs.turnState = TS_GAMEOVER;
        return;
    }
    gs.currentPlayer = 1 - gs.currentPlayer;
    gs.turnState = TS_AIM;
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

static bool inRect(const ButtonRect& r, int x, int y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static void handleFinger(GameState& gs, SDL_Event& event)
{
    // Normalize touch coords to game-world pixel space
    int fx = (int)(event.tfinger.x * GAME_W);
    int fy = (int)(event.tfinger.y * GAME_H);
    // touch y is top-down; convert to game y (bottom-up) for world coords
    // UI buttons are specified in top-down space, so keep fy top-down for UI.
    int guiY = fy;                // top-down
    int worldY = GAME_H - 1 - fy; // bottom-up

    if (event.type == SDL_EVENT_FINGER_DOWN)
    {
        if (gs.turnState == TS_GAMEOVER)
        {
            if (inRect(gs.resetBtn, fx, guiY)) resetRound(gs);
            return;
        }

        // UI buttons take precedence
        if (inRect(gs.resetBtn, fx, guiY)) { resetRound(gs); return; }
        if (gs.turnState == TS_AIM)
        {
            if (inRect(gs.fireBtn,   fx, guiY)) { fire(gs);        return; }
            if (inRect(gs.weaponBtn, fx, guiY)) { cycleWeapon(gs); return; }
        }

        // Drag zones (only during aiming)
        if (gs.turnState != TS_AIM) return;
        Tank& t = gs.tanks[gs.currentPlayer];

        if (fx < GAME_W / 3 && gs.aimFinger == 0)
        {
            gs.aimFinger = event.tfinger.fingerID;
            gs.aimStartY = (float)worldY;
            gs.aimStartAngle = t.aimAngle;
        }
        else if (fx > (GAME_W * 2) / 3 && gs.powerFinger == 0)
        {
            gs.powerFinger = event.tfinger.fingerID;
            gs.powerStartY = (float)worldY;
            gs.powerStartVal = t.power;
        }
    }
    else if (event.type == SDL_EVENT_FINGER_MOTION)
    {
        if (gs.turnState != TS_AIM) return;
        Tank& t = gs.tanks[gs.currentPlayer];

        if (event.tfinger.fingerID == gs.aimFinger && gs.aimFinger != 0)
        {
            float dy = (float)worldY - gs.aimStartY; // up in world = positive
            float sensitivity = 2.0f / GAME_H;
            t.aimAngle = gs.aimStartAngle + dy * sensitivity;
            if (t.aimAngle < 0.05f)               t.aimAngle = 0.05f;
            if (t.aimAngle > (float)M_PI - 0.05f) t.aimAngle = (float)M_PI - 0.05f;
        }
        else if (event.tfinger.fingerID == gs.powerFinger && gs.powerFinger != 0)
        {
            float dy = (float)worldY - gs.powerStartY;
            float sensitivity = 600.0f / GAME_H;
            t.power = gs.powerStartVal + dy * sensitivity;
            if (t.power < 80.0f)  t.power = 80.0f;
            if (t.power > 700.0f) t.power = 700.0f;
        }
    }
    else if (event.type == SDL_EVENT_FINGER_UP)
    {
        if (event.tfinger.fingerID == gs.aimFinger)   gs.aimFinger = 0;
        if (event.tfinger.fingerID == gs.powerFinger) gs.powerFinger = 0;
    }
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

struct RenderCtx
{
    uint8_t* px;
    int pitch;
};

static inline void plot(RenderCtx& c, int x, int y, uint8_t r, uint8_t g, uint8_t b)
{
    if (x < 0 || x >= GAME_W || y < 0 || y >= GAME_H) return;
    int imgY = GAME_H - 1 - y;
    uint8_t* row = c.px + imgY * c.pitch;
    int idx = x * 4;
    row[idx + 0] = r; row[idx + 1] = g; row[idx + 2] = b; row[idx + 3] = 255;
}

static inline void plotBlend(RenderCtx& c, int x, int y, uint8_t r, uint8_t g, uint8_t b, float a)
{
    if (x < 0 || x >= GAME_W || y < 0 || y >= GAME_H) return;
    if (a > 1.0f) a = 1.0f; if (a < 0.0f) a = 0.0f;
    int imgY = GAME_H - 1 - y;
    uint8_t* row = c.px + imgY * c.pitch;
    int idx = x * 4;
    row[idx + 0] = (uint8_t)(r * a + row[idx + 0] * (1 - a));
    row[idx + 1] = (uint8_t)(g * a + row[idx + 1] * (1 - a));
    row[idx + 2] = (uint8_t)(b * a + row[idx + 2] * (1 - a));
    row[idx + 3] = 255;
}

// GUI-space plot (top-down y)
static inline void plotGui(RenderCtx& c, int x, int y, uint8_t r, uint8_t g, uint8_t b)
{
    if (x < 0 || x >= GAME_W || y < 0 || y >= GAME_H) return;
    uint8_t* row = c.px + y * c.pitch;
    int idx = x * 4;
    row[idx + 0] = r; row[idx + 1] = g; row[idx + 2] = b; row[idx + 3] = 255;
}

static void fillRectGui(RenderCtx& c, const ButtonRect& r,
                        uint8_t cr, uint8_t cg, uint8_t cb)
{
    for (int y = r.y; y < r.y + r.h; y++)
        for (int x = r.x; x < r.x + r.w; x++)
            plotGui(c, x, y, cr, cg, cb);
}

static void strokeRectGui(RenderCtx& c, const ButtonRect& r,
                          uint8_t cr, uint8_t cg, uint8_t cb)
{
    for (int x = r.x; x < r.x + r.w; x++)
    {
        plotGui(c, x, r.y, cr, cg, cb);
        plotGui(c, x, r.y + r.h - 1, cr, cg, cb);
    }
    for (int y = r.y; y < r.y + r.h; y++)
    {
        plotGui(c, r.x, y, cr, cg, cb);
        plotGui(c, r.x + r.w - 1, y, cr, cg, cb);
    }
}

static void drawLineGui(RenderCtx& c, int x0, int y0, int x1, int y1,
                        uint8_t r, uint8_t g, uint8_t b)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    while (true)
    {
        plotGui(c, x0, y0, r, g, b);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

// --- Tiny 5x7 bitmap font (digits + uppercase letters + a few punctuation) ---
static const char* GLYPH_CHARS =
    "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ :/-!.";
// Each glyph: 5 bytes, each byte = 1 column, bits 0..6 = top..bottom (7 rows)
static const uint8_t GLYPHS[][5] = {
    {0x3E,0x51,0x49,0x45,0x3E}, // 0
    {0x00,0x42,0x7F,0x40,0x00}, // 1
    {0x42,0x61,0x51,0x49,0x46}, // 2
    {0x21,0x41,0x45,0x4B,0x31}, // 3
    {0x18,0x14,0x12,0x7F,0x10}, // 4
    {0x27,0x45,0x45,0x45,0x39}, // 5
    {0x3C,0x4A,0x49,0x49,0x30}, // 6
    {0x01,0x71,0x09,0x05,0x03}, // 7
    {0x36,0x49,0x49,0x49,0x36}, // 8
    {0x06,0x49,0x49,0x29,0x1E}, // 9
    {0x7E,0x11,0x11,0x11,0x7E}, // A
    {0x7F,0x49,0x49,0x49,0x36}, // B
    {0x3E,0x41,0x41,0x41,0x22}, // C
    {0x7F,0x41,0x41,0x22,0x1C}, // D
    {0x7F,0x49,0x49,0x49,0x41}, // E
    {0x7F,0x09,0x09,0x09,0x01}, // F
    {0x3E,0x41,0x49,0x49,0x7A}, // G
    {0x7F,0x08,0x08,0x08,0x7F}, // H
    {0x00,0x41,0x7F,0x41,0x00}, // I
    {0x20,0x40,0x41,0x3F,0x01}, // J
    {0x7F,0x08,0x14,0x22,0x41}, // K
    {0x7F,0x40,0x40,0x40,0x40}, // L
    {0x7F,0x02,0x0C,0x02,0x7F}, // M
    {0x7F,0x04,0x08,0x10,0x7F}, // N
    {0x3E,0x41,0x41,0x41,0x3E}, // O
    {0x7F,0x09,0x09,0x09,0x06}, // P
    {0x3E,0x41,0x51,0x21,0x5E}, // Q
    {0x7F,0x09,0x19,0x29,0x46}, // R
    {0x46,0x49,0x49,0x49,0x31}, // S
    {0x01,0x01,0x7F,0x01,0x01}, // T
    {0x3F,0x40,0x40,0x40,0x3F}, // U
    {0x1F,0x20,0x40,0x20,0x1F}, // V
    {0x7F,0x20,0x18,0x20,0x7F}, // W
    {0x63,0x14,0x08,0x14,0x63}, // X
    {0x07,0x08,0x70,0x08,0x07}, // Y
    {0x61,0x51,0x49,0x45,0x43}, // Z
    {0x00,0x00,0x00,0x00,0x00}, // space
    {0x00,0x36,0x36,0x00,0x00}, // :
    {0x20,0x10,0x08,0x04,0x02}, // /
    {0x08,0x08,0x08,0x08,0x08}, // -
    {0x00,0x00,0x5F,0x00,0x00}, // !
    {0x00,0x60,0x60,0x00,0x00}, // .
};

static int glyphIndex(char c)
{
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    for (int i = 0; GLYPH_CHARS[i]; i++) if (GLYPH_CHARS[i] == c) return i;
    return -1;
}

static void drawCharGui(RenderCtx& c, int x, int y, char ch, int scale,
                        uint8_t r, uint8_t g, uint8_t b)
{
    int gi = glyphIndex(ch);
    if (gi < 0) return;
    const uint8_t* g5 = GLYPHS[gi];
    for (int col = 0; col < 5; col++)
    {
        uint8_t bits = g5[col];
        for (int row = 0; row < 7; row++)
        {
            if (bits & (1 << row))
            {
                for (int sy = 0; sy < scale; sy++)
                    for (int sx = 0; sx < scale; sx++)
                        plotGui(c, x + col*scale + sx, y + row*scale + sy, r, g, b);
            }
        }
    }
}

static void drawTextGui(RenderCtx& c, int x, int y, const char* s, int scale,
                        uint8_t r, uint8_t g, uint8_t b)
{
    int cx = x;
    while (*s)
    {
        drawCharGui(c, cx, y, *s, scale, r, g, b);
        cx += 6 * scale;
        s++;
    }
}

// ---- World rendering ----

static void drawSky(RenderCtx& c)
{
    for (int y = 0; y < GAME_H; y++)
    {
        float t = (float)y / GAME_H;
        uint8_t r = (uint8_t)(20 + 50 * t);
        uint8_t g = (uint8_t)(40 + 90 * t);
        uint8_t b = (uint8_t)(80 + 140 * t);
        int imgY = GAME_H - 1 - y;
        uint8_t* row = c.px + imgY * c.pitch;
        for (int x = 0; x < GAME_W; x++)
        {
            int idx = x * 4;
            row[idx+0] = r; row[idx+1] = g; row[idx+2] = b; row[idx+3] = 255;
        }
    }
}

static void drawTerrain(RenderCtx& c, const PixelMap& terrain)
{
    for (int y = 0; y < GAME_H; y++)
        for (int x = 0; x < GAME_W; x++)
            if (terrain.isSolid(x, y))
            {
                const Pixel& p = terrain.at(x, y);
                plot(c, x, y, p.r, p.g, p.b);
            }
}

static void drawTank(RenderCtx& c, const Tank& tank)
{
    if (!tank.alive)
    {
        for (int dy = -(int)tank.halfHeight; dy <= (int)tank.halfHeight; dy++)
            for (int dx = -(int)tank.halfWidth; dx <= (int)tank.halfWidth; dx++)
                plot(c, (int)tank.pos.x + dx, (int)tank.pos.y + dy, 60, 30, 30);
        return;
    }
    float ca = cosf(tank.angle), sa = sinf(tank.angle);
    int hw = (int)tank.halfWidth, hh = (int)tank.halfHeight;
    for (int dy = -hh; dy <= hh; dy++)
        for (int dx = -hw; dx <= hw; dx++)
        {
            float wx = tank.pos.x + dx * ca - dy * sa;
            float wy = tank.pos.y + dx * sa + dy * ca;
            float shade = 0.7f + 0.3f * ((float)(dy + hh) / (2 * hh + 1));
            plot(c, (int)roundf(wx), (int)roundf(wy),
                 (uint8_t)(tank.colorR * shade),
                 (uint8_t)(tank.colorG * shade),
                 (uint8_t)(tank.colorB * shade));
        }
    // Barrel in local frame
    float barrelLen = tank.halfWidth * 2.5f;
    float aimLocal = tank.aimAngle - tank.angle;
    for (float t = 0; t < barrelLen; t += 0.5f)
    {
        float lx = cosf(aimLocal) * t;
        float ly = sinf(aimLocal) * t + tank.halfHeight * 0.3f;
        float wx = tank.pos.x + lx * ca - ly * sa;
        float wy = tank.pos.y + lx * sa + ly * ca;
        plot(c, (int)roundf(wx),     (int)roundf(wy),     220, 220, 220);
        plot(c, (int)roundf(wx) + 1, (int)roundf(wy),     200, 200, 200);
    }
}

static void drawWorldFx(RenderCtx& c, const World& world)
{
    for (const auto& p : world.particles.particles)
    {
        if (!p.active) continue;
        float lf = p.life / p.maxLife;
        int x = (int)roundf(p.pos.x), y = (int)roundf(p.pos.y);
        switch (p.type)
        {
            case PT_DEBRIS: plot(c, x, y, p.r, p.g, p.b); break;
            case PT_SPARK:
                plotBlend(c, x,   y, p.r, p.g, p.b, lf);
                plotBlend(c, x+1, y, p.r, p.g, p.b, lf * 0.5f);
                break;
            case PT_SMOKE:
                plotBlend(c, x,   y,   p.r, p.g, p.b, lf * 0.6f);
                plotBlend(c, x+1, y,   p.r, p.g, p.b, lf * 0.4f);
                plotBlend(c, x,   y+1, p.r, p.g, p.b, lf * 0.4f);
                break;
            case PT_FIRE:
            {
                uint8_t fr = (uint8_t)(255 * (0.8f + 0.2f * lf));
                uint8_t fg = (uint8_t)(180 * lf);
                uint8_t fb = (uint8_t)(60 * lf * lf);
                plotBlend(c, x,   y,   fr, fg, fb, 0.9f);
                plotBlend(c, x+1, y,   fr, fg, fb, 0.6f);
                plotBlend(c, x,   y+1, fr, fg, fb, 0.6f);
                break;
            }
            case PT_DUST:
                plotBlend(c, x, y, p.r, p.g, p.b, lf * 0.5f);
                break;
        }
    }

    // Beams
    for (const auto& beam : world.beams)
    {
        float a = beam.life / beam.maxLife;
        int x0 = (int)beam.start.x, y0 = (int)beam.start.y;
        int x1 = (int)beam.end.x,   y1 = (int)beam.end.y;
        int steps = 200;
        for (int s = 0; s <= steps; s++)
        {
            float t = (float)s / steps;
            int hx = (int)(x0 + (x1 - x0) * t);
            int hy = (int)(y0 + (y1 - y0) * t);
            plot(c, hx, hy, beam.r, beam.g, beam.b);
            for (int dd = -1; dd <= 1; dd++)
            {
                plotBlend(c, hx + dd, hy, beam.r, beam.g, beam.b, 0.35f * a);
                plotBlend(c, hx, hy + dd, beam.r, beam.g, beam.b, 0.35f * a);
            }
        }
    }

    // Explosions
    for (const auto& e : world.explosions)
    {
        float a = e.life / e.maxLife;
        int cx = (int)roundf(e.pos.x), cy = (int)roundf(e.pos.y);
        int r = (int)ceilf(e.radius * (1.0f + (1.0f - a) * 0.5f));
        float r2 = (float)r * r;
        for (int dy = -r; dy <= r; dy++)
            for (int dx = -r; dx <= r; dx++)
            {
                float d2 = (float)(dx * dx + dy * dy);
                if (d2 <= r2)
                {
                    float t = 1.0f - sqrtf(d2 / r2);
                    plotBlend(c, cx + dx, cy + dy, e.r, e.g, e.b, t * a * 0.85f);
                }
            }
    }

    // Projectiles
    for (const auto& proj : world.projectiles)
    {
        const WeaponDef& def = weaponDef(proj.weaponKind);
        int cx = (int)roundf(proj.body.pos.x);
        int cy = (int)roundf(proj.body.pos.y);
        int r = (int)ceilf(proj.body.radius);
        for (int dy = -r; dy <= r; dy++)
            for (int dx = -r; dx <= r; dx++)
                if (dx*dx + dy*dy <= r*r)
                    plot(c, cx + dx, cy + dy, def.projR, def.projG, def.projB);
    }
}

static void drawHpBar(RenderCtx& c, const Tank& t, int labelOffset)
{
    int barLen = (int)(t.halfWidth * 3.0f);
    int barY = (int)(t.pos.y + t.halfHeight + 6);
    int hpLen = (int)(barLen * (float)t.hp / t.maxHp);
    int x0 = (int)t.pos.x - barLen / 2;
    for (int i = 0; i < barLen; i++)
    {
        plot(c, x0 + i, barY,     60, 0, 0);
        plot(c, x0 + i, barY + 1, 60, 0, 0);
    }
    for (int i = 0; i < hpLen; i++)
    {
        plot(c, x0 + i, barY,     60, 220, 60);
        plot(c, x0 + i, barY + 1, 60, 220, 60);
    }
    (void)labelOffset;
}

static void drawHud(RenderCtx& c, const GameState& gs)
{
    const Tank& t = gs.tanks[gs.currentPlayer];
    const WeaponDef& def = weaponDef(t.weaponIdx);

    // Fire button
    fillRectGui(c, gs.fireBtn, 180, 40, 40);
    strokeRectGui(c, gs.fireBtn, 255, 255, 255);
    {
        int tx = gs.fireBtn.x + gs.fireBtn.w / 2 - (4 * 6 * 2) / 2;
        int ty = gs.fireBtn.y + gs.fireBtn.h / 2 - 7;
        drawTextGui(c, tx, ty, "FIRE", 2, 255, 255, 255);
    }

    // Weapon button
    fillRectGui(c, gs.weaponBtn, 60, 60, 100);
    strokeRectGui(c, gs.weaponBtn, 255, 255, 255);
    {
        int tx = gs.weaponBtn.x + 4;
        int ty = gs.weaponBtn.y + 4;
        drawTextGui(c, tx, ty, def.name, 2, 255, 255, 255);
    }

    // Reset button (small)
    fillRectGui(c, gs.resetBtn, 40, 40, 40);
    strokeRectGui(c, gs.resetBtn, 200, 200, 200);
    drawTextGui(c, gs.resetBtn.x + 3, gs.resetBtn.y + 3, "R", 1, 255, 255, 255);

    // Turn indicator (top center, under fire button)
    char buf[64];
    snprintf(buf, sizeof(buf), "P%d  PWR %d  HP %d/%d",
             gs.currentPlayer + 1, (int)t.power, t.hp, t.maxHp);
    drawTextGui(c, gs.fireBtn.x + gs.fireBtn.w + 10, 12, buf, 2,
                t.colorR, t.colorG, t.colorB);

    // HP bars above tanks (world-space)
    if (gs.tanks[0].alive) drawHpBar(c, gs.tanks[0], 0);
    if (gs.tanks[1].alive) drawHpBar(c, gs.tanks[1], 0);

    // Aim arc (world-space, anchored at tank) — shown during aiming
    if (gs.turnState == TS_AIM && t.alive)
    {
        int len = 50;
        int cx = (int)t.pos.x;
        int cy = (int)(t.pos.y + t.halfHeight * 0.3f);
        // Arc ticks
        for (float a = 0; a < (float)M_PI; a += 0.05f)
        {
            int ax = cx + (int)(cosf(a) * (len * 0.6f));
            int ay = cy + (int)(sinf(a) * (len * 0.6f));
            plot(c, ax, ay, 80, 80, 80);
        }
        // Current aim ray
        for (float d = 0; d < (float)len; d += 1.0f)
        {
            int ax = cx + (int)(cosf(t.aimAngle) * d);
            int ay = cy + (int)(sinf(t.aimAngle) * d);
            plot(c, ax, ay, 255, 255, 100);
        }
    }

    // Game over overlay
    if (gs.turnState == TS_GAMEOVER)
    {
        // Dim background
        for (int y = 0; y < GAME_H; y++)
            for (int x = 0; x < GAME_W; x++)
                plotGui(c, x, y, 0, 0, 0); // full black; cheap & legible
        const char* msg = (gs.winner == 0) ? "P1 WINS!"
                         : (gs.winner == 1) ? "P2 WINS!"
                         : "DRAW";
        int scale = 5;
        int w = (int)strlen(msg) * 6 * scale;
        drawTextGui(c, GAME_W/2 - w/2, GAME_H/2 - 18, msg, scale, 255, 220, 60);
        drawTextGui(c, GAME_W/2 - 6 * 2 * 8, GAME_H/2 + 40,
                    "TAP R TO RESTART", 2, 220, 220, 220);
    }
}

static void renderFrame(GameState& gs)
{
    void* texPixels; int pitch;
    SDL_LockTexture(gs.frameTex, nullptr, &texPixels, &pitch);
    RenderCtx c { (uint8_t*)texPixels, pitch };

    drawSky(c);
    drawTerrain(c, gs.terrain);

    // Trails
    for (const auto& tp : gs.trails)
        plot(c, (int)roundf(tp.x), (int)roundf(tp.y), 255, 255, 200);

    drawWorldFx(c, gs.world);
    drawTank(c, gs.tanks[0]);
    drawTank(c, gs.tanks[1]);
    drawHud(c, gs);

    SDL_UnlockTexture(gs.frameTex);
    SDL_RenderClear(gs.renderer);
    SDL_RenderTexture(gs.renderer, gs.frameTex, nullptr, nullptr);
    SDL_RenderPresent(gs.renderer);
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

int main(int argc, char* argv[])
{
    (void)argc; (void)argv;

    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }

    SDL_DisplayID displayID = SDL_GetPrimaryDisplay();
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(displayID);
    int screenW = mode ? mode->w : 1920;
    int screenH = mode ? mode->h : 1080;

    SDL_Window* window = SDL_CreateWindow("Artillery", screenW, screenH, SDL_WINDOW_FULLSCREEN);
    if (!window) { SDL_Log("SDL_CreateWindow failed: %s", SDL_GetError()); SDL_Quit(); return 1; }
    SDL_SetWindowFullscreen(window, true);

    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) { SDL_Log("SDL_CreateRenderer failed: %s", SDL_GetError()); SDL_DestroyWindow(window); SDL_Quit(); return 1; }

    SDL_GetWindowSize(window, &screenW, &screenH);
    if (screenH > screenW) { int tmp = screenW; screenW = screenH; screenH = tmp; }

    SDL_Texture* frameTex = SDL_CreateTexture(
        renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING,
        GAME_W, GAME_H);
    if (!frameTex) { SDL_Log("SDL_CreateTexture failed: %s", SDL_GetError()); return 1; }
    SDL_SetTextureScaleMode(frameTex, SDL_SCALEMODE_LINEAR);

    GameState gs = {};
    gs.window = window;
    gs.renderer = renderer;
    gs.frameTex = frameTex;
    gs.screenW = screenW;
    gs.screenH = screenH;
    gs.running = true;

    layoutUI(gs);
    resetRound(gs);

    SDL_Log("Artillery game started: screen=%dx%d game=%dx%d", screenW, screenH, GAME_W, GAME_H);

    Uint64 lastTime = SDL_GetTicksNS();

    while (gs.running)
    {
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            switch (event.type)
            {
                case SDL_EVENT_QUIT: gs.running = false; break;
                case SDL_EVENT_FINGER_DOWN:
                case SDL_EVENT_FINGER_MOTION:
                case SDL_EVENT_FINGER_UP:
                    handleFinger(gs, event);
                    break;
                case SDL_EVENT_KEY_DOWN:
                    if (event.key.scancode == SDL_SCANCODE_AC_BACK ||
                        event.key.scancode == SDL_SCANCODE_ESCAPE) gs.running = false;
                    else if (event.key.scancode == SDL_SCANCODE_R) resetRound(gs);
                    else if (event.key.scancode == SDL_SCANCODE_SPACE) fire(gs);
                    else if (event.key.scancode == SDL_SCANCODE_TAB) cycleWeapon(gs);
                    break;
                default: break;
            }
        }

        // Physics substep — run 2 substeps per render frame for stability
        for (int i = 0; i < 2; i++)
        {
            for (const auto& p : gs.world.projectiles)
                gs.trails.push_back(p.body.pos);
            gs.world.step(DT);
        }

        // Turn state machine
        if (gs.turnState == TS_FIRING)
        {
            gs.resolveTimer += DT * 2;
            if (!gs.world.busy() || gs.resolveTimer > 10.0f)
            {
                advanceTurn(gs);
            }
        }

        renderFrame(gs);

        Uint64 now = SDL_GetTicksNS();
        Uint64 elapsed = now - lastTime;
        Uint64 targetNS = (Uint64)(DT * 2.0f * 1e9f); // 60 Hz render
        if (elapsed < targetNS) SDL_DelayNS(targetNS - elapsed);
        lastTime = SDL_GetTicksNS();
    }

    SDL_DestroyTexture(frameTex);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
