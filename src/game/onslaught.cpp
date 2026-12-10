// Onslaught, the waves mode (ENDLESS.md; user 2026-12-09), on mission 1's map (level 0) for now.
// - the player starts where the mission starts, with its loadout; the level's weapon pickups stay where they are
// - the level's script off: its triggers disarmed each logic tick (all but the visibility zones, mode 4, and the
//   ones setting the scene's look), its objective actions (0x1C2290) and level complete (0x1F45B0) skipped, its
//   spawners' own ticks (0x1B3070) making nothing
// - enemies made by the level's own spawners (0x1B3030, esi the spawner), one picked at random per enemy among the
//   enemy ones (descriptor kind 3-9) with none alive; tougher stand-ins as the waves go (another gun through the
//   spawner's weapon override +0x40/+0x44, more health): the level carries only SOL and LRG of the seven enemy classes
// - waves: more each wave, at most kMaxAlive at once (the living list holds 16, the AI's behaviour slots 16); the
//   next after the last dies and a short break; every 3rd a prize on the left wrist's card (a gun of another
//   mission's, health packs or grenades), the next wave waiting for the choice
// - 3 lives: a death with one left is held (as co-op's down) and the player revived at the level's start
// - night: the renderer darkens the world's draws (vulkan.cpp, OnslaughtNight); the caption's time a night one
#include "game/onslaught.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "game/coop.h"
#include "game/coop_life.h"
#include "game/coop_npcs.h"
#include "game/coop_world.h"
#include "game/layout.h"
#include "kernel/memory.h"
#include "xdk/hle.h"
#include "xr.h"

using namespace kernel;
using layout::kWorld;
using layout::kWorldPlayer;

namespace weapons {
bool GiveCode(X86Context& ctx, const std::string& code);  // weapons.cpp
bool EnsureGunModel(X86Context& ctx, const std::string& code);
std::string HeldCode();
}  // namespace weapons
namespace game {
void TestEvent(const std::string& name);  // vr_totest.cpp
}

