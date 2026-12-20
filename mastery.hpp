// SPDX-License-Identifier: MIT
//
// Arsenal Mastery's rules with no game in them: XP to level, the form a level asks for, the
// experience goal that drives the game's own level-up check, the damage a level gives and the enemy
// rebalance. A port of tiers.luau and power.luau of the RAC-RS mod; tests/logic_test.cpp holds the
// numbers of its README against it.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

#include "mastery_data.hpp"

namespace am {

enum class Scene : std::uint8_t { Every, V3, Off };
enum class Rebalance : std::uint8_t { Off, Standard, Hard };

// The settings, read once a second.
struct Settings {
    double xp_rate = 1.0;
    bool all8 = false;            // "level_cap": all 8 in the first game
    bool mega_by_level = false;   // "mega": Mega and Ultra by level
    Scene scene = Scene::V3;
    bool panel = true;
    Rebalance rebalance = Rebalance::Standard;
    bool level_power = true;
    int start_floor = 1;          // "start_level": 1 (off) to 8
    double weapon_damage = 1.0;
    bool challenge = false;       // the game is in Challenge Mode (not a setting: read from the save)
};

inline int cap_now(const Settings& s) { return (s.all8 || s.challenge) ? 8 : 5; }

// Raw XP a weapon needs for level n (2..8). "All 8 in the first game" squeezes V4..V8 towards V3.
inline std::int32_t need(const WeaponDef& w, int n, const Settings& s) {
    double v = w.xp[n - 2];
    if (n >= 4 && s.all8) {
        const double v3 = w.xp[1];
        v = v3 + (v - v3) / 2.5;
    }
    return static_cast<std::int32_t>(std::floor(v));
}

inline int tier_of(const WeaponDef& w, std::int32_t xp, const Settings& s) {
    const int cap = cap_now(s);
    int t = 1;
    for (int n = 2; n <= cap; ++n) {
        if (xp >= need(w, n, s)) {
            t = n;
        } else {
            break;
        }
    }
    if (s.start_floor > t) {
        t = std::min(s.start_floor, 8);
    }
    return t;
}

// The form index (0 base, 1 evolved or Mega, 2 Mega, 3 Ultra) level t asks for; never below the
// weapon's current one (the mod never takes a form away), never past the chain.
inline int desired_form(const WeaponDef& w, int t, int cur, int len, const Settings& s) {
    int d = 0;
    if (w.kind == Kind::Evo || w.kind == Kind::Evo2) {
        if (t >= 3) {
            d = 1;
        }
        if (w.kind == Kind::Evo && s.challenge) {
            if (s.mega_by_level && t >= 6) {
                d = 2;
            }
            if (t >= 8 && (cur >= 2 || s.mega_by_level)) {
                d = 3;
            }
        }
    } else if (w.kind == Kind::Two) {
        if (s.challenge && s.mega_by_level && t >= 6) {
            d = 1;
        }
    }
    d = std::max(d, cur);
    d = std::min(d, len - 1);
    return d;
}

// The experience goal (raw XP >> 5) to write in the current row: the game's own check starts its
// level-up when the weapon's XP reaches it, and its bar fills towards it. 0: no check, a full bar.
inline std::int32_t want_goal(const WeaponDef& w, std::int32_t, int t, int cur, int len, const Settings& s) {
    const int cap = cap_now(s);
    if (s.scene == Scene::Off) {
        return 0;
    }
    if (s.scene == Scene::V3) {
        for (int n = t + 1; n <= cap; ++n) {
            if (desired_form(w, n, cur, len, s) > cur) {
                return static_cast<std::int32_t>(std::ceil(need(w, n, s) / 32.0));
            }
        }
        return 0;
    }
    if (t >= cap) {
        return 0;
    }
    return static_cast<std::int32_t>(std::ceil(need(w, t + 1, s) / 32.0));
}

// Level power: V1-V2 on the base form, V3 = the evolved form's own damage again, V4-V8 on it.
inline constexpr double kMultEvo[8] = {1.00, 1.25, 1.00, 1.25, 1.55, 1.90, 2.35, 3.00};
inline constexpr double kMultFlat[8] = {1.00, 1.25, 1.50, 1.80, 2.15, 2.60, 3.10, 3.75};

// "No worse weapon": the factor an evolved form needs when its retail damage (direct + area) is
// below its base form's V2 damage (Lava Gun and Hoverbomb Gun: the same as the base). 1 for the rest.
inline double form_floor(const WeaponDef& w) {
    if (w.kind != Kind::Evo && w.kind != Kind::Evo2) {
        return 1.0;
    }
    const Chain* chain = nullptr;
    for (const Chain& c : kChains) {
        if (c.slot == w.slot) {
            chain = &c;
        }
    }
    if (chain == nullptr || chain->n < 2) {
        return 1.0;
    }
    const RowDamage *base = nullptr, *evolved = nullptr;
    for (const RowDamage& d : kRowDamage) {
        if (d.row == chain->rows[0]) {
            base = &d;
        }
        if (d.row == chain->rows[1]) {
            evolved = &d;
        }
    }
    if (base == nullptr || evolved == nullptr) {
        return 1.0;
    }
    const double sb = double(base->direct) + double(base->area);
    const double se = double(evolved->direct) + double(evolved->area);
    if (se > 0 && sb * kMultEvo[1] > se * 1.001) {
        return sb * kMultEvo[1] / se;
    }
    return 1.0;
}

// Level power of weapon w at level t in form fi.
inline double power_at(const WeaponDef& w, int t, int fi) {
    t = std::clamp(t, 1, 8);
    double m;
    if (w.kind == Kind::Evo || w.kind == Kind::Evo2) {
        m = (fi == 0 && t >= 3) ? kMultEvo[1] : kMultEvo[t - 1];
        if (fi == 1) {
            m *= form_floor(w);
        }
    } else {
        m = kMultFlat[t - 1];
    }
    return m;
}

// Story position of each level (0 Aranos .. 20 Yeedil); the side levels take the nearest planet.
inline constexpr int kStoryOrder[27] = {0, 1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13,
                                        14, 15, 16, 17, 18, 19, 20, 12, 10, 12, 2,  1,  2};

// Enemies take 1/r of the damage: r grows with the story position (Challenge Mode a bit more).
inline double rebalance_of(Rebalance mode, int level, bool challenge) {
    if (mode == Rebalance::Off) {
        return 1.0;
    }
    const double p = (level >= 0 && level < 27 ? kStoryOrder[level] : 0) / 20.0;
    double r = (mode == Rebalance::Hard) ? (1 + 0.6 * p) : (1 + 0.25 * p);
    if (challenge) {
        r *= 1.25;
    }
    return r;
}

// What the records of form fi of weapon w hold at level t: retail x this.
inline double form_factor(const WeaponDef& w, int t, int fi, const Settings& s, int level) {
    const double m = s.level_power ? power_at(w, t, fi) : 1.0;
    return m * s.weapon_damage / rebalance_of(s.rebalance, level, s.challenge);
}

inline const WeaponDef* weapon_of(int slot) {
    for (const WeaponDef& w : kWeapons) {
        if (w.slot == slot) {
            return &w;
        }
    }
    return nullptr;
}

inline const Chain* chain_of(int slot) {
    for (const Chain& c : kChains) {
        if (c.slot == slot) {
            return &c;
        }
    }
    return nullptr;
}

inline const RowDamage* damage_of(int row) {
    for (const RowDamage& d : kRowDamage) {
        if (d.row == row) {
            return &d;
        }
    }
    return nullptr;
}

}  // namespace am
