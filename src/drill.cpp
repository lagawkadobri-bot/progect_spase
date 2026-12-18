#include "buildings.hpp"
#include "structurs.hpp"
#include "planets.hpp"
#include "player.hpp"
#include "engine_core.hpp"
#include "settings.hpp"
#include <sstream>

std::vector<drill_const_data> drill_types;
GridTarget opened_drill_target = { 0, { 0, 0, 0 } };
bool has_opened_drill = false;

void LoadDrillsData()
{
    RegisterMiningPowerBlueprintHooks();
    UnloadDrillsModels();
    drill_types.clear();

    std::ifstream file = OpenModConfig("drills.txt");
    if (!file.is_open()) return;

    std::unordered_map<std::string, Model*> cache;
    std::string line;

    while (std::getline(file, line))
    {
        if (line.empty() || line.front() == '#' || line.rfind("//", 0) == 0) continue;

        std::istringstream iss(line);
        unsigned target_id = 0;
        int sx = 1, sy = 1, sz = 1;
        int reach = 5;
        int full_sz = 0;
        int pierce = 0;
        unsigned dmg = 1;
        float tick_sec = 0.5f;
        int auto_out = 1;
        int allow_ins = 1;
        int slots = 3;
        unsigned max_st = 100;
        int pwr_use = 0;
        std::string body_path = "none";
        std::string head_path = "none";
        std::string work_snd = "none";

        if (!(iss >> target_id >> sx >> sy >> sz >> reach >> full_sz >> pierce >> dmg >> tick_sec >> auto_out >> allow_ins >> slots >> max_st >> pwr_use >> body_path >> head_path))
        {
            continue;
        }
        iss >> work_snd;

        drill_const_data info;
        info.work_sound_path = (work_snd != "none" && !work_snd.empty()) ? ResolveModAssetPath(work_snd) : work_snd;
        info.power_usage = pwr_use;
        info.target_id = target_id;
        info.big = bloks_const_data::pack_size(sx, sy, sz);
        info.reach_blocks = (reach > 0) ? reach : 1;
        info.beam_full_size = (full_sz != 0);
        info.pierce_all = (pierce != 0);
        info.dmg = (dmg > 0) ? dmg : 1;
        info.tick_interval = (tick_sec >= 0.1f) ? tick_sec : 0.1f;
        info.auto_output = (auto_out != 0);
        info.allow_inserter = (allow_ins != 0);
        info.slot_count = (uint8_t)(slots < 1 ? 1 : (slots > 5 ? 5 : slots));
        info.max_stack = (uint16_t)(max_st < 1 ? 1 : max_st);

        auto loadCached = [&](const std::string& path) -> Model* {
            if (path == "none" || path.empty()) return nullptr;
            std::string resolvedPath = ResolveModAssetPath(path);
            if (!std::filesystem::exists(resolvedPath)) return nullptr;
            if (cache.count(resolvedPath)) return cache[resolvedPath];
            Model* m = new Model(LoadModel(resolvedPath.c_str()));
            cache[resolvedPath] = m;
            return m;
        };

        info.body_model = loadCached(body_path);
        info.head_model = loadCached(head_path);
        drill_types.push_back(info);
    }
    file.close();
}

void UnloadDrillsModels()
{
    std::vector<Model*> freed;
    for (size_t i = 0; i < drill_types.size(); i++)
    {
        std::array<Model*, 2> ptrs = { drill_types[i].body_model, drill_types[i].head_model };
        for (int k = 0; k < 2; k++)
        {
            if (ptrs[k] != nullptr)
            {
                if (std::find(freed.begin(), freed.end(), ptrs[k]) == freed.end())
                {
                    UnloadModel(*ptrs[k]);
                    delete ptrs[k];
                    freed.push_back(ptrs[k]);
                }
            }
        }
        drill_types[i].body_model = nullptr;
        drill_types[i].head_model = nullptr;
    }
}

bool can_place_drill(unsigned item_id)
{
    if (item_id == 0) return false;
    for (size_t i = 0; i < drill_types.size(); i++)
    {
        if (drill_types[i].target_id == item_id) return true;
    }
    return false;
}

// Вычисляет локальный AABB корпуса бура и его добывающего хитбокса в клетках платформы
static void get_drill_grid_boxes(const drill_const_data& info, GridPos anchor, uint8_t dir, int reachLen,
                                 int& bMinX, int& bMaxX, int& bMinY, int& bMaxY, int& bMinZ, int& bMaxZ,
                                 int& hMinX, int& hMaxX, int& hMinY, int& hMaxY, int& hMinZ, int& hMaxZ)
{
    BlockSize sz = info.get_size();
    // При направлении вдоль оси Z (dir 4 или 5) меняем местами size.x и size.z
    if ((dir % 6) == 4 || (dir % 6) == 5)
    {
        std::swap(sz.x, sz.z);
    }
    bMinX = anchor.x; bMaxX = anchor.x + sz.x - 1;
    bMinY = anchor.y; bMaxY = anchor.y + sz.y - 1;
    bMinZ = anchor.z; bMaxZ = anchor.z + sz.z - 1;

    int cMinX = info.beam_full_size ? bMinX : (anchor.x + sz.x / 2);
    int cMaxX = info.beam_full_size ? bMaxX : cMinX;
    int cMinY = info.beam_full_size ? bMinY : (anchor.y + sz.y / 2);
    int cMaxY = info.beam_full_size ? bMaxY : cMinY;
    int cMinZ = info.beam_full_size ? bMinZ : (anchor.z + sz.z / 2);
    int cMaxZ = info.beam_full_size ? bMaxZ : cMinZ;

    hMinX = cMinX; hMaxX = cMaxX;
    hMinY = cMinY; hMaxY = cMaxY;
    hMinZ = cMinZ; hMaxZ = cMaxZ;

    if (reachLen <= 0)
    {
        hMaxX = hMinX - 1;
        return;
    }

    switch (dir)
    {
        case 0: hMinX = bMaxX + 1; hMaxX = bMaxX + reachLen; break; // +X
        case 1: hMaxX = bMinX - 1; hMinX = bMinX - reachLen; break; // -X
        case 2: hMinY = bMaxY + 1; hMaxY = bMaxY + reachLen; break; // +Y
        case 3: hMaxY = bMinY - 1; hMinY = bMinY - reachLen; break; // -Y
        case 4: hMinZ = bMaxZ + 1; hMaxZ = bMaxZ + reachLen; break; // +Z
        case 5: hMaxZ = bMinZ - 1; hMinZ = bMinZ - reachLen; break; // -Z
    }
}