namespace onslaught {
namespace {

// the game
constexpr uint32_t kGame = 0x2D45F0, kGameState = 0x21070, kInLevel = 0x20F78;
constexpr uint32_t kWorldLevel = 0x5AEC;   // int8: Levels\Level_%02u
constexpr uint32_t kWorldState = 0x5AE0;   // the level loader's step, 0x1C in play
constexpr uint32_t kStatePlaying = 0x1C;
constexpr uint32_t kWorldLastPos = 0x1C0;  // the player's position a frame ago (the triggers sweep from it)
constexpr uint32_t kWorldController = 0x520, kControllerYaw = 0x18;
constexpr uint32_t kPool = 0x2D1980, kAliveList = 0x79B0;  // flags, cap +4, count +8, array +0xC
constexpr uint32_t kAi = 0x2D1988, kAiBehaviourPool = 0x22C48 + 0x7C;
constexpr uint32_t kLogic = 0x2D45D0;  // spawners: arrays +0x78/+0x7C, counts u16 +0x18/+0x1A; triggers +0x48/+0x4C, +0/+2
// a character
constexpr uint32_t kCharName = 0x08, kCharPos = 0xA0, kCharGrenades = 0x286, kCharHealth = 0x2F0;
constexpr uint32_t kCharControl = 0x324, kCharState = 0x384, kCharTeam = 0x39C;
constexpr uint32_t kPlayerMedkits = 0x8E1;  // byte, the game holds 3 (weapons.cpp)
constexpr int kMedkitMax = 3;
// a spawner (0x1B3030 / its tick 0x1B3070): +0x08 its name, +0x18 its descriptor ([+0] the kind: 0-2 squad mates,
// 3-9 the enemy classes REG SOL SHK LRG SHD COM ELT, types 0x24-0x2A), +0x24 its last character, +0x40/+0x44 a weapon
// name over the descriptor's own (0 none: 0x1B2640 then takes the descriptor's +0x20/+0x24)
constexpr uint32_t kSpawnerName = 0x08, kSpawnerDesc = 0x18, kSpawnerChar = 0x24, kSpawnerGun = 0x40;
constexpr uint32_t kSpawn = 0x1B3030;     // esi the spawner; al made
constexpr uint32_t kRelease = 0x1DA1A0;   // stdcall (pool, character)
constexpr uint32_t kAlert = 0x1BE350;     // eax the character; the level (0-4); ret 4: its AI's alert raised to it
// the level's triggers: armed +0x11C, mode +0x120 (4 a visibility zone), outputs +0x10 (count byte +0x14); outputs of
// these vtables set the scene's look (coop_world.cpp SetsTheScene)
constexpr uint32_t kTriggerArmed = 0x11C, kTriggerMode = 0x120;
constexpr uint32_t kLookOutputs[] = {0x28F0A4, 0x28F0E0};
// string ids (Language\Strings\MainUS.bin: an id, then the text, at each offset of its table)
constexpr uint32_t kDaysEarlier = 0x13578A67;  // "4 days earlier", the caption's first line
constexpr uint32_t kTime = 0x3B12312A;         // "07:36hrs", after "veblensk city street" (0xCF4A7AD1)
constexpr uint32_t kFindShotgun = 0x06DD643B;  // "find the shotgun", mission 1's first objective

constexpr int kLives = 3;
constexpr int kMaxAlive = 10;       // at once: the pool's 16 living, the AI's 16 behaviour slots, the frame rate
constexpr int kWaveMax = 40;        // a wave's most in all
constexpr uint64_t kFirstWaveMs = 14000;  // from play: the caption and the start's hint first
constexpr uint64_t kBreakMs = 9000;
constexpr uint64_t kSpawnGapMs = 1300;
constexpr uint64_t kRespawnMs = 4500;     // dead, then up again at the start
constexpr uint64_t kPrizeTimeoutMs = 60000;
constexpr uint64_t kLostMs = 50000;  // an enemy never within kNear of the player this long is let go, another made
// (they hold where they come out: one this far off is in no fight)
constexpr float kNear = 45.0f;

// the stand-ins for other missions' enemies (they can't be loaded here: ENDLESS.md, Needs)
struct Kind {
    const char* label;
    const char* gun;  // its code, nullptr: the spawner's own
    float health;     // times the spawner's
    int from_wave, max_alive;
    float weight, per_wave;  // its chance's weight, and the more each wave after its first
    bool far;                // likes the far spawners
};
constexpr Kind kKinds[] = {
    {"rifleman", nullptr, 1.0f, 1, 99, 10.0f, 0.0f, false},
    {"shotgunner", "SHG", 1.6f, 3, 4, 2.0f, 0.6f, false},
    {"sniper", "SNR", 1.0f, 4, 2, 1.5f, 0.2f, true},
    {"machine gunner", "HVY", 2.5f, 5, 2, 1.0f, 0.35f, false},
    {"rocketeer", "RPG", 1.3f, 7, 1, 0.8f, 0.15f, true},
};
constexpr int kKindCount = int(sizeof(kKinds) / sizeof(kKinds[0]));

// the prizes' guns: none of them in mission 1's own banks (Levels\Level_00\fpguns); weapons.cpp reads a bank from
// another level's folder
constexpr const char* kPrizeGuns[] = {"GK1", "MGN", "M16", "MP1", "P90", "RM1", "SM3", "GRL"};
const char* GunName(const std::string& code) {
    static const std::unordered_map<std::string, const char*> names = {
        {"GK1", "GLOCK"}, {"MGN", "MAGNUM"}, {"M16", "M16"},      {"MP1", "MP5"},
        {"P90", "P90"},   {"RM1", "REMINGTON 870"}, {"SM3", "MAC-10"}, {"GRL", "GRENADE LAUNCHER"}};
    auto it = names.find(code);
    return it == names.end() ? code.c_str() : it->second;
}

struct Foe {
    uint32_t ch = 0, spawner = 0;
    uint64_t name = 0, born = 0, near_at = 0, alerted = 0;
    int kind = 0;
};

enum class Phase { Waiting, Spawning, Fighting, Prize, Break, Over };

std::atomic<bool> g_requested{false};
std::atomic<bool> g_active{false};
std::atomic<int> g_wave{0}, g_left{0}, g_lives{kLives};
std::atomic<bool> g_over{false};

Phase g_phase = Phase::Waiting;
bool g_started = false;      // the level's first frame of play seen
uint64_t g_play_at = 0, g_phase_at = 0, g_last_spawn = 0;
float g_start[3] = {}, g_start_yaw = 0, g_start_health = 100;
int g_total = 0, g_made = 0, g_killed = 0;
std::vector<Foe> g_foes;
std::unordered_map<uint64_t, std::array<float, 3>> g_spawner_at;  // where each spawner's last one came out
std::unordered_set<uint64_t> g_refused;                            // spawners that made nothing (or an ally)
bool g_down = false;
uint64_t g_down_at = 0;
std::deque<std::string> g_hints;
std::mt19937 g_rng{std::random_device{}()};
uint32_t g_disarmed = 0;

// the prize: its choices (render thread draws them, the gun hand's ray picks one)
std::mutex g_prize_lock;
std::vector<std::string> g_choices;  // "GUN:GK1", "HEALTH", "GRENADES"
std::atomic<int> g_picked{-1};
std::atomic<bool> g_prize_up{false};

uint64_t NowMs() {
    using namespace std::chrono;
    return uint64_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

bool Dev(const char* name) {
    std::error_code ec;
    return std::filesystem::exists(app::ExeDir() / name, ec);
}

uint64_t Name(uint32_t at) { return uint64_t(R32(at)) | uint64_t(R32(at + 4)) << 32; }

uint32_t Player() {
    uint32_t world = R32(kWorld);
    return world ? world + kWorldPlayer : 0;
}

int Level() {
    uint32_t world = R32(kWorld);
    return world ? G<int8_t>(world + kWorldLevel) : -1;
}

bool InPlay() {
    uint32_t world = R32(kWorld), game = R32(kGame);
    return world && game && R32(world + kWorldState) == kStatePlaying && R32(game + kGameState) == game + kInLevel;
}

// the waves are this copy's: offline, or the co-op host (the joining copy plays the host's enemies)
bool RunsWaves() { return !coop::Networked() || coop::npcs::HostsEnemies(); }

bool Alive(const Foe& f) { return R32(f.ch + kCharState) == 0 && Name(f.ch + kCharName) == f.name; }

float Dist(const float* a, const float* b) {
    float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

// the game's enemies alive (allies, team 0, and co-op bodies not counted)
int LivingEnemies() {
    uint32_t pool = R32(kPool);
    if (!pool) return 0;
    uint32_t list = pool + kAliveList, cap = std::min(R32(list + 4), 64u), array = R32(list + 0xC);
    int n = 0;
    for (uint32_t i = 0; array && i < cap; i++) {
        uint32_t ch = R32(array + i * 4);
        if (ch && R32(ch + kCharState) == 0 && R32(ch + kCharTeam) != 0 && Name(ch + kCharName) &&
            !coop::npcs::IsBody(ch))
            n++;
    }
    return n;
}

int BehaviourFree() {
    uint32_t ai = R32(kAi);
    if (!ai) return 0;
    uint32_t pool = ai + kAiBehaviourPool, pointers = R32(pool), used = R32(pool + 4), count = R32(pool + 8);
    int n = 0;
    for (uint32_t i = 0; pointers && used && i < std::min(count, 64u); i++)
        if (!G<uint8_t>(used + i) && R32(pointers + i * 4)) n++;
    return n;
}

// the level's enemy spawners (descriptor kind 3-9)
std::vector<uint32_t> EnemySpawners() {
    std::vector<uint32_t> out;
    uint32_t mgr = R32(kLogic);
    if (!mgr) return out;
    for (uint32_t list = 0; list < 2; list++) {
        uint32_t n = G<uint16_t>(mgr + 0x18 + list * 2), array = R32(mgr + 0x78 + list * 4);
        for (uint32_t i = 0; array && i < n && i < 4096; i++) {
            uint32_t s = R32(array + i * 4);
            uint32_t desc = s ? R32(s + kSpawnerDesc) : 0;
            if (!desc || !Name(s + kSpawnerName)) continue;
            uint32_t kind = R32(desc);
            if (kind >= 3 && kind <= 9) out.push_back(s);
        }
    }
    return out;
}

void Hint(const std::string& text) {
    g_hints.push_back(text);
    LOGR("onslaught: \"%s\"", text.c_str());
}

// the hud's hint box (as vr_silencer.cpp's ShowGameHint): hud *0x2D12E4 +0x0C, +0x2114 the text (UTF-16, 0xC8),
// +0x22A4 its number (ours none of the pausing five at 0x28AA80), +0x22B0 its colour. Only while no hint waits
bool ShowHint(const std::string& text) {
    uint32_t list = R32(0x2D12E4), hud = list ? R32(list + 0x0C) : 0;
    if (!hud || G<uint16_t>(hud + 0x2114) || !G<uint8_t>(0x2F3B0E)) return false;
    size_t n = std::min<size_t>(text.size(), 0xC7);
    for (size_t i = 0; i < n; i++) G<uint16_t>(hud + 0x2114 + uint32_t(i) * 2) = uint8_t(text[i]);
    G<uint16_t>(hud + 0x2114 + uint32_t(n) * 2) = 0;
    W32(hud + 0x22A4, 0x7F01);
    const float colour[4] = {0.85f, 0.32f, 0.25f, 1.0f};  // onslaught's: a red, not the game's green
    for (int i = 0; i < 4; i++) G<float>(hud + 0x22B0 + uint32_t(i) * 4) = colour[i];
    return true;
}

void SetPhase(Phase p) {
    g_phase = p;
    g_phase_at = NowMs();
}

// the world's line test (0x1DAFF0: eax &from, ecx &to; world, flags, passes, 0, &result; as ragdoll.cpp's): true when
// nothing of the static world is between
bool ClearLine(X86Context& ctx, const float* from, const float* to) {
    const uint32_t world = R32(layout::kWorld);
    if (!world) return false;
    static uint32_t buf = 0;
    if (!buf) buf = mem::AllocSystem(256, 16);
    std::memset(HostPtr(buf), 0, 256);
    std::memcpy(HostPtr(buf), from, 12);
    std::memcpy(HostPtr(buf + 16), to, 12);
    static constexpr hle::Map kMap =
        hle::Make({hle::eax, hle::ecx, hle::stack, hle::stack, hle::stack, hle::stack, hle::stack});
    return !(hle::Call(ctx, 0x1DAFF0, kMap, {buf, buf + 16, world, 1, 0, 0, buf + 32}) & 0xFF);
}

// a spawner for the next one, at random: none of its own alive, weighted by where its last came out (not on the
// player, not too far; a far one for the snipers). The ones with a clear line to the player far ahead (user
// 2026-12-09: the enemies idled: a level's own idle too till they see the player; one in sight fights, the ragdoll
// test's pinned enemies shot at once)
uint32_t PickSpawner(X86Context& ctx, const float* feet, bool far) {
    std::vector<uint32_t> all = EnemySpawners();
    std::vector<std::pair<uint32_t, float>> w;
    float sum = 0;
    for (uint32_t s : all) {
        uint64_t name = Name(s + kSpawnerName);
        if (g_refused.count(name)) continue;
        uint32_t last = R32(s + kSpawnerChar);
        if (last && R32(last + kCharState) == 0 && Name(last + kCharName) == name) continue;  // one alive a spawner
        bool used = false;
        for (const Foe& f : g_foes) used |= f.spawner == s && Alive(f);
        if (used) continue;
        // where it makes its one: its place record (+0x20, the descriptor's data too) +0x10, x y z and the yaw in
        // degrees (headset: a spawner's place and its character's first place agreed to 0.02 m), else where its last
        // came out. Near ones are wanted: the enemies hold where they come out (headset 2026-12-09, alert 4 or not)
        float weight = 1.0f;
        const float* at = nullptr;
        uint32_t place = R32(s + 0x20);
        if (place && std::isfinite(G<float>(place + 0x10)) && std::isfinite(G<float>(place + 0x18)) &&
            std::fabs(G<float>(place + 0x10)) < 1e5f)
            at = &G<float>(place + 0x10);
        else if (auto it = g_spawner_at.find(name); it != g_spawner_at.end())
            at = it->second.data();
        if (at) {
            float d = Dist(at, feet);
            weight = d < 12 ? 0.05f : far ? (d < 25 ? 0.5f : d < 80 ? 5.0f : 0.5f)
                                          : (d < 45 ? 8.0f : d < 70 ? 2.0f : d < 110 ? 0.3f : 0.05f);
            if (d >= 12 && d < 90) {
                const float eye[3] = {feet[0], feet[1] + 1.6f, feet[2]}, head[3] = {at[0], at[1] + 1.6f, at[2]};
                weight *= ClearLine(ctx, head, eye) ? 25.0f : 0.2f;
            }
        }
        w.push_back({s, weight});
        sum += weight;
    }
    if (w.empty() || sum <= 0) return 0;
    float r = std::uniform_real_distribution<float>(0, sum)(g_rng);
    for (auto& [s, x] : w) {
        if (r < x) return s;
        r -= x;
    }
    return w.back().first;
}

int PickKind(int wave) {
    int alive[kKindCount] = {};
    for (const Foe& f : g_foes)
        if (Alive(f)) alive[f.kind]++;
    float weights[kKindCount] = {}, sum = 0;
    for (int k = 0; k < kKindCount; k++) {
        const Kind& kd = kKinds[k];
        if (wave < kd.from_wave || alive[k] >= kd.max_alive) continue;
        weights[k] = kd.weight + kd.per_wave * float(wave - kd.from_wave);
        sum += weights[k];
    }
    float r = std::uniform_real_distribution<float>(0, std::max(sum, 1e-3f))(g_rng);
    for (int k = 0; k < kKindCount; k++) {
        if (r < weights[k]) return k;
        r -= weights[k];
    }
    return 0;
}

// a gun's name as the game packs it (coop_npcs.cpp PackName): BG1_<code>
uint64_t GunKey(const char* code) {
    std::string t = std::string("bg1_") + code;
    uint64_t n = 0, p = 1;
    for (int k = 0; k < 11; k++) p *= 40;
    for (size_t k = 0; k < 12 && k < t.size(); k++, p /= 40) {
        char c = char(std::tolower(uint8_t(t[k])));
        uint64_t d = c >= '0' && c <= '9' ? uint64_t(c - '0' + 3) : c >= 'a' && c <= 'z' ? uint64_t(c - 'a' + 13) : 39;
        n += d * p;
    }
    return n;
}

// an enemy's brain started (user 2026-12-09, Onslaught's enemies idled): the brain sits at its controller +0xED0, its
// stack of actions' count at +0x4C0 (0x1874E0 pushes, 0x187290 runs the top). A level's own enemy gets base action 34
// as it's set up (0x18D920: esi the brain, the action; the stack cleared, that pushed; ret 4, called at 0x1959F6,
// 0x1CC970, 0x1D2464), then the AI pushes its own (22, 12, 35, 37, 15...: seen with dev_onslaught_aitrace). A spawner's
// enemy made outside the level's own flow never had it: no action, no fight
constexpr uint32_t kBrain = 0xED0, kBrainCount = 0x4C0, kBrainReset = 0x18D920;
constexpr uint32_t kEnemyBaseAction = 34;
void StartBrain(X86Context& ctx, uint32_t ch) {
    const uint32_t ctl = R32(ch + kCharControl);
    if (!ctl) return;
    {
        const uint32_t b = ctl + kBrain, n = R32(b + kBrainCount);
        static int seen = 0;
        if (seen++ < 8)
            LOGR("onslaught: %08X's brain %08X: %u on its stack, top %u, action now %08X", ch, b, n,
                 n && n < 16 ? R32(b + (n - 1) * 4) : 99, R32(ctl + 0x648));
        // (controllers are pooled: a new enemy's brain held a dead one's stack, 4 deep, its action 0, nothing ran.
        // 0x18D920 ends each of them first, then pushes the base: always, at the spawn)
    }
    // (0x18D920 called with the brain left it 4 deep: the stale stack dropped here, then the base pushed by 0x1874E0,
    // eax the action, the brain its argument)
    const uint32_t b = ctl + kBrain;
    for (uint32_t i = 0; i < 8; i++) W32(b + i * 4, 0x4A);
    W32(b + kBrainCount, 0);
    W32(ctl + 0x648, 0);
    static constexpr hle::Map kPush = hle::Make({hle::eax, hle::stack});
    hle::Call(ctx, 0x1874E0, kPush, {kEnemyBaseAction, b});
    static int told = 0;
    if (told++ < 6)
        LOGR("onslaught: %08X's brain started (action %u, %u on its stack)", ch, kEnemyBaseAction,
             R32(ctl + kBrain + kBrainCount));
}

// its behaviour set to fighting (user 2026-12-09: Onslaught's enemies idled): 0x1CC930, edi the controller, eax the
// behaviour; it keeps it at the character's +0x394 and the controller's +0xCA8, pushes that behaviour's base action
// (0x1813D0) on the brain (+0xED0) and sets up +0xD20 (0x18B310). TakeDamage (0x1E76FC) and 0x1AA15C set 0x29 there:
// a hit enemy's. A spawner's enemy made outside the level's own flow never had one set
constexpr uint32_t kSetBehaviour = 0x1CC930, kBehaviourFight = 0x29;
void Fight(X86Context& ctx, uint32_t ch) {
    const uint32_t ctl = R32(ch + kCharControl);
    if (!ctl) return;
    static constexpr hle::Map kMap = hle::Make({hle::eax, hle::edi});
    hle::Call(ctx, kSetBehaviour, kMap, {kBehaviourFight, ctl});
    static int told = 0;
    if (told++ < 4)
        LOGR("onslaught: %08X set to fight (behaviour %X), %u on its brain, action now %08X", ch, kBehaviourFight,
             R32(ctl + kBrain + kBrainCount), R32(ctl + 0x648));
}

// turned to face the player where it stands (the ragdoll test's enemies, set facing the player, shot at once; these,
// facing their spawners' way, never saw the player): the game's teleport (0x1CCCA0, esi the character, ebx &{x, y, z,
// yaw degrees}), its place kept
void FacePlayer(X86Context& ctx, uint32_t ch) {
    const uint32_t p = Player();
    if (!p || !R32(ch + kCharControl)) return;
    const float* at = &G<float>(ch + kCharPos);
    const float* pl = &G<float>(p + kCharPos);
    static uint32_t place = 0;
    if (!place) place = mem::AllocSystem(16, 16);
    float to[4] = {at[0], at[1], at[2], std::atan2(pl[0] - at[0], pl[2] - at[2]) * 57.2957795f};
    // dev_onslaught_near (a test: does one in plain sight fight?): put 6 m in front of the player, facing it
    static const bool near = std::filesystem::exists(app::ExeDir() / "dev_onslaught_near");
    if (near) {
        const float* f = &G<float>(p + 0xD0 + 32);
        const float l = std::sqrt(f[0] * f[0] + f[2] * f[2]);
        if (l > 0.1f) {
            to[0] = pl[0] + f[0] / l * 6.0f, to[1] = pl[1], to[2] = pl[2] + f[2] / l * 6.0f;
            to[3] = std::atan2(-f[0], -f[2]) * 57.2957795f;
        }
    }
    std::memcpy(HostPtr(place), to, 16);
    static constexpr hle::Map kMap = hle::Make({hle::esi, hle::ebx});
    hle::Call(ctx, 0x1CCCA0, kMap, {ch, place});
}

// brought in from its spawner's side to where it sees the player (user 2026-12-09: in plain sight they fight at once,
// the headset run put them 6 m ahead and the player went from 1200 to 8 in 10 s; at their spawners they never saw
// the player): along the line from the player to it, the first of 18, 14, 10 m with ground under it (a line down) and
// a clear line to the player's eyes, facing the player. None: left where it came out
bool BringIn(X86Context& ctx, uint32_t ch) {
    const uint32_t p = Player();
    if (!p) return false;
    const float* at = &G<float>(ch + kCharPos);
    const float* pl = &G<float>(p + kCharPos);
    float d[2] = {at[0] - pl[0], at[2] - pl[2]};
    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1]);
    if (l < 20.0f) return false;
    d[0] /= l, d[1] /= l;
    const float eye[3] = {pl[0], pl[1] + 1.6f, pl[2]};
    for (float r : {18.0f, 14.0f, 10.0f}) {
        const float top[3] = {pl[0] + d[0] * r, pl[1] + 2.0f, pl[2] + d[1] * r};
        const float low[3] = {top[0], pl[1] - 3.0f, top[2]};
        if (ClearLine(ctx, top, low)) continue;  // (no floor under it)
        static uint32_t buf = 0;
        if (!buf) buf = mem::AllocSystem(16, 16);
        // the floor where the line down met it (the line test's result, 0x1DAFF0's last argument, at +0)
        float floor_y = pl[1];
        {
            const uint32_t world = R32(layout::kWorld);
            static uint32_t rb = 0;
            if (!rb) rb = mem::AllocSystem(256, 16);
            std::memset(HostPtr(rb), 0, 256);
            std::memcpy(HostPtr(rb), top, 12);
            std::memcpy(HostPtr(rb + 16), low, 12);
            static constexpr hle::Map kMap =
                hle::Make({hle::eax, hle::ecx, hle::stack, hle::stack, hle::stack, hle::stack, hle::stack});
            if (world && (hle::Call(ctx, 0x1DAFF0, kMap, {rb, rb + 16, world, 1, 0, 0, rb + 32}) & 0xFF))
                floor_y = G<float>(rb + 32 + 4);
        }
        const float head[3] = {top[0], floor_y + 1.6f, top[2]};
        if (!ClearLine(ctx, head, eye)) continue;
        const float to[4] = {top[0], floor_y, top[2], std::atan2(-d[0], -d[1]) * 57.2957795f};
        std::memcpy(HostPtr(buf), to, 16);
        static constexpr hle::Map kTp = hle::Make({hle::esi, hle::ebx});
        hle::Call(ctx, 0x1CCCA0, kTp, {ch, buf});
        static int told = 0;
        if (told++ < 6) LOGR("onslaught: %08X brought in %.0f m from the player, in its sight (from %.0f m)", ch, double(r), double(l));
        return true;
    }
    return false;
}

void Alert(X86Context& ctx, uint32_t ch) {
    static constexpr hle::Map kMap = hle::Make({hle::eax, hle::stack});
    // (idle, no action: brought in where it sees the player, else turned to it)
    if (const uint32_t ctl = R32(ch + kCharControl); ctl && !R32(ctl + 0x648) && !BringIn(ctx, ch)) FacePlayer(ctx, ch);
    if (R32(ch + kCharControl)) hle::Call(ctx, kAlert, kMap, {ch, 4});
}

// one enemy made: a random spawner's, of a kind for this wave
bool SpawnOne(X86Context& ctx, int wave) {
    uint32_t p = Player();
    if (!p) return false;
    const float* feet = &G<float>(p + kCharPos);
    int kind = PickKind(wave);
    const Kind& kd = kKinds[kind];
    uint32_t s = PickSpawner(ctx, feet, kd.far);
    if (!s) {
        static uint64_t told = 0;
        if (NowMs() - told > 5000) told = NowMs(), LOGR("onslaught: no spawner free (%zu enemy spawners)", EnemySpawners().size());
        return false;
    }
    uint64_t name = Name(s + kSpawnerName);
    uint32_t old_lo = R32(s + kSpawnerGun), old_hi = R32(s + kSpawnerGun + 4);
    bool armed = false;
    if (kd.gun && weapons::EnsureGunModel(ctx, kd.gun)) {
        uint64_t key = GunKey(kd.gun);
        W32(s + kSpawnerGun, uint32_t(key)), W32(s + kSpawnerGun + 4, uint32_t(key >> 32));
        armed = true;
    }
    static constexpr hle::Map kSpawnMap = hle::Make({hle::esi});
    bool made = (hle::Call(ctx, kSpawn, kSpawnMap, {s}) & 0xFF) != 0;
    W32(s + kSpawnerGun, old_lo), W32(s + kSpawnerGun + 4, old_hi);
    uint32_t ch = R32(s + kSpawnerChar);
    if (!made || !ch || R32(ch + kCharState) != 0 || Name(ch + kCharName) != name) {
        g_refused.insert(name);
        LOGR("onslaught: spawner %016llX made nothing, left out", (unsigned long long)name);
        return false;
    }
    if (R32(ch + kCharTeam) == 0) {  // an ally's: not ours to fight
        static constexpr hle::Map kReleaseMap = hle::Make({hle::stack, hle::stack});
        hle::Call(ctx, kRelease, kReleaseMap, {R32(kPool), ch});
        g_refused.insert(name);
        LOGR("onslaught: spawner %016llX made an ally, left out", (unsigned long long)name);
        return false;
    }
    float tough = kd.health * std::min(2.0f, 1.0f + 0.05f * float(wave - 1));
    G<float>(ch + kCharHealth) *= tough;
    const float* at = &G<float>(ch + kCharPos);
    g_spawner_at[name] = {at[0], at[1], at[2]};
    Foe f;
    f.ch = ch, f.spawner = s, f.name = name, f.kind = kind;
    f.born = f.near_at = f.alerted = NowMs();
    g_foes.push_back(f);
    // (StartBrain left out: it filled the brain as the level's own enemies' are, 4 deep, and they still idled)
    if (std::filesystem::exists(app::ExeDir() / "dev_onslaught_brain")) StartBrain(ctx, ch);
    // (Fight left out: 0x29 is the dead's class: TakeDamage sets it at a death; a level's REG is 36, 37)
    if (std::filesystem::exists(app::ExeDir() / "dev_onslaught_fight")) Fight(ctx, ch);
    BringIn(ctx, ch);
    Alert(ctx, ch);
    LOGR("onslaught: wave %d #%d a %s%s (class %u, health %.0f) from %016llX at %.1f %.1f %.1f, %.0f m away", wave,
         g_made + 1, kd.label, kd.gun && !armed ? " (its gun unloaded: the spawner's own)" : "",
         R32(R32(s + kSpawnerDesc)), double(G<float>(ch + kCharHealth)), (unsigned long long)name, double(at[0]),
         double(at[1]), double(at[2]), double(Dist(at, feet)));
    return true;
}

int WaveTotal(int wave) { return std::min(kWaveMax, 4 + 2 * (wave - 1)); }
int WaveAlive(int wave) { return std::min(kMaxAlive, 2 + wave); }

void StartWave(int wave) {
    g_wave = wave;
    g_total = WaveTotal(wave);
    g_made = g_killed = 0;
    g_left = g_total;
    g_foes.clear();
    SetPhase(Phase::Spawning);
    Hint("WAVE " + std::to_string(wave) + ": " + std::to_string(g_total) + " ENEMIES");
    LOGR("onslaught: wave %d, %d enemies, %d at once", wave, g_total, WaveAlive(wave));
    game::TestEvent("onslaught_wave");
}

// the prize's choices: two guns not in this mission and not in hand, health packs, grenades
void OfferPrize() {
    std::vector<std::string> guns;
    std::string held = weapons::HeldCode();
    for (const char* g : kPrizeGuns)
        if (held != g) guns.push_back(g);
    std::shuffle(guns.begin(), guns.end(), g_rng);
    {
        std::lock_guard lock(g_prize_lock);
        g_choices = {"GUN:" + guns[0], "GUN:" + guns[1], "HEALTH", "GRENADES"};
    }
    g_picked = -1;
    g_prize_up = true;
    SetPhase(Phase::Prize);
    Hint("WAVE " + std::to_string(g_wave.load()) + " CLEARED: PICK A PRIZE ON YOUR LEFT WRIST");
    LOGR("onslaught: prize offered: %s, %s, health packs, grenades", guns[0].c_str(), guns[1].c_str());
}

void TakePrize(X86Context& ctx, int pick) {
    std::string c;
    {
        std::lock_guard lock(g_prize_lock);
        if (pick >= 0 && pick < int(g_choices.size())) c = g_choices[size_t(pick)];
    }
    g_prize_up = false;
    uint32_t p = Player();
    if (!p) return;
    if (c.rfind("GUN:", 0) == 0) {
        std::string code = c.substr(4);
        bool ok = weapons::GiveCode(ctx, code);
        Hint(std::string("PRIZE: ") + GunName(code));
        LOGR("onslaught: prize %s %s", code.c_str(), ok ? "given" : "not in the table");
    } else if (c == "GRENADES") {
        G<uint16_t>(p + kCharGrenades) = uint16_t(std::min(9, G<uint16_t>(p + kCharGrenades) + 4));
        Hint("PRIZE: 4 GRENADES");
        LOGR("onslaught: prize grenades, now %u", G<uint16_t>(p + kCharGrenades));
    } else {
        G<uint8_t>(p + kPlayerMedkits) = uint8_t(kMedkitMax);
        Hint("PRIZE: HEALTH PACKS FULL");
        LOGR("onslaught: prize health packs, now %d", kMedkitMax);
    }
    game::TestEvent("onslaught_prize");
}

// the player back up at the level's start
void Respawn(X86Context& ctx) {
    if (!coop::life::Revive(ctx, "onslaught: a life left")) return;
    uint32_t world = R32(kWorld), p = Player();
    if (!world || !p) return;
    float* feet = &G<float>(p + kCharPos);
    float* last = &G<float>(world + kWorldLastPos);
    for (int i = 0; i < 3; i++) feet[i] = g_start[i], last[i] = g_start[i];
    G<float>(world + kWorldController + kControllerYaw) = g_start_yaw;
    G<float>(p + kCharHealth) = g_start_health;  // (the start's: 1200 on the headset, not 100)
    g_down = false;
    Hint("BACK IN: " + std::to_string(g_lives.load()) + (g_lives == 1 ? " LIFE LEFT" : " LIVES LEFT"));
    game::TestEvent("onslaught_respawn");
}

bool PlayerDown() {
    uint32_t p = Player();
    uint32_t st = p ? R32(p + kCharState) : 0;
    return InPlay() && (st == 2 || st == 3);
}

// the first frame of play: where the mission starts
void Start() {
    uint32_t world = R32(kWorld), p = Player();
    std::memcpy(g_start, &G<float>(p + kCharPos), 12);
    g_start_yaw = G<float>(world + kWorldController + kControllerYaw);
    g_start_health = std::max(1.0f, G<float>(p + kCharHealth));
    g_play_at = NowMs();
    g_started = true;
    g_lives = kLives;
    g_over = false;
    g_wave = 0;
    g_left = 0;
    SetPhase(Phase::Waiting);
    Hint("ONSLAUGHT  -  OBJECTIVE: SURVIVE");
    LOGR("onslaught: on, mission 1 at %.1f %.1f %.1f facing %.0f; %zu enemy spawners; %s", double(g_start[0]),
         double(g_start[1]), double(g_start[2]), double(g_start_yaw), EnemySpawners().size(),
         RunsWaves() ? "this copy runs the waves" : "the host runs the waves");
    game::TestEvent("onslaught_start");
}

// dev_onslaught_prize_<n>: the prize card's choice n (0-3) made 3 s after it's up, for tests without hands
int DevPrize() {
    static const int pick = [] {
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator(app::ExeDir(), ec)) {
            std::string n = e.path().filename().string();
            if (n.rfind("dev_onslaught_prize_", 0) == 0 && n.size() > 20) return std::atoi(n.c_str() + 20);
        }
        return -1;
    }();
    return pick;
}

void WaveTick(X86Context& ctx, uint64_t now) {
    uint32_t p = Player();
    if (!p) return;
    const float* feet = &G<float>(p + kCharPos);
    // our enemies: deaths counted, the far ones kept hunting, the lost ones let go for another
    for (auto it = g_foes.begin(); it != g_foes.end();) {
        Foe& f = *it;
        if (!Alive(f)) {
            g_killed++;
            LOGR("onslaught: wave %d: a %s down (%d of %d)", g_wave.load(), kKinds[f.kind].label, g_killed, g_total);
            it = g_foes.erase(it);
            continue;
        }
        float d = Dist(&G<float>(f.ch + kCharPos), feet);
        // dev_onslaught_kill: each one killed 8 s after it came (the waves run on without hands)
        static const bool dev_kill = Dev("dev_onslaught_kill");
        if (dev_kill && now - f.born > 8000) {
            const float dir[4] = {0, 0, 1, 0};
            if (coop::world::DevKill(ctx, f.ch, dir)) LOGR("onslaught: dev kill of a %s %.0f m away", kKinds[f.kind].label, double(d));
            f.born = now;  // (tried again in 8 s if it didn't take)
        }
        if (d < kNear) f.near_at = now;
        if (now - f.alerted > 5000) f.alerted = now, Alert(ctx, f.ch);
        if (now - f.near_at > kLostMs && !kKinds[f.kind].far) {
            LOGR("onslaught: a %s %.0f m off for %llu s: let go, another made", kKinds[f.kind].label, double(d),
                 (unsigned long long)(kLostMs / 1000));
            static constexpr hle::Map kReleaseMap = hle::Make({hle::stack, hle::stack});
            hle::Call(ctx, kRelease, kReleaseMap, {R32(kPool), f.ch});
            g_made--;
            it = g_foes.erase(it);
            continue;
        }
        ++it;
    }
    g_left = g_total - g_killed;
    // every 10 s: how far each is (do they come for the player?)
    static uint64_t told = 0;
    if (!g_foes.empty() && now - told > 10000) {
        told = now;
        std::string s;
        for (const Foe& f : g_foes) {
            char b[16];
            // (a * after it: its AI has an action, controller +0x648, which the 0x18A0xx setters give; none: it idles)
            uint32_t ctl = R32(f.ch + kCharControl);
            std::snprintf(b, sizeof b, " %.0f%s", double(Dist(&G<float>(f.ch + kCharPos), feet)),
                          ctl && R32(ctl + 0x648) ? "*" : "");
            s += b;
        }
        LOGR("onslaught: wave %d, %d left, alive at (m):%s; player health %.0f", g_wave.load(), g_left.load(), s.c_str(),
             double(G<float>(p + kCharHealth)));
    }
    switch (g_phase) {
    case Phase::Waiting:
        if (now - g_play_at > kFirstWaveMs) StartWave(1);
        break;
    case Phase::Spawning: {
        int alive = int(g_foes.size());
        if (g_made < g_total && alive < WaveAlive(g_wave) && now - g_last_spawn > kSpawnGapMs &&
            LivingEnemies() < kMaxAlive + 2 && BehaviourFree() >= 2) {
            g_last_spawn = now;
            if (SpawnOne(ctx, g_wave)) g_made++;
        }
        if (g_made >= g_total && g_foes.empty()) {
            LOGR("onslaught: wave %d cleared", g_wave.load());
            game::TestEvent("onslaught_cleared");
            if (g_wave % 3 == 0) OfferPrize();
            else {
                Hint("WAVE " + std::to_string(g_wave.load()) + " CLEARED");
                SetPhase(Phase::Break);
            }
        }
        break;
    }
    case Phase::Prize: {
        int pick = g_picked.exchange(-1);
        if (pick < 0 && DevPrize() >= 0 && now - g_phase_at > 3000) pick = DevPrize();
        if (pick < 0 && (now - g_phase_at > kPrizeTimeoutMs || !xr::Stereo() && now - g_phase_at > 20000)) pick = 2;
        if (pick >= 0) {
            TakePrize(ctx, pick);
            SetPhase(Phase::Break);
        }
        break;
    }
    case Phase::Break:
        if (now - g_phase_at > kBreakMs) StartWave(g_wave + 1);
        break;
    default:
        break;
    }
}

}  // namespace

