// main.cpp
// Multi-scene PNG test harness for the artillery game.
//
// Each scene exercises a piece of the system:
//   1. weapons_<name>: fire each weapon at a tank, render trails + impact
//   2. knockback:      heavy mortar lobbed onto a stationary tank
//   3. cluster_split:  cluster bomb mid-air split
//   4. particles:      explosion debris settling
//
// Output is written to ./output/. Each scene also dumps a quantitative
// summary to stdout so we can sanity-check physics from the terminal.

#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <vector>

#include "vec.hpp"
#include "terrain/pixel_map.hpp"
#include "physics/body.hpp"
#include "physics/particles.hpp"
#include "physics/world.hpp"
#include "weapons/weapon.hpp"
#include "entities/tank.hpp"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

static const int WIDTH  = 800;
static const int HEIGHT = 400;
static const float DT   = 1.0f / 120.0f; // 120 Hz substep for stability

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

struct RenderCtx
{
    uint8_t* px;
    int w, h;
};

static inline void plot(RenderCtx& c, int x, int y, uint8_t r, uint8_t g, uint8_t b)
{
    if (x < 0 || x >= c.w || y < 0 || y >= c.h) return;
    int imgY = c.h - 1 - y;
    int idx = (imgY * c.w + x) * 4;
    c.px[idx + 0] = r;
    c.px[idx + 1] = g;
    c.px[idx + 2] = b;
    c.px[idx + 3] = 255;
}

static inline void plotBlend(RenderCtx& c, int x, int y, uint8_t r, uint8_t g, uint8_t b, float a)
{
    if (x < 0 || x >= c.w || y < 0 || y >= c.h) return;
    if (a > 1.0f) a = 1.0f;
    if (a < 0.0f) a = 0.0f;
    int imgY = c.h - 1 - y;
    int idx = (imgY * c.w + x) * 4;
    c.px[idx + 0] = (uint8_t)(r * a + c.px[idx + 0] * (1 - a));
    c.px[idx + 1] = (uint8_t)(g * a + c.px[idx + 1] * (1 - a));
    c.px[idx + 2] = (uint8_t)(b * a + c.px[idx + 2] * (1 - a));
    c.px[idx + 3] = 255;
}