static bool can_place_drill_on_grid(const BuildGrid& g, const drill_const_data& info, GridPos anchor, uint8_t dir)
{
    int bMinX, bMaxX, bMinY, bMaxY, bMinZ, bMaxZ;
    int hMinX, hMaxX, hMinY, hMaxY, hMinZ, hMaxZ;
    get_drill_grid_boxes(info, anchor, dir, info.reach_blocks,
                         bMinX, bMaxX, bMinY, bMaxY, bMinZ, bMaxZ,
                         hMinX, hMaxX, hMinY, hMaxY, hMinZ, hMaxZ);

    BlockSize bodySz = { bMaxX - bMinX + 1, bMaxY - bMinY + 1, bMaxZ - bMinZ + 1 };
    if (!g.is_box_free(anchor, bodySz) || !g.has_box_support(anchor, bodySz)) return false;

    GridPos beamAnchor = { hMinX, hMinY, hMinZ };
    BlockSize beamSz = { hMaxX - hMinX + 1, hMaxY - hMinY + 1, hMaxZ - hMinZ + 1 };
    if (beamSz.x > 0 && beamSz.y > 0 && beamSz.z > 0)
    {
        if (!g.is_box_free(beamAnchor, beamSz)) return false;
    }

    return true;
}

bool summon_drill(slot& hand, Vector3 aimWorldPos, uint8_t dir)
{
    if (hand.id == 0 || hand.predmet == 0) return false;

    uint32_t snapGridId = 0;
    GridPos anchor;
    if (!find_snap_grid(aimWorldPos, 100.0f, snapGridId, anchor)) return false;

    BuildGrid& g = world_grids[snapGridId];

    int foundType = -1;
    for (int i = 0; i < (int)drill_types.size(); i++)
    {
        if (drill_types[i].target_id == (unsigned)hand.id)
        {
            foundType = i;
            break;
        }
    }
    if (foundType == -1) return false;
    if (!can_place_drill_on_grid(g, drill_types[foundType], anchor, dir)) return false;

    hand.predmet -= 1;
    if (hand.predmet == 0) hand.id = 0;

    drill_node node;
    node.type_id = (uint32_t)foundType;
    node.dir = dir % 6;
    node.timer = 0.0f;
    node.current_reach = drill_types[foundType].pierce_all ? (float)drill_types[foundType].reach_blocks : 0.0f;
    node.is_mining = false;
    BlockSize placedSz = drill_types[foundType].get_size();
    if (node.dir == 4 || node.dir == 5) std::swap(placedSz.x, placedSz.z);
    attach_building_to_power(g, anchor, placedSz, drill_types[foundType].power_usage, true, node.net_id, node.has_power);

    g.drills.emplace(anchor, node);
    ping_unconnected_conveyors(g);
    PlayRandomBuildSound();
    return true;
}

static bool can_fit_meteor_drops(const drill_node& d, const drill_const_data& info, const meteor& met)
{
    const OreType& ore = met.get_ore_info();
    if (ore.drops.empty()) return false;

    int emptySlots = 0;
    for (int s = 0; s < info.slot_count; s++)
    {
        if (d.storage[s].id == 0 || d.storage[s].count == 0) emptySlots++;
    }

    int neededNewSlots = 0;
    for (size_t i = 0; i < ore.drops.size(); i++)
    {
        unsigned dropId = ore.drops[i].item_id;
        if (dropId == 0) continue;

        bool hasSpaceInExisting = false;
        for (int s = 0; s < info.slot_count; s++)
        {
            if (d.storage[s].id == dropId && (d.storage[s].count + info.dmg) <= info.max_stack)
            {
                hasSpaceInExisting = true;
                break;
            }
        }

        if (!hasSpaceInExisting)
        {
            if (info.dmg > info.max_stack) return false;
            neededNewSlots++;
        }
    }

    return emptySlots >= neededNewSlots;
}

static void store_mined_slot(drill_node& d, const drill_const_data& info, slot mined)
{
    if (mined.id == 0 || mined.predmet == 0) return;
    uint16_t rem = mined.predmet;

    for (int s = 0; s < info.slot_count; s++)
    {
        if (d.storage[s].id == (unsigned)mined.id && d.storage[s].count < info.max_stack)
        {
            uint16_t space = info.max_stack - d.storage[s].count;
            uint16_t add = (rem < space) ? rem : space;
            d.storage[s].count += add;
            rem -= add;
            if (rem == 0) return;
        }
    }
    for (int s = 0; s < info.slot_count; s++)
    {
        if (d.storage[s].id == 0 || d.storage[s].count == 0)
        {
            d.storage[s].id = (unsigned)mined.id;
            uint16_t add = (rem < info.max_stack) ? rem : info.max_stack;
            d.storage[s].count = add;
            rem -= add;
            if (rem == 0) return;
        }
    }
}

