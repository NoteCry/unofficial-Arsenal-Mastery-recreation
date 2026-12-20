# Arsenal Mastery for OpenRAC

**Ratchet & Clank 3-style weapon progression (V1–V8) for Ratchet & Clank: Going Commando.**

Arsenal Mastery is a port of the original [Arsenal Mastery mod for RAC-RS]([https://github.com/rac-rs](https://github.com/TheZappster99/rac-rs-mods)), originally developed by rac-rs and released under the MIT License.

The mod introduces Ratchet & Clank 3-style weapon leveling to *Going Commando*. Weapons gain experience through the game's existing weapon XP system, which is already saved by the game. This means **no additional save data is required**.

Each weapon level increases damage and nothing else. V3 corresponds to the game's original weapon upgrade (e.g. Lancer → Heavy Lancer).

The XP requirements, damage curves, and enemy rebalance are based on the original mod's data files and generated using `tools/gen_data.py`.

## Status

**Version:** 0.1.0  
**Development status:** Built and simulated. 

## Features

- **Weapon progression:** Levels V1–V5, with V8 available in Challenge Mode.
- **Level cap:** Configurable "All 8" cap.
- **Starting levels:** Sandbox setting to configure initial weapon levels.
- **XP rate:** Configurable weapon XP gain.
- **Weapon evolution:** Weapons change form at their corresponding upgrade levels. V3 triggers the game's original weapon evolution.
- **Mega / Ultra upgrades:** Weapon forms evolve according to their level in Challenge Mode (configurable through the `mega` setting).
- **Mega purchase persistence:** Purchasing a Mega upgrade preserves the weapon's existing XP and level.
- **Level-based damage:** Configurable damage scaling, ranging from ×1.25 to ×3.0 (×3.75 at the highest level).
- **Damage floor:** Prevents the Lava Gun and Hoverbomb Gun from becoming weaker than their original damage values.
- **Weapon damage multiplier:** Additional configurable damage scaling.
- **Enemy rebalance:** Three difficulty settings: Off, Standard, and Hard.
- **Damage integration:** Level-based damage is applied directly to the weapon's own damage table rows, allowing the modified weapon damage to deliver the killing blow.
- **Level-up notification:** On-screen level-up panel (overlay).
- **Configuration:** Customizable settings and presets.

## Differences from the Original RAC-RS Mod

This port is implemented natively in C++ to accommodate OpenRAC's capabilities and limitations. OpenRAC script mods do not provide direct access to weapon tables, overlays, or game functions.

Key implementation differences:

- **Native C++ implementation:** Provides access to weapon tables, overlays, and game functions unavailable to OpenRAC script mods.
- **Weapon table access:** The item table is retrieved from the game's own address and validated against its contents. `weapon_record` serves as a fallback.
- **Level-up handling:** The game uses `XP >> 5` when checking weapon level-up requirements. Consequently, the original check can trigger a level-up up to 31 XP after the actual threshold. A fallback implementation handles cases where the game's own check fails to initiate the level-up.
- **Game hooks:** The port uses the following hooks:
  - `rac2.weapon.level_up`
  - `rac2.item.upgrade`
  - `rac2.level.load`

## License

This project is released under the **MIT License**. See [LICENSE](LICENSE) for details.

The game addresses in `src/discs.hpp` are factual references to the game's memory layout, sourced from [rac2-decomp](https://github.com/rac-rs) and the GPL-3.0 NG++ mod's `discs.h`, which documents the relevant addresses.

**No NG++ source code has been copied into this project.**