void SetRequested(bool on) {
    g_requested = on;
    LOGR("onslaught: %s for the next load", on ? "asked" : "off");
}

bool Requested() {
    static const bool dev = Dev("dev_onslaught");
    // the ragdoll test build (its files folder named so, as ragdoll.cpp's Enabled): mission 1 is always onslaught's
    static const bool test_build = app::ExeDir().string().find("blackquest.ragdoll") != std::string::npos &&
                                   !Dev("dev_onslaught_off");  // (the test build's mission 1 as it is)
    return g_requested || dev || test_build;
}

bool Available(int level) { return level == 0; }

bool Active() { return g_active; }

bool BlockSpawners() { return g_active; }

bool BlockScript() { return g_active; }

bool HoldDeath() {
    if (!g_active || !PlayerDown()) return false;
    int lives = g_down ? g_lives.load() : g_lives - 1;  // this death not counted yet
    return lives > 0;
}

void BeforeLogic(uint32_t mgr) {
    static const bool keep = Dev("dev_onslaught_keep_triggers");  // (to compare: the level's triggers left armed)
    if (!g_active || !mgr || keep) return;
    // the level's triggers disarmed (its script's way in), each tick: a script may arm one again
    for (uint32_t list = 0; list < 2; list++) {
        uint32_t n = G<uint16_t>(mgr + list * 2), triggers = R32(mgr + 0x48 + list * 4);
        for (uint32_t i = 0; triggers && i < n && i < 8192; i++) {
            uint32_t t = R32(triggers + i * 4);
            if (!t || !G<uint8_t>(t + kTriggerArmed) || R32(t + kTriggerMode) == 4) continue;
            bool look = false;
            uint32_t outs = R32(t + 0x10), k = G<uint8_t>(t + 0x14);
            for (uint32_t o = 0; outs && o < k; o++) {
                uint32_t out = R32(outs + o * 4);
                for (uint32_t v : kLookOutputs) look |= out && R32(out) == v;
            }
            if (look) continue;
            G<uint8_t>(t + kTriggerArmed) = 0;
            if (g_disarmed++ < 400) LOGR("onslaught: trigger %016llX disarmed (mode %u)", (unsigned long long)Name(t + 8), R32(t + kTriggerMode));
        }
    }
}

