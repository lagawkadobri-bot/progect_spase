#include "mobs.hpp"
#include "buildings.hpp"
#include "planets.hpp"
#include "player.hpp"
#include "settings.hpp"
#include "turrets.hpp"
#include "world_env.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <sstream>
#include <thread>

MobManager mob_manager;

namespace
{
    constexpr float MOB_SPATIAL_CELL_SIZE = 40.0f;

    inline GridPos WorldToMobSpatialCell(Vector3 pos)
    {
        return {
            (int)std::floor(pos.x / MOB_SPATIAL_CELL_SIZE),
            (int)std::floor(pos.y / MOB_SPATIAL_CELL_SIZE),
            (int)std::floor(pos.z / MOB_SPATIAL_CELL_SIZE)
        };
    }

    std::mt19937& GetRng()
    {
        thread_local std::mt19937 rng(133742u ^ (uint32_t)std::hash<std::thread::id>{}(std::this_thread::get_id()));
        return rng;
    }

    int RandInt(int a, int b)
    {
        if (a > b) std::swap(a, b);
        std::uniform_int_distribution<int> dist(a, b);
        return dist(GetRng());
    }

    float RandFloat(float a, float b)
    {
        if (a > b) std::swap(a, b);
        std::uniform_real_distribution<float> dist(a, b);
        return dist(GetRng());
    }

    std::string Trim(const std::string& s)
    {
        size_t start = s.find_first_not_of(" \t\r\n");
        if (start == std::string::npos) return "";
        size_t end = s.find_last_not_of(" \t\r\n");
        return s.substr(start, end - start + 1);
    }

    // Парсер диапазона чисел формата "15" или "10-20" или "-18--12"
    bool ParseIntRangeToken(const std::string& token, MobIntRange& outRange)
    {
        std::string t = Trim(token);
        if (t.empty()) return false;

        size_t dash = t.find('-', 1);
        if (dash == std::string::npos)
        {
            int val = std::atoi(t.c_str());
            outRange.min_val = val;
            outRange.max_val = val;
            return true;
        }

        std::string left = t.substr(0, dash);
        std::string right = t.substr(dash + 1);
        outRange.min_val = std::atoi(left.c_str());
        outRange.max_val = std::atoi(right.c_str());
        if (outRange.min_val > outRange.max_val)
            std::swap(outRange.min_val, outRange.max_val);
        return true;
    }

    bool ParseFloatRangeToken(const std::string& token, MobFloatRange& outRange)
    {
        std::string t = Trim(token);
        if (t.empty()) return false;

        size_t dash = t.find('-', 1);
        if (dash == std::string::npos)
        {
            float val = (float)std::atof(t.c_str());
            outRange.min_val = val;
            outRange.max_val = val;
            return true;
        }

        std::string left = t.substr(0, dash);
        std::string right = t.substr(dash + 1);
        outRange.min_val = (float)std::atof(left.c_str());
        outRange.max_val = (float)std::atof(right.c_str());
        if (outRange.min_val > outRange.max_val)
            std::swap(outRange.min_val, outRange.max_val);
        return true;
    }

    // Парсер разброса A-B -> диапазон [-A, +B]
    bool ParseSpreadToken(const std::string& token, MobSpreadRange& outSpread)
    {
        std::string t = Trim(token);
        size_t dash = t.find('-');
        if (dash == std::string::npos)
        {
            float val = std::fabs((float)std::atof(t.c_str()));
            outSpread.neg_deg = val;
            outSpread.pos_deg = val;
            return true;
        }
        outSpread.neg_deg = std::fabs((float)std::atof(t.substr(0, dash).c_str()));
        outSpread.pos_deg = std::fabs((float)std::atof(t.substr(dash + 1).c_str()));
        return true;
    }

    // Парсер списков ID с настраиваемым лимитом (10 для фракций, 5 для биомов), остановка на "none"
    std::vector<int> ParseIdList(const std::string& valueStr, size_t maxCount = 10)
    {
        std::vector<int> result;
        std::istringstream iss(valueStr);
        std::string tok;
        while (iss >> tok && result.size() < maxCount)
        {
            if (tok == "none" || tok == "NONE")
                break;
            result.push_back(std::atoi(tok.c_str()));
        }
        return result;
    }

    // Вычисление точки и нормали поверхности планеты под/над worldPos
    bool SamplePlanetSurface(int planetIdx, Vector3 worldPos, Vector3& outSurfacePos, Vector3& outNormal)
    {
        if (planetIdx < 0 || planetIdx >= (int)world_planets.size())
            return false;

        const PlanetData& pl = world_planets[planetIdx];
        Vector3 radial = Vector3Subtract(worldPos, pl.center);
        float dist = Vector3Length(radial);
        if (dist < 0.001f)
            outNormal = { 0.0f, 1.0f, 0.0f };
        else
            outNormal = Vector3Scale(radial, 1.0f / dist);

        float dropDist = 0.0f;
        Vector3 probeHigh = Vector3Add(pl.center, Vector3Scale(outNormal, pl.sea_level_radius + pl.layer_height * 16.0f));
        if (GetPlanetSurfaceDistanceBelow(planetIdx, probeHigh, pl.layer_height * 40.0f, dropDist))
        {
            outSurfacePos = Vector3Subtract(probeHigh, Vector3Scale(outNormal, dropDist));
            return true;
        }

        outSurfacePos = Vector3Add(pl.center, Vector3Scale(outNormal, pl.sea_level_radius));
        return true;
    }

    bool IsPointInsideAnyPlanet(Vector3 worldPos, float extraMargin = 0.0f)
    {
        for (const auto& pl : world_planets)
        {
            float dist = Vector3Distance(worldPos, pl.center);
            if (dist <= pl.sea_level_radius + extraMargin)
                return true;
        }
        return false;
    }

    // Матрица поворота из ортонормированного базиса (+X вперёд, +Y вверх, +Z вправо)
    Quaternion BasisToQuaternion(Vector3 forward, Vector3 up)
    {
        Vector3 f = Vector3Normalize(forward);
        if (Vector3LengthSqr(f) < 0.0001f) f = { 1.0f, 0.0f, 0.0f };

        Vector3 u = Vector3Normalize(up);
        if (Vector3LengthSqr(u) < 0.0001f) u = { 0.0f, 1.0f, 0.0f };

        Vector3 r = Vector3CrossProduct(f, u);
        if (Vector3LengthSqr(r) < 0.0001f)
        {
            Vector3 alt = (std::fabs(f.y) < 0.9f) ? Vector3{ 0.0f, 1.0f, 0.0f } : Vector3{ 0.0f, 0.0f, 1.0f };
            r = Vector3CrossProduct(f, alt);
        }
        r = Vector3Normalize(r);
        u = Vector3Normalize(Vector3CrossProduct(r, f));

        Matrix m = {
            f.x, u.x, r.x, 0.0f,
            f.y, u.y, r.y, 0.0f,
            f.z, u.z, r.z, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f
        };
        return QuaternionFromMatrix(m);
    }

    bool ContainsId(const std::vector<int>& list, int id)
    {
        return std::find(list.begin(), list.end(), id) != list.end();
    }

    // Проверка пересечения сферы (center, radius) с метеоритами в чанке и постройками базы.
    // Возвращает true при наличии препятствия и заполняет вектор выталкивания pushOut.
    bool CheckWorldObstacleSphere(Vector3 center, float radius, Vector3& outPushDir, float& outPenetration)
    {
        bool hit = false;
        Vector3 totalPush = { 0.0f, 0.0f, 0.0f };
        float maxPen = 0.0f;

        // 1. Проверка метеоритов в текущем чанке
        GridPos ch = WorldToChunkCoord(center);
        int sIdx = GetShardIndexForChunk(ch);
        if (sIdx >= 0 && sIdx < NUM_SHARDS)
        {
            auto cIt = shards[sIdx].chunks.find(ch);
            if (cIt != shards[sIdx].chunks.end())
            {
                for (const auto& m : cIt->second.meteors)
                {
                    if (m.hp == 0 || m.radius == 0) continue;
                    Vector3 mPos = m.spawn_grid.toWorld();
                    float mRad = (float)m.radius;
                    float sumR = radius + mRad;
                    float distSq = Vector3DistanceSqr(center, mPos);
                    if (distSq < sumR * sumR)
                    {
                        float dist = std::sqrt(distSq);
                        Vector3 n = (dist > 0.001f) ? Vector3Scale(Vector3Subtract(center, mPos), 1.0f / dist) : Vector3{ 0.0f, 1.0f, 0.0f };
                        float pen = sumR - dist;
                        totalPush = Vector3Add(totalPush, Vector3Scale(n, pen));
                        maxPen = std::max(maxPen, pen);
                        hit = true;
                    }
                }
            }
        }

        // 2. Проверка построек базы через кэшированный AABB (bounds_min/bounds_max) и O(1) is_cell_solid_cached
        const float maxQueryDist = radius + 15.0f;
        const float maxQueryDistSq = maxQueryDist * maxQueryDist;

        for (const auto& gPair : world_grids)
        {
            const BuildGrid& g = gPair.second;
            if (g.is_empty()) continue;

            // Переводим сферу проверки в локальное пространство грида и отсекаем по кэшированному AABB базы (в метрах)
            Quaternion invRot = QuaternionInvert(g.rotation);
            Vector3 localCenter = Vector3RotateByQuaternion(Vector3Subtract(center, g.origin), invRot);

            GridPos bMin, bMax;
            g.get_local_bounds(bMin, bMax);

            const float minX = bMin.x * 10.0f - 5.0f - maxQueryDist;
            const float maxX = bMax.x * 10.0f + 5.0f + maxQueryDist;
            const float minY = bMin.y * 10.0f - 5.0f - maxQueryDist;
            const float maxY = bMax.y * 10.0f + 5.0f + maxQueryDist;
            const float minZ = bMin.z * 10.0f - 5.0f - maxQueryDist;
            const float maxZ = bMax.z * 10.0f + 5.0f + maxQueryDist;

            if (localCenter.x < minX || localCenter.x > maxX ||
                localCenter.y < minY || localCenter.y > maxY ||
                localCenter.z < minZ || localCenter.z > maxZ)
            {
                continue;
            }

            int minGx = (int)std::floor((localCenter.x - maxQueryDist) / 10.0f);
            int maxGx = (int)std::ceil((localCenter.x + maxQueryDist) / 10.0f);
            int minGy = (int)std::floor((localCenter.y - maxQueryDist) / 10.0f);
            int maxGy = (int)std::ceil((localCenter.y + maxQueryDist) / 10.0f);
            int minGz = (int)std::floor((localCenter.z - maxQueryDist) / 10.0f);
            int maxGz = (int)std::ceil((localCenter.z + maxQueryDist) / 10.0f);

            for (int gx = minGx; gx <= maxGx; ++gx)
            {
                for (int gy = minGy; gy <= maxGy; ++gy)
                {
                    for (int gz = minGz; gz <= maxGz; ++gz)
                    {
                        GridPos gp = { gx, gy, gz };
                        if (!g.is_cell_solid_cached(gp))
                            continue;

                        Vector3 wp = g.gridToWorld(gp);
                        float distSq = Vector3DistanceSqr(center, wp);
                        if (distSq > maxQueryDistSq)
                            continue;

                        float sumR = radius + 5.5f;
                        if (distSq < sumR * sumR)
                        {
                            float dist = std::sqrt(distSq);
                            Vector3 n = (dist > 0.001f) ? Vector3Scale(Vector3Subtract(center, wp), 1.0f / dist) : Vector3{ 0.0f, 1.0f, 0.0f };
                            float pen = sumR - dist;
                            totalPush = Vector3Add(totalPush, Vector3Scale(n, pen));
                            maxPen = std::max(maxPen, pen);
                            hit = true;
                        }
                    }
                }
            }
        }

        if (hit)
        {
            outPushDir = (Vector3LengthSqr(totalPush) > 0.0001f) ? Vector3Normalize(totalPush) : Vector3{ 0.0f, 1.0f, 0.0f };
            outPenetration = maxPen;
        }
        return hit;
    }

    // Быстрая проверка, находится ли точка в пределах 300 м от любой базы или внутри астероидного поля
    bool HasNearbyBasesOrMeteors(Vector3 pos)
    {
        for (const auto& gPair : world_grids)
        {
            if (!gPair.second.is_empty() && Vector3DistanceSqr(pos, gPair.second.origin) <= 300.0f * 300.0f)
                return true;
        }

        GridPos ch = WorldToChunkCoord(pos);
        int sIdx = GetShardIndexForChunk(ch);
        if (sIdx >= 0 && sIdx < NUM_SHARDS)
        {
            auto cIt = shards[sIdx].chunks.find(ch);
            if (cIt != shards[sIdx].chunks.end() && !cIt->second.meteors.empty())
                return true;
        }
        return false;
    }

}

int MobIntRange::Roll() const
{
    return RandInt(min_val, max_val);
}

float MobFloatRange::Roll() const
{
    return RandFloat(min_val, max_val);
}

float MobSpreadRange::RollDeg() const
{
    return RandFloat(-neg_deg, pos_deg);
}

MobManager::~MobManager()
{
    Unload();
}

void MobManager::Init()
{
    active_mobs.clear();
    projectiles.clear();
    floating_texts.clear();
    next_mob_uid = 1;
    next_proj_uid = 1;
    auto_spawn_timer = 0.0f;
}

void MobManager::Unload()
{
    active_mobs.clear();
    projectiles.clear();
    floating_texts.clear();

    for (auto& kv : model_cache)
    {
        if (kv.second.meshCount > 0)
            UnloadModel(kv.second);
    }
    model_cache.clear();

    for (auto& kv : sound_cache)
    {
        if (kv.second.frameCount > 0)
            UnloadSound(kv.second);
    }
    sound_cache.clear();

    auto UnloadStaticPrimitive = [](Model& mdl)
    {
        if (mdl.meshCount > 0)
        {
            UnloadModel(mdl);
            mdl = Model{ 0 };
        }
    };
    UnloadStaticPrimitive(fallback_sphere_red_model);
    UnloadStaticPrimitive(fallback_sphere_lime_model);
    UnloadStaticPrimitive(fallback_sphere_purple_model);
    UnloadStaticPrimitive(fallback_cube_orange_model);
    UnloadStaticPrimitive(fallback_cube_maroon_model);

    spatial_grid.clear();
    uid_to_index.clear();
    sim_mob_indices.clear();
    ai_scratch_pool.clear();
}

