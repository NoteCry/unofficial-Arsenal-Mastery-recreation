// SPDX-License-Identifier: MIT
//
// Arsenal Mastery for OpenRAC (Ratchet & Clank: Going Commando): Ratchet & Clank 3 style weapon levels,
// V1 to V8, from the XP the game already keeps and saves for each weapon. A port of the RAC-RS mod of
// the same name; the rules are in mastery.hpp, what this file does is the game's side of them:
//
//  * every tick, each owned weapon's XP gives its level (the XP rate adds to the game's own gain);
//  * the experience goal of the weapon's current row is written so that the game's own level-up check
//    fires where the mod wants a level-up, and Weapon_LevelUp is let through only when the level asks
//    for the next form (V3 evolves; Mega and Ultra by level in Challenge Mode, if the player wants);
//  * a level-up the game's check does not start, the mod starts: the form's step and the hero's own
//    in-hand upgrade animation (the same function the game's check calls);
//  * Item_Upgrade (the vendor's Mega purchase) keeps the weapon's XP, which the game would clear;
//  * the weapon table's damage is written as retail x the level's power x the "Weapon damage" setting
//    / the enemy rebalance, so a levelled weapon's own damage rises before a hit lands;
//  * a panel after each level-up (the overlay).
//
// Nothing here is tested against a running game: see README.md ("What is untested").

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "discs.hpp"
#include "mastery.hpp"
#include "openrac/games/rac2.hpp"
#include "openrac/mod.hpp"

namespace {

using namespace am;
using openrac::gaddr;
namespace rac2 = openrac::rac2;

constexpr int kXpJump = 20000;     // a larger XP change between two looks is a load, not a kill
constexpr int kSceneGap = 150;     // ticks between two scenes the mod starts
constexpr int kLoadCalm = 100;     // ticks after a level load before the mod starts a scene
constexpr int kRetailGrace = 150;  // ticks the game's own check gets to start a level-up before the mod does
constexpr int kDamageEvery = 10;   // ticks between two passes over the damage records
constexpr int kPanelTicks = 240;   // sixtieths of a second a panel stays (4 s)
constexpr int kPanelWait = 600;    // sixtieths of a second a panel waits for its scene at most
constexpr std::size_t kPanelQueue = 4;

using UpgradeFx = void (*)(std::int32_t, std::int32_t);

struct Weapon {
    const WeaponDef* def = nullptr;
    const Chain* chain = nullptr;
    bool chain_ok = false;      // the table's rows follow the chain's order (checked once a level)
    bool have = false;          // xp / fi hold a look
    std::int32_t xp = 0;
    int fi = 0;
    double acc = 0.0;           // XP-rate remainder
    int tier = 0;               // 0 = not looked at since the last load
    int shown = 0;              // the level whose scene has played
    int wait_since = -1;        // tick the mod began waiting for the game's own check
};

struct Event {
    int weapon = 0;
    int new_tier = 0;
    int fi = 0;
    double from = 1.0;
    double to = 1.0;
    int born = 0;
    int started = -1;
};

struct State {
    openrac::Mod* mod = nullptr;
    const Disc* disc = nullptr;
    UpgradeFx fx = nullptr;
    bool levelup_hooked = false;
    Settings S{};
    Weapon w[kWeaponCount]{};
    std::vector<Event> events;
    gaddr base = 0;             // the item table's address in this level
    bool base_ok = false;
    bool base_logged = false;
    int tick = 0;
    int level_tick = 0;
    int last_scene = -100000;
    int level = -1;
    int logged_form_steps = 0;
    int logged_writes = 0;
    int logged_skips = 0;