void Tick(X86Context& ctx) {
    bool want = Requested() && Available(Level()) && InPlay();
    if (want && !g_active) {
        g_active = true;
        g_started = false;
    }
    if (!g_active) return;
    if (!InPlay()) return;  // paused, a menu, loading: all waits
    uint64_t now = NowMs();
    if (!g_started) Start();
    // the hints, one at a time as the hud takes them
    if (!g_hints.empty() && ShowHint(g_hints.front())) g_hints.pop_front();
    // lives
    bool down = PlayerDown();
    if (down && !g_down) {
        g_down = true;
        g_down_at = now;
        g_lives = std::max(0, g_lives - 1);
        game::TestEvent("onslaught_life_lost");
        LOGR("onslaught: down in wave %d, %d lives left", g_wave.load(), g_lives.load());
        if (g_lives == 0) {
            g_over = true;
            SetPhase(Phase::Over);
            Hint("GAME OVER: WAVE " + std::to_string(g_wave.load()) + " REACHED");
            game::TestEvent("onslaught_game_over");
            LOGR("onslaught: game over at wave %d", g_wave.load());
        }
    }
    if (!down && g_down && !g_over) g_down = false;  // up some other way (co-op's revive)
    if (g_down && !g_over && now - g_down_at > kRespawnMs) Respawn(ctx);
    if (g_over || !RunsWaves()) return;
    WaveTick(ctx, now);
}