Model* MobManager::GetOrLoadModel(const std::string& path)
{
    if (path.empty() || path == "none" || path == "NONE")
        return nullptr;

    auto it = model_cache.find(path);
    if (it != model_cache.end())
        return (it->second.meshCount > 0) ? &it->second : nullptr;

    std::string resolvedPath = ResolveModAssetPath(path);
    if (!FileExists(resolvedPath.c_str()))
    {
        model_cache[path] = Model{ 0 };
        return nullptr;
    }

    Model mdl = LoadModel(resolvedPath.c_str());
    model_cache[path] = mdl;
    return (model_cache[path].meshCount > 0) ? &model_cache[path] : nullptr;
}

void MobManager::PlayCachedSound(const std::string& path)
{
    if (path.empty() || path == "none" || path == "NONE")
        return;

    auto it = sound_cache.find(path);
    if (it == sound_cache.end())
    {
        std::string resolvedPath = ResolveModAssetPath(path);
        if (!FileExists(resolvedPath.c_str()))
        {
            sound_cache[path] = Sound{ 0 };
            return;
        }
        sound_cache[path] = LoadSound(resolvedPath.c_str());
        it = sound_cache.find(path);
    }

    if (it != sound_cache.end() && it->second.frameCount > 0)
    {
        PlaySound(it->second);
    }
}

bool MobManager::LoadConfig(const std::string& filepath)
{
    std::ifstream file = OpenModConfig(filepath);
    if (!file.is_open())
        return false;

    // Пропускаем UTF-8 BOM (EF BB BF), если файл сохранён с ним
    char bom[3] = { 0, 0, 0 };
    file.read(bom, 3);
    if (!((unsigned char)bom[0] == 0xEF && (unsigned char)bom[1] == 0xBB && (unsigned char)bom[2] == 0xBF))
    {
        file.clear();
        file.seekg(0, std::ios::beg);
    }

    mob_types.clear();
    type_id_list.clear();

    MobType current;
    bool in_section = false;

    auto CommitMob = [&]()
    {
        if (!in_section) return;
        if (current.id <= 0)
            return;

        current.spawn_config.spawn_group_size.min_val = std::clamp(current.spawn_config.spawn_group_size.min_val, 1, 5);
        current.spawn_config.spawn_group_size.max_val = std::clamp(current.spawn_config.spawn_group_size.max_val, 1, 5);
        if (current.spawn_config.spawn_group_size.min_val > current.spawn_config.spawn_group_size.max_val)
            std::swap(current.spawn_config.spawn_group_size.min_val, current.spawn_config.spawn_group_size.max_val);

        GetOrLoadModel(current.model_path);
        if (!current.hurt_sound_path.empty() && current.hurt_sound_path != "none" && current.hurt_sound_path != "NONE")
        {
            if (sound_cache.find(current.hurt_sound_path) == sound_cache.end())
            {
                std::string resolvedHurt = ResolveModAssetPath(current.hurt_sound_path);
                if (FileExists(resolvedHurt.c_str()))
                    sound_cache[current.hurt_sound_path] = LoadSound(resolvedHurt.c_str());
            }
        }
        for (const auto& atk : current.attacks)
        {
            if (atk.enabled && !atk.shoot_sound_path.empty() && atk.shoot_sound_path != "none" && atk.shoot_sound_path != "NONE")
            {
                if (sound_cache.find(atk.shoot_sound_path) == sound_cache.end())
                {
                    std::string resolvedShoot = ResolveModAssetPath(atk.shoot_sound_path);
                    if (FileExists(resolvedShoot.c_str()))
                        sound_cache[atk.shoot_sound_path] = LoadSound(resolvedShoot.c_str());
                }
            }
        }
mob_types[current.id] = current;
type_id_list.push_back(current.id);
};
std::string rawLine;
while (std::getline(file, rawLine))
{
std::string line = Trim(rawLine);
if (line.empty() || line[0] == '#' || line[0] == ';' || (line.size() >= 2 && line[0] == '/' && line[1] == '/'))
continue;
if (line == "[MOB]")
{
CommitMob();
current = MobType{};
in_section = true;
continue;
}
if (!in_section)
continue;
size_t eq = line.find('=');
if (eq == std::string::npos)
continue;
std::string key = Trim(line.substr(0, eq));
std::string val = Trim(line.substr(eq + 1));
if (key == "id") current.id = std::atoi(val.c_str());
else if (key == "name") current.name = val;
else if (key == "environment")
current.env = (val == "PLANET" || val == "planet") ? MobEnvironment::PLANET : MobEnvironment::SPACE;
else if (key == "model_path") current.model_path = val;
else if (key == "hurt_sound_path") current.hurt_sound_path = val;
else if (key == "biome_ids") current.spawn_config.biome_ids = ParseIdList(val, 5);
else if (key == "spawn_frequency" || key == "spawn_weight")
current.spawn_config.spawn_frequency = std::max(0.0f, (float)std::atof(val.c_str()));
else if (key == "spawn_group_size")
ParseIntRangeToken(val, current.spawn_config.spawn_group_size);
else if (key == "friendly_ids") current.friendly_ids = ParseIdList(val, 10);
else if (key == "aggressive_ids") current.aggressive_ids = ParseIdList(val, 10);
else if (key == "fear_ids") current.fear_ids = ParseIdList(val, 10);
else if (key == "hitbox_type")
current.hitbox_type = (val == "BOX" || val == "box") ? MobHitboxType::BOX : MobHitboxType::SPHERE;
else if (key == "hitbox_radius") current.hitbox_radius = (float)std::atof(val.c_str());
else if (key == "hitbox_size")
{
std::istringstream iss(val);
iss >> current.hitbox_size.x >> current.hitbox_size.y >> current.hitbox_size.z;
}
else if (key == "max_hp") current.max_hp = std::max(0, std::atoi(val.c_str()));
else if (key == "defense") current.defense = std::max(0, std::atoi(val.c_str()));
else if (key == "max_wander_radius") current.max_wander_radius = std::max(0.0f, (float)std::atof(val.c_str()));
else if (key == "base_speed") current.base_speed = std::max(0.0f, (float)std::atof(val.c_str()));
else if (key == "run_speed") current.run_speed = std::max(0.0f, (float)std::atof(val.c_str()));
else if (key == "sense_friendly") current.sense_friendly = std::max(0.0f, (float)std::atof(val.c_str()));
else if (key == "sense_aggro") current.sense_aggro = std::max(0.0f, (float)std::atof(val.c_str()));
else if (key == "sense_fear") current.sense_fear = std::max(0.0f, (float)std::atof(val.c_str()));
else if (key == "chase_memory_time") current.chase_memory_time = std::max(0.0f, (float)std::atof(val.c_str()));
else if (key == "attack_1" || key == "attack_2" || key == "attack_3")
{
int idx = (key == "attack_1") ? 0 : (key == "attack_2" ? 1 : 2);
std::istringstream iss(val);
std::string firstTok;
iss >> firstTok;
if (firstTok == "none" || firstTok == "NONE" || firstTok.empty())
{
current.attacks[idx].enabled = false;
}
else
{
MobAttackConfig slot;
slot.enabled = true;
ParseIntRangeToken(firstTok, slot.projectile_count);
std::string radTok, spdTok, dmgTok, spXTok, spYTok, rngTok, sndTok, trigTok, cdTok;
if (iss >> radTok >> spdTok >> dmgTok >> spXTok >> spYTok >> rngTok >> sndTok >> trigTok >> cdTok)
{
slot.projectile_radius = (float)std::atof(radTok.c_str());
ParseFloatRangeToken(spdTok, slot.projectile_speed);
ParseIntRangeToken(dmgTok, slot.damage);
ParseSpreadToken(spXTok, slot.spread_x);
ParseSpreadToken(spYTok, slot.spread_y);
ParseFloatRangeToken(rngTok, slot.max_range);
slot.shoot_sound_path = sndTok;
MobFloatRange trigRange;
ParseFloatRangeToken(trigTok, trigRange);
slot.trigger_min_dist = trigRange.min_val;
slot.trigger_max_dist = trigRange.max_val;
slot.cooldown_ticks = std::max(1, std::atoi(cdTok.c_str()));
std::string sumIdTok;
int sumTrig = 0;
if (iss >> sumIdTok)
{
if (sumIdTok == "none" || sumIdTok == "NONE")
slot.summon_mob_id = 0;
else
slot.summon_mob_id = std::max(0, std::atoi(sumIdTok.c_str()));
if (iss >> sumTrig)
slot.summon_trigger = std::clamp(sumTrig, 0, 2);
}
current.attacks[idx] = slot;
}
}
}
else if (key == "on_hit_action")
{
std::istringstream iss(val);
int actId = 0;
iss >> actId;
current.on_hit_action.action_id = actId;
if (actId == 4)
{
std::string distTok;
if (iss >> distTok)
ParseFloatRangeToken(distTok, current.on_hit_action.retreat_dist);
}
}
}
CommitMob();
return !mob_types.empty();
}
const MobType* MobManager::GetMobType(int typeId) const
{
auto it = mob_types.find(typeId);
return (it != mob_types.end()) ? &it->second : nullptr;
}
Vector3 MobManager::GenerateRandomPatrolPoint(const MobInstance& mob, const MobType& type) const
{
    if (type.max_wander_radius <= 0.0f)
        return mob.spawn_pos;

    if (type.env == MobEnvironment::PLANET && mob.planet_id >= 0 && mob.planet_id < (int)world_planets.size())
    {
        Vector3 up = mob.up;
        Vector3 ref = (std::fabs(up.y) < 0.9f) ? Vector3{ 0.0f, 1.0f, 0.0f } : Vector3{ 1.0f, 0.0f, 0.0f };
        Vector3 tangentX = Vector3Normalize(Vector3CrossProduct(up, ref));
        Vector3 tangentZ = Vector3Normalize(Vector3CrossProduct(tangentX, up));

        float angle = RandFloat(0.0f, 2.0f * PI);
        float r = type.max_wander_radius * std::sqrt(RandFloat(0.05f, 1.0f));
        Vector3 approxPos = Vector3Add(mob.spawn_pos,
            Vector3Add(Vector3Scale(tangentX, std::cos(angle) * r), Vector3Scale(tangentZ, std::sin(angle) * r)));

        Vector3 surfPos, surfNorm;
        SamplePlanetSurface(mob.planet_id, approxPos, surfPos, surfNorm);
        return Vector3Add(surfPos, Vector3Scale(surfNorm, 1.2f));
    }

    for (int attempt = 0; attempt < 4; ++attempt)
    {
        Vector3 dir = { RandFloat(-1.0f, 1.0f), RandFloat(-1.0f, 1.0f), RandFloat(-1.0f, 1.0f) };
        if (Vector3LengthSqr(dir) < 0.0001f)
            dir = { 1.0f, 0.0f, 0.0f };
        dir = Vector3Normalize(dir);

        float r = type.max_wander_radius * std::cbrt(RandFloat(0.05f, 1.0f));
        Vector3 candidate = Vector3Add(mob.spawn_pos, Vector3Scale(dir, r));
        if (!IsPointInsideAnyPlanet(candidate, 5.0f))
            return candidate;
    }

    return mob.spawn_pos;
}

uint64_t MobManager::SpawnMob(int typeId, Vector3 worldPos, uint64_t summonerUid, uint64_t forceUid)
{
    const MobType* type = GetMobType(typeId);
    if (!type || typeId <= 0)
        return 0;
    MobInstance mob;
if (forceUid > 0)
{
mob.uid = forceUid;
if (forceUid >= next_mob_uid)
next_mob_uid = forceUid + 1;
}
else
{
mob.uid = next_mob_uid++;
}
mob.type_id = typeId;
mob.summoner_uid = summonerUid;
mob.hp = type->max_hp;
mob.state = (type->base_speed > 0.0f) ? MobAIState::PATROL : MobAIState::IDLE;
if (type->env == MobEnvironment::PLANET)
{
int pIdx = GetPlanetAtWorldPos(worldPos);
if (pIdx < 0 && !world_planets.empty())
{
float bestD = 1e30f;
for (int i = 0; i < (int)world_planets.size(); ++i)
{
float d = Vector3Distance(worldPos, world_planets[i].center);
if (d < bestD) { bestD = d; pIdx = i; }
}
}
mob.planet_id = pIdx;
if (pIdx >= 0)
{
Vector3 surfPos, surfNorm;
SamplePlanetSurface(pIdx, worldPos, surfPos, surfNorm);
mob.up = surfNorm;
mob.pos = Vector3Add(surfPos, Vector3Scale(surfNorm, 1.2f));
}
else
{
mob.pos = worldPos;
mob.up = { 0.0f, 1.0f, 0.0f };
}
}
else
{
mob.pos = worldPos;
mob.up = { 0.0f, 1.0f, 0.0f };
for (const auto& pl : world_planets)
{
Vector3 diff = Vector3Subtract(mob.pos, pl.center);
float d = Vector3Length(diff);
float safeR = pl.sea_level_radius + 35.0f;
if (d < safeR)
{
Vector3 dir = (d > 0.01f) ? Vector3Scale(diff, 1.0f / d) : Vector3{ 0.0f, 1.0f, 0.0f };
mob.pos = Vector3Add(pl.center, Vector3Scale(dir, safeR));
}
}
}
Vector3 randDir = { RandFloat(-1.0f, 1.0f), RandFloat(-1.0f, 1.0f), RandFloat(-1.0f, 1.0f) };
randDir = Vector3Subtract(randDir, Vector3Scale(mob.up, Vector3DotProduct(randDir, mob.up)));
if (Vector3LengthSqr(randDir) < 0.001f)
randDir = Vector3CrossProduct(mob.up, Vector3{ 0.0f, 0.0f, 1.0f });
mob.forward = Vector3Normalize(randDir);
mob.orientation = BasisToQuaternion(mob.forward, mob.up);
    mob.spawn_pos = mob.pos;
    mob.home_chunk = WorldToChunkCoord(mob.pos);
    mob.has_patrol_target = false;
    uid_to_index[mob.uid] = active_mobs.size();
    active_mobs.push_back(std::move(mob));
    return active_mobs.back().uid;
}