static void push_drill_outputs(BuildGrid& g, GridPos anchor, drill_node& d, const drill_const_data& info)
{
    if (!info.auto_output) return;
    BlockSize sz = info.get_size();

    for (int s = 0; s < info.slot_count; s++)
    {
        if (d.storage[s].id == 0 || d.storage[s].count == 0) continue;

        for (int x = anchor.x - 1; x <= anchor.x + sz.x && d.storage[s].count > 0; x++)
        {
            for (int y = anchor.y - 1; y <= anchor.y + sz.y && d.storage[s].count > 0; y++)
            {
                for (int z = anchor.z - 1; z <= anchor.z + sz.z && d.storage[s].count > 0; z++)
                {
                    if (x >= anchor.x && x < anchor.x + sz.x &&
                        y >= anchor.y && y < anchor.y + sz.y &&
                        z >= anchor.z && z < anchor.z + sz.z) continue;

                    int outAxes = (x < anchor.x || x >= anchor.x + sz.x ? 1 : 0) +
                                  (y < anchor.y || y >= anchor.y + sz.y ? 1 : 0) +
                                  (z < anchor.z || z >= anchor.z + sz.z ? 1 : 0);
                    if (outAxes != 1) continue;

                    GridPos np = { x, y, z };
if (insert_item_to_conveyor(g, np, d.storage[s].id, 1, false, anchor))
{
d.storage[s].count -= 1;
if (d.storage[s].count == 0) d.storage[s].id = 0;
}
}
}
}
}
}
namespace
{
    struct DrillMiningEvent
    {
        bool is_planet_ore = false;
        uint32_t grid_id = 0;
        GridPos drill_anchor = { 0, 0, 0 };

        // Для метеоритов
        GridPos meteor_grid_pos = { 0, 0, 0 };
        unsigned dmg = 1;

        // Для планетных руд
        int planet_id = -1;
        size_t ore_idx = 0;
        int random_roll = 50;
    };

    ThreadScratchPool<DrillMiningEvent> g_drillMiningEvents;

    struct TargetMet { GridPos chunkCoord; int idx; float distSq; };
    struct TargetPlanetOre { size_t idx; float distSq; };

    inline int WorkerRand1to100(uint32_t& state)
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return (int)(state % 100u) + 1;
    }
}

void SimulateSingleGridDrills(BuildGrid& g, float dt, size_t workerId)
{
    if (g.drills.empty()) return;

    size_t slotId = (workerId == SIZE_MAX) ? 0 : workerId;
    auto& evBuf = g_drillMiningEvents.Get(slotId);
    uint32_t rngState = (uint32_t)(g.id * 747796405u + (uint32_t)slotId * 2891336453u + 12345u);

    Quaternion invRot = QuaternionInvert(g.rotation);
    for (auto& pair : g.drills)
    {
        drill_node& d = pair.second;
        if (d.type_id >= drill_types.size()) continue;
        const drill_const_data& info = drill_types[d.type_id];
        if (info.power_usage < 0 && !d.has_power)
        {
            d.is_mining = false;
            continue;
        }

        // 1. Автовыдача в соседние конвейеры своей платформы
        push_drill_outputs(g, pair.first, d, info);

        Vector3 drillCenterWorld = g.gridToWorld(pair.first);

        // Если бур с полным пробитием уже добывает и до следующего тика ещё есть время — пропускаем 27-чанковый скан
        if (d.is_mining && info.pierce_all && (d.timer + dt) < info.tick_interval)
        {
            d.current_reach = (float)info.reach_blocks;
            d.timer += dt;
            if (info.work_sound_path != "none" && !info.work_sound_path.empty())
            {
                QueueGridSoundEmitter(workerId, info.work_sound_path, drillCenterWorld);
            }
            continue;
        }

        // 2. Вычисление локального AABB текущей добывающей зоны
        int activeBlocks = info.pierce_all ? info.reach_blocks : (int)std::ceil(d.current_reach);
        activeBlocks = std::clamp(activeBlocks, 1, info.reach_blocks);

        int bMinX, bMaxX, bMinY, bMaxY, bMinZ, bMaxZ;
        int hMinX, hMaxX, hMinY, hMaxY, hMinZ, hMaxZ;
        get_drill_grid_boxes(info, pair.first, d.dir, activeBlocks,
                             bMinX, bMaxX, bMinY, bMaxY, bMinZ, bMaxZ,
                             hMinX, hMaxX, hMinY, hMaxY, hMinZ, hMaxZ);

        BoundingBox localBeamBox = {
            { hMinX * 10.0f - 5.0f, hMinY * 10.0f - 5.0f, hMinZ * 10.0f - 5.0f },
            { hMaxX * 10.0f + 5.0f, hMaxY * 10.0f + 5.0f, hMaxZ * 10.0f + 5.0f }
        };

        thread_local std::vector<TargetMet> hitMeteors;
        hitMeteors.clear();
        GridPos baseChunk = WorldToChunkCoord(drillCenterWorld);

        // Проверяем все 27 чанков (3x3x3) вокруг чанка бура
        for (int dx = -1; dx <= 1; dx++)
        {
            for (int dy = -1; dy <= 1; dy++)
            {
                for (int dz = -1; dz <= 1; dz++)
                {
                    GridPos nChunk = { baseChunk.x + dx, baseChunk.y + dy, baseChunk.z + dz };
                    int shardIdx = GetShardIndexForChunk(nChunk);
                    if (shardIdx < 0 || shardIdx >= NUM_SHARDS) continue;

                    const auto chunkIt = shards[shardIdx].chunks.find(nChunk);
                    if (chunkIt == shards[shardIdx].chunks.end()) continue;

                    const auto& mList = chunkIt->second.meteors;
                    for (int i = 0; i < (int)mList.size(); i++)
                    {
                        if (mList[i].hp == 0 || mList[i].radius == 0) continue;
                        Vector3 mPosWorld = mList[i].spawn_grid.toWorld();
                        Vector3 mPosLocal = Vector3RotateByQuaternion(Vector3Subtract(mPosWorld, g.origin), invRot);
                        float r = (float)mList[i].radius * (float)radius_m;
                        if (CheckCollisionBoxSphere(localBeamBox, mPosLocal, r))
                        {
                            hitMeteors.push_back({ nChunk, i, Vector3DistanceSqr(drillCenterWorld, mPosWorld) });
                        }
                    }
                }
            }
        }

        // Проверка рудных жил планеты
        if (hitMeteors.empty() && g.on_planet)
        {
            int pIdx = -1;
            for (size_t p = 0; p < world_planets.size(); p++)
            {
                if (world_planets[p].id == g.planet_id) { pIdx = (int)p; break; }
            }

            if (pIdx >= 0)
            {
                const PlanetData& pd = world_planets[pIdx];
                thread_local std::vector<TargetPlanetOre> hitOres;
                hitOres.clear();

                for (size_t o = 0; o < pd.spawned_ores.size(); o++)
                {
                    const PlanetOreNode& node = pd.spawned_ores[o];
                    if (node.hp == 0) continue;

                    Vector3 oPosLocal = Vector3RotateByQuaternion(Vector3Subtract(node.world_pos, g.origin), invRot);
                    if (CheckCollisionBoxSphere(localBeamBox, oPosLocal, node.radius))
                    {
                        hitOres.push_back({ o, Vector3DistanceSqr(drillCenterWorld, node.world_pos) });
                    }
                }

                if (!hitOres.empty())
                {
                    if (!info.pierce_all)
                    {
                        std::sort(hitOres.begin(), hitOres.end(), [](const TargetPlanetOre& a, const TargetPlanetOre& b) {
                            return a.distSq < b.distSq;
                        });
                        hitOres.resize(1);
                    }
                    else
                    {
                        d.current_reach = (float)info.reach_blocks;
                    }

                    d.is_mining = true;
                    if (info.work_sound_path != "none" && !info.work_sound_path.empty())
                    {
                        QueueGridSoundEmitter(workerId, info.work_sound_path, drillCenterWorld);
                    }
                    d.timer += dt;
                    if (d.timer >= info.tick_interval)
                    {
                        d.timer -= info.tick_interval;
                        for (size_t k = 0; k < hitOres.size(); k++)
                        {
                            DrillMiningEvent ev;
                            ev.is_planet_ore = true;
                            ev.grid_id = g.id;
                            ev.drill_anchor = pair.first;
                            ev.planet_id = g.planet_id;
                            ev.ore_idx = hitOres[k].idx;
                            ev.dmg = (info.dmg > 0) ? info.dmg : 1;
                            ev.random_roll = WorkerRand1to100(rngState);
                            evBuf.push_back(ev);
                        }
                    }
                    continue;
                }
            }
        }

        if (!info.pierce_all)
        {
            if (hitMeteors.empty())
            {
                d.is_mining = false;
                if (d.current_reach < (float)info.reach_blocks)
                {
                    d.current_reach += dt * 2.5f;
                    if (d.current_reach > (float)info.reach_blocks) d.current_reach = (float)info.reach_blocks;
                }
                continue;
            }
            else
            {
                std::sort(hitMeteors.begin(), hitMeteors.end(), [](const TargetMet& a, const TargetMet& b) {
                    return a.distSq < b.distSq;
                });
                hitMeteors.resize(1);
            }
        }
        else
        {
            d.current_reach = (float)info.reach_blocks;
            if (hitMeteors.empty())
            {
                d.is_mining = false;
                continue;
            }
        }

        d.is_mining = true;
        if (info.work_sound_path != "none" && !info.work_sound_path.empty())
        {
            QueueGridSoundEmitter(workerId, info.work_sound_path, drillCenterWorld);
        }
        d.timer += dt;
        if (d.timer < info.tick_interval) continue;
        d.timer -= info.tick_interval;

        for (int k = (int)hitMeteors.size() - 1; k >= 0; k--)
        {
            GridPos cCoord = hitMeteors[k].chunkCoord;
            int shardIdx = GetShardIndexForChunk(cCoord);
            if (shardIdx < 0 || shardIdx >= NUM_SHARDS) continue;

            const auto chunkIt = shards[shardIdx].chunks.find(cCoord);
            if (chunkIt == shards[shardIdx].chunks.end()) continue;

            int idx = hitMeteors[k].idx;
            if (idx < 0 || idx >= (int)chunkIt->second.meteors.size()) continue;

            const meteor& met = chunkIt->second.meteors[idx];
            if (!can_fit_meteor_drops(d, info, met)) continue;

            DrillMiningEvent ev;
            ev.is_planet_ore = false;
            ev.grid_id = g.id;
            ev.drill_anchor = pair.first;
            ev.meteor_grid_pos = met.spawn_grid;
            ev.dmg = info.dmg;
            evBuf.push_back(ev);
        }
    }
}