void LevelReset() {
    if (g_active) LOGR("onslaught: the level loads again: reached wave %d", g_wave.load());
    g_active = false;
    g_started = false;
    g_foes.clear();
    g_spawner_at.clear();
    g_refused.clear();
    g_hints.clear();
    g_down = false;
    g_over = false;
    g_prize_up = false;
    g_wave = 0, g_left = 0, g_lives = kLives;
    g_disarmed = 0;
}

uint32_t Text(uint32_t id) {
    if (!Requested() || (R32(kWorld) && !Available(Level()))) return 0;
    const char* text = id == kDaysEarlier ? "onslaught" : id == kTime ? "23:40hrs" : id == kFindShotgun ? "survive" : nullptr;
    if (!text) return 0;
    // in guest memory once each, 128 bytes at least: the hud's message box copies 127 (prompts.cpp)
    static std::unordered_map<uint32_t, uint32_t> copies;
    auto [it, made] = copies.try_emplace(id, 0);
    if (made) {
        it->second = mem::AllocSystem(128);
        if (it->second) {
            std::memset(HostPtr(it->second), 0, 128);
            std::memcpy(HostPtr(it->second), text, std::strlen(text));
        }
        LOGR("onslaught: string %08X is \"%s\"", id, text);
    }
    return it->second;
}

}  // namespace onslaught