static void plotLine(RenderCtx& c, int x0, int y0, int x1, int y1,
                     uint8_t r, uint8_t g, uint8_t b)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    while (true)
    {
        plot(c, x0, y0, r, g, b);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void drawSky(RenderCtx& c)
{
    for (int y = 0; y < c.h; y++)
    {
        float t = (float)y / c.h;
        uint8_t r = (uint8_t)(20 + 50 * t);
        uint8_t g = (uint8_t)(40 + 90 * t);
        uint8_t b = (uint8_t)(80 + 140 * t);
        for (int x = 0; x < c.w; x++)
            plot(c, x, y, r, g, b);
    }
}

static void drawTerrain(RenderCtx& c, const PixelMap& terrain)
{
    for (int y = 0; y < c.h; y++)
    {
        for (int x = 0; x < c.w; x++)
        {
            if (terrain.isSolid(x, y))
            {
                const Pixel& p = terrain.at(x, y);
                plot(c, x, y, p.r, p.g, p.b);
            }
        }
    }
}

static void drawTrail(RenderCtx& c, const std::vector<Vec2f>& trail,
                      uint8_t r, uint8_t g, uint8_t b)
{
    for (const auto& tp : trail)
        plot(c, (int)roundf(tp.x), (int)roundf(tp.y), r, g, b);
}

static void drawTank(RenderCtx& c, const Tank& tank)
{
    if (!tank.alive)
    {
        // Dead: dark wreck
        for (int dy = -(int)tank.halfHeight; dy <= (int)tank.halfHeight; dy++)
            for (int dx = -(int)tank.halfWidth; dx <= (int)tank.halfWidth; dx++)
                plot(c, (int)tank.pos.x + dx, (int)tank.pos.y + dy, 60, 30, 30);
        return;
    }

    // Body — rotated rectangle
    float ca = cosf(tank.angle), sa = sinf(tank.angle);
    int hw = (int)tank.halfWidth;
    int hh = (int)tank.halfHeight;
    for (int dy = -hh; dy <= hh; dy++)
    {
        for (int dx = -hw; dx <= hw; dx++)
        {
            float wx = tank.pos.x + dx * ca - dy * sa;
            float wy = tank.pos.y + dx * sa + dy * ca;
            // Slight shading: top brighter
            float shade = 0.7f + 0.3f * ((float)(dy + hh) / (2 * hh + 1));
            plot(c, (int)roundf(wx), (int)roundf(wy),
                 (uint8_t)(tank.colorR * shade),
                 (uint8_t)(tank.colorG * shade),
                 (uint8_t)(tank.colorB * shade));
        }
    }

    // Barrel — rendered in the tank's local frame so it tilts with the body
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

    // HP pip line above the tank
    int barLen = (int)(tank.halfWidth * 2.0f);
    int barY = (int)(tank.pos.y + tank.halfHeight + 4);
    int hpLen = (int)(barLen * (float)tank.hp / tank.maxHp);
    for (int i = 0; i < barLen; i++)
        plot(c, (int)tank.pos.x - barLen / 2 + i, barY, 60, 0, 0);
    for (int i = 0; i < hpLen; i++)
        plot(c, (int)tank.pos.x - barLen / 2 + i, barY, 60, 220, 60);
}

static void drawWorldFx(RenderCtx& c, const World& world)
{
    // Particles
    for (const auto& p : world.particles.particles)
    {
        if (!p.active) continue;
        float lifeFrac = p.life / p.maxLife;
        int x = (int)roundf(p.pos.x);
        int y = (int)roundf(p.pos.y);

        switch (p.type)
        {
            case PT_DEBRIS:
                plot(c, x, y, p.r, p.g, p.b);
                break;
            case PT_SPARK:
                plotBlend(c, x, y, p.r, p.g, p.b, lifeFrac);
                plotBlend(c, x + 1, y, p.r, p.g, p.b, lifeFrac * 0.5f);
                break;
            case PT_SMOKE:
                plotBlend(c, x, y, p.r, p.g, p.b, lifeFrac * 0.6f);
                plotBlend(c, x + 1, y, p.r, p.g, p.b, lifeFrac * 0.4f);
                plotBlend(c, x, y + 1, p.r, p.g, p.b, lifeFrac * 0.4f);
                break;
            case PT_FIRE:
            {
                // Color shifts from yellow-white -> orange -> red as life decays
                uint8_t fr = (uint8_t)(255 * (0.8f + 0.2f * lifeFrac));
                uint8_t fg = (uint8_t)(180 * lifeFrac);
                uint8_t fb = (uint8_t)(60 * lifeFrac * lifeFrac);
                plotBlend(c, x, y, fr, fg, fb, 0.9f);
                plotBlend(c, x + 1, y, fr, fg, fb, 0.6f);
                plotBlend(c, x, y + 1, fr, fg, fb, 0.6f);
                break;
            }
            case PT_DUST:
                plotBlend(c, x, y, p.r, p.g, p.b, lifeFrac * 0.5f);
                break;
        }
    }

    // Beam flashes
    for (const auto& beam : world.beams)
    {
        float a = beam.life / beam.maxLife;
        // Core line
        plotLine(c, (int)beam.start.x, (int)beam.start.y,
                    (int)beam.end.x,   (int)beam.end.y,
                    beam.r, beam.g, beam.b);
        // Halo
        for (int dx = -1; dx <= 1; dx++)
            for (int dy = -1; dy <= 1; dy++)
            {
                if (!dx && !dy) continue;
                int x0 = (int)beam.start.x + dx;
                int y0 = (int)beam.start.y + dy;
                int x1 = (int)beam.end.x + dx;
                int y1 = (int)beam.end.y + dy;
                // Sample a few points along the line for the halo
                int steps = 60;
                for (int s = 0; s <= steps; s++)
                {
                    float t = (float)s / steps;
                    int hx = (int)(x0 + (x1 - x0) * t);
                    int hy = (int)(y0 + (y1 - y0) * t);
                    plotBlend(*&c, hx, hy, beam.r, beam.g, beam.b, 0.25f * a);
                }
            }
    }

    // Active explosions (fading flash)
    for (const auto& e : world.explosions)
    {
        float a = e.life / e.maxLife;
        int cx = (int)roundf(e.pos.x);
        int cy = (int)roundf(e.pos.y);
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

    // Active projectiles
    for (const auto& proj : world.projectiles)
    {
        const WeaponDef& def = weaponDef(proj.weaponKind);
        int cx = (int)roundf(proj.body.pos.x);
        int cy = (int)roundf(proj.body.pos.y);
        int r = (int)ceilf(proj.body.radius);
        for (int dy = -r; dy <= r; dy++)
            for (int dx = -r; dx <= r; dx++)
                if (dx * dx + dy * dy <= r * r)
                    plot(c, cx + dx, cy + dy, def.projR, def.projG, def.projB);
    }
}

// ---------------------------------------------------------------------------
// Simulation helpers
// ---------------------------------------------------------------------------

static void simulateUntilSettled(World& world, std::vector<Vec2f>* trails,
                                 int maxSteps = 4000)
{
    int steps = 0;
    while (world.busy() && steps < maxSteps)
    {
        if (trails)
            for (const auto& p : world.projectiles)
                trails->push_back(p.body.pos);
        world.step(DT);
        steps++;
    }
}

static const char* weaponName(int k)
{
    return weaponDef(k).name;
}

// Vacuum ballistic solver: returns lower-arc launch angle for a given target
// offset and speed. Used as a starting hint for the sim-based finder below.
static bool aimVacuum(float dx, float dy, float v, float g, float& outAngle)
{
    if (dx == 0.0f) { outAngle = (dy >= 0) ? (float)M_PI * 0.5f : -(float)M_PI * 0.5f; return true; }
    bool flip = false;
    if (dx < 0) { dx = -dx; flip = true; }
    float a = g * dx * dx / (2.0f * v * v);
    float disc = dx * dx - 4.0f * a * (a + dy);
    if (disc < 0) return false;
    float u_low  = (dx - sqrtf(disc)) / (2.0f * a);
    outAngle = atanf(u_low);
    if (flip) outAngle = (float)M_PI - outAngle;
    return true;
}

// Standalone projectile simulator that does NOT mutate terrain or world.
// Returns the impact position (or last position if it never landed in maxSteps).
// Mirrors World::stepProjectile but read-only.
static Vec2f simulateProjectile(const PixelMap& terrain, Vec2f gravity, float worldDrag,
                                int weaponKind, Vec2f from, Vec2f vel, float dt, int maxSteps)
{
    const WeaponDef& def = weaponDef(weaponKind);
    Body body(from, vel, def.projectileMass, def.projectileRadius);

    for (int i = 0; i < maxSteps; i++)
    {
        Vec2f halfVel = body.vel + body.acc * (dt * 0.5f);
        body.pos += halfVel * dt;

        Vec2f newAcc = gravity;
        float effDrag = worldDrag * def.dragScale;
        if (effDrag > 0.0f && body.vel.lenSq() > 0.0f)
        {
            float speed = body.vel.len();
            newAcc += body.vel * (-effDrag * speed / body.mass);
        }
        body.vel = halfVel + newAcc * (dt * 0.5f);
        body.acc = newAcc;

        int px = (int)roundf(body.pos.x);
        int py = (int)roundf(body.pos.y);
        if (terrain.isSolid(px, py)) return body.pos;
        if (body.pos.x < -200 || body.pos.x > terrain.width + 200 || body.pos.y < -200)
            return body.pos;
    }
    return body.pos;
}

// Brute-force angle finder. Returns the launch angle (radians) whose simulated
// trajectory lands closest to `targetPos`. Always returns *something* — even if
// the best miss is huge, the closest sample wins.
static float findFiringAngle(const PixelMap& terrain, Vec2f gravity, float worldDrag,
                             int weaponKind, Vec2f from, Vec2f targetPos, float power)
{
    float bestAngle = (float)M_PI / 4.0f;
    float bestMiss  = 1e30f;
    const int N = 80;
    for (int i = 0; i < N; i++)
    {
        float deg = 5.0f + (80.0f * i) / (N - 1);
        float angle = deg * (float)M_PI / 180.0f;
        // Mirror angle for left-firing if target is to the left
        if (targetPos.x < from.x) angle = (float)M_PI - angle;
        Vec2f vel(cosf(angle) * power, sinf(angle) * power);
        Vec2f impact = simulateProjectile(terrain, gravity, worldDrag, weaponKind,
                                          from, vel, 1.0f / 120.0f, 1500);
        Vec2f miss = impact - targetPos;
        float m2 = miss.lenSq();
        if (m2 < bestMiss) { bestMiss = m2; bestAngle = angle; }
    }
    return bestAngle;
}

// Airburst angle finder for fused weapons (cluster). Picks an angle whose
// projectile, after `fuseTime` seconds of flight, is closest to `airburstPos`.
// Ignores terrain collision (airburst is a sky event).
static float findAirburstAngle(Vec2f gravity, float worldDrag,
                               int weaponKind, Vec2f from, Vec2f airburstPos,
                               float power, float fuseTime)
{
    const WeaponDef& def = weaponDef(weaponKind);
    const float dt = 1.0f / 120.0f;
    const int steps = (int)(fuseTime / dt);
    float bestAngle = (float)M_PI / 4.0f;
    float bestMiss  = 1e30f;
    const int N = 80;
    for (int i = 0; i < N; i++)
    {
        float deg = 5.0f + (80.0f * i) / (N - 1);
        float angle = deg * (float)M_PI / 180.0f;
        if (airburstPos.x < from.x) angle = (float)M_PI - angle;

        Body body(from, Vec2f(cosf(angle) * power, sinf(angle) * power),
                  def.projectileMass, def.projectileRadius);
        for (int s = 0; s < steps; s++)
        {
            Vec2f halfVel = body.vel + body.acc * (dt * 0.5f);
            body.pos += halfVel * dt;
            Vec2f newAcc = gravity;
            float effDrag = worldDrag * def.dragScale;
            if (effDrag > 0.0f && body.vel.lenSq() > 0.0f)
            {
                float speed = body.vel.len();
                newAcc += body.vel * (-effDrag * speed / body.mass);
            }
            body.vel = halfVel + newAcc * (dt * 0.5f);
            body.acc = newAcc;
        }
        Vec2f miss = body.pos - airburstPos;
        float m2 = miss.lenSq();
        if (m2 < bestMiss) { bestMiss = m2; bestAngle = angle; }
    }
    return bestAngle;
}

// ---------------------------------------------------------------------------
// Scenes
// ---------------------------------------------------------------------------

static void sceneWeaponDemo(int weaponKind, const char* outName)
{
    PixelMap terrain(WIDTH, HEIGHT);
    // Gentle terrain so hitscan has clear LOS across the map
    terrain.generateTerrain(HEIGHT / 3, 8, 3);

    Tank shooter;
    shooter.colorR = 80; shooter.colorG = 140; shooter.colorB = 220;
    shooter.pos = Vec2f(80.0f, (float)terrain.surfaceY(80) + shooter.halfHeight + 1);
    shooter.power = 460.0f;
    shooter.recomputeInertia();

    Tank target;
    target.colorR = 220; target.colorG = 80; target.colorB = 80;
    int tx = WIDTH - 120;
    target.pos = Vec2f((float)tx, (float)terrain.surfaceY(tx) + target.halfHeight + 1);
    target.aimAngle = (float)M_PI - 0.8f;
    target.recomputeInertia();

    World world;
    world.setTerrain(&terrain);
    world.addTank(&shooter);
    world.addTank(&target);

    // Set aim angle BEFORE computing muzzle position so the muzzle is in the
    // right place. Hitscan → direct line. Fused cluster → airburst above target.
    // Anything else → sim-aim using the actual weapon's mass/drag.
    const WeaponDef& aimDef = weaponDef(weaponKind);
    if (aimDef.isInstant)
    {
        Vec2f dir = (target.pos - shooter.pos).norm();
        shooter.aimAngle = atan2f(dir.y, dir.x);
    }
    else if (aimDef.clusterCount > 0 && aimDef.fuseTime > 0.0f)
    {
        Vec2f tmpMuzzle = shooter.muzzleWorld();
        Vec2f airburst(target.pos.x, target.pos.y + 70.0f);
        shooter.aimAngle = findAirburstAngle(world.gravity, world.drag,
                                             weaponKind, tmpMuzzle, airburst,
                                             shooter.power, aimDef.fuseTime);
    }
    else
    {
        Vec2f tmpMuzzle = shooter.muzzleWorld();
        shooter.aimAngle = findFiringAngle(terrain, world.gravity, world.drag,
                                           weaponKind, tmpMuzzle, target.pos,
                                           shooter.power);
    }

    Vec2f muzzle = shooter.muzzleWorld();
    Vec2f vel;
    if (weaponDef(weaponKind).isInstant)
    {
        Vec2f dir = (target.pos - muzzle).norm();
        vel = dir; // direction only — speed irrelevant for hitscan
    }
    else
    {
        vel = Vec2f(cosf(shooter.aimAngle) * shooter.power,
                    sinf(shooter.aimAngle) * shooter.power);
    }

    int hpBefore = target.hp;
    Vec2f targetBefore = target.pos;

    world.launchWeapon(weaponKind, 0, muzzle, vel);

    std::vector<Vec2f> trail;
    simulateUntilSettled(world, &trail);

    // Render
    std::vector<uint8_t> framebuffer(WIDTH * HEIGHT * 4);
    RenderCtx ctx{ framebuffer.data(), WIDTH, HEIGHT };
    drawSky(ctx);
    drawTerrain(ctx, terrain);
    drawTrail(ctx, trail, 255, 255, 200);
    drawWorldFx(ctx, world);
    drawTank(ctx, shooter);
    drawTank(ctx, target);

    char path[256];
    snprintf(path, sizeof(path), "output/scene_%s.png", outName);
    stbi_write_png(path, WIDTH, HEIGHT, 4, framebuffer.data(), WIDTH * 4);

    Vec2f delta = target.pos - targetBefore;
    int hpAfter = target.hp;
    printf("  [%s] trail=%zu, target HP %d->%d, target moved (%.1f, %.1f), alive=%d\n",
           weaponName(weaponKind), trail.size(), hpBefore, hpAfter,
           delta.x, delta.y, target.alive ? 1 : 0);
}

static void sceneKnockback()
{
    // Heavy mortar lobbed near a tank — capture multiple frames as the tank
    // tumbles through the air.
    PixelMap terrain(WIDTH, HEIGHT);
    terrain.generateTerrain(HEIGHT / 3, 8, 3);

    Tank shooter;
    shooter.colorR = 80; shooter.colorG = 140; shooter.colorB = 220;
    shooter.pos = Vec2f(80.0f, (float)terrain.surfaceY(80) + shooter.halfHeight + 1);
    shooter.power = 460.0f;
    shooter.recomputeInertia();

    Tank target;
    target.colorR = 220; target.colorG = 80; target.colorB = 80;
    int tx = WIDTH - 120;
    target.pos = Vec2f((float)tx, (float)terrain.surfaceY(tx) + target.halfHeight + 1);
    target.recomputeInertia();
    target.maxHp = 250; target.hp = 250; // beefy so we see motion not just death

    World world;
    world.setTerrain(&terrain);
    world.addTank(&shooter);
    world.addTank(&target);

    Vec2f tmpMuzzle = shooter.muzzleWorld();
    shooter.aimAngle = findFiringAngle(terrain, world.gravity, world.drag,
                                       WK_HEAVY, tmpMuzzle, target.pos,
                                       shooter.power);
    Vec2f muzzle = shooter.muzzleWorld();
    Vec2f vel(cosf(shooter.aimAngle) * shooter.power,
              sinf(shooter.aimAngle) * shooter.power);
    world.launchWeapon(WK_HEAVY, 0, muzzle, vel);

    std::vector<Vec2f> trail;
    Vec2f targetStart = target.pos;
    int frame = 0;
    int snapshotEvery = 30; // ~0.25s
    int steps = 0;
    int maxSteps = 4000;

    std::vector<uint8_t> framebuffer(WIDTH * HEIGHT * 4);
    RenderCtx ctx{ framebuffer.data(), WIDTH, HEIGHT };

    while (world.busy() && steps < maxSteps)
    {
        for (const auto& p : world.projectiles) trail.push_back(p.body.pos);
        world.step(DT);
        steps++;
        if (steps % snapshotEvery == 0 && frame < 8)
        {
            drawSky(ctx);
            drawTerrain(ctx, terrain);
            drawTrail(ctx, trail, 255, 255, 200);
            drawWorldFx(ctx, world);
            drawTank(ctx, shooter);
            drawTank(ctx, target);
            char path[256];
            snprintf(path, sizeof(path), "output/scene_knockback_%02d.png", frame);
            stbi_write_png(path, WIDTH, HEIGHT, 4, framebuffer.data(), WIDTH * 4);
            frame++;
        }
    }

    // Final frame after settle
    drawSky(ctx);
    drawTerrain(ctx, terrain);
    drawTrail(ctx, trail, 255, 255, 200);
    drawWorldFx(ctx, world);
    drawTank(ctx, shooter);
    drawTank(ctx, target);
    stbi_write_png("output/scene_knockback_final.png", WIDTH, HEIGHT, 4,
                   framebuffer.data(), WIDTH * 4);

    Vec2f d = target.pos - targetStart;
    printf("  [knockback] target moved (%.1f, %.1f), final HP=%d alive=%d, frames=%d\n",
           d.x, d.y, target.hp, target.alive ? 1 : 0, frame + 1);
}

static void scenePowerCheck()
{
    // Confirms a max-power flat shot can cross the map.
    PixelMap terrain(WIDTH, HEIGHT);
    terrain.generateTerrain(HEIGHT / 4, 6, 2);

    Tank shooter;
    shooter.pos = Vec2f(40.0f, (float)terrain.surfaceY(40) + shooter.halfHeight + 1);
    shooter.aimAngle = 45.0f * (float)M_PI / 180.0f;
    shooter.power = 600.0f;
    shooter.recomputeInertia();

    World world;
    world.setTerrain(&terrain);
    world.addTank(&shooter);

    Vec2f muzzle = shooter.muzzleWorld();
    Vec2f vel(cosf(shooter.aimAngle) * shooter.power,
              sinf(shooter.aimAngle) * shooter.power);
    world.launchWeapon(WK_SHELL, 0, muzzle, vel);

    std::vector<Vec2f> trail;
    Vec2f apex(0, 0);
    Vec2f impact(0, 0);
    int steps = 0;
    while (world.busy() && steps < 4000)
    {
        for (const auto& p : world.projectiles)
        {
            trail.push_back(p.body.pos);
            if (p.body.pos.y > apex.y) apex = p.body.pos;
            impact = p.body.pos;
        }
        world.step(DT);
        steps++;
    }

    std::vector<uint8_t> framebuffer(WIDTH * HEIGHT * 4);
    RenderCtx ctx{ framebuffer.data(), WIDTH, HEIGHT };
    drawSky(ctx);
    drawTerrain(ctx, terrain);
    drawTrail(ctx, trail, 255, 255, 200);
    drawWorldFx(ctx, world);
    drawTank(ctx, shooter);
    stbi_write_png("output/scene_power_check.png", WIDTH, HEIGHT, 4,
                   framebuffer.data(), WIDTH * 4);

    printf("  [power] max-power 45deg shell: apex (%.0f,%.0f), impact (%.0f,%.0f), range=%.0f\n",
           apex.x, apex.y, impact.x, impact.y, impact.x - muzzle.x);
}

static void sceneClusterSplit()
{
    PixelMap terrain(WIDTH, HEIGHT);
    terrain.generateTerrain(HEIGHT / 3, 25, 4);

    Tank shooter;
    shooter.pos = Vec2f(80.0f, (float)terrain.surfaceY(80) + shooter.halfHeight + 1);
    shooter.power = 460.0f;
    shooter.recomputeInertia();

    World world;
    world.setTerrain(&terrain);
    world.addTank(&shooter);

    // Aim cluster bomb at the middle of the map so the split is visible
    Vec2f tmpMuzzle = shooter.muzzleWorld();
    Vec2f clusterTarget((float)(WIDTH / 2), tmpMuzzle.y + 60.0f);
    float v = shooter.power * 1.12f;
    float angle = 1.0f;
    if (!aimVacuum(clusterTarget.x - tmpMuzzle.x,
                   clusterTarget.y - tmpMuzzle.y,
                   v, fabsf(world.gravity.y), angle))
        angle = 1.0f;
    shooter.aimAngle = angle;
    Vec2f muzzle = shooter.muzzleWorld();
    Vec2f vel(cosf(angle) * v, sinf(angle) * v);
    world.launchWeapon(WK_CLUSTER, 0, muzzle, vel);

    std::vector<Vec2f> trail;
    simulateUntilSettled(world, &trail);

    std::vector<uint8_t> framebuffer(WIDTH * HEIGHT * 4);
    RenderCtx ctx{ framebuffer.data(), WIDTH, HEIGHT };
    drawSky(ctx);
    drawTerrain(ctx, terrain);
    drawTrail(ctx, trail, 255, 255, 200);
    drawWorldFx(ctx, world);
    drawTank(ctx, shooter);
    stbi_write_png("output/scene_cluster_split.png", WIDTH, HEIGHT, 4,
                   framebuffer.data(), WIDTH * 4);

    printf("  [cluster] trail points=%zu (should include parent + frags)\n", trail.size());
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

int main()
{
    printf("Artillery Physics Test Harness\n");
    printf("==============================\n");
    printf("World: %dx%d, dt=%.4fs\n\n", WIDTH, HEIGHT, DT);

    srand(1234);

    printf("Power check:\n");
    scenePowerCheck();

    printf("\nWeapon demos:\n");
    sceneWeaponDemo(WK_SHELL,   "shell");
    sceneWeaponDemo(WK_HEAVY,   "heavy");
    sceneWeaponDemo(WK_CLUSTER, "cluster");
    sceneWeaponDemo(WK_NAPALM,  "napalm");
    sceneWeaponDemo(WK_RAILGUN, "railgun");
    sceneWeaponDemo(WK_DIGGER,  "digger");

    printf("\nCluster split detail:\n");
    sceneClusterSplit();

    printf("\nKnockback (multi-frame):\n");
    sceneKnockback();

    printf("\nDone! See output/*.png\n");
    return 0;
}