void FlushDrillMiningEvents()
{
    g_drillMiningEvents.ForEachCollected([](const DrillMiningEvent& ev) {
        auto gIt = world_grids.find(ev.grid_id);
        if (gIt == world_grids.end()) return;
        auto dIt = gIt->second.drills.find(ev.drill_anchor);
        if (dIt == gIt->second.drills.end()) return;

        drill_node& d = dIt->second;
        if (d.type_id >= drill_types.size()) return;
        const drill_const_data& info = drill_types[d.type_id];

        if (ev.is_planet_ore)
        {
            for (size_t p = 0; p < world_planets.size(); p++)
            {
                if (world_planets[p].id != ev.planet_id) continue;
                PlanetData& pd = world_planets[p];
                if (ev.ore_idx >= pd.spawned_ores.size()) break;

                PlanetOreNode& node = pd.spawned_ores[ev.ore_idx];
                if (node.hp == 0) break;

                const PlanetOreType* oreInfo = GetPlanetOreTypeById(node.ore_type_id);
                if (!oreInfo || oreInfo->drops.empty()) break;
unsigned actualHits = (node.hp >= ev.dmg) ? ev.dmg : node.hp;
node.hp -= actualHits;
for (size_t dr = 0; dr < oreInfo->drops.size(); dr++)
{
const PlanetOreDrop& rule = oreInfo->drops[dr];
if (rule.item_id != 0 && ev.random_roll >= rule.min_chance && ev.random_roll <= rule.max_chance)
{
unsigned totalDrop = (unsigned)rule.count * actualHits;
while (totalDrop > 0)
{
uint8_t chunk = (totalDrop > 255) ? 255 : (uint8_t)totalDrop;
store_mined_slot(d, info, slot(rule.item_id, chunk));
totalDrop -= chunk;
}
}
}
if (node.hp == 0)
{
pd.removed_ores.insert(node.node_id);
}
break;
}
}
else
{
out_3slot mined;
bool destroyed = false;
if (DamageOrDestroyMeteor(ev.meteor_grid_pos, ev.dmg, &mined, &destroyed))
{
store_mined_slot(d, info, mined.i1);
store_mined_slot(d, info, mined.i2);
store_mined_slot(d, info, mined.i3);
}
}
});
g_drillMiningEvents.ClearAllKeepCapacity();
}
void tick_all_drills()
{
float dt = GetFrameTime();
for (auto& gPair : world_grids)
{
SimulateSingleGridDrills(gPair.second, dt, SIZE_MAX);
}
FlushDrillMiningEvents();
}
bool raycast_drill(const Camera3D& cam, float maxDist, GridTarget& outTarget, float& outDist)
{
bool found = false;
float closest = maxDist;
for (const auto& gPair : world_grids)
{
const BuildGrid& g = gPair.second;
Ray localRay = MakeLocalRay(cam, g);
for (const auto& pair : g.drills)
{
const drill_node& d = pair.second;
if (d.type_id >= drill_types.size()) continue;
BlockSize sz = drill_types[d.type_id].get_size();
if ((d.dir % 6) == 4 || (d.dir % 6) == 5) std::swap(sz.x, sz.z);
Vector3 anchorLocal = pair.first.toWorld();
BoundingBox box = {
{ anchorLocal.x - 5.0f, anchorLocal.y - 5.0f, anchorLocal.z - 5.0f },
{ anchorLocal.x - 5.0f + sz.x * 10.0f, anchorLocal.y - 5.0f + sz.y * 10.0f, anchorLocal.z - 5.0f + sz.z * 10.0f }
};
RayCollision hit = GetRayCollisionBox(localRay, box);
if (hit.hit && hit.distance <= closest)
{
if (Vector3DotProduct(localRay.direction, Vector3Subtract(hit.point, localRay.position)) > 0.0f)
{
closest = hit.distance;
outTarget = { g.id, pair.first };
outDist = hit.distance;
found = true;
}
}
}
}
return found;
}
void dismantle_drill(GridTarget target, inventori& inv, Vector3 dropPos)
{
    auto gIt = world_grids.find(target.grid_id);
    if (gIt == world_grids.end()) return;
    BuildGrid& g = gIt->second;

    auto it = g.drills.find(target.pos);
    if (it == g.drills.end()) return;
    drill_node& d = it->second;

    BlockSize sz = { 1, 1, 1 };
    if (d.type_id < drill_types.size())
    {
        const drill_const_data& info = drill_types[d.type_id];
        sz = info.get_size();
        if ((d.dir % 6) == 4 || (d.dir % 6) == 5) std::swap(sz.x, sz.z);

        // 1. Возврат самого бура в хотбар (или рюкзак / дроп)
        if (info.target_id > 0)
        {
            slot rem = inv.add_prefer_hotbar(slot(info.target_id, 1));
            if (rem.id != 0 && rem.predmet > 0) SpawnItemDrop(dropPos, rem);
        }

        // 2. Возврат ресурсов из буфера в общий инвентарь
        for (int s = 0; s < info.slot_count; s++)
        {
            while (d.storage[s].id != 0 && d.storage[s].count > 0)
            {
                uint8_t chunk = (d.storage[s].count > 100) ? 100 : (uint8_t)d.storage[s].count;
                slot rem = inv.add(slot(d.storage[s].id, chunk));
                uint8_t added = chunk - (uint8_t)rem.predmet;
                if (added > 0) d.storage[s].count -= added;
                if (rem.predmet > 0)
                {
                    while (d.storage[s].count > 0)
                    {
                        uint8_t dropChunk = (d.storage[s].count > 255) ? 255 : (uint8_t)d.storage[s].count;
                        SpawnItemDrop(dropPos, slot(d.storage[s].id, dropChunk));
                        d.storage[s].count -= dropChunk;
                    }
                    break;
                }
            }
        }

        // 3. Отключение от энергосети
        if (d.net_id != 0 && info.power_usage != 0)
        {
            update_network_power_delta(g, d.net_id, -info.power_usage);
        }
    }

    // 4. Закрытие GUI, удаление и сброс стыковки соседних конвейеров
    if (has_opened_drill && opened_drill_target == target) has_opened_drill = false;
    g.drills.erase(it);

    for (auto& cPair : g.conveyors)
    {
        GridPos off = cPair.second.get_next_offset();
        GridPos nextPos = { cPair.first.x + off.x, cPair.first.y + off.y, cPair.first.z + off.z };
        if (nextPos.x >= target.pos.x && nextPos.x < target.pos.x + sz.x &&
            nextPos.y >= target.pos.y && nextPos.y < target.pos.y + sz.y &&
            nextPos.z >= target.pos.z && nextPos.z < target.pos.z + sz.z)
        {
            cPair.second.connected = 0;
        }
    }
}
void draw_drill_preview(const drill_const_data& info, Vector3 aimWorldPos, uint8_t dir)
{
uint32_t snapGridId = 0;
GridPos anchor;
if (!find_snap_grid(aimWorldPos, 100.0f, snapGridId, anchor))
{
BlockSize sz = info.get_size();
DrawCubeWires(aimWorldPos, sz.x * 10.0f, sz.y * 10.0f, sz.z * 10.0f, RED);
return;
}
const BuildGrid& g = world_grids[snapGridId];
bool canPlace = can_place_drill_on_grid(g, info, anchor, dir);
Color bodyCol = canPlace ? GREEN : RED;
Color beamCol = canPlace ? SKYBLUE : ORANGE;
int bMinX, bMaxX, bMinY, bMaxY, bMinZ, bMaxZ;
int hMinX, hMaxX, hMinY, hMaxY, hMinZ, hMaxZ;
get_drill_grid_boxes(info, anchor, dir, info.reach_blocks,
bMinX, bMaxX, bMinY, bMaxY, bMinZ, bMaxZ,
hMinX, hMaxX, hMinY, hMaxY, hMinZ, hMaxZ);
Vector3 axis; float angle;
QuaternionToAxisAngle(g.rotation, &axis, &angle);
Vector3 bLocalCenter = { (bMinX + bMaxX) * 5.0f, (bMinY + bMaxY) * 5.0f, (bMinZ + bMaxZ) * 5.0f };
Vector3 bWorldCenter = Vector3Add(g.origin, Vector3RotateByQuaternion(bLocalCenter, g.rotation));
Vector3 bSize = { (bMaxX - bMinX + 1) * 10.0f, (bMaxY - bMinY + 1) * 10.0f, (bMaxZ - bMinZ + 1) * 10.0f };
rlPushMatrix();
rlTranslatef(bWorldCenter.x, bWorldCenter.y, bWorldCenter.z);
rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
DrawCubeWires({ 0, 0, 0 }, bSize.x, bSize.y, bSize.z, bodyCol);
rlPopMatrix();
Vector3 hLocalCenter = { (hMinX + hMaxX) * 5.0f, (hMinY + hMaxY) * 5.0f, (hMinZ + hMaxZ) * 5.0f };
Vector3 hWorldCenter = Vector3Add(g.origin, Vector3RotateByQuaternion(hLocalCenter, g.rotation));
Vector3 hSize = { (hMaxX - hMinX + 1) * 10.0f, (hMaxY - hMinY + 1) * 10.0f, (hMaxZ - hMinZ + 1) * 10.0f };
rlPushMatrix();
rlTranslatef(hWorldCenter.x, hWorldCenter.y, hWorldCenter.z);
rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
DrawCubeWires({ 0, 0, 0 }, hSize.x, hSize.y, hSize.z, beamCol);
rlPopMatrix();
}
void draw_drill_hud_tooltip(const Camera3D& cam)
{
GridTarget target;
float dist = 0.0f;
if (!raycast_drill(cam, 60.0f, target, dist)) return;
auto gIt = world_grids.find(target.grid_id);
if (gIt == world_grids.end()) return;
const BuildGrid& g = gIt->second;
auto it = g.drills.find(target.pos);
if (it == g.drills.end()) return;
const drill_node& d = it->second;
if (d.type_id >= drill_types.size()) return;
const drill_const_data& info = drill_types[d.type_id];
BlockSize sz = info.get_size();
if ((d.dir % 6) == 4 || (d.dir % 6) == 5) std::swap(sz.x, sz.z);
Vector3 localCenter = {
(target.pos.x + (sz.x - 1) * 0.5f) * 10.0f,
(target.pos.y + (sz.y - 1) * 0.5f) * 10.0f,
(target.pos.z + (sz.z - 1) * 0.5f) * 10.0f
};
Vector3 centerWorld = Vector3Add(g.origin, Vector3RotateByQuaternion(localCenter, g.rotation));
Vector3 camDir = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
if (Vector3DotProduct(camDir, Vector3Subtract(centerWorld, cam.position)) <= 0.0f) return;
Vector2 startPos = GetWorldToScreen(centerWorld, cam);
Vector2 kneePos = { startPos.x + 45.0f, startPos.y - 45.0f };
Vector2 endPos = { kneePos.x + 210.0f, kneePos.y };
Color lineCol = d.is_mining ? GREEN : SKYBLUE;
DrawCircleV(startPos, 4.0f, GOLD);
DrawLineEx(startPos, kneePos, 2.0f, lineCol);
DrawLineEx(kneePos, endPos, 2.0f, lineCol);
static const std::array<const char*, 6> dirNames = { "+X", "-X", "+Y", "-Y", "+Z", "-Z" };
const char* dirStr = (d.dir < 6) ? dirNames[d.dir] : "?";
DrawTextRu(TextFormat("DRILL [%s] | %s | [E] Open [X] Del", dirStr, d.is_mining ? "MINING" : "IDLE"), (int)kneePos.x + 6, (int)kneePos.y - 22, 14, WHITE);
std::string bufStr = "Storage:";
for (int s = 0; s < info.slot_count; s++)
{
if (d.storage[s].id != 0 && d.storage[s].count > 0)
bufStr += TextFormat(" #%u(%u)", d.storage[s].id, (unsigned)d.storage[s].count);
}
if (bufStr == "Storage:") bufStr += " Empty";
DrawTextRu(bufStr.c_str(), (int)kneePos.x + 6, (int)kneePos.y + 6, 13, LIGHTGRAY);
}
void draw_drill_gui(inventori& inv)
{
if (!has_opened_drill) return;
auto gIt = world_grids.find(opened_drill_target.grid_id);
if (gIt == world_grids.end()) { has_opened_drill = false; return; }
BuildGrid& g = gIt->second;
auto it = g.drills.find(opened_drill_target.pos);
if (it == g.drills.end()) { has_opened_drill = false; return; }
drill_node& d = it->second;
if (d.type_id >= drill_types.size()) return;
const drill_const_data& info = drill_types[d.type_id];
const int slotSize = 64;
const int pad = 12;
int invGridW = 8 * (60 + 10);
int invCenterStartX = (GetScreenWidth() - invGridW) / 2;
int panelW = std::max(260, (int)info.slot_count * (slotSize + pad) + 30);
int panelH = 160;
int panelX = invCenterStartX + invGridW + 25;
int panelY = GetScreenHeight() / 3;
DrawUiPanelBg(ui_textures.panel_drill, { (float)panelX, (float)panelY, (float)panelW, (float)panelH }, WHITE, Fade(BLACK, 0.88f), SKYBLUE);
DrawTextRu("DRILL STORAGE (Click / Shift+RMB Take All)", panelX + 12, panelY + 12, 14, GOLD);
Vector2 mouse = GetMousePosition();
bool isShiftHeld = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
int totalSlotsW = info.slot_count * slotSize + (info.slot_count - 1) * pad;
int startX = panelX + (panelW - totalSlotsW) / 2;
int startY = panelY + 55;
for (int s = 0; s < info.slot_count; s++)
{
int sx = startX + s * (slotSize + pad);
int sy = startY;
Rectangle r = { (float)sx, (float)sy, (float)slotSize, (float)slotSize };
bool hover = CheckCollisionPointRec(mouse, r);
DrawUiPanelBg(ui_textures.slot_machine, r, hover ? GOLD : WHITE, Fade(DARKGRAY, hover ? 0.7f : 0.45f), hover ? GOLD : ORANGE);
if (d.storage[s].id != 0 && d.storage[s].count > 0)
{
unsigned id = d.storage[s].id;
if (id < item_textures.size() && item_textures[id].id != 0)
{
Texture2D tex = item_textures[id];
Rectangle src = { 0.0f, 0.0f, (float)tex.width, (float)tex.height };
Rectangle dst = { (float)sx + 4, (float)sy + 4, (float)slotSize - 8, (float)slotSize - 8 };
DrawTexturePro(tex, src, dst, { 0.0f, 0.0f }, 0.0f, WHITE);
}
else
{
DrawTextRu(TextFormat("#%u", id), sx + 12, sy + 20, 18, WHITE);
}
DrawTextRu(TextFormat("x%u", (unsigned)d.storage[s].count), sx + 5, sy + slotSize - 18, 15, WHITE);
if (hover && (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || (isShiftHeld && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))))
{
uint8_t toMove = (d.storage[s].count > 100) ? 100 : (uint8_t)d.storage[s].count;
slot rem = inv.add(slot(d.storage[s].id, toMove));
uint8_t actuallyAdded = toMove - (uint8_t)rem.predmet;
d.storage[s].count -= actuallyAdded;
if (d.storage[s].count == 0) d.storage[s].id = 0;
}
}
}
}
void draw_all_drills(const Camera3D* cam)
{
    for (const auto& gPair : world_grids)
    {
        const BuildGrid& g = gPair.second;
        Vector3 gridAxis; float gridAngle;
        QuaternionToAxisAngle(g.rotation, &gridAxis, &gridAngle);

        for (const auto& pair : g.drills)
        {
            const drill_node& d = pair.second;
            if (d.type_id >= drill_types.size()) continue;
            const drill_const_data& info = drill_types[d.type_id];

            int bMinX, bMaxX, bMinY, bMaxY, bMinZ, bMaxZ;
            int hMinX, hMaxX, hMinY, hMaxY, hMinZ, hMaxZ;
            int curBlocks = info.pierce_all ? info.reach_blocks : (int)std::ceil(d.current_reach);
            curBlocks = std::max(1, curBlocks);

            get_drill_grid_boxes(info, pair.first, d.dir, curBlocks,
                                 bMinX, bMaxX, bMinY, bMaxY, bMinZ, bMaxZ,
                                 hMinX, hMaxX, hMinY, hMaxY, hMinZ, hMaxZ);

            Vector3 bLocalCenter = { (bMinX + bMaxX) * 5.0f, (bMinY + bMaxY) * 5.0f, (bMinZ + bMaxZ) * 5.0f };
            Vector3 bWorldCenter = Vector3Add(g.origin, Vector3RotateByQuaternion(bLocalCenter, g.rotation));
            Vector3 bSize = { (bMaxX - bMinX + 1) * 10.0f, (bMaxY - bMinY + 1) * 10.0f, (bMaxZ - bMinZ + 1) * 10.0f };
            float bodyRadius = std::sqrt(bSize.x * bSize.x + bSize.y * bSize.y + bSize.z * bSize.z) * 0.5f;

            Quaternion qLocalRot = QuaternionIdentity();
            switch (d.dir % 6)
            {
                case 0: qLocalRot = QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, 0.0f); break;
                case 1: qLocalRot = QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, 180.0f * DEG2RAD); break;
                case 2: qLocalRot = QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, 90.0f * DEG2RAD); break;
                case 3: qLocalRot = QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, -90.0f * DEG2RAD); break;
                case 4: qLocalRot = QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, -90.0f * DEG2RAD); break;
                case 5: qLocalRot = QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, 90.0f * DEG2RAD); break;
            }
            Quaternion qFinalRot = QuaternionMultiply(g.rotation, qLocalRot);
            Vector3 rotAxis = { 0.0f, 1.0f, 0.0f };
            float rotAng = 0.0f;
            QuaternionToAxisAngle(qFinalRot, &rotAxis, &rotAng);

            bool hasBodyModel = (info.body_model != nullptr && info.body_model->meshCount > 0 && info.body_model->meshes != nullptr);
            // 1. Корпус бура через GPU-батчер инстансинга


            if (hasBodyModel)
            {
                Matrix matRot = QuaternionToMatrix(qFinalRot);
                Matrix matPos = MatrixTranslate(bWorldCenter.x, bWorldCenter.y, bWorldCenter.z);
                Matrix transform = MatrixMultiply(matRot, matPos);
                if (cam != nullptr)
                {
                    g_instancedBatcher.Submit(info.body_model, transform, bWorldCenter, bodyRadius, *cam);
                }
                else
                {
                    g_instancedBatcher.SubmitPreCulled(info.body_model, transform);
                }
            }
            else if (cam == nullptr || IsSphereInFrustum(*cam, bWorldCenter, bodyRadius))
            {
                rlPushMatrix();
                rlTranslatef(bWorldCenter.x, bWorldCenter.y, bWorldCenter.z);
                rlRotatef(gridAngle * RAD2DEG, gridAxis.x, gridAxis.y, gridAxis.z);
                DrawCube({ 0, 0, 0 }, bSize.x - 0.4f, bSize.y - 0.4f, bSize.z - 0.4f, DARKGRAY);
                DrawCubeWires({ 0, 0, 0 }, bSize.x, bSize.y, bSize.z, d.is_mining ? GREEN : SKYBLUE);
                rlPopMatrix();
            }

            // 2. Буровая штанга / луч (отдельным проходом)
            Vector3 hLocalCenter = { (hMinX + hMaxX) * 5.0f, (hMinY + hMaxY) * 5.0f, (hMinZ + hMaxZ) * 5.0f };
            Vector3 hWorldCenter = Vector3Add(g.origin, Vector3RotateByQuaternion(hLocalCenter, g.rotation));
            Vector3 hSize = { (hMaxX - hMinX + 1) * 10.0f, (hMaxY - hMinY + 1) * 10.0f, (hMaxZ - hMinZ + 1) * 10.0f };
            float beamRadius = std::sqrt(hSize.x * hSize.x + hSize.y * hSize.y + hSize.z * hSize.z) * 0.5f;
            if (cam != nullptr && !IsSphereInFrustum(*cam, hWorldCenter, beamRadius)) continue;

            bool hasHeadModel = (info.head_model != nullptr && info.head_model->meshCount > 0 && info.head_model->meshes != nullptr);
            if (hasHeadModel)
            {
                DrawModelEx(*info.head_model, hWorldCenter, rotAxis, rotAng * RAD2DEG, { 1.0f, 1.0f, 1.0f }, WHITE);
            }
            else
            {
                Color beamCol = d.is_mining ? Fade(ORANGE, 0.45f) : Fade(SKYBLUE, 0.25f);
                rlPushMatrix();
                rlTranslatef(hWorldCenter.x, hWorldCenter.y, hWorldCenter.z);
                rlRotatef(gridAngle * RAD2DEG, gridAxis.x, gridAxis.y, gridAxis.z);
                DrawCube({ 0, 0, 0 }, hSize.x * 0.6f, hSize.y * 0.6f, hSize.z * 0.6f, beamCol);
                DrawCubeWires({ 0, 0, 0 }, hSize.x, hSize.y, hSize.z, d.is_mining ? GOLD : SKYBLUE);
                rlPopMatrix();
            }
        }
    }
}


