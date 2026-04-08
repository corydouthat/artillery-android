// world.hpp
// Physics world: gravity, projectile stepping, terrain collision,
// per-weapon impact behavior, tank knockback, particle effects.

#ifndef WORLD_HPP
#define WORLD_HPP

#include <cmath>
#include <cstdlib>
#include <vector>
#include <algorithm>
#include "vec.hpp"
#include "body.hpp"
#include "particles.hpp"
#include "../terrain/pixel_map.hpp"
#include "../weapons/weapon.hpp"
#include "../entities/tank.hpp"

struct Projectile
{
    Body  body;
    int   weaponKind;     // WeaponKind
    int   ownerIdx;       // index into World::tanks
    float age;            // seconds since launch
    bool  exploded;

    Projectile() : weaponKind(WK_SHELL), ownerIdx(-1), age(0), exploded(false) {}
};

struct Explosion
{
    Vec2f pos;
    float radius;
    float life;
    float maxLife;
    uint8_t r, g, b;
};

struct BeamFlash
{
    Vec2f start, end;
    float life;
    float maxLife;
    uint8_t r, g, b;
};

class World
{
public:
    Vec2f gravity;
    float drag;            // base drag coefficient (quadratic)
    PixelMap* terrain;

    std::vector<Projectile> projectiles;
    std::vector<Tank*>      tanks;        // borrowed
    ParticleSystem          particles;
    std::vector<Explosion>  explosions;   // active visual flashes
    std::vector<BeamFlash>  beams;        // active beam visuals

    World()
        : gravity(0.0f, -260.0f)
        , drag(0.0006f)        // light quadratic drag — shots arc but reach across the map
        , terrain(nullptr)
    {}

    void setTerrain(PixelMap* t) { terrain = t; particles.gravity = gravity; }
    void addTank(Tank* t) { tanks.push_back(t); }

    bool busy() const
    {
        if (!projectiles.empty()) return true;
        if (particles.activeCount() > 0) return true;
        for (const auto* t : tanks) if (t && t->alive && t->isMoving()) return true;
        return false;
    }

    // Launch the given weapon from `pos` with `vel`. Hitscan weapons fire instantly.
    void launchWeapon(int weaponKind, int ownerIdx, Vec2f pos, Vec2f vel)
    {
        const WeaponDef& def = weaponDef(weaponKind);

        if (def.isInstant)
        {
            Vec2f dir(vel);
            if (dir.lenSq() > 0.0f) dir = dir.norm();
            else dir = Vec2f(1, 0);
            doRailgun(ownerIdx, pos, dir, def);
            return;
        }

        Projectile p;
        p.body = Body(pos, vel, def.projectileMass, def.projectileRadius);
        p.weaponKind = weaponKind;
        p.ownerIdx = ownerIdx;
        p.age = 0.0f;
        projectiles.push_back(p);
    }

    void step(float dt)
    {
        // Step projectiles
        for (auto& p : projectiles)
        {
            if (!p.body.active) continue;
            stepProjectile(p, dt);
        }

        // Step tanks
        for (auto* t : tanks)
            if (t) t->update(dt, terrain, gravity);

        // Step particles
        particles.update(dt, terrain);

        // Apply burning fire to tanks (damage over time)
        for (auto& part : particles.particles)
        {
            if (!part.active || part.type != PT_FIRE) continue;
            for (auto* t : tanks)
            {
                if (!t || !t->alive) continue;
                Vec2f d = t->pos - part.pos;
                if (fabsf(d.x) < t->halfWidth + 2 && fabsf(d.y) < t->halfHeight + 2)
                {
                    t->takeDamage(8.0f * dt); // light DoT
                }
            }
        }

        // Decay visual effects
        for (auto& e : explosions) e.life -= dt;
        explosions.erase(std::remove_if(explosions.begin(), explosions.end(),
            [](const Explosion& e){ return e.life <= 0.0f; }), explosions.end());

        for (auto& b : beams) b.life -= dt;
        beams.erase(std::remove_if(beams.begin(), beams.end(),
            [](const BeamFlash& b){ return b.life <= 0.0f; }), beams.end());

        // Remove dead projectiles
        projectiles.erase(
            std::remove_if(projectiles.begin(), projectiles.end(),
                [](const Projectile& p){ return !p.body.active; }),
            projectiles.end());
    }

private:
    void stepProjectile(Projectile& p, float dt)
    {
        const WeaponDef& def = weaponDef(p.weaponKind);

        // Velocity Verlet
        Vec2f halfVel = p.body.vel + p.body.acc * (dt * 0.5f);
        p.body.pos += halfVel * dt;

        // Compute acceleration
        Vec2f newAcc = gravity;
        float effDrag = drag * def.dragScale;
        if (effDrag > 0.0f && p.body.vel.lenSq() > 0.0f)
        {
            float speed = p.body.vel.len();
            Vec2f dragForce = p.body.vel * (-effDrag * speed / p.body.mass);
            newAcc += dragForce;
        }
        p.body.vel = halfVel + newAcc * (dt * 0.5f);
        p.body.acc = newAcc;

        p.age += dt;

        // Cluster bomb fuse
        if (def.clusterCount > 0 && def.fuseTime > 0.0f && p.age >= def.fuseTime)
        {
            splitCluster(p, def);
            p.body.active = false;
            return;
        }

        // Tank collision (treat tank as AABB)
        for (size_t ti = 0; ti < tanks.size(); ti++)
        {
            Tank* t = tanks[ti];
            if (!t || !t->alive) continue;
            if ((int)ti == p.ownerIdx && p.age < 0.15f) continue; // grace period vs owner
            if (fabsf(p.body.pos.x - t->pos.x) < t->halfWidth + p.body.radius &&
                fabsf(p.body.pos.y - t->pos.y) < t->halfHeight + p.body.radius)
            {
                explode(p.body.pos, p.weaponKind, p.ownerIdx);
                p.body.active = false;
                return;
            }
        }

        // Terrain collision
        if (terrain)
        {
            int px = (int)roundf(p.body.pos.x);
            int py = (int)roundf(p.body.pos.y);

            if (terrain->isSolid(px, py))
            {
                explode(p.body.pos, p.weaponKind, p.ownerIdx);
                p.body.active = false;
                return;
            }
            // Off-map cleanup
            if (p.body.pos.x < -200 || p.body.pos.x > terrain->width + 200 ||
                p.body.pos.y < -200)
            {
                p.body.active = false;
            }
        }
    }