namespace game {

using namespace onslaught;

float OnslaughtNight() {
    if (!onslaught::Active()) return 0.0f;
    // dev_onslaught_night_<percent>: the light left (0 or off: no night)
    static const float night = [] {
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator(app::ExeDir(), ec)) {
            std::string n = e.path().filename().string();
            if (n.rfind("dev_onslaught_night_", 0) == 0 && n.size() > 20) return std::atoi(n.c_str() + 20) / 100.0f;
        }
        return 0.34f;
    }();
    return night;
}

float OnslaughtNightTint() { return 0.55f; }

bool OnslaughtCardWanted() { return onslaught::Active() && g_prize_up && xr::Stereo(); }

std::string OnslaughtTip() {
    if (!onslaught::Active()) return {};
    char s[96];
    int wave = g_wave, left = g_left, lives = g_lives;
    if (g_over) std::snprintf(s, sizeof s, "GAME OVER  -  WAVE %d", wave);
    else if (wave == 0) std::snprintf(s, sizeof s, "ONSLAUGHT  -  LIVES %d", lives);
    else if (!RunsWaves()) std::snprintf(s, sizeof s, "ONSLAUGHT  -  LIVES %d", lives);
    else std::snprintf(s, sizeof s, "WAVE %d   ENEMIES %d   LIVES %d", wave, left, lives);
    return s;
}