static uint8_t RotateDrillDirCW(uint8_t d, uint8_t rot)
{
    uint8_t dir = d % 6;
    if (dir == 2 || dir == 3) return dir;
    static const uint8_t ring[4] = { 0, 4, 1, 5 }; // +X -> +Z -> -X -> -Z
    int idx = 0;
    for (int i = 0; i < 4; i++) { if (ring[i] == dir) { idx = i; break; } }
    return ring[(idx + (rot & 0x03)) & 0x03];
}

void collect_drills_for_blueprint(const BuildGrid& g, GridPos boxMin, GridPos boxMax, std::vector<BlueprintItemEntry>& outEntries)
{
    for (const auto& pair : g.drills)
    {
        const GridPos& anchor = pair.first;
        const drill_node& d = pair.second;
        if (d.type_id >= drill_types.size()) continue;

        const drill_const_data& info = drill_types[d.type_id];
        BlockSize sz = info.get_size();
        if ((d.dir % 6) == 4 || (d.dir % 6) == 5) std::swap(sz.x, sz.z);

        bool overlaps = !(anchor.x + sz.x - 1 < boxMin.x || anchor.x > boxMax.x ||
                          anchor.y + sz.y - 1 < boxMin.y || anchor.y > boxMax.y ||
                          anchor.z + sz.z - 1 < boxMin.z || anchor.z > boxMax.z);
        if (!overlaps) continue;

        BlueprintItemEntry entry;
        entry.kind = BlueprintEntityKind::DRILL;
        entry.rel_pos = anchor; // Сырая координата сетки; ядро чертежей само вычтет minCell
        entry.size = sz;
        entry.type_id = d.type_id;
        entry.item_id = info.target_id;
        entry.dir = d.dir % 6;
        entry.roll = 0;
        entry.requires_foundation = true;
        outEntries.push_back(entry);
    }
}