void MobManager::ClearAllMobs()
{
    active_mobs.clear();
    projectiles.clear();
    floating_texts.clear();
    spatial_grid.clear();
    uid_to_index.clear();
    sim_mob_indices.clear();
}

void MobManager::RebuildUidIndex()
{
    uid_to_index.clear();
    uid_to_index.reserve(active_mobs.size());
    for (size_t i = 0; i < active_mobs.size(); ++i)
    {
        uid_to_index[active_mobs[i].uid] = i;
    }
}
std::vector<MobInstance> MobManager::ExtractMobsInChunk(GridPos chunkCoord)
{
    std::vector<MobInstance> extracted;
    for (size_t i = 0; i < active_mobs.size(); )
    {
        GridPos mobChunk = WorldToChunkCoord(active_mobs[i].pos);
        if (mobChunk == chunkCoord)
        {
            active_mobs[i].home_chunk = mobChunk;
            uid_to_index.erase(active_mobs[i].uid);
            extracted.push_back(std::move(active_mobs[i]));
            if (i + 1 < active_mobs.size())
            {
                active_mobs[i] = std::move(active_mobs.back());
                uid_to_index[active_mobs[i].uid] = i;
            }
            active_mobs.pop_back();
        }
        else
        {
            ++i;
        }
    }
    return extracted;
}

void MobManager::RestoreMobs(const std::vector<MobInstance>& savedMobs)
{
for (const auto& saved : savedMobs)
{
const MobType* type = GetMobType(saved.type_id);
if (!type)
continue;
// Избегаем дубликатов по UID
bool exists = false;
for (const auto& m : active_mobs)
{
if (m.uid == saved.uid && saved.uid > 0)
{
exists = true;
break;
}
}
if (exists)
continue;
MobInstance restored = saved;
if (restored.uid == 0)
restored.uid = next_mob_uid++;
else if (restored.uid >= next_mob_uid)
next_mob_uid = restored.uid + 1;
        restored.home_chunk = WorldToChunkCoord(restored.pos);
        restored.has_target = false;
        restored.has_patrol_target = false;
        restored.state = (type->base_speed > 0.0f) ? MobAIState::PATROL : MobAIState::IDLE;
        uid_to_index[restored.uid] = active_mobs.size();
        active_mobs.push_back(std::move(restored));

}
}
size_t MobManager::CountMobsInChunk(GridPos chunkCoord) const
{
size_t count = 0;
for (const auto& m : active_mobs)
{
if (WorldToChunkCoord(m.pos) == chunkCoord)
++count;
}
return count;
}
int MobManager::CountActiveMinionsOf(uint64_t summonerUid) const
{
if (summonerUid == 0)
return 0;
int count = 0;
for (const auto& m : active_mobs)
{
if (m.summoner_uid == summonerUid)
++count;
}
return count;
}
void MobManager::TrySummonFromAttack(int summonMobId, Vector3 spawnPos, uint64_t summonerUid, int maxActiveMobs, int maxPerSummoner)
{
    (void)maxActiveMobs;
    if (summonMobId <= 0)
        return;
    if (summonerUid > 0 && maxPerSummoner > 0 && CountActiveMinionsOf(summonerUid) >= maxPerSummoner)
        return;

    // Вычисляем радиус оболочки призывателя за O(1) через uid_to_index
    float offsetDist = 8.0f;
    auto uIt = uid_to_index.find(summonerUid);
    if (uIt != uid_to_index.end() && uIt->second < active_mobs.size() && active_mobs[uIt->second].uid == summonerUid)
    {
        const MobType* sumType = GetMobType(active_mobs[uIt->second].type_id);
        if (sumType)
        {
            float r = GetMobBoundingRadius(*sumType);
            offsetDist = r * 5.0f + 10.0f;
        }
    }

    Vector3 dir = { RandFloat(-1.0f, 1.0f), RandFloat(-1.0f, 1.0f), RandFloat(-1.0f, 1.0f) };
    if (Vector3LengthSqr(dir) < 0.001f) dir = { 1.0f, 0.0f, 0.0f };
    dir = Vector3Normalize(dir);

    SpawnMob(summonMobId, Vector3Add(spawnPos, Vector3Scale(dir, offsetDist)), summonerUid);
}
bool MobManager::CheckSphereHitbox(const MobInstance& mob, const MobType& type, Vector3 point, float sphereRadius) const
{
if (type.hitbox_type == MobHitboxType::SPHERE)
{
float sumR = type.hitbox_radius + sphereRadius;
return Vector3DistanceSqr(mob.pos, point) <= sumR * sumR;
}
Vector3 f = Vector3Normalize(mob.forward);
Vector3 u = Vector3Normalize(mob.up);
Vector3 r = Vector3Normalize(Vector3CrossProduct(f, u));
u = Vector3CrossProduct(r, f);
Vector3 rel = Vector3Subtract(point, mob.pos);
float lx = Vector3DotProduct(rel, f);
float ly = Vector3DotProduct(rel, u);
float lz = Vector3DotProduct(rel, r);
Vector3 half = Vector3Scale(type.hitbox_size, 0.5f);
float cx = std::clamp(lx, -half.x, half.x);
float cy = std::clamp(ly, -half.y, half.y);
float cz = std::clamp(lz, -half.z, half.z);
float dx = lx - cx;
float dy = ly - cy;
float dz = lz - cz;
return (dx * dx + dy * dy + dz * dz) <= (sphereRadius * sphereRadius);
}
bool MobManager::CheckSegmentHitbox(const MobInstance& mob, const MobType& type, Vector3 segStart, Vector3 segEnd, float segRadius) const
{
Vector3 seg = Vector3Subtract(segEnd, segStart);
float len = Vector3Length(seg);
int steps = std::max(1, (int)std::ceil(len / std::max(0.25f, segRadius + 0.5f)));
for (int i = 0; i <= steps; ++i)
{
float t = (float)i / (float)steps;
Vector3 p = Vector3Lerp(segStart, segEnd, t);
if (CheckSphereHitbox(mob, type, p, segRadius))
return true;
}
return false;
}
bool MobManager::DamageMob(uint64_t mobUid, int incomingDamage, Vector3 hitPos, MobUpdateResult* outResult, bool isPlayerAttack)
{
for (size_t i = 0; i < active_mobs.size(); ++i)
{
MobInstance& mob = active_mobs[i];
if (mob.uid != mobUid)
continue;
const MobType* type = GetMobType(mob.type_id);
if (!type)
return false;
if (type->max_hp == 0)
return true;
if (incomingDamage < 0)
{
int healAmount = -incomingDamage;
int actualHeal = std::min(healAmount, type->max_hp - mob.hp);
mob.hp += actualHeal;
if (actualHeal > 0)
{
MobFloatingText ft;
ft.pos = Vector3Add(hitPos, Vector3Scale(mob.up, 1.5f));
ft.text = "+" + std::to_string(actualHeal);
ft.color = GREEN;
floating_texts.push_back(ft);
}
return true;
}
int final_dmg = incomingDamage - type->defense;
if (final_dmg < 0)
final_dmg = 0;
        mob.hp = std::max(0, mob.hp - final_dmg);
        mob.hit_flash_timer = 0.16f;
        PlayCachedSound(type->hurt_sound_path);

        // Если моб-танк из рейдовой группы принял на себя удар — подаём сигнал всей стае начинать штурм!
        if (mob.raid_id > 0 && mob.state != MobAIState::RAID_ASSAULT)
        {
            TriggerRaidAssault(mob.raid_id, mob.pos);
        }

MobFloatingText ft;
ft.pos = Vector3Add(hitPos, Vector3Scale(mob.up, 1.5f));
ft.text = (final_dmg > 0) ? ("-" + std::to_string(final_dmg)) : "БРОНЯ";
ft.color = (final_dmg > 0) ? ORANGE : SKYBLUE;
floating_texts.push_back(ft);
        // При получении урона моб мгновенно агрится на игрока (если игрок не в списке союзников)
        if (!ContainsId(type->friendly_ids, 0))
        {
            mob.has_target = true;
            mob.target_is_player = true;
            mob.target_mob_uid = 0;
            mob.last_known_target_pos = hitPos;
            mob.memory_timer = std::max(type->chase_memory_time, 5.0f);

            // Если у моба задан on_hit_action = 1..3 (например, призыв миньонов у улья при атаке по нему)
            int act = type->on_hit_action.action_id;
            if (act >= 1 && act <= 3 && mob.attack_cooldowns[act - 1] <= 0.5f)
            {
                MobUpdateContext tmpCtx;
                tmpCtx.player_pos = hitPos;
                ExecuteAttack(mob, *type, act - 1, hitPos, tmpCtx);
            }
        }

if (mob.hp <= 0)
{
    if (outResult)
    {
        MobDeathEvent ev;
        ev.mob_uid = mob.uid;
        ev.type_id = mob.type_id;
        ev.pos = mob.pos;
        ev.chunk = WorldToChunkCoord(mob.pos);
        outResult->death_events.push_back(ev);
        if (isPlayerAttack)
            outResult->any_mob_killed_by_player = true;
    }
    uid_to_index.erase(mob.uid);
    if (i + 1 < active_mobs.size())
    {
        active_mobs[i] = std::move(active_mobs.back());
        uid_to_index[active_mobs[i].uid] = i;
    }
    active_mobs.pop_back();
}
return true;
}
return false;
}
void MobManager::ProcessPlayerLaserShots(std::vector<laser_shot>& playerShots, int shotDamage, MobUpdateResult& outResult)
{
if (playerShots.empty() || active_mobs.empty())
return;
float dt = GetFrameTime();
if (dt <= 0.0f) dt = 0.016f;
for (size_t s = 0; s < playerShots.size(); )
{
const laser_shot& shot = playerShots[s];
Vector3 prevPos = Vector3Subtract(shot.pos, Vector3Scale(shot.dir, shot.speed * dt));
bool hitAny = false;
for (size_t m = 0; m < active_mobs.size(); ++m)
{
const MobInstance& mob = active_mobs[m];
const MobType* type = GetMobType(mob.type_id);
if (!type) continue;
if (CheckSegmentHitbox(mob, *type, prevPos, shot.pos, 0.35f))
{
DamageMob(mob.uid, shotDamage, shot.pos, &outResult, true);
hitAny = true;
break;
}
}
if (hitAny)
playerShots.erase(playerShots.begin() + (ptrdiff_t)s);
else
++s;
}
}

void MobManager::SpawnPlayerConfiguredAttack(int mobTypeId, int attackSlot, Vector3 origin, Vector3 direction, float damageMult)
{
    FireExternalMobAttack(mobTypeId, attackSlot, origin, direction, Vector3{ 0.0f, 1.0f, 0.0f }, damageMult, 0);
}

void MobManager::FireExternalMobAttack(int mobTypeId, int attackSlot1to3, Vector3 originPos, Vector3 aimDir, Vector3 upVec, float damageMult, uint64_t ownerUid)
{
    int slotIdx = attackSlot1to3 - 1;
    if (slotIdx < 0 || slotIdx >= 3)
        return;

    const MobType* type = GetMobType(mobTypeId);
    if (!type)
        return;

    const MobAttackConfig& slot = type->attacks[slotIdx];
    if (!slot.enabled)
        return;

    PlayCachedSound(slot.shoot_sound_path);

    Vector3 f = Vector3Normalize(aimDir);
    if (Vector3LengthSqr(f) < 0.0001f)
        f = { 1.0f, 0.0f, 0.0f };

    Vector3 u = Vector3Normalize(upVec);
    if (Vector3LengthSqr(u) < 0.0001f)
        u = { 0.0f, 1.0f, 0.0f };

    Vector3 r = Vector3CrossProduct(f, u);
    if (Vector3LengthSqr(r) < 0.0001f)
    {
        Vector3 alt = (std::fabs(f.y) < 0.9f) ? Vector3{ 0.0f, 1.0f, 0.0f } : Vector3{ 0.0f, 0.0f, 1.0f };
        r = Vector3CrossProduct(f, alt);
    }
    r = Vector3Normalize(r);
    u = Vector3Normalize(Vector3CrossProduct(r, f));

    int count = std::max(1, slot.projectile_count.Roll());
    for (int i = 0; i < count; ++i)
    {
        float yawRad = slot.spread_x.RollDeg() * DEG2RAD;
        float pitchRad = slot.spread_y.RollDeg() * DEG2RAD;
        Vector3 dirYaw = Vector3RotateByAxisAngle(f, u, yawRad);
        Vector3 dirFinal = Vector3Normalize(Vector3RotateByAxisAngle(dirYaw, r, pitchRad));

        float rolledRange = std::max(0.0f, slot.max_range.Roll());
        if (rolledRange <= 0.0001f)
            continue;

        int baseDmg = slot.damage.Roll();
        int scaledDmg = (int)std::round((float)baseDmg * damageMult);
        if (baseDmg > 0 && damageMult > 0.0f && scaledDmg < 1)
            scaledDmg = 1;

        MobProjectile proj;
        proj.id = next_proj_uid++;
        proj.owner_mob_uid = ownerUid;
        proj.owner_type_id = 0; // Пометка: снаряд выпущен игроком/модулем игрока
        proj.attack_slot = attackSlot1to3;
        proj.pos = originPos;
        proj.dir = dirFinal;
        proj.speed = std::max(1.0f, slot.projectile_speed.Roll());
        proj.radius = std::max(0.05f, slot.projectile_radius);
        proj.damage = scaledDmg;
        proj.max_distance = rolledRange;
        proj.traveled_distance = 0.0f;
        proj.summon_mob_id = 0;
        proj.summon_trigger = 0;
        projectiles.push_back(proj);
    }
}