// the prize: four buttons on the wrist's card, one chosen by holding the gun hand's ray on it a second (as the
// test checklist's PASS)
void OnslaughtCardUi() {
    std::vector<std::string> choices;
    {
        std::lock_guard lock(g_prize_lock);
        choices = g_choices;
    }
    if (choices.size() < 4 || !g_prize_up) return;
    using Clock = std::chrono::steady_clock;
    const float W = float(xr::kCardW), H = float(xr::kCardH);
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 22.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(26, 20));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(16, 18, 22, 235));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(200, 70, 60, 255));
    ImGui::Begin("##onslaught_prize", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::SetWindowFontScale(1.0f);
    const float scale = 30.0f / ImGui::GetFontSize();
    ImGui::SetWindowFontScale(scale * 1.2f);
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(245, 245, 245, 255));
    ImGui::Text("WAVE %d CLEARED: PICK A PRIZE", g_wave.load());
    ImGui::PopStyleColor();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float top = 96, gap = 18, bw = (W - 26 * 2 - gap) / 2, bh = (H - top - 26 - gap) / 2;
    float u = 0, v = 0;
    bool pointing = xr::CardPointer(u, v);
    ImVec2 pt(u * W, v * H);
    static int hover = -1;
    static Clock::time_point since;
    static bool need_leave = false;
    auto now = Clock::now();
    int h = -1;
    ImVec2 a[4], b[4];
    for (int i = 0; i < 4; i++) {
        float x = 26 + float(i % 2) * (bw + gap), y = top + float(i / 2) * (bh + gap);
        a[i] = ImVec2(x, y), b[i] = ImVec2(x + bw, y + bh);
        if (pointing && pt.x >= a[i].x && pt.x <= b[i].x && pt.y >= a[i].y && pt.y <= b[i].y) h = i;
    }
    if (h < 0) need_leave = false;
    if (need_leave) h = -1;
    if (h != hover) hover = h, since = now;
    float held = hover >= 0 ? std::chrono::duration<float>(now - since).count() : 0.0f;
    ImGui::SetWindowFontScale(scale);
    for (int i = 0; i < 4; i++) {
        const std::string& c = choices[size_t(i)];
        std::string label = c.rfind("GUN:", 0) == 0 ? GunName(c.substr(4)) : c == "HEALTH" ? "HEALTH PACKS" : "4 GRENADES";
        ImU32 tint = i < 2 ? IM_COL32(220, 160, 60, 255) : i == 2 ? IM_COL32(60, 170, 80, 255) : IM_COL32(150, 150, 160, 255);
        dl->AddRectFilled(a[i], b[i], IM_COL32(40, 44, 52, 255), 14);
        if (hover == i) dl->AddRectFilled(a[i], ImVec2(a[i].x + (b[i].x - a[i].x) * std::min(held, 1.0f), b[i].y), tint, 14);
        dl->AddRect(a[i], b[i], tint, 14, 0, 3);
        ImVec2 ts = ImGui::CalcTextSize(label.c_str());
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2((a[i].x + b[i].x - ts.x) / 2, (a[i].y + b[i].y - ts.y) / 2),
                    IM_COL32(245, 245, 245, 255), label.c_str());
    }
    if (pointing) dl->AddCircleFilled(pt, 9, IM_COL32(255, 255, 255, 220));
    if (hover >= 0 && held >= 1.0f) {
        xr::Pulse(1, 0.3f, 0.03f);
        need_leave = true;
        g_picked = hover;
        LOGR("onslaught: prize %d picked by hand", hover);
        hover = -1;
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);
}

}  // namespace game