bool validate_drill_blueprint(const BuildGrid& g, const BlueprintItemEntry& entry, GridPos pasteOrigin, uint8_t blueprintRotation, GridPos targetPos)
{
    (void)pasteOrigin;
    const drill_const_data* infoPtr = nullptr;
    if (entry.type_id < drill_types.size() && (entry.item_id == 0 || drill_types[entry.type_id].target_id == entry.item_id))
    {
        infoPtr = &drill_types[entry.type_id];
    }
    else
    {
        for (size_t i = 0; i < drill_types.size(); i++)
        {
            if (drill_types[i].target_id == entry.item_id)
            {
                infoPtr = &drill_types[i];
                break;
            }
        }
    }
    if (!infoPtr) return false;

    uint8_t rotDir = RotateDrillDirCW(entry.dir, blueprintRotation);
    int bMinX, bMaxX, bMinY, bMaxY, bMinZ, bMaxZ;
    int hMinX, hMaxX, hMinY, hMaxY, hMinZ, hMaxZ;
    get_drill_grid_boxes(*infoPtr, targetPos, rotDir, infoPtr->reach_blocks,
                         bMinX, bMaxX, bMinY, bMaxY, bMinZ, bMaxZ,
                         hMinX, hMaxX, hMinY, hMaxY, hMinZ, hMaxZ);

    GridPos beamAnchor = { hMinX, hMinY, hMinZ };
    BlockSize beamSz = { hMaxX - hMinX + 1, hMaxY - hMinY + 1, hMaxZ - hMinZ + 1 };
    if (beamSz.x > 0 && beamSz.y > 0 && beamSz.z > 0)
    {
        if (!g.is_box_free(beamAnchor, beamSz)) return false;
    }
    return true;
}

