// SPDX-License-Identifier: MIT
//
// Loads the built mod (the .so) into a fake game and plays weapons through their levels. The fake
// game is the SDK's table of host functions with a 32 MB memory, an item table with the retail
// damages and chains (the mod's own data), the weapon XP / row / owned arrays at the NTSC-U v1.01
// addresses, and stand-ins for the game's functions that the mod hooks or calls:
//   Weapon_LevelUp   the row moves to the next, the XP is kept at least the old row's goal << 5
//   Item_Upgrade     the Mega purchase: two rows on (one for the two-version weapons), XP cleared
//   the game's own per-tick level-up check: a held weapon whose XP >> 5 reaches its row's goal calls
//   Weapon_LevelUp (and, like the game, starts its scene first: counted as `scenes`)
// It checks what the mod writes into the game's memory and what it lets the game do. It cannot say
// whether the game's real code behaves as the stand-ins do: that needs the game.
//
//   sim_test <path to arsenal_mastery.so>

#include <dlfcn.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "discs.hpp"
#include "mastery.hpp"
#include "openrac/mod.hpp"

using namespace am;

static int failures = 0;
#define CHECK(c)                                                                  \
    do {                                                                          \
        if (!(c)) {                                                               \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c);              \
            ++failures;                                                           \
        }                                                                         \
    } while (0)
static bool near(double a, double b, double e = 1e-4) { return std::fabs(a - b) <= e * std::max(1.0, std::fabs(b)); }

// ---- the fake game ------------------------------------------------------------------------------------

static uint8_t* mem;
static const Disc* D = &kDiscs[0];  // NTSC-U v1.01
static std::map<std::string, std::string> settings;
static std::map<std::string, void*> hooks;  // by name: the replacement the mod took
static std::vector<std::string> logs;
static openrac_frame_fn frame_fn;
static void* frame_user;
static int level = 0;
static int scenes = 0, level_up_calls = 0;
static std::vector<std::pair<int, int>> fx_calls;
static bool retail_check = true;

template <class T> T rd(uint32_t a) { T v; std::memcpy(&v, mem + a, sizeof v); return v; }
template <class T> void wr(uint32_t a, T v) { std::memcpy(mem + a, &v, sizeof v); }

static uint32_t row_at(int row) { return D->weapon_table + kRowBytes * row; }
static int32_t xp_of(int item) { return rd<int32_t>(D->exp + 4 * item); }
static void set_xp(int item, int32_t v) { wr<int32_t>(D->exp + 4 * item, v); }
static int row_of(int item) { return rd<uint8_t>(D->slot + item); }
static void set_row(int item, int row) { wr<uint8_t>(D->slot + item, static_cast<uint8_t>(row)); }
static double direct_of(int row) { return rd<float>(row_at(row) + kRowDirect); }
static int32_t goal_of(int row) { return rd<int32_t>(row_at(row) + kRowGoal); }
static void hold(int item, bool ready) {
    wr<int32_t>(D->hero + kHeroHeld, item);
    wr<int32_t>(D->hero + kHeroReady, ready ? 1 : 0);
}

// The game's own functions.
static void game_level_up(int32_t item) {
    ++level_up_calls;
    const int row = row_of(item);
    const int next = rd<int16_t>(row_at(row) + kRowNext);
    if (next == 0) return;
    const int32_t goal = goal_of(row);
    set_row(item, next);
    if ((xp_of(item) >> 5) < goal) set_xp(item, goal << 5);
}
static int32_t game_upgrade(int32_t item) {
    const int row = row_of(item);
    const WeaponDef* w = weapon_of(item);
    const int moves = 1; (void)w;
    int cur = row;
    for (int i = 0; i < moves; ++i) {
        const int nx = rd<int16_t>(row_at(cur) + kRowNext);
        if (nx == 0) return i == 0 ? 0 : 1;
        cur = nx;
    }
    set_row(item, cur);
    set_xp(item, 0);
    return 1;
}
static int32_t game_level_load(int32_t, int32_t) { return 0; }
static void game_fx(int32_t item, int32_t row) { fx_calls.push_back({item, row}); }

