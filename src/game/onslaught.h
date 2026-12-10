#pragma once
// Onslaught (ENDLESS.md, renamed 2026-12-09): waves of enemies on mission 1's map (Veblensk City Street, level 0)
// at night. The level's own start, loadout and weapon pickups; its triggers, objectives, spawner ticks and level
// complete off; enemies made by the level's own spawners, picked at random; 3 lives, a prize every 3 waves.
// In co-op the host runs the waves (its enemies reach the partner through coop_npcs.cpp's sync). Game thread unless
// said otherwise.
#include <cstdint>
#include <string>

#include "kernel/kernel.h"

namespace onslaught {

// the front end (another session wires it): the next load of mission 1 is onslaught's. Also on with the dev
// marker dev_onslaught in the app's folder. Any thread
void SetRequested(bool on);
bool Requested();
bool Available(int level);  // the levels it runs on: 0 for now
bool Active();              // requested and that level loaded: any thread

// hooks in existing wrappers
bool BlockSpawners();               // coop_npcs.cpp 0x1B3070: the level's spawners make nothing of their own
bool BlockScript();                 // coop_world.cpp 0x1C2290 (objective actions), 0x1F45B0 (level complete)
bool HoldDeath();                   // coop_life.cpp: a death with a life left is no mission failed
void BeforeLogic(uint32_t mgr);     // coop_world.cpp 0x1E7FF0 before the game: the level's triggers disarmed
void Tick(X86Context& ctx);         // and after it: the waves, lives, prizes
void LevelReset();                  // coop_world.cpp LevelReset: a level (re)loads
uint32_t Text(uint32_t id);         // prompts.cpp 0x1F3A80: onslaught's words for the level's caption, 0 none

}  // namespace onslaught

namespace game {
float OnslaughtNight();       // vulkan.cpp, render thread: the world's light at night (0: not night)
float OnslaughtNightTint();   // how far toward the moonlit colour
bool OnslaughtCardWanted();   // vr_totest.cpp, render thread: the prize card is up
void OnslaughtCardUi();       // in the card's imgui frame
std::string OnslaughtTip();   // the wrist strip's line: wave, enemies, lives (empty: none)
}  // namespace game
