// body.hpp
// Simple 2D rigid body for projectile physics

#ifndef BODY_HPP
#define BODY_HPP

#include "vec.hpp"

struct Body
{
    Vec2f pos;
    Vec2f vel;
    Vec2f acc;
    float mass;
    float radius;    // collision radius
    bool active;

    Body() : mass(1.0f), radius(2.0f), active(false) {}

    Body(Vec2f p, Vec2f v, float m = 1.0f, float r = 2.0f)
        : pos(p), vel(v), mass(m), radius(r), active(true) {}
};

#endif
