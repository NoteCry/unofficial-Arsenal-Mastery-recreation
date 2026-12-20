// SPDX-License-Identifier: MIT
// Holds src/mastery.hpp against the numbers in the RAC-RS mod's README. No game needed:
//   g++ -std=c++17 -Isrc tests/logic_test.cpp -o logic_test && ./logic_test
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "mastery.hpp"

static int failures = 0;
#define CHECK(cond)                                                                   \
    do {                                                                              \
        if (!(cond)) {                                                                \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);               \
            ++failures;                                                               \
        }                                                                             \
    } while (0)
static bool near(double a, double b) { return std::fabs(a - b) < 1e-9; }

int main() {
    using namespace am;
    Settings s;  // defaults: standard cap, scene V3, standard rebalance

    // README table rows (V2..V8).
    const WeaponDef* lancer = weapon_of(0x1e);
    CHECK(lancer && lancer->xp[0] == 3600 && lancer->xp[1] == 8960 && lancer->xp[6] == 310000);
    const WeaponDef* bomb = weapon_of(0x0c);
    CHECK(bomb && bomb->xp[2] == 21000 && bomb->xp[5] == 155000);
    const WeaponDef* wrench = weapon_of(0x0a);
    CHECK(wrench && wrench->kind == Kind::Wrench && wrench->xp[0] == 1200 && wrench->xp[6] == 45000);
    const WeaponDef* zodiac = weapon_of(0x2b);
    CHECK(zodiac && zodiac->kind == Kind::None && zodiac->xp[3] == 65000);
    CHECK(kWeaponCount == 25 && kChainCount == 25);

    // Levels: standard cap V5, Challenge Mode V8, start floor.
    CHECK(tier_of(*lancer, 0, s) == 1);
    CHECK(tier_of(*lancer, 3599, s) == 1);
    CHECK(tier_of(*lancer, 3600, s) == 2);
    CHECK(tier_of(*lancer, 8960, s) == 3);
    CHECK(tier_of(*lancer, 54000, s) == 5);
    CHECK(tier_of(*lancer, 400000, s) == 5);
    s.challenge = true;
    CHECK(tier_of(*lancer, 143600, s) == 6);
    CHECK(tier_of(*lancer, 310000, s) == 8);
    s.challenge = false;
    s.start_floor = 4;
    CHECK(tier_of(*lancer, 0, s) == 4);
    s.start_floor = 1;

    // "All 8 in the first game": V4..V8 squeezed towards V3.
    s.all8 = true;
    CHECK(need(*lancer, 3, s) == 8960);
    CHECK(need(*lancer, 4, s) == 14976);   // 8960 + (24000 - 8960) / 2.5
    CHECK(need(*lancer, 8, s) == 129376);  // 8960 + (310000 - 8960) / 2.5
    CHECK(tier_of(*lancer, 129376, s) == 8);
    s.all8 = false;

    // Forms: V3 evolves; Mega / Ultra only in Challenge Mode.
    CHECK(desired_form(*lancer, 2, 0, 4, s) == 0);
    CHECK(desired_form(*lancer, 3, 0, 4, s) == 1);
    CHECK(desired_form(*lancer, 8, 1, 4, s) == 1);  // not Challenge Mode
    s.challenge = true;
    CHECK(desired_form(*lancer, 8, 1, 4, s) == 1);  // "keep vendors": no Mega by level
    CHECK(desired_form(*lancer, 8, 2, 4, s) == 3);  // a Mega weapon turns Ultra at V8
    s.mega_by_level = true;
    CHECK(desired_form(*lancer, 6, 1, 4, s) == 2);
    CHECK(desired_form(*lancer, 8, 1, 4, s) == 3);
    CHECK(desired_form(*bomb, 6, 0, 2, s) == 1);
    CHECK(desired_form(*bomb, 5, 0, 2, s) == 0);
    CHECK(desired_form(*zodiac, 8, 0, 1, s) == 0);
    CHECK(desired_form(*weapon_of(0x09), 3, 0, 2, s) == 1);  // Clank Zapper evolves, no Mega
    CHECK(desired_form(*weapon_of(0x09), 8, 1, 2, s) == 1);
    CHECK(desired_form(*lancer, 1, 2, 4, s) == 2);  // never takes a form away
    s.challenge = false;
    s.mega_by_level = false;

    // Goals: V3 mode = the next form change (the Lancer's is the game's own 8960 / 32 = 280).
    s.scene = Scene::V3;
    CHECK(want_goal(*lancer, 0, 1, 0, 4, s) == 280);
    CHECK(want_goal(*lancer, 0, 3, 1, 4, s) == 0);  // no more form changes in the first game
    s.scene = Scene::Every;
    CHECK(want_goal(*lancer, 0, 1, 0, 4, s) == 113);  // ceil(3600 / 32)
    CHECK(want_goal(*lancer, 0, 5, 1, 4, s) == 0);    // at the cap
    s.scene = Scene::Off;
    CHECK(want_goal(*lancer, 0, 1, 0, 4, s) == 0);

    // Power: weapons that evolve.
    CHECK(near(power_at(*lancer, 1, 0), 1.00));
    CHECK(near(power_at(*lancer, 2, 0), 1.25));
    CHECK(near(power_at(*lancer, 3, 0), 1.25));  // still the base form: V2's bonus
    CHECK(near(power_at(*lancer, 3, 1), 1.00));  // the evolved weapon with its own damage
    CHECK(near(power_at(*lancer, 4, 1), 1.25));
    CHECK(near(power_at(*lancer, 5, 1), 1.55));
    CHECK(near(power_at(*lancer, 6, 1), 1.90));
    CHECK(near(power_at(*lancer, 7, 1), 2.35));
    CHECK(near(power_at(*lancer, 8, 1), 3.00));
    // Weapons that keep their form and the wrench.
    for (int t = 1; t <= 8; ++t) {
        const double flat[8] = {1.00, 1.25, 1.50, 1.80, 2.15, 2.60, 3.10, 3.75};
        CHECK(near(power_at(*zodiac, t, 0), flat[t - 1]));
        CHECK(near(power_at(*wrench, t, 0), flat[t - 1]));
        CHECK(near(power_at(*bomb, t, 1), flat[t - 1]));
    }
    // Lava Gun and Hoverbomb Gun: the evolved form has the base's damage, so x1.25 more; nobody else.
    CHECK(near(form_floor(*weapon_of(0x1d)), 1.25));
    CHECK(near(form_floor(*weapon_of(0x19)), 1.25));
    CHECK(near(power_at(*weapon_of(0x1d), 3, 1), 1.25));
    CHECK(near(power_at(*weapon_of(0x1d), 8, 1), 3.75));
    int floored = 0;
    for (const WeaponDef& w : kWeapons) {
        if (form_floor(w) > 1.0) {
            ++floored;
        }
    }
    CHECK(floored == 2);

    // No level makes any form of any weapon hit weaker than the weapon one level before it (README:
    // "no level-up makes a weapon weaker"), counting a weapon's retail damage as direct + area.
    for (const WeaponDef& w : kWeapons) {
        const Chain* c = chain_of(w.slot);
        CHECK(c != nullptr);
        if (c == nullptr || c->n < 2) {
            continue;
        }
        const RowDamage* b = damage_of(c->rows[0]);
        const RowDamage* e = damage_of(c->rows[1]);
        CHECK(b != nullptr && e != nullptr);
        if (b == nullptr || e == nullptr) {
            continue;
        }
        const double v2_base = (b->direct + b->area) * power_at(w, 2, 0);
        const double v3_evolved = (e->direct + e->area) * power_at(w, 3, 1);
        if (w.kind == Kind::Evo || w.kind == Kind::Evo2) {
            if (!(v3_evolved + 1e-6 >= v2_base)) {
                std::printf("weaker on evolving: %s  V2 %.3f -> V3 %.3f\n", w.name, v2_base, v3_evolved);
                ++failures;
            }
        }
    }

    // Rebalance: up to 20 % less at Yeedil (Standard), 38 % (Hard), 20 % more in Challenge Mode.
    CHECK(near(rebalance_of(Rebalance::Off, 20, false), 1.0));
    CHECK(near(rebalance_of(Rebalance::Standard, 0, false), 1.0));
    CHECK(near(1.0 / rebalance_of(Rebalance::Standard, 20, false), 0.8));
    CHECK(std::fabs(1.0 / rebalance_of(Rebalance::Hard, 20, false) - 0.625) < 1e-9);
    CHECK(near(1.0 / rebalance_of(Rebalance::Standard, 20, true), 0.64));
    CHECK(near(rebalance_of(Rebalance::Standard, 99, false), 1.0));  // an unknown level: no change

    // The factor the records hold: level power x weapon damage / rebalance.
    s = Settings{};
    s.weapon_damage = 2.0;
    s.rebalance = Rebalance::Standard;
    CHECK(near(form_factor(*lancer, 5, 1, s, 20), 1.55 * 2.0 / 1.25));
    s.level_power = false;
    CHECK(near(form_factor(*lancer, 5, 1, s, 20), 2.0 / 1.25));

    if (failures == 0) {
        std::printf("all checks passed\n");
        return 0;
    }
    std::printf("%d check(s) failed\n", failures);
    return 1;
}