    openrac::Memory mem() const { return mod->memory(); }
    int sixtieths(int n) const { return std::max(1, n * disc->tick_rate / 60); }
    gaddr row_addr(int row) const { return base + kRowBytes * static_cast<gaddr>(row); }
    gaddr at(std::uint32_t a) const { return mod->relocate(a); }
};

State* g = nullptr;

Weapon* find_weapon(int slot) {
    for (Weapon& w : g->w) {
        if (w.def != nullptr && w.def->slot == slot) {
            return &w;
        }
    }
    return nullptr;
}

// Settings --------------------------------------------------------------------------------------------

void read_settings() {
    openrac::Mod& m = *g->mod;
    Settings& s = g->S;
    s.xp_rate = std::clamp(m.setting<double>("xp_rate"), 0.5, 3.0);
    s.all8 = m.setting<std::string>("level_cap") == "all8";
    s.mega_by_level = m.setting<std::string>("mega") == "level";
    const std::string scene = m.setting<std::string>("scene");
    s.scene = scene == "every" ? Scene::Every : scene == "off" ? Scene::Off : Scene::V3;
    s.panel = m.setting<bool>("panel");
    const std::string rb = m.setting<std::string>("rebalance");
    s.rebalance = rb == "off" ? Rebalance::Off : rb == "hard" ? Rebalance::Hard : Rebalance::Standard;
    s.level_power = m.setting<bool>("level_power");
    const std::string sl = m.setting<std::string>("start_level");
    s.start_floor = (sl.size() == 2 && sl[0] == 'v') ? std::clamp(sl[1] - '0', 1, 8) : 1;
    s.weapon_damage = std::clamp(m.setting<double>("weapon_damage"), 0.25, 4.0);
    const gaddr progress = g->at(g->disc->progress);
    s.challenge = g->mem().read<std::int16_t>(progress + kProgressCycle) != 0;
    g->level = m.loaded_level();
}

// The item table ----------------------------------------------------------------------------------------

// The table's address in the level loaded now, checked by its content: the Lancer's row points at the
// Heavy Lancer's. Another address (the port's own weapon_record, if it differs) is tried before giving up.
void find_base() {
    auto good = [](gaddr b) {
        if (b == 0) {
            return false;
        }
        return g->mem().read<std::int16_t>(b + kRowBytes * 0x1e + kRowNext) == 0x3c;
    };
    g->base = g->at(g->disc->weapon_table);
    g->base_ok = good(g->base);
    if (!g->base_ok) {
        const gaddr rec = g->mod->weapon_record(0x1e);
        if (rec >= kRowBytes * 0x1e && good(rec - kRowBytes * 0x1e)) {
            g->base = rec - kRowBytes * 0x1e;
            g->base_ok = true;
        }
    }
    if (!g->base_logged || !g->base_ok) {
        g->base_logged = g->base_ok;
        char line[160];
        std::snprintf(line, sizeof line, "item table %s at 0x%x (level %d)", g->base_ok ? "found" : "NOT found, damage and goals wait",
                      static_cast<unsigned>(g->base), g->level);
        g->mod->info(line);
    }
    for (Weapon& w : g->w) {
        w.chain_ok = false;
        if (!g->base_ok || w.chain == nullptr) {
            continue;
        }
        // Each row of the chain points at the next, and the last at none.
        bool ok = true;
        for (int i = 0; i < w.chain->n; ++i) {
            const int next = g->mem().read<std::int16_t>(g->row_addr(w.chain->rows[i]) + kRowNext);
            const int want = (i + 1 < w.chain->n) ? w.chain->rows[i + 1] : 0;
            // The OmniWrench's rows are not one chain of the game's own: it is read by level only.
            if (w.def->kind != Kind::Wrench && next != want) {
                ok = false;
            }
        }
        w.chain_ok = ok;
        if (!ok) {
            g->mod->warn(std::string(w.def->name) + ": the item table's rows are not as expected, the weapon stays retail");
        }
    }
}

// The weapon's words ------------------------------------------------------------------------------------

bool owned(const Weapon& w) {
    if (w.def->kind == Kind::Wrench) {
        return true;  // the OmniWrench's owned byte stays 0: it is always there
    }
    return g->mem().read<std::uint8_t>(g->at(g->disc->owned) + w.def->slot) != 0;
}

std::int32_t read_xp(const Weapon& w) { return g->mem().read<std::int32_t>(g->at(g->disc->exp) + 4 * w.def->slot); }
void write_xp(const Weapon& w, std::int32_t v) { g->mem().write<std::int32_t>(g->at(g->disc->exp) + 4 * w.def->slot, v); }
int read_row(const Weapon& w) { return g->mem().read<std::uint8_t>(g->at(g->disc->slot) + w.def->slot); }

int held_item() { return g->mem().read<std::int32_t>(g->at(g->disc->hero) + kHeroHeld); }
bool hero_ready() { return g->mem().read<std::int32_t>(g->at(g->disc->hero) + kHeroReady) != 0; }

// The form index of the row the weapon is at, -1 when it is none of the chain's.
int form_index(const Weapon& w, int row) {
    for (int i = 0; i < w.chain->n; ++i) {
        if (w.chain->rows[i] == row) {
            return i;
        }
    }
    return -1;
}

// Writes the goal (raw XP >> 5) of the weapon's current row when it differs.
void put_goal(Weapon& w, const std::int32_t goal) {
    const gaddr row = g->row_addr(w.chain->rows[w.fi]);
    if (g->mem().read<std::int32_t>(row + kRowGoal) != goal) {
        g->mem().write<std::int32_t>(row + kRowGoal, goal);
    }
}

// Damage ------------------------------------------------------------------------------------------------

bool near_(double a, double b) { return std::fabs(a - b) <= 1e-5 * std::max(1.0, std::fabs(b)); }

// A record's value is retail, or retail x one factor in 0.05..25 on both words (this mod's own earlier
// write, also out of a quick save made with the mod on). Anything else is another mod's or another
// disc's, and is left alone.
bool plausible(double cd, double ca, double rd, double ra) {
    if (std::isnan(cd) || std::isnan(ca)) {
        return false;
    }
    double k = -1.0;
    const double cur[2] = {cd, ca}, ret[2] = {rd, ra};
    for (int i = 0; i < 2; ++i) {
        if (ret[i] == 0.0) {
            if (cur[i] != 0.0) {
                return false;
            }
        } else {
            const double r = cur[i] / ret[i];
            if (r < 0.05 || r > 25.0 || (k >= 0.0 && !near_(r, k))) {
                return false;
            }
            k = r;
        }
    }
    return true;
}

void put_damage(const Weapon& w, int row, double factor) {
    const RowDamage* d = damage_of(row);
    if (d == nullptr) {
        return;
    }
    const gaddr a = g->row_addr(row);
    const float cd = g->mem().read<float>(a + kRowDirect), ca = g->mem().read<float>(a + kRowArea);
    const float wd = static_cast<float>(d->direct * factor), wa = static_cast<float>(d->area * factor);
    if (near_(cd, wd) && near_(ca, wa)) {
        return;
    }
    if (!plausible(cd, ca, d->direct, d->area)) {
        return;
    }
    if (d->direct != 0.0f) {
        g->mem().write<float>(a + kRowDirect, wd);
    }
    if (d->area != 0.0f) {
        g->mem().write<float>(a + kRowArea, wa);
    }
    if (g->logged_writes < 24) {
        ++g->logged_writes;
        char line[160];
        std::snprintf(line, sizeof line, "damage %s row 0x%02x: %g / %g -> %g / %g (x%.3f)", w.def->name, row, cd, ca, wd, wa, factor);
        g->mod->info(line);
    }
}

void damage_pass() {
    if (!g->base_ok) {
        return;
    }
    for (const Weapon& w : g->w) {
        if (w.def == nullptr || !w.chain_ok || w.tier == 0) {
            continue;
        }
        for (int i = 0; i < w.chain->n; ++i) {
            put_damage(w, w.chain->rows[i], form_factor(*w.def, w.tier, i, g->S, g->level));
        }
    }
}

// Level-ups ---------------------------------------------------------------------------------------------

void announce(Weapon& w, int old_tier, int new_tier) {
    char line[160];
    std::snprintf(line, sizeof line, "%s: V%d -> V%d (XP %d, %s)", w.def->name, old_tier, new_tier, w.xp, w.def->forms[std::min(w.fi, w.def->form_count - 1)]);
    g->mod->info(line);
    if (!g->S.panel || g->events.size() >= kPanelQueue) {
        return;
    }
    Event e;
    e.weapon = static_cast<int>(&w - g->w);
    e.new_tier = new_tier;
    e.fi = w.fi;
    e.from = power_at(*w.def, old_tier, w.fi);
    e.to = power_at(*w.def, new_tier, w.fi);
    e.born = g->tick;
    g->events.push_back(e);
}

// The form's step: the game's own Weapon_LevelUp (the row moves on, the ammo is filled), with the goal
// at the weapon's XP so that it keeps it.
void form_step(Weapon& w) {
    auto next = g->mod->original<rac2::Weapon_LevelUp>();
    if (next == nullptr) {
        return;
    }
    put_goal(w, std::max<std::int32_t>(1, w.xp >> 5));
    next(w.def->slot);
    const int fi = form_index(w, read_row(w));
    if (fi >= 0) {
        w.fi = fi;
    }
    w.xp = read_xp(w);
    if (g->logged_form_steps < 40) {
        ++g->logged_form_steps;
        g->mod->info(std::string(w.def->name) + ": form " + std::to_string(w.fi) + " (" + w.def->forms[std::min(w.fi, w.def->form_count - 1)] + ")");
    }
}

void step(Weapon& w) {
    if (w.def == nullptr || !w.chain_ok || !owned(w)) {
        return;
    }
    const Settings& S = g->S;
    std::int32_t xp = read_xp(w);
    const int row = read_row(w);
    const int fi = form_index(w, row);
    if (fi < 0) {
        return;
    }
    const int len = w.chain->n;

    // A load (a quick load, or a save that brings less XP): look at the weapon again, quietly.
    const bool bought = w.have && fi > w.fi && xp == 0 && w.xp > 0;
    if (w.have && !bought && (xp < w.xp || xp - w.xp > kXpJump)) {
        w.tier = 0;
        w.have = false;
    }
    // The XP rate: the extra XP goes into the game's own weapon XP, so it is saved with the game.
    if (w.have && w.fi == fi && S.xp_rate != 1.0) {
        const std::int32_t d = xp - w.xp;
        if (d > 0 && d < kXpJump) {
            w.acc += d * (S.xp_rate - 1.0);
            const std::int32_t n = static_cast<std::int32_t>(w.acc >= 0 ? std::floor(w.acc) : -std::floor(-w.acc));
            if (n != 0) {
                w.acc -= n;
                xp = std::max<std::int32_t>(0, xp + n);
                write_xp(w, xp);
            }
        }
    }
    w.xp = xp;
    w.fi = fi;
    w.have = true;

    const int t = tier_of(*w.def, xp, S);
    if (w.tier == 0) {
        w.tier = w.shown = t;  // levels reached before this look get no scene
    } else if (t > w.tier) {
        const int old = w.tier;
        w.tier = t;
        announce(w, old, t);
    } else if (t < w.tier) {
        w.tier = t;
        w.shown = std::min(w.shown, t);
    }

    const int d = desired_form(*w.def, t, fi, len, S);
    const bool forms = w.def->kind != Kind::Wrench && w.def->kind != Kind::None && g->levelup_hooked;
    if (forms) {
        put_goal(w, want_goal(*w.def, xp, t, fi, len, S));
    }

    // A form the level asks for, or a level-up whose scene has not played.
    const bool form_due = forms && d > fi;
    const bool scene_due = forms && S.scene == Scene::Every && w.tier > w.shown;
    if (!forms || (!form_due && !scene_due)) {
        w.shown = std::max(w.shown, w.tier);
        w.wait_since = -1;
        return;
    }
    if (!form_due && S.scene != Scene::Every) {
        w.shown = w.tier;
        return;
    }
    if (S.scene == Scene::Off) {
        // No scene at all: the weapon changes at once.
        form_step(w);
        w.shown = w.tier;
        return;
    }
    // A scene is wanted: while the weapon is in hand and the hero can play it. The game's own check gets
    // the first go (it starts the scene and calls Weapon_LevelUp, which the hook below lets through or
    // not); a level-up it does not start, the mod does.
    const bool ready = held_item() == w.def->slot && hero_ready() && g->tick - g->last_scene > kSceneGap && g->tick - g->level_tick > kLoadCalm;
    if (!ready) {
        w.wait_since = -1;
        return;
    }
    if (w.wait_since < 0) {
        w.wait_since = g->tick;
        return;
    }
    if (g->tick - w.wait_since < kRetailGrace) {
        return;
    }
    w.wait_since = -1;
    g->last_scene = g->tick;
    if (form_due) {
        form_step(w);
    }
    if (g->fx != nullptr) {
        g->fx(w.def->slot, read_row(w));
    }
    w.shown = w.tier;
}

// Hooks -------------------------------------------------------------------------------------------------

// The game's own check calls this when a weapon's XP reaches its row's goal: the form's step. Let it
// through when the level asks for the next form; otherwise the scene already played and the weapon stays.
template <class Next>
void on_level_up(Next original, std::int32_t item) {
    Weapon* w = g != nullptr ? find_weapon(item) : nullptr;
    if (w == nullptr || !w->chain_ok || w->def->kind == Kind::Wrench || !g->levelup_hooked) {
        original(item);
        return;
    }
    read_settings();
    const std::int32_t xp = read_xp(*w);
    const int fi = form_index(*w, read_row(*w));
    if (fi < 0) {
        original(item);
        return;
    }
    const int t = tier_of(*w->def, xp, g->S);
    const int d = desired_form(*w->def, t, fi, w->chain->n, g->S);
    w->wait_since = -1;
    if (d > fi) {
        w->xp = xp;
        put_goal(*w, std::max<std::int32_t>(1, xp >> 5));  // keep the XP where it is
        original(item);
        const int nf = form_index(*w, read_row(*w));
        if (nf >= 0) {
            w->fi = nf;
        }
        w->xp = read_xp(*w);
        w->shown = std::max(w->shown, t);
        g->last_scene = g->tick;
        return;
    }
    // The level-up is a scene only: the weapon keeps its form.
    w->shown = std::max(w->shown, t);
    g->last_scene = g->tick;
    put_goal(*w, want_goal(*w->def, xp, t, fi, w->chain->n, g->S));
    if (g->logged_skips < 12) {
        ++g->logged_skips;
        g->mod->info(std::string(w->def->name) + ": form change skipped at V" + std::to_string(t) + " (stays " + w->def->forms[std::min(fi, w->def->form_count - 1)] + ")");
    }
}

// The vendor's Mega purchase: the game clears the weapon's XP; the weapon keeps its XP and its level.
template <class Next>
std::int32_t on_upgrade(Next original, std::int32_t item) {
    Weapon* w = g != nullptr ? find_weapon(item) : nullptr;
    if (w == nullptr) {
        return original(item);
    }
    const std::int32_t before = read_xp(*w);
    const std::int32_t r = original(item);
    if (r == 1 && before > 0) {
        write_xp(*w, before);
        w->xp = before;
        const int fi = form_index(*w, read_row(*w));
        if (fi >= 0) {
            w->fi = fi;
        }
        g->mod->info(std::string(w->def->name) + ": Mega bought, XP " + std::to_string(before) + " kept");
    }
    return r;
}

// A level loaded (a new level, a travel, a save): the item table and the weapons are looked at again.
void on_level_loaded() {
    g->level_tick = g->tick;
    read_settings();
    find_base();
    for (Weapon& w : g->w) {
        w.have = false;
        w.tier = 0;
        w.shown = 0;
        w.wait_since = -1;
    }
    g->events.clear();
    if (g->base_ok) {
        // The table is written again by every load: put the mod's rows back at once, once the levels are known.
        g->logged_writes = 0;
    }
}

// The panel ---------------------------------------------------------------------------------------------

void draw(void*, const openrac_overlay* ov) {
    if (g == nullptr || g->events.empty() || ov == nullptr) {
        return;
    }
    Event& e = g->events.front();
    const Weapon& w = g->w[e.weapon];
    // Wait for the scene (while it is wanted and the weapon is still waiting for it), but not for ever.
    const bool waiting = g->S.scene != Scene::Off && w.shown < e.new_tier && (g->tick - e.born) < g->sixtieths(kPanelWait);
    if (e.started < 0) {
        if (waiting) {
            return;
        }
        e.started = g->tick;
    }
    const int age = g->tick - e.started;
    if (age > g->sixtieths(kPanelTicks)) {
        g->events.erase(g->events.begin());
        return;
    }
    const double count = std::clamp(age / static_cast<double>(g->sixtieths(60)), 0.0, 1.0);
    const double shown = g->S.level_power ? e.from + (e.to - e.from) * count : 1.0;
    const double from = g->S.level_power ? e.from : 1.0;
    const double fade = std::min(1.0, (g->sixtieths(kPanelTicks) - age) / static_cast<double>(g->sixtieths(40)));
    const std::uint32_t a = static_cast<std::uint32_t>(std::clamp(fade, 0.0, 1.0) * 230.0);

    char title[96], body[96];
    std::snprintf(title, sizeof title, "%s  V%d", w.def->forms[std::min(e.fi, w.def->form_count - 1)], e.new_tier);
    if (g->S.level_power) {
        std::snprintf(body, sizeof body, "Damage x%.2f >> x%.2f", from, shown);
    } else {
        std::snprintf(body, sizeof body, "Level %d", e.new_tier);
    }
    const float tw = std::max(ov->text_width(ov->context, 15.0f, title), ov->text_width(ov->context, 12.0f, body));
    const float pw = tw + 28.0f, ph = 46.0f;
    const float x = (512.0f - pw) / 2.0f, y = 64.0f;
    ov->rect(ov->context, x, y, pw, ph, 0x0A142800u | (a * 190 / 230));
    ov->rect(ov->context, x, y, pw, 2.0f, 0x4FB3FF00u | a);
    ov->text(ov->context, x + 14.0f, y + 6.0f, 15.0f, 0xFFFFFF00u | a, title);
    ov->text(ov->context, x + 14.0f, y + 25.0f, 12.0f, 0x9FD4FF00u | a, body);
}

// Load --------------------------------------------------------------------------------------------------

void load(openrac::Mod& mod) {
    if (mod.game() != "rac2") {
        throw openrac::Error("Arsenal Mastery is for Ratchet & Clank: Going Commando");
    }
    const Disc* disc = disc_of(mod.version());
    if (disc == nullptr) {
        throw openrac::Error("Arsenal Mastery does not know this disc of Going Commando");
    }

    static State state;
    g = &state;
    g->mod = &mod;
    g->disc = disc;
    for (int i = 0; i < kWeaponCount; ++i) {
        g->w[i].def = &kWeapons[i];
        g->w[i].chain = chain_of(kWeapons[i].slot);
    }
    g->fx = mod.function<UpgradeFx>(disc->upgrade_fx);
    read_settings();

    // The hooks. Without Weapon_LevelUp the levels still count and the damage still rises, but no
    // weapon evolves by level (the game's own rules stay).
    try {
        mod.hook<rac2::Weapon_LevelUp>([](auto original, std::int32_t item) { on_level_up(original, item); });
        g->levelup_hooked = true;
    } catch (const openrac::Error& e) {
        mod.warn(std::string("no Weapon_LevelUp hook (") + e.what() + "): weapons keep the game's own evolving");
    }
    try {
        mod.hook<rac2::Item_Upgrade>([](auto original, std::int32_t item) -> std::int32_t { return on_upgrade(original, item); });
    } catch (const openrac::Error& e) {
        mod.warn(std::string("no Item_Upgrade hook (") + e.what() + "): the game's Mega purchase clears the XP");
    }
    mod.hook<rac2::Level_Load>([](auto original, std::int32_t load_, std::int32_t resume) -> std::int32_t {
        const std::int32_t r = original(load_, resume);
        on_level_loaded();
        return r;
    });

    mod.on_frame([] {
        State& s = *g;
        ++s.tick;
        if (s.mod->loaded_level() < 0) {
            return;
        }
        if (s.tick % 60 == 0) {
            read_settings();
        }
        if (!s.base_ok) {
            if (s.tick % 10 == 0) {
                find_base();
            }
            return;
        }
        for (Weapon& w : s.w) {
            step(w);
        }
        if (s.tick % kDamageEvery == 0) {
            damage_pass();
        }
    });

    if (!mod.on_overlay(&draw, nullptr)) {
        mod.warn("this port draws no overlay: no level-up panel");
    }
    if (g->fx == nullptr) {
        mod.warn(std::string("this build has no ") + disc->upgrade_fx + ": the mod starts no upgrade scene itself");
    }
    mod.info(std::string("ready on ") + std::string(mod.version()) + ": " + std::to_string(kWeaponCount) + " weapons");
}

}  // namespace

OPENRAC_MOD_CPP("rac2-arsenal-mastery", "0.1.0", load)