bool MobManager::HasMobInRadius(Vector3 center, float radius, int targetMobTypeId) const
{
    if (radius <= 0.0f || active_mobs.empty() || spatial_grid.empty())
        return false;

    const float radiusSq = radius * radius;
    GridPos minCell = WorldToMobSpatialCell({ center.x - radius, center.y - radius, center.z - radius });
    GridPos maxCell = WorldToMobSpatialCell({ center.x + radius, center.y + radius, center.z + radius });

    for (int cx = minCell.x; cx <= maxCell.x; ++cx)
    {
        for (int cy = minCell.y; cy <= maxCell.y; ++cy)
        {
            for (int cz = minCell.z; cz <= maxCell.z; ++cz)
            {
                GridPos cellKey = { cx, cy, cz };
                auto cellIt = spatial_grid.find(cellKey);
                if (cellIt == spatial_grid.end())
                    continue;

                for (size_t idx : cellIt->second)
                {
                    if (idx >= active_mobs.size())
                        continue;

                    const MobInstance& mob = active_mobs[idx];
                    const MobType* type = GetMobType(mob.type_id);
                    if (!type)
                        continue;

                    if (type->max_hp > 0 && mob.hp <= 0)
                        continue;

                    if (targetMobTypeId == 0)
                    {
                        if (!ContainsId(type->aggressive_ids, 0))
                            continue;
                    }
                    else
                    {
                        if (mob.type_id != targetMobTypeId)
                            continue;
                    }

                    if (Vector3DistanceSqr(center, mob.pos) <= radiusSq)
                        return true;
                }
            }
        }
    }

    return false;
}

void MobManager::UpdateOrientation(MobInstance& mob, Vector3 desiredForward, Vector3 desiredUp, float dt)
{
Vector3 u = Vector3Normalize(desiredUp);
if (Vector3LengthSqr(u) < 0.001f) u = mob.up;
mob.up = u;
Vector3 f = Vector3Subtract(desiredForward, Vector3Scale(u, Vector3DotProduct(desiredForward, u)));
if (Vector3LengthSqr(f) > 0.0001f)
{
f = Vector3Normalize(f);
float turnRate = std::clamp(dt * 8.0f, 0.0f, 1.0f);
mob.forward = Vector3Normalize(Vector3Lerp(mob.forward, f, turnRate));
}
mob.orientation = BasisToQuaternion(mob.forward, mob.up);
}
void MobManager::SnapMobToSurfaceOrSpace(MobInstance& mob, const MobType& type)
{
if (type.env == MobEnvironment::PLANET && mob.planet_id >= 0 && mob.planet_id < (int)world_planets.size())
{
Vector3 surfPos, surfNorm;
SamplePlanetSurface(mob.planet_id, mob.pos, surfPos, surfNorm);
mob.up = surfNorm;
float hoverHeight = (type.hitbox_type == MobHitboxType::BOX) ? (type.hitbox_size.y * 0.5f) : type.hitbox_radius;
mob.pos = Vector3Add(surfPos, Vector3Scale(surfNorm, std::max(0.8f, hoverHeight)));
}
else if (type.env == MobEnvironment::SPACE)
{
for (const auto& pl : world_planets)
{
Vector3 diff = Vector3Subtract(mob.pos, pl.center);
float d = Vector3Length(diff);
float minR = pl.sea_level_radius + 15.0f;
if (d < minR)
{
Vector3 n = (d > 0.01f) ? Vector3Scale(diff, 1.0f / d) : Vector3{ 0.0f, 1.0f, 0.0f };
mob.pos = Vector3Add(pl.center, Vector3Scale(n, minR));
}
}
}
    mob.home_chunk = WorldToChunkCoord(mob.pos);
}

float MobManager::GetMobBoundingRadius(const MobType& type) const
{
    if (type.hitbox_type == MobHitboxType::SPHERE)
        return std::max(0.5f, type.hitbox_radius);
    return std::max({ type.hitbox_size.x, type.hitbox_size.y, type.hitbox_size.z }) * 0.5f;
}

Vector3 MobManager::ComputeSmartSteering(MobInstance& mob, const MobType& type, Vector3 desiredDir, float distToGoal, bool applyFlankJitter, float dt)
{
    Vector3 baseDir = Vector3Normalize(desiredDir);
    if (Vector3LengthSqr(baseDir) < 0.0001f)
        baseDir = mob.forward;

    Vector3 steerDir = baseDir;
    float myRadius = GetMobBoundingRadius(type);

    // 1. Случайный фланговый заход (конус +-45 градусов вокруг цели, чтобы не лететь по одной прямой)
    if (applyFlankJitter && distToGoal > 12.0f)
    {
        mob.flank_recalc_timer -= dt;
        if (mob.flank_recalc_timer <= 0.0f)
        {
            mob.flank_recalc_timer = RandFloat(1.8f, 3.6f);
            mob.flank_yaw_deg = RandFloat(-45.0f, 45.0f);
            mob.flank_pitch_deg = (type.env == MobEnvironment::SPACE) ? RandFloat(-35.0f, 35.0f) : 0.0f;
        }

        // Чем ближе к цели, тем сильнее сужается конус (чтобы гарантированно дойти до точки удара)
        float coneScale = std::clamp((distToGoal - 10.0f) / 60.0f, 0.0f, 1.0f);
        float yawRad = (mob.flank_yaw_deg * coneScale) * DEG2RAD;
        float pitchRad = (mob.flank_pitch_deg * coneScale) * DEG2RAD;

        Vector3 right = Vector3CrossProduct(baseDir, mob.up);
        if (Vector3LengthSqr(right) < 0.001f)
            right = Vector3CrossProduct(baseDir, Vector3{ 0.0f, 0.0f, 1.0f });
        right = Vector3Normalize(right);

        steerDir = Vector3RotateByAxisAngle(baseDir, mob.up, yawRad);
        if (type.env == MobEnvironment::SPACE)
            steerDir = Vector3RotateByAxisAngle(steerDir, right, pitchRad);
        steerDir = Vector3Normalize(steerDir);
    }

    // 2. Мягкий облёт соседних мобов через Spatial Hash Grid (проверяем только 27 соседних ячеек 40x40x40м)
    Vector3 separation = { 0.0f, 0.0f, 0.0f };
    GridPos baseCell = WorldToMobSpatialCell(mob.pos);

    for (int dx = -1; dx <= 1; ++dx)
    {
        for (int dy = -1; dy <= 1; ++dy)
        {
            for (int dz = -1; dz <= 1; ++dz)
            {
                GridPos neighborCell = { baseCell.x + dx, baseCell.y + dy, baseCell.z + dz };
                auto cellIt = spatial_grid.find(neighborCell);
                if (cellIt == spatial_grid.end())
                    continue;

                for (size_t otherIdx : cellIt->second)
                {
                    if (otherIdx >= active_mobs.size()) continue;
                    const MobInstance& other = active_mobs[otherIdx];
                    if (other.uid == mob.uid) continue;

                    const MobType* otherType = GetMobType(other.type_id);
                    float otherR = otherType ? GetMobBoundingRadius(*otherType) : 1.5f;

                    // Комфортная дистанция между мобами (радиусы + 4.5 м)
                    float comfortDist = myRadius + otherR + 4.5f;
                    Vector3 diff = Vector3Subtract(mob.pos, other.pos);
                    float distSq = Vector3DistanceSqr(mob.pos, other.pos);

                    if (distSq < comfortDist * comfortDist)
                    {
                        float dist = std::sqrt(distSq);
                        Vector3 away = (dist > 0.01f)
                            ? Vector3Scale(diff, 1.0f / dist)
                            : Vector3{ RandFloat(-1.0f, 1.0f), RandFloat(-1.0f, 1.0f), RandFloat(-1.0f, 1.0f) };
                        away = Vector3Normalize(away);

                        float weight = (comfortDist - dist) / comfortDist;
                        separation = Vector3Add(separation, Vector3Scale(away, weight * 1.6f));
                    }
                }
            }
        }
    }

    if (Vector3LengthSqr(separation) > 0.0001f)
    {
        steerDir = Vector3Normalize(Vector3Add(steerDir, separation));
    }

    // 3. Осмотр пути на 1 шаг вперёд только если рядом (в пределах 300 м) есть база или астероидное поле
    if (HasNearbyBasesOrMeteors(mob.pos))
    {
        float lookAhead = myRadius + 8.0f;
        Vector3 probePos = Vector3Add(mob.pos, Vector3Scale(steerDir, lookAhead));
        Vector3 dummyPush;
        float dummyPen = 0.0f;

        if (CheckWorldObstacleSphere(probePos, myRadius + 1.0f, dummyPush, dummyPen))
    {
        Vector3 right = Vector3CrossProduct(steerDir, mob.up);
        if (Vector3LengthSqr(right) < 0.001f)
            right = Vector3CrossProduct(steerDir, Vector3{ 0.0f, 0.0f, 1.0f });
        right = Vector3Normalize(right);
        Vector3 localUp = Vector3Normalize(Vector3CrossProduct(right, steerDir));

        // Проверяем веер кандидатов объезда (влево/вправо, вверх/вниз)
        const std::array<Vector3, 6> candidates = {
            Vector3Normalize(Vector3Add(steerDir, Vector3Scale(right, 0.85f))),
            Vector3Normalize(Vector3Subtract(steerDir, Vector3Scale(right, 0.85f))),
            Vector3Normalize(Vector3Add(steerDir, Vector3Scale(localUp, 0.85f))),
            Vector3Normalize(Vector3Subtract(steerDir, Vector3Scale(localUp, 0.85f))),
            Vector3Normalize(Vector3Add(steerDir, Vector3Scale(right, 1.6f))),
            Vector3Normalize(Vector3Subtract(steerDir, Vector3Scale(right, 1.6f)))
        };

        bool foundClear = false;
        for (const Vector3& cand : candidates)
        {
            Vector3 testPt = Vector3Add(mob.pos, Vector3Scale(cand, lookAhead));
            if (!CheckWorldObstacleSphere(testPt, myRadius + 1.0f, dummyPush, dummyPen))
            {
                steerDir = cand;
                foundClear = true;
                break;
            }
        }

            // Если со всех сторон плотно зажато — уходим вдоль нормали выталкивания препятствия
            if (!foundClear)
            {
                steerDir = Vector3Normalize(Vector3Add(steerDir, Vector3Scale(dummyPush, 1.5f)));
            }
        }
    }

    return steerDir;
}

void MobManager::ResolveWorldObstaclesCollision(MobInstance& mob, const MobType& type)
{
    float myRadius = GetMobBoundingRadius(type);
    Vector3 pushDir = { 0.0f, 1.0f, 0.0f };
    float penetration = 0.0f;

    // Выталкиваем моба из метеоритов и блоков базы при касании
    if (CheckWorldObstacleSphere(mob.pos, myRadius, pushDir, penetration))
    {
        mob.pos = Vector3Add(mob.pos, Vector3Scale(pushDir, penetration + 0.15f));
        mob.home_chunk = WorldToChunkCoord(mob.pos);
    }
}

void MobManager::ExecuteAttack(MobInstance& mob, const MobType& type, int slotIdx, Vector3 aimTargetPos, const MobUpdateContext& ctx, MobAIScratch* scratch)
{
    if (slotIdx < 0 || slotIdx >= 3)
        return;
    const MobAttackConfig& slot = type.attacks[slotIdx];
    if (!slot.enabled)
        return;
    mob.attack_cooldowns[slotIdx] = slot.GetCooldownSeconds();

    if (scratch)
    {
        if (!slot.shoot_sound_path.empty() && slot.shoot_sound_path != "none" && slot.shoot_sound_path != "NONE")
            scratch->sounds_to_play.push_back(slot.shoot_sound_path);
    }
    else
    {
        PlayCachedSound(slot.shoot_sound_path);
    }

    Vector3 baseDir = Vector3Subtract(aimTargetPos, mob.pos);
    if (Vector3LengthSqr(baseDir) < 0.0001f)
        baseDir = mob.forward;
    else
        baseDir
= Vector3Normalize(baseDir);
Vector3 f = baseDir;
Vector3 u = mob.up;
Vector3 r = Vector3CrossProduct(f, u);
if (Vector3LengthSqr(r) < 0.0001f)
r = Vector3CrossProduct(f, Vector3{ 0.0f, 0.0f, 1.0f });
r = Vector3Normalize(r);
u = Vector3Normalize(Vector3CrossProduct(r, f));
int count = std::max(1, slot.projectile_count.Roll());
for (int i = 0; i < count; ++i)
{
float yawRad = slot.spread_x.RollDeg() * DEG2RAD;
float pitchRad = slot.spread_y.RollDeg() * DEG2RAD;
Vector3 dirYaw = Vector3RotateByAxisAngle(f, u, yawRad);
Vector3 dirFinal = Vector3Normalize(Vector3RotateByAxisAngle(dirYaw, r, pitchRad));
Vector3 spawnPoint = Vector3Add(mob.pos, Vector3Scale(f, 1.2f));
float rolledRange = std::max(0.0f, slot.max_range.Roll());
if (slot.summon_mob_id > 0 && slot.summon_trigger == 1)
{
if (scratch)
scratch->pending_summons.push_back({ slot.summon_mob_id, spawnPoint, mob.uid });
else
TrySummonFromAttack(slot.summon_mob_id, spawnPoint, mob.uid, ctx.max_active_mobs, ctx.max_summoned_per_mob);
}
if (rolledRange <= 0.0001f)
{
if (slot.summon_mob_id > 0 && slot.summon_trigger == 2)
{
if (scratch)
scratch->pending_summons.push_back({ slot.summon_mob_id, spawnPoint, mob.uid });
else
TrySummonFromAttack(slot.summon_mob_id, spawnPoint, mob.uid, ctx.max_active_mobs, ctx.max_summoned_per_mob);
}
continue;
}
MobProjectile proj;
proj.id = scratch ? 0 : next_proj_uid++;
proj.owner_mob_uid = mob.uid;
proj.owner_type_id = mob.type_id;
proj.attack_slot = slotIdx + 1;
proj.pos = spawnPoint;
proj.dir = dirFinal;
proj.speed = std::max(1.0f, slot.projectile_speed.Roll());
proj.radius = std::max(0.05f, slot.projectile_radius);
proj.damage = slot.damage.Roll();
proj.max_distance = rolledRange;
proj.traveled_distance = 0.0f;
proj.summon_mob_id = slot.summon_mob_id;
proj.summon_trigger = slot.summon_trigger;
if (scratch)
scratch->spawned_projectiles.push_back(proj);
else
projectiles.push_back(proj);
}
}
float MobManager::EstimateMobDPS(const MobType& type) const
{
    float bestDps = 0.0f;
    for (const auto& atk : type.attacks)
    {
        if (!atk.enabled) continue;
        float avgDmg = (float)(atk.damage.min_val + atk.damage.max_val) * 0.5f;
        if (avgDmg <= 0.0f) continue;
        float avgCount = (float)(atk.projectile_count.min_val + atk.projectile_count.max_val) * 0.5f;
        float cd = std::max(0.1f, atk.GetCooldownSeconds());
        float dps = (avgDmg * avgCount) / cd;
        if (dps > bestDps) bestDps = dps;
    }
    return bestDps;
}

