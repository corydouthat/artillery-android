// tank.hpp
// Tank as a 2D rigid body: position, velocity, rotation, HP.
// Tanks experience gravity, rest on terrain via footprint sampling, and
// take impulses from explosions (with torque from offset hits).

#ifndef TANK_HPP
#define TANK_HPP

#include <cmath>
#include <cstdint>
#include "vec.hpp"
#include "../terrain/pixel_map.hpp"

struct Tank
{
    // Linear state
    Vec2f pos;        // chassis center
    Vec2f vel;

    // Rotational state
    float angle;      // body rotation in radians (0 = upright)
    float angVel;

    // Aim & loadout (player input)
    float aimAngle;   // turret angle in world space (radians from +x)
    float power;      // launch power in pixels/sec
    int   weaponIdx;  // selected WeaponKind

    // Combat
    int   hp;
    int   maxHp;
    bool  alive;

    // Physical body
    float halfWidth;
    float halfHeight;
    float mass;
    float moment;     // moment of inertia (precomputed)

    // World contact
    bool  grounded;
    float groundedTimer; // seconds airborne since last grounded

    // Color
    uint8_t colorR, colorG, colorB;

    Tank()
        : pos(0, 0), vel(0, 0)
        , angle(0), angVel(0)
        , aimAngle(1.0f), power(300.0f), weaponIdx(0)
        , hp(100), maxHp(100), alive(true)
        , halfWidth(8), halfHeight(4), mass(50.0f), moment(50.0f * 80.0f)
        , grounded(false), groundedTimer(0.0f)
        , colorR(80), colorG(140), colorB(220)
    {}

    void recomputeInertia()
    {
        // Solid rectangle: I = (1/12) * m * (w^2 + h^2)
        float w = halfWidth * 2.0f;
        float h = halfHeight * 2.0f;
        moment = (1.0f / 12.0f) * mass * (w * w + h * h);
        if (moment < 1.0f) moment = 1.0f;
    }

    // Apply impulse `J` (mass*velocity units) at world point `at`.
    // The point's offset from the center contributes torque.
    void applyImpulse(const Vec2f& J, const Vec2f& at)
    {
        if (!alive) return;
        vel += J / mass;
        Vec2f r = at - pos;
        float torque = r % J;          // 2D cross
        angVel += torque / moment;
        // Tanks lift off the ground when hit
        grounded = false;
    }

    void takeDamage(float dmg)
    {
        if (!alive) return;
        float h = (float)hp - dmg;
        if (h <= 0.0f) { hp = 0; alive = false; }
        else hp = (int)h;
    }

    // Returns max terrain surface Y under the tank's footprint.
    int sampleGround(const PixelMap* terrain) const
    {
        if (!terrain) return -1;
        int leftX  = (int)floorf(pos.x - halfWidth);
        int rightX = (int)ceilf (pos.x + halfWidth);
        int maxG = -1;
        for (int x = leftX; x <= rightX; x++)
        {
            int sy = terrain->surfaceY(x);
            if (sy > maxG) maxG = sy;
        }
        return maxG;
    }

    void update(float dt, PixelMap* terrain, const Vec2f& worldGravity)
    {
        if (!alive)
        {
            // Dead tanks still settle on the ground (so the wreck stays put)
            vel += worldGravity * dt;
            pos += vel * dt;
            int g = sampleGround(terrain);
            if (g >= 0)
            {
                float groundY = (float)g + halfHeight;
                if (pos.y < groundY) { pos.y = groundY; vel = Vec2f(0,0); }
            }
            return;
        }

        // Apply gravity (always — we want hanging tanks to fall)
        vel += worldGravity * dt;

        // Light air drag
        vel *= (1.0f - 0.4f * dt);
        angVel *= (1.0f - 1.5f * dt);

        // Integrate
        pos += vel * dt;
        angle += angVel * dt;

        // Terrain collision via footprint sampling
        int maxG = sampleGround(terrain);
        bool wasGrounded = grounded;
        grounded = false;
        if (maxG >= 0)
        {
            float groundY = (float)maxG + halfHeight;
            if (pos.y < groundY)
            {
                float pen = groundY - pos.y;
                pos.y = groundY;

                // Vertical bounce — fairly damped (tanks aren't basketballs)
                if (vel.y < 0.0f)
                    vel.y = -vel.y * 0.18f;

                // Horizontal friction
                vel.x *= 0.55f;
                angVel *= 0.4f;

                // Slow tanks come to rest, snapping upright
                float speed = vel.len();
                if (speed < 8.0f && fabsf(angVel) < 1.0f && pen < 4.0f)
                {
                    vel = Vec2f(0, 0);
                    angVel = 0;
                    // Smooth toward upright
                    angle *= 0.7f;
                    if (fabsf(angle) < 0.02f) angle = 0;
                    grounded = true;
                }
                else
                {
                    // Counts as briefly grounded for jump purposes but still moving
                    grounded = false;
                }
            }
        }

        groundedTimer = grounded ? 0.0f : groundedTimer + dt;
        (void)wasGrounded;
    }

    // Muzzle position in world space (end of barrel)
    Vec2f muzzleWorld() const
    {
        float barrelLen = halfWidth * 2.5f;
        return Vec2f(pos.x + cosf(aimAngle) * barrelLen,
                     pos.y + halfHeight * 0.3f + sinf(aimAngle) * barrelLen);
    }

    bool isMoving() const
    {
        return vel.lenSq() > 1.0f || fabsf(angVel) > 0.05f;
    }
};

#endif
