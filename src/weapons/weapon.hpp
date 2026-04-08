// weapon.hpp
// Weapon definitions: data-driven table of all weapon kinds.
// Tunable from one place; the world dispatches per-weapon behavior in
// World::onProjectileImpact / World::launchWeapon.

#ifndef WEAPON_HPP
#define WEAPON_HPP

#include <cstdint>

enum WeaponKind
{
    WK_SHELL = 0,        // basic projectile, small explosion
    WK_HEAVY,            // big shell: huge crater, big knockback
    WK_CLUSTER,          // splits into fragments mid-air after fuse
    WK_NAPALM,           // showers burning particles on impact
    WK_RAILGUN,          // hitscan beam, no projectile
    WK_DIGGER,           // small explosion but tunnels deep on impact

    // Internal-only kinds (not selectable in UI)
    WK_CLUSTER_FRAG,

    WK_COUNT
};

// Number of weapons the player can cycle through
static const int NUM_SELECTABLE_WEAPONS = 6;

struct WeaponDef
{
    const char* name;

    // Projectile physics
    float projectileMass;
    float projectileRadius;
    float dragScale;        // 1.0 = world default; 0.5 = half drag

    // Explosion / impact
    float explosionRadius;  // crater radius
    float damage;           // HP damage at center (falls off with distance)
    float knockback;        // peak impulse magnitude

    // Visuals
    int   particleCount;
    uint8_t projR, projG, projB;
    uint8_t flashR, flashG, flashB;

    // Special behaviors
    bool  isInstant;        // hitscan (no projectile body)
    int   clusterCount;     // >0: split into N fragments
    float fuseTime;         // >0: explode mid-air after this many seconds
    bool  digger;           // carve a vertical channel on impact
    bool  napalm;           // spawn lingering fire particles
};

// Centralized weapon table — TUNE HERE
inline const WeaponDef& weaponDef(int kind)
{
    static const WeaponDef table[WK_COUNT] = {
        // SHELL — baseline, fast and accurate
        {
            /*name*/            "Shell",
            /*projMass*/        1.0f,
            /*projRadius*/      2.0f,
            /*dragScale*/       1.0f,
            /*explRadius*/      24.0f,
            /*damage*/          30.0f,
            /*knockback*/       900.0f,
            /*particleCount*/   40,
            /*projColor*/       255, 220, 50,
            /*flashColor*/      255, 200, 60,
            /*isInstant*/       false,
            /*clusterCount*/    0,
            /*fuseTime*/        0.0f,
            /*digger*/          false,
            /*napalm*/          false,
        },
        // HEAVY — slow & arching, devastating
        {
            "Heavy",
            4.0f,   3.5f,
            0.6f,   // less drag — heavy mass + low drag = punchy long arcs
            55.0f,  90.0f,  3500.0f,
            120,
            255, 100, 30,
            255, 140, 40,
            false, 0, 0.0f, false, false,
        },
        // CLUSTER — splits in air into 6 fragments
        {
            "Cluster",
            1.2f,  3.0f,
            1.0f,
            14.0f, 18.0f,  450.0f,    // weak parent (fragments do the work)
            20,
            200, 200, 255,
            220, 220, 255,
            false,
            6,                          // 6 fragments
            1.4f,                       // fuse time before splitting (lobbed bomb opens mid-arc)
            false, false,
        },
        // NAPALM — small crater + lots of lingering fire
        {
            "Napalm",
            1.5f,  3.0f,
            1.0f,
            16.0f, 20.0f,  500.0f,
            160,                         // many fire particles
            255, 80, 20,
            255, 120, 30,
            false, 0, 0.0f, false,
            true,                        // napalm flag
        },
        // RAILGUN — instant beam, narrow channel
        {
            "Railgun",
            0.0f,  0.0f,
            0.0f,
            8.0f,  70.0f,  1200.0f,
            80,
            220, 240, 255,
            220, 240, 255,
            true,                        // hitscan
            0, 0.0f, false, false,
        },
        // DIGGER — carves a vertical tunnel
        {
            "Digger",
            2.5f,  3.0f,
            1.0f,
            10.0f, 25.0f,  600.0f,
            30,
            120, 220, 120,
            150, 240, 150,
            false, 0, 0.0f,
            true,                        // digger flag
            false,
        },
        // CLUSTER_FRAG (internal — what cluster splits into)
        {
            "Frag",
            0.6f,  2.0f,
            1.0f,
            18.0f, 22.0f,  600.0f,
            25,
            220, 220, 255,
            220, 220, 255,
            false, 0, 0.0f, false, false,
        },
    };
    return table[kind];
}

#endif