// The host table.
static void* orig_for(const std::string& n) {
    if (n.find("LevelUp") != std::string::npos || n.find("level_up") != std::string::npos) return reinterpret_cast<void*>(&game_level_up);
    if (n.find("Upgrade") != std::string::npos || n.find("item.upgrade") != std::string::npos) return reinterpret_cast<void*>(&game_upgrade);
    if (n.find("Level_Load") != std::string::npos || n.find("level.load") != std::string::npos) return reinterpret_cast<void*>(&game_level_load);
    return nullptr;
}
static int host_hook(openrac_mod*, const char* name, const char*, void* replacement, void** original) {
    void* o = orig_for(name);
    if (!o) return OPENRAC_HOOK_UNKNOWN;
    *original = o;
    hooks[name] = replacement;
    return OPENRAC_HOOK_OK;
}
static void host_log(openrac_mod*, int, const char* t) { logs.push_back(t); }
static void host_fail(openrac_mod*, const char* r) { logs.push_back(std::string("FAIL: ") + r); }
static int host_bool(openrac_mod*, const char* k) { return settings.count(k) && settings[k] == "1"; }
static double host_float(openrac_mod*, const char* k) { return settings.count(k) ? std::atof(settings[k].c_str()) : 0.0; }
static const char* host_string(openrac_mod*, const char* k) { return settings.count(k) ? settings[k].c_str() : ""; }
static int host_on_frame(openrac_mod*, openrac_frame_fn fn, void* user) { frame_fn = fn; frame_user = user; return 0; }
static void* host_function(const char* name) { return std::strcmp(name, D->upgrade_fx) == 0 ? reinterpret_cast<void*>(&game_fx) : nullptr; }
static openrac_gaddr host_relocate(openrac_gaddr a) { return a; }
static int host_loaded_level() { return level; }
static openrac_gaddr host_weapon_record(openrac_mod*, int32_t item) { return row_at(item); }
static int host_on_overlay(openrac_mod*, openrac_overlay_fn, void*) { return OPENRAC_HOOK_OK; }

// Calls a hook the mod took, as the port would: the replacement(original-ignored) is a C thunk.
static void call_level_up(int32_t item) {
    for (auto& [k, v] : hooks)
        if (k.find("level_up") != std::string::npos || k.find("LevelUp") != std::string::npos) reinterpret_cast<void (*)(int32_t)>(v)(item);
}
static int32_t call_upgrade(int32_t item) {
    for (auto& [k, v] : hooks)
        if (k.find("upgrade") != std::string::npos || k.find("Upgrade") != std::string::npos) return reinterpret_cast<int32_t (*)(int32_t)>(v)(item);
    return -1;
}

// One game tick: the game's own level-up check, then the mod's callback.
static void tick(int n = 1) {
    for (int i = 0; i < n; ++i) {
        if (retail_check) {
            for (const WeaponDef& w : kWeapons) {
                const int row = row_of(w.slot);
                const int32_t goal = goal_of(row);
                const bool has_next = rd<int16_t>(row_at(row) + kRowNext) != 0;
                if (rd<int32_t>(D->hero + kHeroHeld) == w.slot && rd<int32_t>(D->hero + kHeroReady) && has_next && goal > 0 &&
                    (xp_of(w.slot) >> 5) >= goal && w.kind != Kind::Wrench) {
                    ++scenes;
                    call_level_up(w.slot);
                }
            }
        }
        frame_fn(frame_user);
    }
}

// A fresh game: the table, the arrays, the settings.
static void reset(const std::map<std::string, std::string>& s) {
    std::memset(mem, 0, 32u << 20);
    settings = {{"xp_rate", "1.0"}, {"level_cap", "standard"}, {"mega", "keep"}, {"scene", "v3"}, {"panel", "1"},
                {"rebalance", "off"}, {"level_power", "1"}, {"start_level", "off"}, {"weapon_damage", "1.0"}};
    for (auto& [k, v] : s) settings[k] = v;
    for (const Chain& c : kChains) {
        for (int i = 0; i < c.n; ++i) {
            const uint32_t r = row_at(c.rows[i]);
            wr<int16_t>(r + kRowNext, static_cast<int16_t>(i + 1 < c.n ? c.rows[i + 1] : 0));
            const RowDamage* d = damage_of(c.rows[i]);
            if (d) { wr<float>(r + kRowDirect, d->direct); wr<float>(r + kRowArea, d->area); }
            // the game's own goals: the base row at the weapon's V3 XP, the others never reached
            const WeaponDef* w = weapon_of(c.slot);
            wr<int32_t>(r + kRowGoal, i == 0 ? w->xp[1] / 32 : 999999);
        }
        set_row(c.slot, c.rows[0]);
        wr<uint8_t>(D->owned + c.slot, 1);
    }
    wr<int16_t>(D->progress + kProgressCycle, 0);
    hold(-1, false);
    scenes = level_up_calls = 0;
    fx_calls.clear();
    logs.clear();
    hooks.clear();
    retail_check = true;
}