bool MobManager::EvaluateBestBaseTarget(MobInstance& mob, const MobType& type, float& outRequiredPower)
{
    if (type.sense_aggro <= 0.0f || !ContainsId(type.aggressive_ids, 0))
        return false;

    float myDps = EstimateMobDPS(type);
    if (myDps <= 0.1f)
        return false;

    float mySpeed = std::max(1.0f, type.run_speed > 0.0f ? type.run_speed : type.base_speed);
    float maxRange = type.sense_aggro * 1.35f;

    bool foundAny = false;
    float bestScoreTime = 1e30f;

    MobTargetKind bestKind = MobTargetKind::NONE;
    uint64_t bestTurretUid = 0;
    uint32_t bestGridId = 0;
    GridPos bestGridPos = { 0, 0, 0 };
    Vector3 bestTargetPos = { 0.0f, 0.0f, 0.0f };
    bool bestBypass = false;
    float bestReqPower = 0.0f;

    // 1. Приоритетно оцениваем все турели в радиусе агра
    const auto& allTurrets = turret_manager.GetAllTurrets();
    for (const auto& t : allTurrets)
    {
        if (t.hp <= 0) continue;
        auto gIt = world_grids.find(t.grid_id);
        if (gIt == world_grids.end()) continue;

        const BuildGrid& g = gIt->second;
        Vector3 tWorldPos = g.gridToWorld(t.anchor);
        float dist = Vector3Distance(mob.pos, tWorldPos);
        if (dist > maxRange) continue;

        // Считаем сколько стен/фундаментов/блоков перекрывают прямую линию от моба до турели
        int wallsBlocking = 0;
        Vector3 rayDir = Vector3Normalize(Vector3Subtract(tWorldPos, mob.pos));
        int sampleSteps = std::max(1, (int)(dist / 10.0f));
        for (int s = 1; s < sampleSteps; ++s)
        {
            Vector3 samplePt = Vector3Add(mob.pos, Vector3Scale(rayDir, (float)s * 10.0f));
            GridPos gp = g.worldToGrid(samplePt);
            if (gp == t.anchor) continue;
            if (g.foundations.count(gp) || g.blocks.count(gp) || g.drills.count(gp) || g.science_labs.count(gp))
            {
                wallsBlocking++;
            }
        }

        // Оценочное ХП одной стены/фундамента ~ 150 HP
        float wallBreakTime = (wallsBlocking * 150.0f) / myDps;
        float turretKillTime = (float)t.hp / myDps;

        // Вариант А: Идти напрямую и проламывать стены
        float timeDirect = (dist / mySpeed) + wallBreakTime + turretKillTime;
        // Вариант Б: Оббежать стены по флангу (+45% к дистанции пути, без траты времени на ломание стен)
        float timeBypass = (wallsBlocking > 0) ? ((dist * 1.45f) / mySpeed + turretKillTime) : timeDirect;

        bool useBypass = (wallsBlocking > 0 && timeBypass < timeDirect);
        float effectiveTime = useBypass ? timeBypass : timeDirect;

        // Оценка боевой мощи турели (ХП * ДПС турели)
        const TurretType* tType = turret_manager.GetTurretType(t.type_id);
        float turretDps = 25.0f;
        if (tType)
        {
            float avgTDmg = (float)(tType->attack.damage.min_val + tType->attack.damage.max_val) * 0.5f;
            float avgTCnt = (float)(tType->attack.projectile_count.min_val + tType->attack.projectile_count.max_val) * 0.5f;
            turretDps = std::max(10.0f, (avgTDmg * avgTCnt) / std::max(0.1f, tType->attack.GetCooldownSeconds()));
        }
        float targetPower = (float)t.hp * turretDps * (1.0f + wallsBlocking * 0.25f);

        if (effectiveTime < bestScoreTime)
        {
            bestScoreTime = effectiveTime;
            foundAny = true;
            bestKind = MobTargetKind::TURRET;
            bestTurretUid = t.uid;
            bestGridId = t.grid_id;
            bestGridPos = t.anchor;
            bestTargetPos = tWorldPos;
            bestBypass = useBypass;
            bestReqPower = targetPower;
        }
    }

    // 2. Если турелей в радиусе нет — ищем ближайшую стену / фундамент / завод базы
    if (!foundAny)
    {
        for (const auto& gPair : world_grids)
        {
            const BuildGrid& g = gPair.second;
            if (g.is_empty()) continue;
            if (Vector3Distance(mob.pos, g.origin) > maxRange + 250.0f) continue;

            auto checkStruct = [&](GridPos gp, float structHp)
            {
                Vector3 wp = g.gridToWorld(gp);
                float dist = Vector3Distance(mob.pos, wp);
                if (dist > maxRange) return;

                float timeToKill = (dist / mySpeed) + (structHp / myDps);
                if (timeToKill < bestScoreTime)
                {
                    bestScoreTime = timeToKill;
                    foundAny = true;
                    bestKind = MobTargetKind::WALL_OR_BLOCK;
                    bestTurretUid = 0;
                    bestGridId = g.id;
                    bestGridPos = gp;
                    bestTargetPos = wp;
                    bestBypass = false;
                    bestReqPower = structHp * 5.0f;
                }
            };

            for (const auto& fPair : g.foundations) checkStruct(fPair.first, 150.0f);
            for (const auto& bPair : g.blocks)      checkStruct(bPair.first, 250.0f);
            for (const auto& dPair : g.drills)      checkStruct(dPair.first, 200.0f);
            for (const auto& lPair : g.science_labs)checkStruct(lPair.first, 200.0f);
        }
    }

    if (foundAny)
    {
        mob.has_target = true;
        mob.target_is_player = false;
        mob.target_kind = bestKind;
        mob.target_turret_uid = bestTurretUid;
        mob.target_grid_id = bestGridId;
        mob.target_grid_pos = bestGridPos;
        mob.bypass_walls = bestBypass;
        mob.last_known_target_pos = bestTargetPos;
        mob.memory_timer = std::max(type.chase_memory_time, 6.0f);
        outRequiredPower = bestReqPower;
        return true;
    }

    return false;
}

void MobManager::FormOrJoinRaid(MobInstance& leader, const MobType& leaderType, float requiredPower)
{
    if (leader.raid_id == 0)
    {
        leader.raid_id = leader.uid;
        leader.is_raid_leader = true;
        leader.raid_gather_timer = 0.0f;

        // Точка сбора стаи на безопасном расстоянии (110 м от цели в сторону лидера)
        Vector3 fromTarget = Vector3Subtract(leader.pos, leader.last_known_target_pos);
        if (Vector3LengthSqr(fromTarget) < 0.01f) fromTarget = Vector3Scale(leader.forward, -1.0f);
        fromTarget = Vector3Normalize(fromTarget);
        leader.raid_rally_pos = Vector3Add(leader.last_known_target_pos, Vector3Scale(fromTarget, 125.0f));
    }

    float groupPower = (float)std::max(1, leader.hp) * std::max(1.0f, EstimateMobDPS(leaderType));
    float callRadius = std::max(180.0f, leaderType.sense_aggro * 1.8f);

    // Созываем всех подвижных союзников (friendly_ids, у которых скорость != 0)
    for (auto& ally : active_mobs)
    {
        if (ally.uid == leader.uid) continue;
        if (ally.raid_id != 0 && ally.raid_id != leader.raid_id) continue;
        if (!ContainsId(leaderType.friendly_ids, ally.type_id)) continue;

        const MobType* allyType = GetMobType(ally.type_id);
        if (!allyType) continue;

        // Только подвижные мобы (скорость не равна 0)
        if (allyType->run_speed <= 0.0f && allyType->base_speed <= 0.0f)
            continue;

        if (Vector3Distance(leader.pos, ally.pos) > callRadius)
            continue;

        ally.raid_id = leader.raid_id;
        ally.is_raid_leader = false;
        ally.has_target = true;
        ally.target_is_player = false;
        ally.target_kind = leader.target_kind;
        ally.target_turret_uid = leader.target_turret_uid;
        ally.target_grid_id = leader.target_grid_id;
        ally.target_grid_pos = leader.target_grid_pos;
        ally.bypass_walls = leader.bypass_walls;
        ally.last_known_target_pos = leader.last_known_target_pos;
        ally.raid_rally_pos = leader.raid_rally_pos;
        ally.memory_timer = std::max(allyType->chase_memory_time, 8.0f);

        if (leader.state == MobAIState::RAID_GATHERING)
            ally.state = MobAIState::RAID_GATHERING;

        groupPower += (float)std::max(1, ally.hp) * std::max(1.0f, EstimateMobDPS(*allyType));
        if (groupPower >= requiredPower * 1.1f)
            break;
    }

    // Если стая уже набрала достаточную силу — сразу начинаем организованное сближение (RAID_ADVANCE)
    if (groupPower >= requiredPower)
    {
        for (auto& member : active_mobs)
        {
            if (member.raid_id == leader.raid_id)
                member.state = MobAIState::RAID_ADVANCE;
        }
    }
    else
    {
        leader.state = MobAIState::RAID_GATHERING;
    }
}

void MobManager::TriggerRaidAssault(uint64_t raidId, Vector3 alertPos)
{
    if (raidId == 0) return;
    for (auto& m : active_mobs)
    {
        if (m.raid_id != raidId) continue;
        m.state = MobAIState::RAID_ASSAULT;
        m.has_target = true;
        if (Vector3LengthSqr(m.last_known_target_pos) < 0.01f)
            m.last_known_target_pos = alertPos;
    }
}

