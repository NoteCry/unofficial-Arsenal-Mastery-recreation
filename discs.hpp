// SPDX-License-Identifier: MIT
//
// Going Commando on each disc: where the weapon state lives. The addresses are facts about the game,
// the same globals on every disc at that disc's address (rac2-decomp's symbols and the NG++ mod's
// discs.h, which names them; checked there against the three discs). They are passed through
// relocate_data before use, as the SDK asks of every global.
//
// Per item (0..63), indexed by the item's id (the weapon's slot):
//   slot[item]  u8   the row of the item table the item is at now (g_itemEquippedSlot)
//   exp[item]   s32  its experience, << 5 (g_weaponXp)
//   owned[item] u8   non-zero when owned (g_inventoryOwned)

#pragma once

#include <cstdint>
#include <string_view>

namespace am {

struct Disc {
    const char* version;           // openrac_api.version
    std::uint32_t weapon_table;    // the item table's rows, kRowBytes each (g_weaponTable)
    std::uint32_t slot;
    std::uint32_t exp;
    std::uint32_t owned;
    std::uint32_t hero;            // the hero (his fields are kHero*)
    std::uint32_t progress;        // the save block (g_boltCount): +kProgressCycle the Challenge Mode counter
    const char* upgrade_fx;        // the in-hand level-up (item, row): the hero's blue-lightning animation
    int tick_rate;                 // the game's ticks a second (PAL's code counts in fiftieths)
};

inline constexpr Disc kDiscs[] = {
    {"ntsc", 0x00239BA0u, 0x00139568u, 0x00139868u, 0x001A7AF8u, 0x00189E20u, 0x001A79F8u, "func_L00_0037E6A8", 60},
    {"pal", 0x00239BA0u, 0x001395E8u, 0x001398E8u, 0x001A7B80u, 0x00189EA0u, 0x001A7A80u, "func_L00_003813E0", 50},
    {"ntsc2", 0x00239B20u, 0x00139568u, 0x00139868u, 0x001A7B00u, 0x00189E20u, 0x001A7A00u, "func_L00_0037FB10", 60},
};

inline const Disc* disc_of(std::string_view version) {
    for (const Disc& d : kDiscs) {
        if (version == d.version) {
            return &d;
        }
    }
    return nullptr;
}

// An item's row in the item table (the same layout on the three discs).
inline constexpr std::uint32_t kRowBytes = 0xE0u;
inline constexpr std::uint32_t kRowNext = 0x4Au;     // s16: the next version's row, 0 at the last
inline constexpr std::uint32_t kRowGoal = 0x6Cu;     // s32: experience (>> 5) to the next version; <= 0 a full bar
inline constexpr std::uint32_t kRowDirect = 0x70u;   // f32: the shot's direct damage, copied into every hit
inline constexpr std::uint32_t kRowArea = 0x74u;     // f32: the blast's area damage

// The hero's fields.
inline constexpr std::uint32_t kHeroReady = 0x0340u;  // s32: non-zero when he can play a level-up
inline constexpr std::uint32_t kHeroHeld = 0x1248u;   // s32: the item in his hand (-1 none)

// The save block: the Challenge Mode counter (s16, +1 at each new game in Challenge Mode).
inline constexpr std::uint32_t kProgressCycle = 0x12u;

// The items the game has: the arrays above are this long.
inline constexpr int kItems = 64;

}  // namespace am