static void* lib;
static openrac_api api;
static void load_mod() {
    std::memset(&api, 0, sizeof api);
    api.size = sizeof api; api.api_major = 1; api.api_minor = 42;
    api.game = "rac2"; api.version = "ntsc"; api.openrac_version = "test"; api.platform = "test";
    api.memory = mem;
    api.log = host_log; api.fail = host_fail;
    api.setting_bool = host_bool; api.setting_float = host_float; api.setting_string = host_string;
    api.hook = host_hook; api.on_frame = host_on_frame; api.function = host_function;
    api.relocate_data = host_relocate; api.loaded_level = host_loaded_level;
    api.weapon_record = host_weapon_record; api.on_overlay = host_on_overlay;
    auto load = reinterpret_cast<int (*)(const openrac_api*, openrac_mod*)>(dlsym(lib, "openrac_mod_load"));
    int r = load(&api, reinterpret_cast<openrac_mod*>(0x1000));
    if (r != 0) { std::printf("mod refused to load\n"); for (auto& l : logs) std::printf("  %s\n", l.c_str()); std::exit(2); }
}

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: sim_test <arsenal_mastery.so>\n"); return 2; }
    lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!lib) { std::printf("dlopen: %s\n", dlerror()); return 2; }
    mem = static_cast<uint8_t*>(std::calloc(32u << 20, 1));

    const int L = 0x1e, HL = 0x3c, MHL = 0x4f, UHL = 0x50;  // Lancer, Heavy, Mega, Ultra rows

    // ---- A: default settings, a Lancer from V1 to V5 -----------------------------------------------------
    reset({});
    load_mod();
    tick(12);
    hold(L, true);
    tick(12);
    CHECK(near(direct_of(L), 0.5));                 // V1: retail
    CHECK(goal_of(L) == 280);                       // "V3 mode": the goal is the form change, the game's own 8960 / 32
    set_xp(L, 3600);
    tick(12);
    CHECK(row_of(L) == L);                          // V2: no form change
    CHECK(near(direct_of(L), 0.5 * 1.25));          // V2: x1.25 on the base weapon
    CHECK(near(direct_of(HL), 0.67 * 1.25));        // (and what it will be when evolved)
    CHECK(level_up_calls == 0 && scenes == 0);
    set_xp(L, 8960);
    tick(12);
    CHECK(scenes == 1 && level_up_calls == 1);      // the game's own check fired once
    CHECK(row_of(L) == HL);                         // V3: the game's own upgrade
    CHECK(xp_of(L) == 8960);                        // with the XP kept
    CHECK(near(direct_of(HL), 0.67 * 1.00));        // V3: the evolved weapon with its own damage
    CHECK(goal_of(HL) == 0);                        // nothing more to change in the first game
    set_xp(L, 24000);
    tick(12);
    CHECK(near(direct_of(HL), 0.67 * 1.25));        // V4
    CHECK(scenes == 1);                             // no scene for a level that changes nothing (scene = V3)
    set_xp(L, 54000);
    tick(12);
    CHECK(near(direct_of(HL), 0.67 * 1.55));        // V5
    set_xp(L, 400000);
    tick(12);
    CHECK(near(direct_of(HL), 0.67 * 1.55));        // the cap
    CHECK(row_of(L) == HL);                         // no Mega outside Challenge Mode
    // the Mega purchase keeps the XP and the level
    set_xp(L, 60000);
    set_row(L, HL);
    CHECK(call_upgrade(L) == 1);
    CHECK(row_of(L) == MHL && xp_of(L) == 60000);
    tick(3);
    CHECK(near(direct_of(MHL), 4.0 * 1.55));        // the Mega weapon's retail damage x V5's power

    // ---- B: the XP rate doubles the game's gain ----------------------------------------------------------
    reset({{"xp_rate", "2.0"}});
    load_mod();
    tick(12);
    hold(L, false);
    tick(3);
    int32_t x = 0;
    for (int i = 0; i < 10; ++i) { x += 100; set_xp(L, xp_of(L) + 100); tick(1); }
    CHECK(xp_of(L) == 2000);                        // x2.0
    const int32_t before = xp_of(L);
    tick(3);
    CHECK(xp_of(L) == before);                      // and nothing more without a gain
    (void)x;

    // ---- C: Challenge Mode, Mega and Ultra by level ------------------------------------------------------
    reset({{"mega", "level"}});
    load_mod();
    tick(12);
    wr<int16_t>(D->progress + kProgressCycle, 1);   // Challenge Mode
    hold(L, true);
    set_xp(L, 8960);
    tick(12);
    CHECK(row_of(L) == HL);
    CHECK(goal_of(HL) == static_cast<int32_t>(std::ceil(143600 / 32.0)));  // the next form change: V6 = Mega
    set_xp(L, 143616);  // the game's check compares XP >> 5 with the goal rounded up
    tick(12);
    CHECK(row_of(L) == MHL);                        // V6 turns the weapon Mega
    set_xp(L, 310016);
    tick(12);
    CHECK(row_of(L) == UHL);                        // V8 turns it Ultra
    CHECK(near(direct_of(UHL), 8.0 * 3.0));         // Ultra's retail damage x V8's x3

    // ---- D: a weapon out of hand waits; the mod starts the step itself after the game's check does not ---
    reset({});
    load_mod();
    tick(12);
    retail_check = false;                            // the game's check does not test this row
    hold(-1, false);
    set_xp(L, 8960);
    tick(400);
    CHECK(row_of(L) == L && fx_calls.empty());       // not in hand: waits
    hold(L, true);
    tick(60);
    CHECK(row_of(L) == L);                           // gives the game's own check its time first
    tick(200);
    CHECK(row_of(L) == HL);                          // then does the step itself
    CHECK(fx_calls.size() == 1 && fx_calls[0].first == L && fx_calls[0].second == HL);  // and plays the animation into the new row
    CHECK(xp_of(L) == 8960);
    tick(400);
    CHECK(fx_calls.size() == 1);                     // once

    // ---- E: "every level": the game's scene, the weapon keeps its form, the goal moves on ----------------
    reset({{"scene", "every"}});
    load_mod();
    tick(12);
    hold(L, true);
    tick(3);
    CHECK(goal_of(L) == 113);                        // ceil(3600 / 32): the next level, V2
    set_xp(L, 3616);
    tick(12);
    CHECK(scenes == 1 && level_up_calls == 0);       // the game's check started a scene; the mod did not let the form change through
    CHECK(row_of(L) == L);
    CHECK(goal_of(L) == 280);                        // and the goal is V3 now
    set_xp(L, 8960);
    tick(12);
    CHECK(row_of(L) == HL && level_up_calls == 1);

    // ---- F: scene off: the weapon changes at once, whether in hand or not -----------------------------------
    reset({{"scene", "off"}});
    load_mod();
    tick(12);
    hold(-1, false);
    set_xp(L, 8960);
    tick(12);
    CHECK(row_of(L) == HL && fx_calls.empty() && scenes == 0);

    // ---- G: the sandbox and the cap ---------------------------------------------------------------------------
    reset({{"start_level", "v5"}});
    load_mod();
    tick(12);
    hold(-1, false);
    tick(12);
    CHECK(near(direct_of(L), 0.5 * 1.25));           // V5 is at least V3 in form, but a base-form weapon still holds V2's power
    reset({{"level_cap", "all8"}});
    load_mod();
    tick(12);
    set_xp(L, 129376);
    tick(12);
    // all-8: V8 at 129376 on the evolved weapon (the form change came with V3's goal on the way up)
    hold(L, true);
    tick(12);
    CHECK(near(direct_of(HL), 0.67 * 3.0));

    // ---- H: rebalance and weapon damage -------------------------------------------------------------------
    reset({{"rebalance", "standard"}, {"weapon_damage", "2.0"}});
    level = 20;                                      // Yeedil
    load_mod();
    tick(12);
    hold(-1, false);
    tick(12);
    CHECK(near(direct_of(L), 0.5 * 2.0 / 1.25));
    level = 0;

    // ---- I: a quick load that brings less XP is looked at again quietly -------------------------------------
    reset({});
    load_mod();
    tick(12);
    hold(L, true);
    set_xp(L, 54000);
    tick(3);
    set_xp(L, 100);
    set_row(L, L);
    tick(12);
    CHECK(near(direct_of(L), 0.5 * 1.0));            // V1 again

    // The mod never wrote to the games' memory outside what it owns: the unrelated weapon rows keep retail.
    CHECK(near(direct_of(0x2b), 100.0 * 1.0));       // the Zodiac, still V1
    int warned = 0;
    for (auto& l : logs) if (l.find("NOT found") != std::string::npos) ++warned;
    CHECK(warned == 0);

    if (failures == 0) std::printf("simulation: all checks passed\n");
    else std::printf("simulation: %d check(s) failed\n", failures);
    return failures == 0 ? 0 : 1;
}