void place_drill_from_blueprint(BuildGrid& g, const BlueprintItemEntry& entry, GridPos pasteOrigin, uint8_t blueprintRotation, GridPos targetPos)
{
    (void)pasteOrigin;
    int foundType = -1;
    if (entry.type_id < drill_types.size() && (entry.item_id == 0 || drill_types[entry.type_id].target_id == entry.item_id))
    {
        foundType = (int)entry.type_id;
    }
    else
    {
        for (int i = 0; i < (int)drill_types.size(); i++)
        {
            if (drill_types[i].target_id == entry.item_id)
            {
                foundType = i;
                break;
            }
        }
    }
    if (foundType < 0) return;

    uint8_t dir = RotateDrillDirCW(entry.dir, blueprintRotation);

    drill_node node;
    node.type_id = (uint32_t)foundType;
    node.dir = dir;
    node.timer = 0.0f;
    node.current_reach = drill_types[foundType].pierce_all ? (float)drill_types[foundType].reach_blocks : 0.0f;
    node.is_mining = false;

    BlockSize placedSz = drill_types[foundType].get_size();
    if (node.dir == 4 || node.dir == 5) std::swap(placedSz.x, placedSz.z);
    attach_building_to_power(g, targetPos, placedSz, drill_types[foundType].power_usage, true, node.net_id, node.has_power);

    g.drills.emplace(targetPos, node);
    ping_unconnected_conveyors(g);
}