// dev_onslaught_aitrace (user 2026-12-09: Onslaught's enemies idle, their controller's action +0x648 never set): the
// game's action setters (each writes [edi+0x648], found by the stores in the recompiled code; reached through tables)
// logged with who called them (the return address on the stack) and their registers, once per caller, to find what
// gives a level's enemy its first action
namespace {
bool AiTrace() {
    static const bool on = std::filesystem::exists(app::ExeDir() / "dev_onslaught_aitrace");
    return on;
}
void TraceSetter(X86Context& ctx, uint32_t fn) {
    if (!AiTrace()) return;
    static std::set<uint64_t> seen;
    const uint32_t ret = kernel::R32(ctx.esp);
    if (seen.size() > 200 || !seen.insert(uint64_t(fn) << 32 | ret).second) return;
    LOGR("onslaught: aitrace %06X from %06X (eax %08X ecx %08X esi %08X edi %08X)", fn, ret, ctx.eax, ctx.ecx, ctx.esi,
         ctx.edi);
}
}  // namespace
#define ONS_TRACE(addr)                                \
    X86_EXTERN_FUNC(__imp__sub_00##addr);              \
    X86_FUNC(sub_00##addr) {                           \
        TraceSetter(ctx, 0x##addr);                    \
        __imp__sub_00##addr(ctx, base);                \
    }
ONS_TRACE(189FC0)
ONS_TRACE(18A050)
ONS_TRACE(18A110)
ONS_TRACE(18A600)
ONS_TRACE(18A9B0)
ONS_TRACE(191500)
ONS_TRACE(191AC0)
ONS_TRACE(1923F0)
ONS_TRACE(198970)
ONS_TRACE(199D80)
ONS_TRACE(19A370)
// the brain's action requests (0x1874E0: eax the action, [esp+4] the brain; its stack's count at +0x4C0, the actions'
// objects from +0x718; 0x187290 gives the top one its turn): what the game pushes, by whom
X86_EXTERN_FUNC(__imp__sub_001874E0);
X86_FUNC(sub_001874E0) {
    if (AiTrace()) {
        static std::set<uint64_t> seen;
        const uint32_t ret = kernel::R32(ctx.esp), brain = kernel::R32(ctx.esp + 4);
        if (seen.size() < 300 && seen.insert(uint64_t(ctx.eax) << 32 | ret).second) {
            // whose brain: the character whose controller (+0x324) sits nearest under it
            uint32_t who = 0, off = ~0u;
            const uint32_t pool = kernel::R32(0x2D1980);
            for (int i = 0; pool && i < 32; i++) {
                const uint32_t ch = pool + 0xA0 + uint32_t(i) * 0x3C0, ctl = kernel::R32(ch + 0x324);
                if (ctl && brain >= ctl && brain - ctl < off) off = brain - ctl, who = ch;
            }
            LOGR("onslaught: aipush action %u brain %08X from %06X (character %08X team %u type %u, controller +%X)",
                 ctx.eax, brain, ret, who, who ? kernel::R32(who + 0x39C) : 0, who ? kernel::R32(who + 0xC4) : 0, off);
        }
    }
    __imp__sub_001874E0(ctx, base);
}