void MobManager::UpdateRaidsCoordination(float dt)
{
    bool hasAnyRaid = false;
    for (const auto& m : active_mobs)
    {
        if (m.raid_id != 0)
        {
            hasAnyRaid = true;
            break;
        }
    }
    if (!hasAnyRaid)
        return;

    // Группируем участников каждого активного рейда, определяем самого медленного (танка)
    std::unordered_map<uint64_t, std::vector<size_t>> raids;
    for (size_t i = 0; i < active_mobs.size(); ++i)
    {
        if (active_mobs[i].raid_id != 0)
        {
            raids[active_mobs[i].raid_id].push_back(i);
            active_mobs[i].is_raid_tank = false;
        }
    }

    for (auto& rPair : raids)
    {
        auto& indices = rPair.second;
        if (indices.empty()) continue;
// Находим самого медленного (и самого жирного) моба в группе — он назначается танком авангарда
size_t tankIdx = indices[0];
float minSpeed = 1e30f;
int maxHp = -1;
bool anyInGathering = false;
bool anyInAdvance = false;
float maxGatherTimer = 0.0f;
for (size_t idx : indices)
{
MobInstance& m = active_mobs[idx];
const MobType* mt = GetMobType(m.type_id);
float spd = mt ? (mt->run_speed > 0.0f ? mt->run_speed : mt->base_speed) : 10.0f;
if (spd < minSpeed - 0.1f || (std::fabs(spd - minSpeed) <= 0.1f && m.hp > maxHp))
{
minSpeed = spd;
maxHp = m.hp;
tankIdx = idx;
}
if (m.state == MobAIState::RAID_GATHERING)
{
anyInGathering = true;
m.raid_gather_timer += dt;
maxGatherTimer = std::max(maxGatherTimer, m.raid_gather_timer);
}
if (m.state == MobAIState::RAID_ADVANCE)
anyInAdvance = true;
}
active_mobs[tankIdx].is_raid_tank = true;
// Если стая собиралась дольше 5.5 секунд — выдвигаемся тем составом, который успел собраться
if (anyInGathering && maxGatherTimer >= 5.5f)
{
for (size_t idx : indices)
active_mobs[idx].state = MobAIState::RAID_ADVANCE;
anyInAdvance = true;
}
// Проверяем, не пора ли передовому танку подать сигнал к общему штурму (подошёл близко к цели)
if (anyInAdvance)
{
MobInstance& tank = active_mobs[tankIdx];
float distToTarget = Vector3Distance(tank.pos, tank.last_known_target_pos);
if (distToTarget <= 45.0f)
{
TriggerRaidAssault(rPair.first, tank.last_known_target_pos);
}
}
}
}
void MobManager::UpdateMobAI(size_t mobIndex, MobInstance& mob, const MobType& type, const MobUpdateContext& ctx, MobUpdateResult& outResult, MobAIScratch* scratch)
{
    (void)outResult;
    float dt = ctx.dt;
    if (mob.hit_flash_timer > 0.0f)
        mob.hit_flash_timer = std::max(0.0f, mob.hit_flash_timer - dt);
    for (int i = 0; i < 3; ++i)
    {
        if (mob.attack_cooldowns[i] > 0.0f)
            mob.attack_cooldowns[i] = std::max(0.0f, mob.attack_cooldowns[i] - dt);
    }


    mob.sense_timer -= dt;
    bool runFullSensorScan = (mob.sense_timer <= 0.0f);
    if (runFullSensorScan)
    {
        mob.sense_timer = 0.20f + RandFloat(0.0f, 0.08f);

        bool foundFear = false;
        Vector3 fearPos = { 0.0f, 0.0f, 0.0f };
        float bestFearDist = type.sense_fear;
        float distToPlayer = Vector3Distance(mob.pos, ctx.player_pos);
        if (type.sense_fear > 0.0f && ContainsId(type.fear_ids, 0) && distToPlayer <= bestFearDist)
        {
            foundFear = true;
            fearPos = ctx.player_pos;
            bestFearDist = distToPlayer;
        }
        if (type.sense_fear > 0.0f && !type.fear_ids.empty())
        {
            for (const auto& other : active_mobs)
            {
                if (other.uid == mob.uid) continue;
                if (!ContainsId(type.fear_ids, other.type_id)) continue;
                float d = Vector3Distance(mob.pos, other.pos);
                if (d <= bestFearDist)
                {
                    foundFear = true;
                    fearPos = other.pos;
                    bestFearDist = d;
                }
            }
        }
        if (foundFear)
        {
            mob.state = MobAIState::FLEE;
            mob.has_target = false;
            Vector3 away = Vector3Subtract(mob.pos, fearPos);
            if (Vector3LengthSqr(away) < 0.001f) away = mob.forward;
            away = Vector3Normalize(away);
            if (type.run_speed > 0.0f)
            {
                mob.vel = Vector3Scale(away, type.run_speed);
                mob.pos = Vector3Add(mob.pos, Vector3Scale(mob.vel, dt));
                SnapMobToSurfaceOrSpace(mob, type);
                UpdateOrientation(mob, away, mob.up, dt);
            }
            return;
        }

        bool hasHealAttack = false;
        for (const auto& atk : type.attacks)
        {
            if (atk.enabled && atk.damage.min_val < 0)
                hasHealAttack = true;
        }

        bool foundEnemy = false;
        bool enemyIsPlayer = false;
        uint64_t enemyMobUid = 0;
        Vector3 enemyPos = { 0.0f, 0.0f, 0.0f };
        float bestTargetDist = 1e30f;

        if (type.sense_aggro > 0.0f && ContainsId(type.aggressive_ids, 0) && distToPlayer <= type.sense_aggro)
        {
            foundEnemy = true;
            enemyIsPlayer = true;
            enemyPos = ctx.player_pos;
            bestTargetDist = distToPlayer;
        }

        for (const auto& other : active_mobs)
        {
            // Само-цель (для авто-спавна ульем) выбирается только если поблизости нет реальных врагов (игрока)
            bool isSelf = (other.uid == mob.uid);
            if (isSelf && !ContainsId(type.aggressive_ids, type.id))
                continue;

            float d = isSelf ? (type.sense_aggro * 0.99f) : Vector3Distance(mob.pos, other.pos);

            if (type.sense_aggro > 0.0f && ContainsId(type.aggressive_ids, other.type_id) && d <= type.sense_aggro)
            {
                if (d < bestTargetDist)
                {
                    foundEnemy = true;
                    enemyIsPlayer = false;
                    enemyMobUid = other.uid;
                    enemyPos = other.pos;
                    bestTargetDist = d;
                }
            }
            else if (hasHealAttack && type.sense_friendly > 0.0f && ContainsId(type.friendly_ids, other.type_id) && d <= type.sense_friendly)
            {
                const MobType* otherType = GetMobType(other.type_id);
                if (otherType && otherType->max_hp > 0 && other.hp < otherType->max_hp && d < bestTargetDist)
                {
                    foundEnemy = true;
                    enemyIsPlayer = false;
                    enemyMobUid = other.uid;
                    enemyPos = other.pos;
                    bestTargetDist = d;
                }
            }
        }

        if (foundEnemy)
        {
            mob.has_target = true;
            mob.target_is_player = enemyIsPlayer;
            mob.target_kind = enemyIsPlayer ? MobTargetKind::PLAYER : MobTargetKind::MOB;
            mob.target_mob_uid = enemyMobUid;
            mob.last_known_target_pos = enemyPos;
            mob.memory_timer = type.chase_memory_time;
        }
        else
        {
            // Если живых врагов рядом нет — проверяем турели и стены базы в радиусе агра
            float reqPower = 0.0f;
            if (EvaluateBestBaseTarget(mob, type, reqPower))
            {
                float myPower = (float)std::max(1, mob.hp) * std::max(1.0f, EstimateMobDPS(type));
                // Если в соло сил не хватает и моб подвижный — организуем рейд с сородичами
                if (myPower < reqPower && (type.run_speed > 0.0f || type.base_speed > 0.0f) && mob.state != MobAIState::RAID_ASSAULT)
                {
                    if (scratch)
                        scratch->raid_requests.push_back({ mobIndex, reqPower });
                    else
                        FormOrJoinRaid(mob, type, reqPower);
                }
                else if (mob.raid_id == 0)
                {
                    mob.state = MobAIState::CHASE;
                }
            }
        }
    }

    // Между тиками сенсора сопровождаем уже захваченную цель (поиск моба по UID за O(1))
    if (mob.has_target)
    {
        if (mob.target_kind == MobTargetKind::PLAYER)
        {
            mob.last_known_target_pos = ctx.player_pos;
        }
        else if (mob.target_kind == MobTargetKind::MOB)
        {
            bool stillAlive = false;
            auto tIt = uid_to_index.find(mob.target_mob_uid);
            if (tIt != uid_to_index.end() && tIt->second < active_mobs.size() && active_mobs[tIt->second].uid == mob.target_mob_uid)
            {
                mob.last_known_target_pos = active_mobs[tIt->second].pos;
                stillAlive = true;
            }
            if (!stillAlive)
                mob.memory_timer = 0.0f;
        }
        else if (mob.target_kind == MobTargetKind::TURRET)
        {
            bool turretAlive = false;
            for (const auto& t : turret_manager.GetAllTurrets())
            {
                if (t.uid == mob.target_turret_uid && t.hp > 0)
                {
                    turretAlive = true;
                    break;
                }
            }
            if (!turretAlive)
                mob.memory_timer = 0.0f;
        }

        else if (mob.target_kind == MobTargetKind::WALL_OR_BLOCK)
        {
            auto gIt = world_grids.find(mob.target_grid_id);
            if (gIt == world_grids.end() ||
                (!gIt->second.foundations.count(mob.target_grid_pos) &&
                 !gIt->second.blocks.count(mob.target_grid_pos) &&
                 !gIt->second.drills.count(mob.target_grid_pos) &&
                 !gIt->second.science_labs.count(mob.target_grid_pos)))
            {
                mob.memory_timer = 0.0f;
            }
        }

        mob.memory_timer -= dt;
        if (mob.memory_timer <= 0.0f)
        {
            mob.has_target = false;
            mob.target_kind = MobTargetKind::NONE;
            mob.raid_id = 0;
            mob.is_raid_leader = false;
            mob.is_raid_tank = false;
        }
    }

// В бою (CHASE / RETREAT_HIT_AND_RUN) и при побеге (FLEE) радиус max_wander_radius не ограничивает движение.
// Ограничение зоны действует только в мирном состоянии (патруль / АФК).
if (mob.state == MobAIState::RETREAT_HIT_AND_RUN && mob.has_target)
{
    float dist = Vector3Distance(mob.pos, mob.last_known_target_pos);
    if (dist >= mob.hit_and_run_target_dist || type.run_speed <= 0.0f)
    {
        mob.state = MobAIState::CHASE;
    }
    else
    {
        Vector3 away = Vector3Subtract(mob.pos, mob.last_known_target_pos);
        if (Vector3LengthSqr(away) < 0.001f) away = Vector3Scale(mob.forward, -1.0f);
        away = Vector3Normalize(away);

        mob.vel = Vector3Scale(away, type.run_speed);
        mob.pos = Vector3Add(mob.pos, Vector3Scale(mob.vel, dt));
        SnapMobToSurfaceOrSpace(mob, type);
        UpdateOrientation(mob, away, mob.up, dt);
        return;
    }
}
    // Специальная логика движения для фаз сбора и тактического сближения рейда
    if (mob.has_target && mob.raid_id > 0 && (mob.state == MobAIState::RAID_GATHERING || mob.state == MobAIState::RAID_ADVANCE))
    {
        if (mob.state == MobAIState::RAID_GATHERING)
        {
            // Летим/идём в точку сбора стаи и ждём сородичей
            Vector3 toRally = Vector3Subtract(mob.raid_rally_pos, mob.pos);
            float distRally = Vector3Length(toRally);
            if (distRally > 12.0f && type.run_speed > 0.0f)
            {
                Vector3 dir = Vector3Scale(toRally, 1.0f / distRally);
                Vector3 smartDir = ComputeSmartSteering(mob, type, dir, distRally, false, dt);
                mob.vel = Vector3Scale(smartDir, type.run_speed);
                mob.pos = Vector3Add(mob.pos, Vector3Scale(mob.vel, dt));
                SnapMobToSurfaceOrSpace(mob, type);
                ResolveWorldObstaclesCollision(mob, type);
                UpdateOrientation(mob, smartDir, mob.up, dt);
            }
            else
            {
                // На точке сбора смотрим в сторону цели и ждём остальных
                Vector3 lookDir = Vector3Normalize(Vector3Subtract(mob.last_known_target_pos, mob.pos));
                UpdateOrientation(mob, lookDir, mob.up, dt);
                mob.vel = { 0.0f, 0.0f, 0.0f };
            }
            return;
        }
        else if (mob.state == MobAIState::RAID_ADVANCE)
        {
            // Находим танка (самого медленного в группе) и его скорость
            float slowestSpeed = type.run_speed > 0.0f ? type.run_speed : type.base_speed;
            Vector3 tankPos = mob.pos;
            for (const auto& member : active_mobs)
            {
                if (member.raid_id != mob.raid_id) continue;
                const MobType* mType = GetMobType(member.type_id);
                if (mType)
                {
                    float s = mType->run_speed > 0.0f ? mType->run_speed : mType->base_speed;
                    if (s > 0.0f && s < slowestSpeed) slowestSpeed = s;
                }
                if (member.is_raid_tank)
                    tankPos = member.pos;
            }

            Vector3 toTarget = Vector3Subtract(mob.last_known_target_pos, mob.pos);
            float distToTarget = Vector3Length(toTarget);
            Vector3 dirToTarget = (distToTarget > 0.001f) ? Vector3Scale(toTarget, 1.0f / distToTarget) : mob.forward;

            // Если моб НЕ танк — он держится в эшелоне позади танка на 14 метров, чтобы танк принял первый удар
            Vector3 formationGoal = mob.last_known_target_pos;
            if (!mob.is_raid_tank)
            {
                Vector3 backFromTank = Vector3Subtract(tankPos, Vector3Scale(dirToTarget, 14.0f));
                formationGoal = backFromTank;
            }

            Vector3 toGoal = Vector3Subtract(formationGoal, mob.pos);
            float distGoal = Vector3Length(toGoal);
            if (distGoal > 2.5f && slowestSpeed > 0.0f)
            {
                Vector3 moveDir = Vector3Scale(toGoal, 1.0f / distGoal);
                Vector3 smartDir = ComputeSmartSteering(mob, type, moveDir, distGoal, false, dt);
                mob.vel = Vector3Scale(smartDir, slowestSpeed);
                mob.pos = Vector3Add(mob.pos, Vector3Scale(mob.vel, dt));
                SnapMobToSurfaceOrSpace(mob, type);
                ResolveWorldObstaclesCollision(mob, type);
                UpdateOrientation(mob, smartDir, mob.up, dt);
            }
            return;
        }
    }

    if (mob.has_target)
    {
        Vector3 toTarget = Vector3Subtract(mob.last_known_target_pos, mob.pos);
        float distToTarget = Vector3Length(toTarget);
        Vector3 dirToTarget = (distToTarget > 0.001f) ? Vector3Scale(toTarget, 1.0f / distToTarget) : mob.forward;
    UpdateOrientation(mob, dirToTarget, mob.up, dt);
    bool inAnyAttackRange = false;
    for (int s = 0; s < 3; ++s)
    {
        const MobAttackConfig& slot = type.attacks[s];
        if (!slot.enabled) continue;
        if (distToTarget >= slot.trigger_min_dist && distToTarget <= slot.trigger_max_dist)
        {
            inAnyAttackRange = true;
                if (mob.attack_cooldowns[s] <= 0.0f)
                {
                    ExecuteAttack(mob, type, s, mob.last_known_target_pos, ctx, scratch);
                }

        }
    }
        if (inAnyAttackRange)
        {
            mob.state = MobAIState::ATTACK;
            // Даже на дистанции атаки поддерживаем мягкое разделение, чтобы ближники не слипались в 1 точку
            Vector3 sepDir = ComputeSmartSteering(mob, type, dirToTarget, 0.0f, false, dt);
            Vector3 lateral = Vector3Subtract(sepDir, Vector3Scale(dirToTarget, Vector3DotProduct(sepDir, dirToTarget)));
            if (Vector3LengthSqr(lateral) > 0.01f && type.base_speed > 0.0f)
            {
                mob.pos = Vector3Add(mob.pos, Vector3Scale(lateral, type.base_speed * 0.45f * dt));
                SnapMobToSurfaceOrSpace(mob, type);
                ResolveWorldObstaclesCollision(mob, type);
            }
            mob.vel = { 0.0f, 0.0f, 0.0f };
        }
        else
        {
            mob.state = MobAIState::CHASE;
            if (type.run_speed > 0.0f)
            {
                Vector3 smartDir = ComputeSmartSteering(mob, type, dirToTarget, distToTarget, true, dt);
                mob.vel = Vector3Scale(smartDir, type.run_speed);
                mob.pos = Vector3Add(mob.pos, Vector3Scale(mob.vel, dt));
                SnapMobToSurfaceOrSpace(mob, type);
                ResolveWorldObstaclesCollision(mob, type);
                UpdateOrientation(mob, smartDir, mob.up, dt);
            }
        }
        return;
    }
    if (type.max_wander_radius > 0.0f && Vector3Distance(mob.pos, mob.spawn_pos) > type.max_wander_radius)
    {
        mob.state = MobAIState::RETURN_TO_SPAWN;
        if (type.base_speed > 0.0f)
        {
            Vector3 toSpawn = Vector3Normalize(Vector3Subtract(mob.spawn_pos, mob.pos));
            Vector3 smartDir = ComputeSmartSteering(mob, type, toSpawn, Vector3Distance(mob.pos, mob.spawn_pos), false, dt);
            mob.vel = Vector3Scale(smartDir, type.run_speed > 0.0f ? type.run_speed : type.base_speed);
            mob.pos = Vector3Add(mob.pos, Vector3Scale(mob.vel, dt));
            SnapMobToSurfaceOrSpace(mob, type);
            ResolveWorldObstaclesCollision(mob, type);
            UpdateOrientation(mob, smartDir, mob.up, dt);
        }
        return;
    }

if (type.base_speed <= 0.0f)
{
mob.state = MobAIState::IDLE;
mob.vel = { 0.0f, 0.0f, 0.0f };
return;
}
    if (type.max_wander_radius > 0.0f)
    {
        mob.state = MobAIState::PATROL;
        if (!mob.has_patrol_target)
        {
            mob.current_patrol_target = GenerateRandomPatrolPoint(mob, type);
            mob.has_patrol_target = true;
            float distToTarget = Vector3Distance(mob.pos, mob.current_patrol_target);
            mob.sector_travel_timer = 0.0f;
            float rawTime = std::round((distToTarget / std::max(0.1f, type.base_speed)) * 1.2f);
            mob.sector_max_travel_time = std::max(2.0f, rawTime);
            mob.dwell_timer = 0.0f;
        }

        float distToCenter = Vector3Distance(mob.pos, mob.current_patrol_target);
        if (distToCenter <= 3.5f)
        {
            mob.vel = { 0.0f, 0.0f, 0.0f };
            mob.dwell_timer += dt;
            if (mob.dwell_timer >= 1.0f)
            {
                mob.dwell_timer = 0.0f;
                mob.has_patrol_target = false;
            }
        }
        else
        {
            mob.sector_travel_timer += dt;
            if (mob.sector_travel_timer > mob.sector_max_travel_time)
            {
                mob.sector_travel_timer = 0.0f;
                mob.has_patrol_target = false;
            }
            else
            {
                Vector3 moveDir = Vector3Normalize(Vector3Subtract(mob.current_patrol_target, mob.pos));
                Vector3 smartDir = ComputeSmartSteering(mob, type, moveDir, distToCenter, false, dt);
                mob.vel = Vector3Scale(smartDir, type.base_speed);
                mob.pos = Vector3Add(mob.pos, Vector3Scale(mob.vel, dt));
                SnapMobToSurfaceOrSpace(mob, type);
                ResolveWorldObstaclesCollision(mob, type);
                UpdateOrientation(mob, smartDir, mob.up, dt);
            }
        }
        return;
    }

    mob.state = MobAIState::PATROL;
    mob.dwell_timer -= dt;
    if (mob.dwell_timer <= 0.0f)
    {
        mob.dwell_timer = RandFloat(3.0f, 7.0f);
        Vector3 randTurn = { RandFloat(-1.0f, 1.0f), RandFloat(-0.4f, 0.4f), RandFloat(-1.0f, 1.0f) };
        Vector3 newDir = Vector3Normalize(Vector3Add(mob.forward, randTurn));
        UpdateOrientation(mob, newDir, mob.up, 1.0f);
    }
    Vector3 smartFreeDir = ComputeSmartSteering(mob, type, mob.forward, 50.0f, false, dt);
    mob.vel = Vector3Scale(smartFreeDir, type.base_speed);
    mob.pos = Vector3Add(mob.pos, Vector3Scale(mob.vel, dt));
    SnapMobToSurfaceOrSpace(mob, type);
    ResolveWorldObstaclesCollision(mob, type);
    UpdateOrientation(mob, smartFreeDir, mob.up, dt);

}
void MobManager::UpdateProjectiles(const MobUpdateContext& ctx, MobUpdateResult& outResult)
{
float dt = ctx.dt;
for (size_t i = 0; i < projectiles.size(); )
{
MobProjectile& proj = projectiles[i];
float stepDist = proj.speed * dt;
Vector3 prevPos = proj.pos;
proj.pos = Vector3Add(proj.pos, Vector3Scale(proj.dir, stepDist));
proj.traveled_distance += stepDist;
        bool destroyProj = (proj.traveled_distance >= proj.max_distance);
        if (!destroyProj && IsPointInsideAnyPlanet(proj.pos, -0.5f))
            destroyProj = true;

        // Проверка попадания вражеских снарядов по турелям и постройкам/стенам базы
        if (!destroyProj && proj.damage > 0)
        {
            if (turret_manager.DamageTurretAtWorldPos(proj.pos, proj.radius, proj.damage))
            {
                destroyProj = true;
            }
            else
            {
                for (const auto& gPair : world_grids)
                {
                    const BuildGrid& g = gPair.second;
                    if (g.is_empty() || Vector3DistanceSqr(proj.pos, g.origin) > 300.0f * 300.0f)
                        continue;

                    GridPos gp = g.worldToGrid(proj.pos);
                    if (g.foundations.count(gp) || g.blocks.count(gp) || g.drills.count(gp) || g.science_labs.count(gp) || g.conveyors.count(gp))
                    {
                        MobDamageBuildingEvent bEv;
                        bEv.attacker_uid = proj.owner_mob_uid;
                        bEv.grid_id = g.id;
                        bEv.grid_pos = gp;
                        bEv.damage = proj.damage;
                        bEv.hit_pos = proj.pos;
                        outResult.building_damage_events.push_back(bEv);
                        destroyProj = true;
                        break;
                    }
                }
            }
        }

if (!destroyProj && proj.owner_type_id != 0)
{
float hitR = ctx.player_radius + proj.radius;
if (Vector3DistanceSqr(proj.pos, ctx.player_pos) <= hitR * hitR)
{

MobDamagePlayerEvent ev;
ev.attacker_uid = proj.owner_mob_uid;
ev.attacker_type_id = proj.owner_type_id;
ev.damage = proj.damage;
ev.hit_pos = proj.pos;
outResult.player_damage_events.push_back(ev);
if (proj.damage > 0)
{
for (auto& owner : active_mobs)
{
if (owner.uid != proj.owner_mob_uid) continue;
const MobType* ownerType = GetMobType(owner.type_id);
if (!ownerType) break;
int act = ownerType->on_hit_action.action_id;
if (act >= 1 && act <= 3)
{
ExecuteAttack(owner, *ownerType, act - 1, ctx.player_pos, ctx);
}
else if (act == 4)
{
owner.state = MobAIState::RETREAT_HIT_AND_RUN;
owner.hit_and_run_target_dist = ownerType->on_hit_action.retreat_dist.Roll();
}
break;
}
}
destroyProj = true;
}
}
if (!destroyProj)
{
const MobType* ownerType = GetMobType(proj.owner_type_id);
for (size_t m = 0; m < active_mobs.size(); ++m)
{
MobInstance& targetMob = active_mobs[m];
if (targetMob.uid == proj.owner_mob_uid)
continue;
const MobType* targetType = GetMobType(targetMob.type_id);
if (!targetType)
continue;
if (ownerType)
{
bool isFriendly = ContainsId(ownerType->friendly_ids, targetMob.type_id);
if (proj.damage < 0 && !isFriendly) continue;
if (proj.damage > 0 && isFriendly) continue;
}
if (CheckSegmentHitbox(targetMob, *targetType, prevPos, proj.pos, proj.radius))
{
uint64_t hitTargetUid = targetMob.uid;
Vector3 hitTargetPos = targetMob.pos;
bool isPlayerProj = (proj.owner_type_id == 0);
DamageMob(hitTargetUid, proj.damage, proj.pos, &outResult, isPlayerProj);
if (proj.damage > 0 && ownerType)
{
for (auto& owner : active_mobs)
{
if (owner.uid != proj.owner_mob_uid) continue;
int act = ownerType->on_hit_action.action_id;
if (act >= 1 && act <= 3)
{
ExecuteAttack(owner, *ownerType, act - 1, hitTargetPos, ctx);
}
else if (act == 4)
{
owner.state = MobAIState::RETREAT_HIT_AND_RUN;
owner.hit_and_run_target_dist = ownerType->on_hit_action.retreat_dist.Roll();
}
break;
}
}
destroyProj = true;
break;
}
}
}
if (destroyProj)
{
if (proj.summon_mob_id > 0 && proj.summon_trigger == 2)
{
TrySummonFromAttack(proj.summon_mob_id, proj.pos, proj.owner_mob_uid, ctx.max_active_mobs, ctx.max_summoned_per_mob);
}
projectiles.erase(projectiles.begin() + (ptrdiff_t)i);
}
else
++i;
}
}
void MobManager::UpdateAutoSpawn(const MobUpdateContext& ctx)
{
if (!ctx.enable_auto_spawn || type_id_list.empty())
return;
if ((int)active_mobs.size() >= ctx.max_active_mobs)
return;
auto_spawn_timer -= ctx.dt;
if (auto_spawn_timer > 0.0f)
return;
auto_spawn_timer = 0.8f;
int playerPlanet = GetPlanetAtWorldPos(ctx.player_pos);
MobEnvironment targetEnv = (playerPlanet >= 0) ? MobEnvironment::PLANET : MobEnvironment::SPACE;
std::vector<const MobType*> candidates;
float totalWeight = 0.0f;
for (int id : type_id_list)
{
const MobType* t = GetMobType(id);
if (!t || t->env != targetEnv)
continue;
if (t->spawn_config.spawn_frequency <= 0.0f)
continue;
if (!t->spawn_config.biome_ids.empty() && ctx.current_biome_id >= 0)
{
if (!ContainsId(t->spawn_config.biome_ids, ctx.current_biome_id))
continue;
}
candidates.push_back(t);
totalWeight += t->spawn_config.spawn_frequency;
}
if (candidates.empty() || totalWeight <= 0.0f)
return;
float roll = RandFloat(0.0f, totalWeight);
const MobType* chosenType = candidates.back();
float accum = 0.0f;
for (const MobType* cand : candidates)
{
accum += cand->spawn_config.spawn_frequency;
if (roll <= accum)
{
chosenType = cand;
break;
}
}
    float simLimit = (ctx.mob_simulation_dist > 0.0f) ? ctx.mob_simulation_dist : ctx.max_render_dist;
    float minD = std::max(30.0f, ctx.auto_spawn_min_dist);
    float maxD = std::max(minD + 20.0f, std::min(ctx.auto_spawn_max_dist, simLimit * 0.85f));
    float dist = RandFloat(minD, maxD);

    // Определяем вектор курса игрока (в первую очередь по его скорости полёта, иначе по направлению камеры)
    Vector3 forwardHint = { 0.0f, 0.0f, 0.0f };
    static Vector3 prevPlayerPos = ctx.player_pos;
    static bool hasPrevPlayerPos = false;
    if (hasPrevPlayerPos)
    {
        Vector3 moveDelta = Vector3Subtract(ctx.player_pos, prevPlayerPos);
        if (Vector3LengthSqr(moveDelta) > 0.01f)
            forwardHint = Vector3Normalize(moveDelta);
    }
    prevPlayerPos = ctx.player_pos;
    hasPrevPlayerPos = true;

    Vector3 randDir = { RandFloat(-1.0f, 1.0f), RandFloat(-1.0f, 1.0f), RandFloat(-1.0f, 1.0f) };
    if (Vector3LengthSqr(randDir) < 0.001f) randDir = { 1.0f, 0.0f, 0.0f };
    randDir = Vector3Normalize(randDir);

    // 80% спавна направляем в переднюю полусферу (конус ~75° по курсу полёта игрока), 20% — вокруг игрока
    if (Vector3LengthSqr(forwardHint) > 0.001f && RandFloat(0.0f, 1.0f) < 0.80f)
    {
        if (Vector3DotProduct(randDir, forwardHint) < 0.0f)
            randDir = Vector3Scale(randDir, -1.0f);

        // Смещаем ближе к курсу движения, чтобы мобы регулярно попадались на пути
        randDir = Vector3Normalize(Vector3Add(Vector3Scale(forwardHint, 1.35f), randDir));
    }

    Vector3 groupCenter = Vector3Add(ctx.player_pos, Vector3Scale(randDir, dist));

int groupCount = std::clamp(chosenType->spawn_config.spawn_group_size.Roll(), 1, 5);
for (int g = 0; g < groupCount; ++g)
{
if ((int)active_mobs.size() >= ctx.max_active_mobs)
break;
Vector3 offset = { 0.0f, 0.0f, 0.0f };
if (g > 0)
{
float angle = (float)g * (2.0f * PI / (float)groupCount) + RandFloat(-0.35f, 0.35f);
float spreadR = RandFloat(3.5f, 8.5f);
offset = { std::cos(angle) * spreadR, RandFloat(-2.0f, 2.0f), std::sin(angle) * spreadR };
}
SpawnMob(chosenType->id, Vector3Add(groupCenter, offset), 0);
}
}
MobUpdateResult MobManager::Update(const MobUpdateContext& ctx)
{
MobUpdateResult result;
if (ctx.dt <= 0.0f)
return result;
    float simDist = std::max(100.0f, ctx.mob_simulation_dist);
    float simDistSq = simDist * simDist;

    // Если чанковый стриминг выключен — удаляем мобов за пределами дистанции симуляции / деспавна.
    // При use_chunk_streaming == true выгрузкой и сохранением в saved_chunk_mobs управляет менеджер чанков.
    if (!ctx.use_chunk_streaming)
    {
        float effectiveDespawn = std::max(ctx.despawn_radius, simDist * 1.25f);
        float effectiveDespawnSq = effectiveDespawn * effectiveDespawn;
        for (size_t i = 0; i < active_mobs.size(); )
        {
            if (Vector3DistanceSqr(active_mobs[i].pos, ctx.player_pos) > effectiveDespawnSq)
            {
                uid_to_index.erase(active_mobs[i].uid);
                if (i + 1 < active_mobs.size())
                {
                    active_mobs[i] = std::move(active_mobs.back());
                    uid_to_index[active_mobs[i].uid] = i;
                }
                active_mobs.pop_back();
            }
            else
            {
                ++i;
            }
        }
    }

    // Перестраиваем Spatial Hash Grid (40x40x40 м), uid_to_index и sim_mob_indices за один линейный проход O(N)
    for (auto& kv : spatial_grid)
        kv.second.clear();
    uid_to_index.clear();
    uid_to_index.reserve(active_mobs.size());

    sim_mob_indices.clear();
    if (sim_mob_indices.capacity() < active_mobs.size())
        sim_mob_indices.reserve(active_mobs.size());

    for (size_t i = 0; i < active_mobs.size(); ++i)
    {
        uid_to_index[active_mobs[i].uid] = i;
        spatial_grid[WorldToMobSpatialCell(active_mobs[i].pos)].push_back(i);

        if (Vector3DistanceSqr(active_mobs[i].pos, ctx.player_pos) <= simDistSq)
            sim_mob_indices.push_back(i);
    }

    // Прогреваем кэш границ и solid_cells всех непустых платформ в главном потоке до запуска многопоточного ИИ
    for (auto& gPair : world_grids)
    {
        if (!gPair.second.is_empty())
        {
            GridPos bMin, bMax;
            gPair.second.get_local_bounds(bMin, bMax);
        }
    }

    // Координация групповых рейдов (определение танка авангарда, скорости группы и сигнала к штурму)
    UpdateRaidsCoordination(ctx.dt);

    // Обновление ИИ мобов внутри дистанции симуляции (параллельно через g_jobSystem при >= 16 мобах)
    if (sim_mob_indices.size() >= 16)
    {
        size_t workerCount = std::max<size_t>(1, g_jobSystem.GetWorkerCount());
        if (ai_scratch_pool.size() < workerCount + 1)
            ai_scratch_pool.resize(workerCount + 1);

        g_jobSystem.ParallelFor(sim_mob_indices.size(), [&](size_t idx, size_t workerId)
        {
            MobAIScratch& scratch = ai_scratch_pool[workerId % ai_scratch_pool.size()];
            size_t mobIdx = sim_mob_indices[idx];
            const MobType* type = GetMobType(active_mobs[mobIdx].type_id);
            if (!type) return;
            UpdateMobAI(mobIdx, active_mobs[mobIdx], *type, ctx, result, &scratch);
        });

        // Сливаем отложенные звуки, проджектайлы, спавны миньонов и запросы рейдов в главном потоке
        for (auto& scratch : ai_scratch_pool)
        {
            for (const auto& snd : scratch.sounds_to_play)
                PlayCachedSound(snd);

            for (auto& proj : scratch.spawned_projectiles)
            {
                proj.id = next_proj_uid++;
                projectiles.push_back(std::move(proj));
            }

            for (const auto& sum : scratch.pending_summons)
                TrySummonFromAttack(sum.summon_mob_id, sum.spawn_pos, sum.summoner_uid, ctx.max_active_mobs, ctx.max_summoned_per_mob);

            for (const auto& req : scratch.raid_requests)
            {
                if (req.mob_index < active_mobs.size())
                {
                    const MobType* lType = GetMobType(active_mobs[req.mob_index].type_id);
                    if (lType)
                        FormOrJoinRaid(active_mobs[req.mob_index], *lType, req.required_power);
                }
            }
            scratch.Clear();
        }
    }
    else
    {
        for (size_t mobIdx : sim_mob_indices)
        {
            const MobType* type = GetMobType(active_mobs[mobIdx].type_id);
            if (!type) continue;
            UpdateMobAI(mobIdx, active_mobs[mobIdx], *type, ctx, result, nullptr);
        }
    }

    // Обновление снарядов (только если в мире есть активные проджектайлы)
    if (!projectiles.empty())
    {
        UpdateProjectiles(ctx, result);
    }

    // Обновление всплывающих индикаторов урона/лечения (только если список не пуст)
    if (!floating_texts.empty())
    {
        for (size_t i = 0; i < floating_texts.size(); )
        {
            floating_texts[i].timer += ctx.dt;
            floating_texts[i].pos.y += ctx.dt * 1.6f;
            if (floating_texts[i].timer >= floating_texts[i].max_time)
            {
                if (i + 1 < floating_texts.size())
                    floating_texts[i] = std::move(floating_texts.back());
                floating_texts.pop_back();
            }
            else
            {
                ++i;
            }
        }
    }

// Автоспавн вокруг игрока (если не переопределено внешним чанковым спавнером)
UpdateAutoSpawn(ctx);
return result;
}
void MobManager::Draw3D(const Camera3D& cam, float enemyRenderDist) const
{
    float renderLimit = std::max(50.0f, enemyRenderDist);
    float renderLimitSq = renderLimit * renderLimit;
    constexpr float TEMP_VISUAL_SCALE = 5.0f;

    for (const auto& mob : active_mobs)
    {
        const MobType* type = GetMobType(mob.type_id);
        if (!type) continue;

        float boundingRadius = GetMobBoundingRadius(*type) * TEMP_VISUAL_SCALE;
        if (!IsSphereInFrustum(cam, mob.pos, boundingRadius))
            continue;

        if (Vector3DistanceSqr(cam.position, mob.pos) > renderLimitSq)
            continue;
        Color tint = (mob.hit_flash_timer > 0.0f && type->max_hp > 0) ? RED : WHITE;
        Model* mdl = nullptr;
        if (!type->model_path.empty() && type->model_path != "none")
        {
            auto it = model_cache.find(type->model_path);
            if (it != model_cache.end() && it->second.meshCount > 0)
                mdl = const_cast<Model*>(&it->second);
        }

        if (mdl)
        {
            if (mob.hit_flash_timer <= 0.0f || type->max_hp == 0)
            {
                Matrix matScale = MatrixScale(TEMP_VISUAL_SCALE, TEMP_VISUAL_SCALE, TEMP_VISUAL_SCALE);
                Matrix matRot = QuaternionToMatrix(mob.orientation);
                Matrix matTrans = MatrixTranslate(mob.pos.x, mob.pos.y, mob.pos.z);
                Matrix fullMat = MatrixMultiply(MatrixMultiply(matScale, matRot), matTrans);
                g_instancedBatcher.Submit(mdl, fullMat, mob.pos, boundingRadius, cam);
            }
            else
            {
                Vector3 axis = { 0.0f, 1.0f, 0.0f };
                float angle = 0.0f;
                QuaternionToAxisAngle(mob.orientation, &axis, &angle);
                DrawModelEx(*mdl, mob.pos, axis, angle * RAD2DEG, Vector3{ TEMP_VISUAL_SCALE, TEMP_VISUAL_SCALE, TEMP_VISUAL_SCALE }, tint);
            }
        }
        else
        {
            auto EnsureSphereModel = [](Model& mdl, Color col) -> Model*
            {
                if (mdl.meshCount == 0)
                {
                    mdl = LoadModelFromMesh(GenMeshSphere(1.0f, 10, 10));
                    if (mdl.meshCount > 0 && mdl.materialCount > 0)
                        mdl.materials[0].maps[MATERIAL_MAP_DIFFUSE].color = col;
                }
                return (mdl.meshCount > 0) ? &mdl : nullptr;
            };

            auto EnsureCubeModel = [](Model& mdl, Color col) -> Model*
            {
                if (mdl.meshCount == 0)
                {
                    mdl = LoadModelFromMesh(GenMeshCube(1.0f, 1.0f, 1.0f));
                    if (mdl.meshCount > 0 && mdl.materialCount > 0)
                        mdl.materials[0].maps[MATERIAL_MAP_DIFFUSE].color = col;
                }
                return (mdl.meshCount > 0) ? &mdl : nullptr;
            };

            if (type->hitbox_type == MobHitboxType::SPHERE)
            {
                Model* sphereMdl = (type->max_hp == 0)
                    ? EnsureSphereModel(fallback_sphere_purple_model, PURPLE)
                    : EnsureSphereModel(fallback_sphere_red_model, RED);

                if (sphereMdl)
                {
                    float r = type->hitbox_radius * TEMP_VISUAL_SCALE;
                    Matrix matScale = MatrixScale(r, r, r);
                    Matrix matTrans = MatrixTranslate(mob.pos.x, mob.pos.y, mob.pos.z);
                    Matrix fullMat = MatrixMultiply(matScale, matTrans);
                    g_instancedBatcher.Submit(sphereMdl, fullMat, mob.pos, boundingRadius, cam);
                }
            }
            else
            {
                Model* cubeMdl = (type->env == MobEnvironment::PLANET)
                    ? EnsureCubeModel(fallback_cube_orange_model, ORANGE)
                    : EnsureCubeModel(fallback_cube_maroon_model, MAROON);

                if (cubeMdl)
                {
                    Vector3 scaledSize = Vector3Scale(type->hitbox_size, TEMP_VISUAL_SCALE);
                    Matrix matScale = MatrixScale(scaledSize.x, scaledSize.y, scaledSize.z);
                    Matrix matRot = QuaternionToMatrix(mob.orientation);
                    Matrix matTrans = MatrixTranslate(mob.pos.x, mob.pos.y, mob.pos.z);
                    Matrix fullMat = MatrixMultiply(MatrixMultiply(matScale, matRot), matTrans);
                    g_instancedBatcher.Submit(cubeMdl, fullMat, mob.pos, boundingRadius, cam);
                }
            }
        }
    }

    for (const auto& proj : projectiles)
    {
        float projVisualRadius = proj.radius * TEMP_VISUAL_SCALE;
        if (!IsSphereInFrustum(cam, proj.pos, projVisualRadius))
            continue;

        if (Vector3DistanceSqr(cam.position, proj.pos) > renderLimitSq)
            continue;

        Model* projMdl = nullptr;
        if (proj.damage < 0)
        {
            if (fallback_sphere_lime_model.meshCount == 0)
            {
                fallback_sphere_lime_model = LoadModelFromMesh(GenMeshSphere(1.0f, 10, 10));
                if (fallback_sphere_lime_model.meshCount > 0 && fallback_sphere_lime_model.materialCount > 0)
                    fallback_sphere_lime_model.materials[0].maps[MATERIAL_MAP_DIFFUSE].color = LIME;
            }
            if (fallback_sphere_lime_model.meshCount > 0)
                projMdl = &fallback_sphere_lime_model;
        }
        else
        {
            if (fallback_sphere_red_model.meshCount == 0)
            {
                fallback_sphere_red_model = LoadModelFromMesh(GenMeshSphere(1.0f, 10, 10));
                if (fallback_sphere_red_model.meshCount > 0 && fallback_sphere_red_model.materialCount > 0)
                    fallback_sphere_red_model.materials[0].maps[MATERIAL_MAP_DIFFUSE].color = RED;
            }
            if (fallback_sphere_red_model.meshCount > 0)
                projMdl = &fallback_sphere_red_model;
        }

        if (projMdl)
        {
            Matrix matScale = MatrixScale(projVisualRadius, projVisualRadius, projVisualRadius);
            Matrix matTrans = MatrixTranslate(proj.pos.x, proj.pos.y, proj.pos.z);
            Matrix fullMat = MatrixMultiply(matScale, matTrans);
            g_instancedBatcher.Submit(projMdl, fullMat, proj.pos, projVisualRadius, cam);
        }
    }

}
void MobManager::DrawHUD(const Camera3D& cam, float maxHudDist) const
{
int screenW = GetScreenWidth();
int screenH = GetScreenHeight();
for (const auto& mob : active_mobs)
{
const MobType* type = GetMobType(mob.type_id);
if (!type) continue;
float dist = Vector3Distance(cam.position, mob.pos);
if (dist > maxHudDist) continue;
Vector3 toMob = Vector3Subtract(mob.pos, cam.position);
Vector3 camFwd = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
if (Vector3DotProduct(toMob, camFwd) <= 0.0f)
continue;
float topOffset = (type->hitbox_type == MobHitboxType::BOX) ? (type->hitbox_size.y * 0.65f + 0.8f) : (type->hitbox_radius + 1.0f);
Vector3 headWorld = Vector3Add(mob.pos, Vector3Scale(mob.up, topOffset));
Vector2 screenPos = GetWorldToScreen(headWorld, cam);
if (screenPos.x < -100 || screenPos.x > screenW + 100 || screenPos.y < -100 || screenPos.y > screenH + 100)
continue;
        int fontSize = 16;
        static std::unordered_map<int, int> nameWidthCache;
        int textW = 0;
        auto wIt = nameWidthCache.find(type->id);
        if (wIt != nameWidthCache.end())
        {
            textW = wIt->second;
        }
        else
        {
            textW = MeasureText(type->name.c_str(), fontSize);
            nameWidthCache[type->id] = textW;
        }
        int drawX = (int)screenPos.x - textW / 2;
        int drawY = (int)screenPos.y - 26;

DrawTextRu(type->name.c_str(), drawX, drawY, fontSize, RAYWHITE);
if (type->max_hp > 0)
{
int barW = 76;
int barH = 7;
int barX = (int)screenPos.x - barW / 2;
int barY = drawY + 18;
float hpRatio = std::clamp((float)mob.hp / (float)type->max_hp, 0.0f, 1.0f);
DrawRectangle(barX - 1, barY - 1, barW + 2, barH + 2, BLACK);
DrawRectangle(barX, barY, (int)(barW * hpRatio), barH, (hpRatio > 0.35f) ? GREEN : RED);
char hpBuf[32];
std::snprintf(hpBuf, sizeof(hpBuf), "%d/%d", mob.hp, type->max_hp);
DrawTextRu(hpBuf, barX, barY + 9, 12, LIGHTGRAY);
}
}
for (const auto& ft : floating_texts)
{
Vector3 toFt = Vector3Subtract(ft.pos, cam.position);
Vector3 camFwd = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
if (Vector3DotProduct(toFt, camFwd) <= 0.0f)
continue;
Vector2 sp = GetWorldToScreen(ft.pos, cam);
DrawTextRu(ft.text.c_str(), (int)sp.x - 16, (int)sp.y, 18, ft.color);
}
}