    // Cluster bomb splits into N fragments at current position
    void splitCluster(const Projectile& parent, const WeaponDef& def)
    {
        // Spawn a small flash to mark the split
        Explosion ex;
        ex.pos = parent.body.pos;
        ex.radius = 8.0f;
        ex.maxLife = 0.25f; ex.life = 0.25f;
        ex.r = 240; ex.g = 240; ex.b = 255;
        explosions.push_back(ex);

        particles.burst(parent.body.pos, 30, 40.0f, 120.0f,
                        220, 220, 255, PT_SPARK, 0.2f, 0.5f);

        for (int i = 0; i < def.clusterCount; i++)
        {
            // Fragments fly out in a downward fan, inheriting parent velocity
            float angle = -(float)M_PI * 0.5f
                + ((i + 0.5f) / def.clusterCount - 0.5f) * (float)M_PI * 0.9f;
            float speed = 90.0f + ((float)rand() / RAND_MAX) * 60.0f;
            Vec2f fragVel = parent.body.vel * 0.6f
                          + Vec2f(cosf(angle) * speed, sinf(angle) * speed);

            Projectile frag;
            const WeaponDef& fdef = weaponDef(WK_CLUSTER_FRAG);
            frag.body = Body(parent.body.pos, fragVel,
                             fdef.projectileMass, fdef.projectileRadius);
            frag.weaponKind = WK_CLUSTER_FRAG;
            frag.ownerIdx = parent.ownerIdx;
            frag.age = 0.18f; // already past owner grace
            projectiles.push_back(frag);
        }
    }

    // Hitscan beam: trace pixels until hit terrain, tank, or off-map.
    // Damage and knockback applied to first tank intersected; carve a thin
    // channel through terrain at impact.
    void doRailgun(int ownerIdx, Vec2f origin, Vec2f dir, const WeaponDef& def)
    {
        const float maxDist = terrain ? (float)(terrain->width + terrain->height) * 1.2f : 4000.0f;
        const float stepLen = 0.8f;

        Vec2f hit = origin + dir * maxDist;
        bool gotHit = false;
        Tank* hitTank = nullptr;

        for (float d = 0.0f; d < maxDist; d += stepLen)
        {
            Vec2f p = origin + dir * d;

            // Tank intersection
            for (size_t ti = 0; ti < tanks.size(); ti++)
            {
                Tank* t = tanks[ti];
                if (!t || !t->alive) continue;
                if ((int)ti == ownerIdx && d < 16.0f) continue;
                if (fabsf(p.x - t->pos.x) < t->halfWidth &&
                    fabsf(p.y - t->pos.y) < t->halfHeight)
                {
                    hit = p;
                    hitTank = t;
                    gotHit = true;
                    break;
                }
            }
            if (gotHit) break;

            // Terrain
            if (terrain && terrain->isSolid((int)roundf(p.x), (int)roundf(p.y)))
            {
                hit = p;
                gotHit = true;
                break;
            }

            // Off-map
            if (terrain && (p.x < 0 || p.x >= terrain->width || p.y < 0 || p.y >= terrain->height))
            {
                hit = p; gotHit = true; break;
            }
        }

        // Visual beam
        BeamFlash bf;
        bf.start = origin; bf.end = hit;
        bf.maxLife = 0.4f; bf.life = 0.4f;
        bf.r = def.flashR; bf.g = def.flashG; bf.b = def.flashB;
        beams.push_back(bf);

        // Apply effects at hit point
        if (hitTank)
        {
            hitTank->takeDamage(def.damage);
            hitTank->applyImpulse(dir * def.knockback, hit);
        }

        // Carve a small crater along the impact spot
        if (terrain && def.explosionRadius > 0.0f)
        {
            terrain->destroyCircle(hit.x, hit.y, def.explosionRadius);
        }

        // Spark/flash particles along the beam
        for (int i = 0; i < def.particleCount; i++)
        {
            float t = ((float)rand() / RAND_MAX);
            Vec2f along = origin + (hit - origin) * t;
            particles.burst(along, 1, 20.0f, 80.0f,
                            def.flashR, def.flashG, def.flashB,
                            PT_SPARK, 0.1f, 0.3f);
        }
        // Big sparks at impact
        particles.burst(hit, 30, 60.0f, 200.0f,
                        def.flashR, def.flashG, def.flashB,
                        PT_SPARK, 0.2f, 0.6f);
    }

