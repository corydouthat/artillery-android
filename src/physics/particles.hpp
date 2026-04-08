// particles.hpp
// Pool-based particle system for explosion debris, sparks, smoke, fire.
// Each particle has a type which controls its update behavior.

#ifndef PARTICLES_HPP
#define PARTICLES_HPP

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>
#include "vec.hpp"
#include "../terrain/pixel_map.hpp"

enum ParticleType
{
    PT_DEBRIS = 0,  // chunks of terrain: gravity, collide+settle
    PT_SPARK,       // bright fast-fading bits, gravity, no collision
    PT_SMOKE,       // rises slowly, fades, no collision
    PT_FIRE,        // rises slowly with flicker, hot color, lingers
    PT_DUST,        // light slow-falling cloud
};

struct Particle
{
    Vec2f pos;
    Vec2f vel;
    float life;       // remaining seconds
    float maxLife;
    uint8_t r, g, b;
    uint8_t type;
    bool active;
    bool deposited;   // for debris that came to rest as terrain

    Particle()
        : life(0), maxLife(1), r(255), g(255), b(255),
          type(PT_SPARK), active(false), deposited(false)
    {}
};

class ParticleSystem
{
public:
    std::vector<Particle> particles;
    Vec2f gravity;
    float drag;

    ParticleSystem() : gravity(0.0f, -260.0f), drag(0.5f) {}

    void clear() { particles.clear(); }

    int activeCount() const
    {
        int n = 0;
        for (const auto& p : particles) if (p.active) n++;
        return n;
    }

    Particle& spawn()
    {
        // Reuse inactive slot when possible
        for (auto& slot : particles)
        {
            if (!slot.active) { slot = Particle(); slot.active = true; return slot; }
        }
        particles.emplace_back();
        particles.back().active = true;
        return particles.back();
    }

    // Convenience: spawn an isotropic burst
    void burst(Vec2f pos, int count, float speedMin, float speedMax,
               uint8_t r, uint8_t g, uint8_t b, uint8_t type,
               float lifeMin, float lifeMax)
    {
        for (int i = 0; i < count; i++)
        {
            Particle& p = spawn();
            p.pos = pos;
            float angle = ((float)rand() / RAND_MAX) * 2.0f * (float)M_PI;
            float speed = speedMin + ((float)rand() / RAND_MAX) * (speedMax - speedMin);
            p.vel = Vec2f(cosf(angle) * speed, sinf(angle) * speed);
            p.r = r; p.g = g; p.b = b;
            p.type = type;
            p.maxLife = lifeMin + ((float)rand() / RAND_MAX) * (lifeMax - lifeMin);
            p.life = p.maxLife;
        }
    }

    // Directed cone burst — used for upward debris cones from impacts
    void cone(Vec2f pos, Vec2f dir, float spread, int count,
              float speedMin, float speedMax,
              uint8_t r, uint8_t g, uint8_t b, uint8_t type,
              float lifeMin, float lifeMax)
    {
        float baseAngle = atan2f(dir.y, dir.x);
        for (int i = 0; i < count; i++)
        {
            Particle& p = spawn();
            p.pos = pos;
            float a = baseAngle + (((float)rand() / RAND_MAX) - 0.5f) * spread;
            float speed = speedMin + ((float)rand() / RAND_MAX) * (speedMax - speedMin);
            p.vel = Vec2f(cosf(a) * speed, sinf(a) * speed);
            p.r = r; p.g = g; p.b = b;
            p.type = type;
            p.maxLife = lifeMin + ((float)rand() / RAND_MAX) * (lifeMax - lifeMin);
            p.life = p.maxLife;
        }
    }

    void update(float dt, PixelMap* terrain)
    {
        for (auto& p : particles)
        {
            if (!p.active) continue;

            p.life -= dt;
            if (p.life <= 0.0f) { p.active = false; continue; }

            switch (p.type)
            {
                case PT_DEBRIS:
                {
                    // Gravity + light air drag
                    p.vel += gravity * dt;
                    p.vel *= (1.0f - drag * dt);

                    Vec2f next = p.pos + p.vel * dt;

                    // Terrain collision
                    if (terrain && terrain->isSolid((int)roundf(next.x), (int)roundf(next.y)))
                    {
                        // Try to settle as a deposited pixel just above the surface
                        int sx = (int)roundf(next.x);
                        int sy = terrain->surfaceY(sx);
                        if (sy >= 0 && sy + 1 < terrain->height &&
                            !terrain->isSolid(sx, sy + 1))
                        {
                            terrain->setPixel(sx, sy + 1, p.r, p.g, p.b);
                        }
                        p.deposited = true;
                        p.active = false;
                    }
                    else
                    {
                        p.pos = next;
                    }
                    break;
                }
                case PT_SPARK:
                {
                    p.vel += gravity * 0.6f * dt;
                    p.vel *= (1.0f - 0.8f * dt);
                    p.pos += p.vel * dt;
                    // Sparks dim as they fade — handled at render time
                    break;
                }
                case PT_SMOKE:
                {
                    // Buoyant: anti-gravity that decays
                    p.vel.y += 30.0f * dt;
                    p.vel *= (1.0f - 1.2f * dt);
                    // Slight horizontal jitter
                    p.vel.x += (((float)rand() / RAND_MAX) - 0.5f) * 8.0f * dt;
                    p.pos += p.vel * dt;
                    break;
                }
                case PT_FIRE:
                {
                    // Rises with flicker
                    p.vel.y += 40.0f * dt;
                    p.vel *= (1.0f - 1.5f * dt);
                    p.vel.x += (((float)rand() / RAND_MAX) - 0.5f) * 20.0f * dt;
                    p.pos += p.vel * dt;
                    // Fire damages terrain very lightly while it burns (creates smoldering)
                    break;
                }
                case PT_DUST:
                {
                    p.vel += gravity * 0.15f * dt;
                    p.vel *= (1.0f - 0.5f * dt);
                    p.pos += p.vel * dt;
                    break;
                }
            }
        }
    }
};

#endif