    // Generic explosion: applies damage/knockback to all tanks in radius,
    // carves the terrain, spawns particles, and adds a visual flash.
    void explode(Vec2f pos, int weaponKind, int ownerIdx)
    {
        const WeaponDef& def = weaponDef(weaponKind);
        (void)ownerIdx;

        // Visual flash
        Explosion ex;
        ex.pos = pos;
        ex.radius = def.explosionRadius;
        ex.maxLife = 0.45f;
        ex.life = ex.maxLife;
        ex.r = def.flashR; ex.g = def.flashG; ex.b = def.flashB;
        explosions.push_back(ex);

        // Carve terrain
        if (terrain)
        {
            terrain->destroyCircle(pos.x, pos.y, def.explosionRadius);

            // Digger weapon: extra vertical channel
            if (def.digger)
            {
                for (int dy = 0; dy < (int)(def.explosionRadius * 4); dy += 2)
                {
                    terrain->destroyCircle(pos.x, pos.y - dy, def.explosionRadius * 0.8f);
                }
            }
        }

        // Knockback + damage to tanks
        for (auto* t : tanks)
        {
            if (!t || !t->alive) continue;
            Vec2f delta = t->pos - pos;
            float dist = delta.len();
            float r = def.explosionRadius * 3.0f; // knockback range > crater radius
            if (dist < r)
            {
                float falloff = 1.0f - (dist / r);
                falloff *= falloff; // quadratic falloff for snappier feel
                Vec2f dir = (dist > 0.001f) ? (delta / dist) : Vec2f(0, 1);
                // Bias upward so tanks pop up rather than just sliding
                dir.y += 0.6f;
                dir = dir.norm();
                Vec2f J = dir * (def.knockback * falloff);
                t->applyImpulse(J, pos);

                float dmg = def.damage * falloff;
                t->takeDamage(dmg);
            }
        }

        // Particle effects: per-weapon
        if (def.napalm)
        {
            // Lots of fire, some smoke, some sparks
            particles.burst(pos, def.particleCount, 30.0f, 140.0f,
                            255, 100, 30, PT_FIRE, 1.5f, 3.5f);
            particles.burst(pos, def.particleCount / 4, 10.0f, 50.0f,
                            80, 80, 80, PT_SMOKE, 1.0f, 2.5f);
            particles.burst(pos, def.particleCount / 3, 80.0f, 200.0f,
                            255, 200, 80, PT_SPARK, 0.2f, 0.6f);
        }
        else if (def.digger)
        {
            // Mostly downward debris
            particles.cone(pos, Vec2f(0, -1), (float)M_PI * 0.6f,
                           def.particleCount, 60.0f, 180.0f,
                           120, 220, 120, PT_DEBRIS, 1.0f, 2.0f);
            particles.burst(pos, 20, 30.0f, 100.0f, 200, 230, 200, PT_SPARK, 0.2f, 0.5f);
        }
        else
        {
            // Standard: debris cone upward + sparks + smoke
            int debrisCount = def.particleCount;
            int sparkCount  = def.particleCount / 2;
            int smokeCount  = def.particleCount / 3;

            // Debris flies upward in a cone (mostly), terrain colored
            uint8_t dr = 140, dg = 90, db = 50; // dirt
            particles.cone(pos, Vec2f(0, 1), (float)M_PI * 0.9f,
                           debrisCount, 80.0f, 260.0f,
                           dr, dg, db, PT_DEBRIS, 1.2f, 2.4f);

            // Bright sparks burst outward
            particles.burst(pos, sparkCount, 60.0f, 240.0f,
                            def.flashR, def.flashG, def.flashB,
                            PT_SPARK, 0.2f, 0.7f);

            // Smoke lingering
            particles.burst(pos, smokeCount, 10.0f, 40.0f,
                            80, 80, 80, PT_SMOKE, 1.0f, 2.5f);
        }
    }

};

#endif
