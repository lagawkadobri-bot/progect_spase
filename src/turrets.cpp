#include "turrets.hpp"
#include "core_types.hpp"
#include "engine_core.hpp"
#include "logistics.hpp"
#include "mining_power.hpp"
#include "player.hpp"
#include "settings.hpp"


extern std::ifstream OpenModConfig(const std::string& filename);

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <sstream>

TurretManager turret_manager;

namespace
{
    std::mt19937& GetTurretRng()
    {
        static std::mt19937 rng(991731u);
        return rng;
    }

    int RandIntT(int a, int b)
    {
        if (a > b) std::swap(a, b);
        std::uniform_int_distribution<int> dist(a, b);
        return dist(GetTurretRng());
    }

    float RandFloatT(float a, float b)
    {
        if (a > b) std::swap(a, b);
        std::uniform_real_distribution<float> dist(a, b);
        return dist(GetTurretRng());
    }

    std::string TrimT(const std::string& s)
    {
        size_t start = s.find_first_not_of(" \t\r\n");
        if (start == std::string::npos) return "";
        size_t end = s.find_last_not_of(" \t\r\n");
        return s.substr(start, end - start + 1);
    }

    bool ParseIntRangeT(const std::string& token, TurretIntRange& outRange)
    {
        std::string t = TrimT(token);
        if (t.empty()) return false;
        size_t dash = t.find('-', 1);
        if (dash == std::string::npos)
        {
            int val = std::atoi(t.c_str());
            outRange.min_val = outRange.max_val = val;
            return true;
        }
        outRange.min_val = std::atoi(t.substr(0, dash).c_str());
        outRange.max_val = std::atoi(t.substr(dash + 1).c_str());
        if (outRange.min_val > outRange.max_val)
            std::swap(outRange.min_val, outRange.max_val);
        return true;
    }

    bool ParseFloatRangeT(const std::string& token, TurretFloatRange& outRange)
    {
        std::string t = TrimT(token);
        if (t.empty()) return false;
        size_t dash = t.find('-', 1);
        if (dash == std::string::npos)
        {
            float val = (float)std::atof(t.c_str());
            outRange.min_val = outRange.max_val = val;
            return true;
        }
        outRange.min_val = (float)std::atof(t.substr(0, dash).c_str());
        outRange.max_val = (float)std::atof(t.substr(dash + 1).c_str());
        if (outRange.min_val > outRange.max_val)
            std::swap(outRange.min_val, outRange.max_val);
        return true;
    }

    bool ParseSpreadT(const std::string& token, TurretSpreadRange& outSpread)
    {
        std::string t = TrimT(token);
        size_t dash = t.find('-');
        if (dash == std::string::npos)
        {
            float val = std::fabs((float)std::atof(t.c_str()));
            outSpread.neg_deg = outSpread.pos_deg = val;
            return true;
        }
        outSpread.neg_deg = std::fabs((float)std::atof(t.substr(0, dash).c_str()));
        outSpread.pos_deg = std::fabs((float)std::atof(t.substr(dash + 1).c_str()));
        return true;
    }

    bool CellInsideBox(GridPos cell, GridPos anchor, BlockSize sz)
    {
        return cell.x >= anchor.x && cell.x < anchor.x + sz.x &&
               cell.y >= anchor.y && cell.y < anchor.y + sz.y &&
               cell.z >= anchor.z && cell.z < anchor.z + sz.z;
    }

    bool BoxesOverlap(GridPos a1, BlockSize s1, GridPos a2, BlockSize s2)
    {
        return (a1.x < a2.x + s2.x && a1.x + s1.x > a2.x) &&
               (a1.y < a2.y + s2.y && a1.y + s1.y > a2.y) &&
               (a1.z < a2.z + s2.z && a1.z + s1.z > a2.z);
    }

    void DisconnectConveyorsPointingToBox(uint32_t gridId, GridPos anchor, BlockSize sz)
    {
        auto gIt = world_grids.find(gridId);
        if (gIt == world_grids.end())
            return;

        BuildGrid& g = gIt->second;
        for (auto& kv : g.conveyors)
        {
            GridPos off = kv.second.get_next_offset();
            GridPos targetCell = { kv.first.x + off.x, kv.first.y + off.y, kv.first.z + off.z };
            if (CellInsideBox(targetCell, anchor, sz))
            {
                kv.second.connected = 0;
            }
        }
    }

    void ReturnItemPreferHotbar(inventori& inv, unsigned itemId, unsigned count, Vector3 dropPos)
    {
        if (itemId == 0 || count == 0)
            return;

        slot rem = inv.add_prefer_hotbar(slot{ itemId, count });
        if (rem.predmet > 0)
        {
            SpawnItemDrop(dropPos, rem);
        }
    }

    GridPos RotateTurretRelInBounds(GridPos relPos, BlockSize objSize, BlockSize boundsSize, uint8_t rot)
    {
        return RotateBlueprintRelPos(relPos, objSize, boundsSize, rot);
    }
}

int TurretIntRange::Roll() const { return RandIntT(min_val, max_val); }
float TurretFloatRange::Roll() const { return RandFloatT(min_val, max_val); }
float TurretSpreadRange::RollDeg() const { return RandFloatT(-neg_deg, pos_deg); }

TurretManager::~TurretManager()
{
    Unload();
}

void TurretManager::Init()
{
    turrets.clear();
    projectiles.clear();
    grid_umbrellas.clear();
    next_turret_uid = 1;
    next_proj_uid = 1;
    scan_tick_accum = 0.0f;
    has_opened_turret = false;
}

void TurretManager::Unload()
{
    turrets.clear();
    projectiles.clear();
    grid_umbrellas.clear();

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
}

Model* TurretManager::GetOrLoadModel(const std::string& path)
{
    if (path.empty() || path == "none" || path == "NONE")
        return nullptr;

    std::string resolvedPath = ResolveModAssetPath(path);

    auto it = model_cache.find(resolvedPath);
    if (it != model_cache.end())
        return (it->second.meshCount > 0) ? &it->second : nullptr;

    if (!FileExistsUtf8(resolvedPath))
    {
        model_cache[resolvedPath] = Model{ 0 };
        return nullptr;
    }

    Model mdl = LoadModel(resolvedPath.c_str());
    model_cache[resolvedPath] = mdl;
    return (model_cache[resolvedPath].meshCount > 0) ? &model_cache[resolvedPath] : nullptr;
}

void TurretManager::PlayCachedSound(const std::string& path)
{
    if (path.empty() || path == "none" || path == "NONE")
        return;

    std::string resolvedPath = ResolveModAssetPath(path);

    auto it = sound_cache.find(resolvedPath);
    if (it == sound_cache.end())
    {
        if (!FileExistsUtf8(resolvedPath))
        {
            sound_cache[resolvedPath] = Sound{ 0 };
            return;
        }
        sound_cache[resolvedPath] = LoadSound(resolvedPath.c_str());
        it = sound_cache.find(resolvedPath);
    }

    if (it != sound_cache.end() && it->second.frameCount > 0)
        PlaySound(it->second);
}

bool TurretManager::LoadConfig(const std::string& filepath)
{
    std::ifstream file = OpenModConfig(filepath);
    if (!file.is_open())
        return false;

    char bom[3] = { 0, 0, 0 };
    file.read(bom, 3);
    if (!((unsigned char)bom[0] == 0xEF && (unsigned char)bom[1] == 0xBB && (unsigned char)bom[2] == 0xBF))
    {
        file.clear();
        file.seekg(0, std::ios::beg);
    }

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

    turret_types.clear();
    item_to_type_id.clear();

    TurretType current;
    bool in_section = false;

    auto CommitTurret = [&]()
    {
        if (!in_section || current.type_id <= 0 || current.item_id <= 0)
            return;

        current.size_x = std::max(1, current.size_x);
        current.size_y = std::max(1, current.size_y);
        current.size_z = std::max(1, current.size_z);

        GetOrLoadModel(current.base_model_path);
        GetOrLoadModel(current.head_model_path);

        if (!current.attack.shoot_sound_path.empty() && current.attack.shoot_sound_path != "none" && current.attack.shoot_sound_path != "NONE")
        {
            std::string resolvedSoundPath = ResolveModAssetPath(current.attack.shoot_sound_path);
            if (sound_cache.find(resolvedSoundPath) == sound_cache.end() &&
                FileExistsUtf8(resolvedSoundPath))
            {
                sound_cache[resolvedSoundPath] = LoadSound(resolvedSoundPath.c_str());
            }
        }

        turret_types[current.type_id] = current;
        item_to_type_id[current.item_id] = current.type_id;
    };

    std::string rawLine;
    while (std::getline(file, rawLine))
    {
        std::string line = TrimT(rawLine);
        if (line.empty() || line[0] == '#' || line[0] == ';' || (line.size() >= 2 && line[0] == '/' && line[1] == '/'))
            continue;

        if (line == "[TURRET]")
        {
            CommitTurret();
            current = TurretType{};
            in_section = true;
            continue;
        }

        if (!in_section)
            continue;

        size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;

        std::string key = TrimT(line.substr(0, eq));
        std::string val = TrimT(line.substr(eq + 1));

        if (key == "type_id" || key == "id") current.type_id = std::atoi(val.c_str());
        else if (key == "item_id") current.item_id = std::atoi(val.c_str());
        else if (key == "name") current.name = val;
        else if (key == "max_hp") current.max_hp = std::max(1, std::atoi(val.c_str()));
        else if (key == "defense") current.defense = std::max(0, std::atoi(val.c_str()));
        else if (key == "size")
        {
            std::istringstream iss(val);
            iss >> current.size_x >> current.size_y >> current.size_z;
        }
        else if (key == "base_model_path") current.base_model_path = val;
        else if (key == "head_model_path") current.head_model_path = val;
        else if (key == "uses_power")
            current.uses_power = (val == "1" || val == "true" || val == "TRUE" || val == "yes");
        else if (key == "power_consumption")
            current.power_consumption = std::max(0, std::atoi(val.c_str()));
        else if (key == "requires_foundation")
            current.requires_foundation = (val == "1" || val == "true" || val == "TRUE" || val == "yes");
        else if (key == "ammo_item_id")
            current.ammo_item_id = (val == "none" || val == "NONE") ? 0 : std::max(0, std::atoi(val.c_str()));
        else if (key == "max_ammo_buffer")
            current.max_ammo_buffer = std::max(0, std::atoi(val.c_str()));
        else if (key == "attack")
        {
            // Формат аналогичен mobs.txt:
            // count radius speed damage spreadX spreadY range sound_path cooldown_ticks
            std::istringstream iss(val);
            std::string cntTok, radTok, spdTok, dmgTok, spXTok, spYTok, rngTok, sndTok, cdTok;
            if (iss >> cntTok >> radTok >> spdTok >> dmgTok >> spXTok >> spYTok >> rngTok >> sndTok >> cdTok)
            {
                ParseIntRangeT(cntTok, current.attack.projectile_count);
                current.attack.projectile_radius = std::max(0.05f, (float)std::atof(radTok.c_str()));
                ParseFloatRangeT(spdTok, current.attack.projectile_speed);
                ParseIntRangeT(dmgTok, current.attack.damage);
                ParseSpreadT(spXTok, current.attack.spread_x);
                ParseSpreadT(spYTok, current.attack.spread_y);
                ParseFloatRangeT(rngTok, current.attack.max_range);
                current.attack.shoot_sound_path = sndTok;
                current.attack.cooldown_ticks = std::max(1, std::atoi(cdTok.c_str()));
            }
        }
    }

    CommitTurret();
    return !turret_types.empty();
}
const TurretType* TurretManager::GetTurretType(int typeId) const
{
    auto it = turret_types.find(typeId);
    return (it != turret_types.end()) ? &it->second : nullptr;
}

unsigned TurretManager::GetItemIdForTurretType(int typeId) const
{
    const TurretType* type = GetTurretType(typeId);
    return (type && type->item_id > 0) ? (unsigned)type->item_id : 0;
}

const TurretType* TurretManager::GetTurretTypeByItem(int itemId) const
{
auto it = item_to_type_id.find(itemId);
if (it == item_to_type_id.end())
return nullptr;
return GetTurretType(it->second);
}
bool TurretManager::CanPlaceTurretItem(unsigned itemId) const
{
return GetTurretTypeByItem((int)itemId) != nullptr;
}
Vector3 TurretManager::GetTurretWorldCenter(const BuildGrid& g, const TurretInstance& t, const TurretType& type) const
{
    BlockSize sz = type.get_rotated_size(t.rotation);
    Vector3 localCenter = {
        (t.anchor.x + (sz.x - 1) * 0.5f) * 10.0f,
        (t.anchor.y + (sz.y - 1) * 0.5f) * 10.0f,
        (t.anchor.z + (sz.z - 1) * 0.5f) * 10.0f
    };
    return Vector3Add(g.origin, Vector3RotateByQuaternion(localCenter, g.rotation));
}

Vector3 TurretManager::GetTurretPivotWorld(const BuildGrid& g, const TurretInstance& t, const TurretType& type) const
{
    // Центр поворотной пушки совпадает с центром габаритного куба корпуса
    return GetTurretWorldCenter(g, t, type);
}

Quaternion TurretManager::GetTurretBaseRotation(const BuildGrid& g, uint8_t rotation) const
{
    float yaw = (float)(rotation & 3) * (PI * 0.5f);
    Quaternion localRot = QuaternionFromAxisAngle(Vector3{ 0.0f, 1.0f, 0.0f }, yaw);
    return QuaternionMultiply(g.rotation, localRot);
}

Vector3 TurretManager::GetTurretBarrelForward(const BuildGrid& g, const TurretInstance& t) const
{
    // В локальном базисе основания: yaw вокруг +Y, pitch вокруг локальной оси вправо
    Vector3 localFwd = {
        std::cos(t.pitch_rad) * std::cos(t.yaw_rad),
        std::sin(t.pitch_rad),
        std::cos(t.pitch_rad) * std::sin(t.yaw_rad)
    };
    Quaternion baseRot = GetTurretBaseRotation(g, t.rotation);
    return Vector3Normalize(Vector3RotateByQuaternion(localFwd, baseRot));
}

void TurretManager::MarkGridUmbrellaDirty(uint32_t gridId)
{
    grid_umbrellas[gridId].dirty = true;
}

void TurretManager::RebuildGridUmbrella(uint32_t gridId, GridUmbrellaCache& cache)
{
    cache.dirty = false;
    cache.r_umbrella = 0.0f;

    auto gIt = world_grids.find(gridId);
    if (gIt == world_grids.end())
        return;

    const BuildGrid& g = gIt->second;
    Vector3 sumPos = { 0.0f, 0.0f, 0.0f };
    int count = 0;

    for (const auto& t : turrets)
    {
        if (t.grid_id != gridId) continue;
        const TurretType* type = GetTurretType(t.type_id);
        if (!type) continue;
        sumPos = Vector3Add(sumPos, GetTurretWorldCenter(g, t, *type));
        ++count;
    }

    if (count == 0)
        return;

    cache.grid_center = Vector3Scale(sumPos, 1.0f / (float)count);

    float maxUmbrella = 0.0f;
    for (const auto& t : turrets)
    {
        if (t.grid_id != gridId) continue;
        const TurretType* type = GetTurretType(t.type_id);
        if (!type) continue;

        Vector3 tPos = GetTurretWorldCenter(g, t, *type);
        float distFromCenter = Vector3Distance(cache.grid_center, tPos);
        float range = std::max(type->attack.max_range.min_val, type->attack.max_range.max_val);
        maxUmbrella = std::max(maxUmbrella, distFromCenter + range);
    }

    cache.r_umbrella = maxUmbrella;
}

bool TurretManager::IsCellOccupiedByTurret(uint32_t gridId, GridPos cell) const
{
    for (const auto& t : turrets)
    {
        if (t.grid_id != gridId) continue;
        const TurretType* type = GetTurretType(t.type_id);
        if (!type) continue;
        if (CellInsideBox(cell, t.anchor, type->get_rotated_size(t.rotation)))
            return true;
    }
    return false;
}

bool TurretManager::IsBoxFreeOfTurrets(uint32_t gridId, GridPos anchor, BlockSize sz) const
{
    for (const auto& t : turrets)
    {
        if (t.grid_id != gridId) continue;
        const TurretType* type = GetTurretType(t.type_id);
        if (!type) continue;
        if (BoxesOverlap(anchor, sz, t.anchor, type->get_rotated_size(t.rotation)))
            return false;
    }
    return true;
}

void TurretManager::SyncPowerWithGrid(uint32_t gridId)
{
    auto gIt = world_grids.find(gridId);
    if (gIt == world_grids.end())
        return;

    BuildGrid& g = gIt->second;
    for (auto& t : turrets)
    {
        if (t.grid_id != gridId) continue;
        const TurretType* type = GetTurretType(t.type_id);
        if (!type || !type->uses_power)
        {
            t.net_id = 0;
            t.has_power = true;
            continue;
        }

        BlockSize sz = type->get_rotated_size(t.rotation);
        bool isWorking = (type->ammo_item_id == 0 || t.ammo_count > 0);
        attach_building_to_power(g, t.anchor, sz, type->power_consumption, isWorking, t.net_id, t.has_power);
    }
}

bool TurretManager::PlaceTurret(slot& hand, Vector3 aimWorldPos, uint8_t rotation)
{
    const TurretType* type = GetTurretTypeByItem((int)hand.id);
    if (!type || hand.predmet == 0)
        return false;

    uint32_t gridId = 0;
    GridPos localPos = { 0, 0, 0 };
    if (!find_snap_grid(aimWorldPos, 18.0f, gridId, localPos))
        return false;

    auto gIt = world_grids.find(gridId);
    if (gIt == world_grids.end())
        return false;

    BuildGrid& g = gIt->second;
    uint8_t rot = rotation & 3;
    BlockSize sz = type->get_rotated_size(rot);

    if (!g.is_box_free(localPos, sz) || !IsBoxFreeOfTurrets(gridId, localPos, sz))
        return false;
    if (type->requires_foundation && !g.has_box_support(localPos, sz))
        return false;

    TurretInstance inst;
    inst.uid = next_turret_uid++;
    inst.type_id = type->type_id;
    inst.grid_id = gridId;
    inst.anchor = localPos;
    inst.rotation = rot;
    inst.hp = type->max_hp;
    inst.has_power = !type->uses_power;

    if (type->uses_power)
    {
        attach_building_to_power(g, inst.anchor, sz, type->power_consumption, false, inst.net_id, inst.has_power);
    }

    turrets.push_back(inst);
    MarkGridUmbrellaDirty(gridId);
    ping_unconnected_conveyors(g);
    PlayRandomBuildSound();

    hand.predmet--;
    if (hand.predmet == 0)
        hand.id = 0;

    return true;
}

bool TurretManager::RaycastTurret(const Camera3D& cam, float maxDist, GridTarget& outTarget, float& outDist) const
{
    bool hitAny = false;
    float bestDist = maxDist;

    for (const auto& t : turrets)
    {
        const TurretType* type = GetTurretType(t.type_id);
        if (!type) continue;
        auto gIt = world_grids.find(t.grid_id);
        if (gIt == world_grids.end()) continue;

        const BuildGrid& g = gIt->second;
        Ray localRay = MakeLocalRay(cam, g);
        BlockSize sz = type->get_rotated_size(t.rotation);

        BoundingBox box;
        box.min = { (t.anchor.x - 0.5f) * 10.0f, (t.anchor.y - 0.5f) * 10.0f, (t.anchor.z - 0.5f) * 10.0f };
        box.max = {
            (t.anchor.x + sz.x - 0.5f) * 10.0f,
            (t.anchor.y + sz.y - 0.5f) * 10.0f,
            (t.anchor.z + sz.z - 0.5f) * 10.0f
        };

        RayCollision col = GetRayCollisionBox(localRay, box);
        if (col.hit && col.distance <= bestDist)
        {
            bestDist = col.distance;
            outTarget = { t.grid_id, t.anchor };
            outDist = col.distance;
            hitAny = true;
        }
    }

    return hitAny;
}

void TurretManager::DismantleTurret(GridTarget target, inventori& inv, Vector3 dropPos)
{
    for (size_t i = 0; i < turrets.size(); ++i)
    {
        if (turrets[i].grid_id != target.grid_id || !(turrets[i].anchor == target.pos))
            continue;

        const TurretType* type = GetTurretType(turrets[i].type_id);
        if (type)
        {
            if (type->item_id > 0)
            {
                ReturnItemPreferHotbar(inv, (unsigned)type->item_id, 1, dropPos);
            }

            if (type->ammo_item_id > 0 && turrets[i].ammo_count > 0)
            {
                slot ammoRem = inv.add(slot{ (unsigned)type->ammo_item_id, (unsigned)turrets[i].ammo_count });
                if (ammoRem.predmet > 0)
                    SpawnItemDrop(dropPos, ammoRem);
            }
        }

        if (has_opened_turret && opened_turret_target.grid_id == target.grid_id && opened_turret_target.pos == target.pos)
            has_opened_turret = false;

        uint32_t gid = turrets[i].grid_id;
        GridPos oldAnchor = turrets[i].anchor;
        BlockSize oldSz = type ? type->get_rotated_size(turrets[i].rotation) : BlockSize{ 1, 1, 1 };

        turrets.erase(turrets.begin() + (ptrdiff_t)i);
        DisconnectConveyorsPointingToBox(gid, oldAnchor, oldSz);
        MarkGridUmbrellaDirty(gid);
        PlayRandomBuildSound();
        return;
    }
}

void TurretManager::RemoveTurretsOnGrid(uint32_t gridId)
{
    for (size_t i = 0; i < turrets.size(); )
    {
        if (turrets[i].grid_id == gridId)
            turrets.erase(turrets.begin() + (ptrdiff_t)i);
        else
            ++i;
    }
    grid_umbrellas.erase(gridId);
    if (has_opened_turret && opened_turret_target.grid_id == gridId)
        has_opened_turret = false;
}
bool TurretManager::CanInsertAmmoAt(uint32_t gridId, GridPos cell, unsigned itemId) const
{
    for (const auto& t : turrets)
    {
        if (t.grid_id != gridId) continue;
        const TurretType* type = GetTurretType(t.type_id);
        if (!type || type->ammo_item_id <= 0) continue;
        if ((unsigned)type->ammo_item_id != itemId) continue;
        if (t.ammo_count >= type->max_ammo_buffer) continue;
        if (CellInsideBox(cell, t.anchor, type->get_rotated_size(t.rotation)))
            return true;
    }
    return false;
}

bool TurretManager::InsertAmmoAt(uint32_t gridId, GridPos cell, unsigned itemId, unsigned count)
{
    if (count == 0) return false;
    for (auto& t : turrets)
    {
        if (t.grid_id != gridId) continue;
        const TurretType* type = GetTurretType(t.type_id);
        if (!type || type->ammo_item_id <= 0) continue;
        if ((unsigned)type->ammo_item_id != itemId) continue;
        if (t.ammo_count >= type->max_ammo_buffer) continue;
        if (!CellInsideBox(cell, t.anchor, type->get_rotated_size(t.rotation)))
            continue;

        int space = type->max_ammo_buffer - t.ammo_count;
        int added = std::min<int>((int)count, space);
        t.ammo_count += added;
        return added > 0;
    }
    return false;
}

bool TurretManager::DamageTurretByUid(uint64_t uid, int incomingDamage)
{
    if (incomingDamage <= 0) return false;
    for (size_t i = 0; i < turrets.size(); ++i)
    {
        if (turrets[i].uid != uid) continue;
        const TurretType* type = GetTurretType(turrets[i].type_id);
        if (!type) return false;

        int finalDmg = std::max(0, incomingDamage - type->defense);
        turrets[i].hp = std::max(0, turrets[i].hp - finalDmg);
        turrets[i].hit_flash_timer = 0.16f;

        if (turrets[i].hp <= 0)
        {
            uint32_t gid = turrets[i].grid_id;
            GridPos oldAnchor = turrets[i].anchor;
            BlockSize oldSz = type->get_rotated_size(turrets[i].rotation);

            if (has_opened_turret && opened_turret_target.grid_id == gid && opened_turret_target.pos == turrets[i].anchor)
                has_opened_turret = false;
            turrets.erase(turrets.begin() + (ptrdiff_t)i);
            DisconnectConveyorsPointingToBox(gid, oldAnchor, oldSz);
            MarkGridUmbrellaDirty(gid);
        }
        return true;
    }
    return false;
}

bool TurretManager::DamageTurretAtWorldPos(Vector3 hitPos, float hitRadius, int incomingDamage)
{
    for (const auto& t : turrets)
    {
        const TurretType* type = GetTurretType(t.type_id);
        if (!type) continue;
        auto gIt = world_grids.find(t.grid_id);
        if (gIt == world_grids.end()) continue;

        const BuildGrid& g = gIt->second;
        Vector3 center = GetTurretWorldCenter(g, t, *type);
        BlockSize sz = type->get_rotated_size(t.rotation);

        // Переводим точку удара в ориентированный локальный базис платформы (g.rotation)
        Vector3 localRel = Vector3RotateByQuaternion(Vector3Subtract(hitPos, center), QuaternionInvert(g.rotation));
        Vector3 half = { sz.x * 5.0f, sz.y * 5.0f, sz.z * 5.0f };

        float dx = localRel.x - std::clamp(localRel.x, -half.x, half.x);
        float dy = localRel.y - std::clamp(localRel.y, -half.y, half.y);
        float dz = localRel.z - std::clamp(localRel.z, -half.z, half.z);

        if (dx * dx + dy * dy + dz * dz <= hitRadius * hitRadius)
            return DamageTurretByUid(t.uid, incomingDamage);
    }
    return false;
}

bool TurretManager::IsMobValidTarget(const MobInstance& mob, const MobType& mType, TurretTargetMode mode) const
{
    if (mType.max_hp <= 0 || mob.hp <= 0)
        return false;

    if (mode == TurretTargetMode::ALL_EXCEPT_PLAYER)
        return true; // Все живые мобы; игрок сюда вообще не попадает

    // HOSTILE_ONLY: в aggressive_ids присутствует 0 (игрок)
    return std::find(mType.aggressive_ids.begin(), mType.aggressive_ids.end(), 0) != mType.aggressive_ids.end();
}

uint64_t TurretManager::FindBestMobForTurret(const TurretInstance& t, const TurretType& type, Vector3 pivotWorld, float maxRange) const
{
    const auto& mobs = mob_manager.GetActiveMobs();
    float bestDistSq = maxRange * maxRange;
    uint64_t bestUid = 0;

    for (const auto& mob : mobs)
    {
        const MobType* mType = mob_manager.GetMobType(mob.type_id);
        if (!mType || !IsMobValidTarget(mob, *mType, t.target_mode))
            continue;

        float dSq = Vector3DistanceSqr(pivotWorld, mob.pos);
        if (dSq <= bestDistSq)
        {
            bestDistSq = dSq;
            bestUid = mob.uid;
        }
    }
    return bestUid;
}

void TurretManager::FireTurret(TurretInstance& t, const TurretType& type, const BuildGrid& g, Vector3 pivotWorld, Vector3 aimPos)
{
    if (type.ammo_item_id > 0)
    {
        if (t.ammo_count <= 0)
            return;
        t.ammo_count--;
    }

    t.cooldown_timer = type.attack.GetCooldownSeconds();
    PlayCachedSound(type.attack.shoot_sound_path);

    Vector3 f = Vector3Subtract(aimPos, pivotWorld);
    if (Vector3LengthSqr(f) < 0.0001f)
        f = GetTurretBarrelForward(g, t);
    else
        f = Vector3Normalize(f);

    Vector3 u = Vector3RotateByQuaternion(Vector3{ 0.0f, 1.0f, 0.0f }, g.rotation);
    Vector3 r = Vector3CrossProduct(f, u);
    if (Vector3LengthSqr(r) < 0.0001f)
        r = Vector3CrossProduct(f, Vector3{ 0.0f, 0.0f, 1.0f });
    r = Vector3Normalize(r);
    u = Vector3Normalize(Vector3CrossProduct(r, f));

    int count = std::max(1, type.attack.projectile_count.Roll());
    for (int i = 0; i < count; ++i)
    {
        float yawRad = type.attack.spread_x.RollDeg() * DEG2RAD;
        float pitchRad = type.attack.spread_y.RollDeg() * DEG2RAD;

        Vector3 dirYaw = Vector3RotateByAxisAngle(f, u, yawRad);
        Vector3 dirFinal = Vector3Normalize(Vector3RotateByAxisAngle(dirYaw, r, pitchRad));

        TurretProjectile proj;
        proj.id = next_proj_uid++;
        proj.owner_turret_uid = t.uid;
        proj.pos = Vector3Add(pivotWorld, Vector3Scale(f, 3.0f));
        proj.dir = dirFinal;
        proj.speed = std::max(1.0f, type.attack.projectile_speed.Roll());
        proj.radius = std::max(0.05f, type.attack.projectile_radius);
        proj.damage = type.attack.damage.Roll();
        proj.max_distance = std::max(5.0f, type.attack.max_range.Roll());
        proj.traveled_distance = 0.0f;

        projectiles.push_back(proj);
    }
}

void TurretManager::UpdateProjectiles(float dt, MobUpdateResult& outMobResult)
{
    auto& mobs = mob_manager.GetActiveMobsMutable();
    for (size_t i = 0; i < projectiles.size(); )
    {
        TurretProjectile& proj = projectiles[i];
        float stepDist = proj.speed * dt;
        Vector3 prevPos = proj.pos;
        proj.pos = Vector3Add(proj.pos, Vector3Scale(proj.dir, stepDist));
        proj.traveled_distance += stepDist;

        bool destroyProj = (proj.traveled_distance >= proj.max_distance);

        if (!destroyProj && !mobs.empty())
        {
            int steps = std::max(1, (int)std::ceil(stepDist / std::max(0.25f, proj.radius + 0.5f)));
            for (const auto& mob : mobs)
            {
                const MobType* mType = mob_manager.GetMobType(mob.type_id);
                if (!mType || mType->max_hp <= 0) continue;

                bool hit = false;
                for (int s = 0; s <= steps; ++s)
                {
                    float frac = (float)s / (float)steps;
                    Vector3 p = Vector3Lerp(prevPos, proj.pos, frac);
                    if (mType->hitbox_type == MobHitboxType::SPHERE)
                    {
                        float sumR = mType->hitbox_radius + proj.radius;
                        if (Vector3DistanceSqr(mob.pos, p) <= sumR * sumR) { hit = true; break; }
                    }
                    else
                    {
                        Vector3 f = Vector3Normalize(mob.forward);
                        Vector3 u = Vector3Normalize(mob.up);
                        Vector3 r = Vector3Normalize(Vector3CrossProduct(f, u));
                        u = Vector3CrossProduct(r, f);
                        Vector3 rel = Vector3Subtract(p, mob.pos);
                        float lx = Vector3DotProduct(rel, f);
                        float ly = Vector3DotProduct(rel, u);
                        float lz = Vector3DotProduct(rel, r);
                        Vector3 half = Vector3Scale(mType->hitbox_size, 0.5f);
                        float dx = lx - std::clamp(lx, -half.x, half.x);
                        float dy = ly - std::clamp(ly, -half.y, half.y);
                        float dz = lz - std::clamp(lz, -half.z, half.z);
                        if (dx * dx + dy * dy + dz * dz <= proj.radius * proj.radius) { hit = true; break; }
                    }
                }

                if (hit)
                {
                    mob_manager.DamageMob(mob.uid, proj.damage, proj.pos, &outMobResult);
                    destroyProj = true;
                    break;
                }
            }
        }

        if (destroyProj)
            projectiles.erase(projectiles.begin() + (ptrdiff_t)i);
        else
            ++i;
    }
}

void TurretManager::Update(float dt, MobUpdateResult& outMobResult)
{
    if (dt <= 0.0f)
        return;

    // Шаг 10-тикового таймера (1 тик = 0.1 сек)
    scan_tick_accum += dt;
    bool advanceScanTick = false;
    if (scan_tick_accum >= 0.1f)
    {
        scan_tick_accum = std::fmod(scan_tick_accum, 0.1f);
        advanceScanTick = true;
    }

    // Обновляем охранные шары R_umbrella для платформ с турелями
    std::unordered_map<uint32_t, bool> gridHasAnyMobInUmbrella;
    std::unordered_map<uint32_t, bool> gridShouldScanThisFrame;

    const auto& activeMobs = mob_manager.GetActiveMobs();

    for (const auto& t : turrets)
    {
        auto uIt = grid_umbrellas.find(t.grid_id);
        if (uIt == grid_umbrellas.end() || uIt->second.dirty)
        {
            RebuildGridUmbrella(t.grid_id, grid_umbrellas[t.grid_id]);
        }
    }

    for (auto& kv : grid_umbrellas)
    {
        uint32_t gid = kv.first;
        GridUmbrellaCache& cache = kv.second;
        if (cache.r_umbrella <= 0.0f)
            continue;

        // Уровень 1 (Сон базы): проверяем наличие хотя бы одного моба в общем шаре платформы
        bool anyMobInside = false;
        float rSq = cache.r_umbrella * cache.r_umbrella;
        for (const auto& mob : activeMobs)
        {
if (Vector3DistanceSqr(cache.grid_center, mob.pos) <= rSq)
{
anyMobInside = true;
break;
}
}
gridHasAnyMobInUmbrella[gid] = anyMobInside;
if (!anyMobInside)
{
cache.scan_tick_counter = 0;
gridShouldScanThisFrame[gid] = false;
}
else
{
// Уровень 2 (Дежурный скан 1 раз в 10 тиков)
if (advanceScanTick)
cache.scan_tick_counter++;
if (cache.scan_tick_counter >= 10)
{
cache.scan_tick_counter = 0;
gridShouldScanThisFrame[gid] = true;
}
else
{
gridShouldScanThisFrame[gid] = false;
}
}
}
    // Обновление каждой турели
    for (auto& t : turrets)
    {
        if (t.hit_flash_timer > 0.0f)
            t.hit_flash_timer = std::max(0.0f, t.hit_flash_timer - dt);
        if (t.cooldown_timer > 0.0f)
            t.cooldown_timer = std::max(0.0f, t.cooldown_timer - dt);

        const TurretType* type = GetTurretType(t.type_id);
        if (!type) continue;

        auto gIt = world_grids.find(t.grid_id);
        if (gIt == world_grids.end()) continue;
        BuildGrid& g = gIt->second;
        // Проверка энергии
        if (type->uses_power)
        {
            if (t.net_id > 0 && t.net_id < g.power_grids.size())
                t.has_power = g.power_grids[t.net_id].powered;
            else
                t.has_power = false;

if (!t.has_power)
{
t.has_active_target = false;
continue;
}
}
else
{
t.has_power = true;
}
// Если требуются патроны и их нет — турель не ищет цели
if (type->ammo_item_id > 0 && t.ammo_count <= 0)
{
t.has_active_target = false;
continue;
}
// Уровень 1: база спит, мобов в охранном шаре нет
if (!gridHasAnyMobInUmbrella[t.grid_id])
{
t.has_active_target = false;
continue;
}
Vector3 pivotWorld = GetTurretPivotWorld(g, t, *type);
float maxRange = std::max(type->attack.max_range.min_val, type->attack.max_range.max_val);
// Проверяем валидность текущей активной цели (Уровень 3)
const MobInstance* lockedMob = nullptr;
if (t.has_active_target)
{
for (const auto& mob : activeMobs)
{
if (mob.uid == t.target_mob_uid)
{
const MobType* mType = mob_manager.GetMobType(mob.type_id);
if (mType && IsMobValidTarget(mob, *mType, t.target_mode) &&
Vector3DistanceSqr(pivotWorld, mob.pos) <= maxRange * maxRange)
{
lockedMob = &mob;
}
break;
}
}
if (!lockedMob)
t.has_active_target = false;
}
// Если цели нет — выполняем поиск только по дежурному скану 1 раз в 10 тиков (Уровень 2)
if (!lockedMob && gridShouldScanThisFrame[t.grid_id])
{
uint64_t foundUid = FindBestMobForTurret(t, *type, pivotWorld, maxRange);
if (foundUid != 0)
{
t.has_active_target = true;
t.target_mob_uid = foundUid;
for (const auto& mob : activeMobs)
{
if (mob.uid == foundUid) { lockedMob = &mob; break; }
}
}
}
// Уровень 3: активное слежение и стрельба каждый тик
if (lockedMob)
{
float dist = Vector3Distance(pivotWorld, lockedMob->pos);
float avgSpeed = std::max(1.0f, (type->attack.projectile_speed.min_val + type->attack.projectile_speed.max_val) * 0.5f);
float timeOfFlight = dist / avgSpeed;
Vector3 predictedPos = Vector3Add(lockedMob->pos, Vector3Scale(lockedMob->vel, timeOfFlight));
// Переводим цель в локальный базис основания турели
Quaternion invBaseRot = QuaternionInvert(GetTurretBaseRotation(g, t.rotation));
Vector3 localDir = Vector3RotateByQuaternion(Vector3Subtract(predictedPos, pivotWorld), invBaseRot);
if (Vector3LengthSqr(localDir) > 0.0001f)
{
localDir = Vector3Normalize(localDir);
float desiredYaw = std::atan2(localDir.z, localDir.x);
float desiredPitch = std::asin(std::clamp(localDir.y, -0.98f, 0.98f));
float turnStep = std::clamp(dt * 8.0f, 0.0f, 1.0f);
float diffYaw = desiredYaw - t.yaw_rad;
while (diffYaw > PI) diffYaw -= 2.0f * PI;
while (diffYaw < -PI) diffYaw += 2.0f * PI;
t.yaw_rad += diffYaw * turnStep;
t.pitch_rad += (desiredPitch - t.pitch_rad) * turnStep;
}
if (t.cooldown_timer <= 0.0f)
{
FireTurret(t, *type, g, pivotWorld, predictedPos);
}
}
}
UpdateProjectiles(dt, outMobResult);
}
void TurretManager::Draw3D(const Camera3D& cam, float maxRenderDist) const
{
    float limitSq = maxRenderDist * maxRenderDist;

    for (const auto& t : turrets)
    {
        const TurretType* type = GetTurretType(t.type_id);
        if (!type) continue;
        auto gIt = world_grids.find(t.grid_id);
        if (gIt == world_grids.end()) continue;

        const BuildGrid& g = gIt->second;
        Vector3 baseCenter = GetTurretWorldCenter(g, t, *type);
        if (Vector3DistanceSqr(cam.position, baseCenter) > limitSq)
            continue;

        BlockSize sz = type->get_rotated_size(t.rotation);
        float boundRadius = std::sqrt((float)(sz.x * sz.x + sz.y * sz.y + sz.z * sz.z)) * 5.5f;

        // Отсечение турелей вне поля зрения камеры (Frustum Culling)
        if (!IsSphereInFrustum(cam, baseCenter, boundRadius))
            continue;

        bool isHitFlashing = (t.hit_flash_timer > 0.0f);
        Quaternion baseRot = GetTurretBaseRotation(g, t.rotation);

        // 1. Неподвижное основание (GPU-инстансинг через g_instancedBatcher)
        Model* baseMdl = nullptr;
        if (!type->base_model_path.empty() && type->base_model_path != "none" && type->base_model_path != "NONE")
        {
            auto it = model_cache.find(ResolveModAssetPath(type->base_model_path));
            if (it != model_cache.end() && it->second.meshCount > 0)
                baseMdl = const_cast<Model*>(&it->second);
        }

        if (baseMdl)
        {
            if (isHitFlashing)
            {
                Vector3 axis = { 0.0f, 1.0f, 0.0f };
                float angle = 0.0f;
                QuaternionToAxisAngle(baseRot, &axis, &angle);
                DrawModelEx(*baseMdl, baseCenter, axis, angle * RAD2DEG, Vector3{ 1.0f, 1.0f, 1.0f }, RED);
            }
            else
            {
                Matrix baseMat = MatrixMultiply(
                    QuaternionToMatrix(baseRot),
                    MatrixTranslate(baseCenter.x, baseCenter.y, baseCenter.z)
                );
                g_instancedBatcher.SubmitPreCulled(baseMdl, baseMat);
            }
        }
        else
        {
            Vector3 fullBoxSize = { sz.x * 10.0f, sz.y * 10.0f, sz.z * 10.0f };
            Color bodyFill = isHitFlashing ? Color{ 200, 60, 60, 150 } : Color{ 65, 72, 84, 135 };
            Matrix rotMat = QuaternionToMatrix(g.rotation);
            Matrix transMat = MatrixTranslate(baseCenter.x, baseCenter.y, baseCenter.z);
            rlPushMatrix();
            rlMultMatrixf(MatrixToFloat(MatrixMultiply(rotMat, transMat)));
            DrawCubeV(Vector3{ 0.0f, 0.0f, 0.0f }, fullBoxSize, bodyFill);
            DrawCubeWiresV(Vector3{ 0.0f, 0.0f, 0.0f }, fullBoxSize, DARKGRAY);
            rlPopMatrix();
        }

        // 2. Поворотная пушка (GPU-инстансинг через g_instancedBatcher)
        Vector3 pivotWorld = GetTurretPivotWorld(g, t, *type);
        Quaternion yawQ = QuaternionFromAxisAngle(Vector3{ 0.0f, 1.0f, 0.0f }, t.yaw_rad);
        Quaternion pitchQ = QuaternionFromAxisAngle(Vector3{ 0.0f, 0.0f, 1.0f }, t.pitch_rad);
        Quaternion headRot = QuaternionMultiply(baseRot, QuaternionMultiply(yawQ, pitchQ));

        Model* headMdl = nullptr;
        if (!type->head_model_path.empty() && type->head_model_path != "none" && type->head_model_path != "NONE")
        {
            auto it = model_cache.find(ResolveModAssetPath(type->head_model_path));
            if (it != model_cache.end() && it->second.meshCount > 0)
                headMdl = const_cast<Model*>(&it->second);
        }

        if (headMdl)
        {
            if (isHitFlashing)
            {
                Vector3 axis = { 0.0f, 1.0f, 0.0f };
                float angle = 0.0f;
                QuaternionToAxisAngle(headRot, &axis, &angle);
                DrawModelEx(*headMdl, pivotWorld, axis, angle * RAD2DEG, Vector3{ 1.0f, 1.0f, 1.0f }, RED);
            }
            else
            {
                Matrix headMat = MatrixMultiply(
                    QuaternionToMatrix(headRot),
                    MatrixTranslate(pivotWorld.x, pivotWorld.y, pivotWorld.z)
                );
                g_instancedBatcher.SubmitPreCulled(headMdl, headMat);
            }
        }
        else
        {
            float minDim = (float)std::min({ sz.x, sz.y, sz.z }) * 10.0f;
            float maxDim = (float)std::max({ sz.x, sz.y, sz.z }) * 10.0f;
            float sphereRadius = minDim * 0.34f;
            float barrelLength = maxDim * 0.68f;
            float barrelRadius = std::max(0.35f, minDim * 0.065f);

            DrawSphere(pivotWorld, sphereRadius, LIGHTGRAY);
            DrawSphereWires(pivotWorld, sphereRadius, 8, 8, DARKGRAY);

            Vector3 fwd = GetTurretBarrelForward(g, t);
            Vector3 barrelTip = Vector3Add(pivotWorld, Vector3Scale(fwd, barrelLength));
            DrawCylinderEx(pivotWorld, barrelTip, barrelRadius * 1.15f, barrelRadius, 8, GRAY);
            DrawSphere(barrelTip, barrelRadius * 1.05f, ORANGE);
        }
    }

    // Отрисовка снарядов турели
    for (const auto& proj : projectiles)
    {
        if (Vector3DistanceSqr(cam.position, proj.pos) > limitSq)
            continue;
        if (!IsSphereInFrustum(cam, proj.pos, proj.radius * 3.5f))
            continue;
        DrawSphere(proj.pos, proj.radius * 3.0f, GOLD);
    }
}

void TurretManager::DrawTurretPreview(unsigned itemId, Vector3 aimWorldPos, uint8_t rotation) const
{
    const TurretType* type = GetTurretTypeByItem((int)itemId);
    if (!type) return;

    uint8_t rot = rotation & 3;
    BlockSize sz = type->get_rotated_size(rot);

    uint32_t gridId = 0;
    GridPos localPos = { 0, 0, 0 };
    bool hasSnap = find_snap_grid(aimWorldPos, 18.0f, gridId, localPos);

    bool valid = false;
    Vector3 worldCenter = aimWorldPos;
    Quaternion previewRot = QuaternionFromAxisAngle(Vector3{ 0.0f, 1.0f, 0.0f }, (float)rot * (PI * 0.5f));

    if (hasSnap)
    {
        auto gIt = world_grids.find(gridId);
        if (gIt != world_grids.end())
        {
            const BuildGrid& g = gIt->second;
            bool supportOk = !type->requires_foundation || g.has_box_support(localPos, sz);
            valid = g.is_box_free(localPos, sz) &&
                    IsBoxFreeOfTurrets(gridId, localPos, sz) &&
                    supportOk;

            Vector3 localCenter = {
                (localPos.x + (sz.x - 1) * 0.5f) * 10.0f,
                (localPos.y + (sz.y - 1) * 0.5f) * 10.0f,
                (localPos.z + (sz.z - 1) * 0.5f) * 10.0f
            };
            worldCenter = Vector3Add(g.origin, Vector3RotateByQuaternion(localCenter, g.rotation));
            previewRot = g.rotation;
        }
    }

    Color fillCol = valid ? Color{ 80, 220, 120, 140 } : Color{ 230, 70, 70, 140 };
    Color wireCol = valid ? GREEN : RED;

    Matrix rotMat = QuaternionToMatrix(previewRot);
    Matrix transMat = MatrixTranslate(worldCenter.x, worldCenter.y, worldCenter.z);
    rlPushMatrix();
    rlMultMatrixf(MatrixToFloat(MatrixMultiply(rotMat, transMat)));
    DrawCubeV(Vector3{ 0.0f, 0.0f, 0.0f }, Vector3{ sz.x * 9.6f, sz.y * 9.6f, sz.z * 9.6f }, fillCol);
    DrawCubeWiresV(Vector3{ 0.0f, 0.0f, 0.0f }, Vector3{ sz.x * 9.8f, sz.y * 9.8f, sz.z * 9.8f }, wireCol);
    rlPopMatrix();
}

void TurretManager::DrawHUDTooltip(const Camera3D& cam) const
{
    GridTarget hit;
    float dist = 0.0f;
    if (!RaycastTurret(cam, 15.0f, hit, dist))
        return;

    for (const auto& t : turrets)
    {
        if (t.grid_id != hit.grid_id || !(t.anchor == hit.pos))
            continue;
        const TurretType* type = GetTurretType(t.type_id);
        if (!type) return;

        int cx = GetScreenWidth() / 2;
        int cy = GetScreenHeight() / 2 + 34;

        char buf[160];
        const char* modeText = (t.target_mode == TurretTargetMode::HOSTILE_ONLY) ? "Только враги" : "Все кроме игрока";
        std::snprintf(buf, sizeof(buf), "%s | HP: %d/%d | Режим: %s [E]", type->name.c_str(), t.hp, type->max_hp, modeText);
        DrawTextRu(buf, cx - 170, cy, 18, RAYWHITE);
        return;
    }
}

bool TurretManager::TryOpenTurretGUI(const Camera3D& cam, float maxDist)
{
    GridTarget hit;
    float dist = 0.0f;
    if (!RaycastTurret(cam, maxDist, hit, dist))
        return false;

    opened_turret_target = hit;
    has_opened_turret = true;
    return true;
}

void TurretManager::DrawTurretGUI(inventori& inv, Vector3 dropPos)
{
    (void)dropPos;
    if (!has_opened_turret)
        return;

    TurretInstance* targetTurret = nullptr;
    for (auto& t : turrets)
    {
        if (t.grid_id == opened_turret_target.grid_id && t.anchor == opened_turret_target.pos)
        {
            targetTurret = &t;
            break;
        }
    }

    if (!targetTurret)
    {
        has_opened_turret = false;
        return;
    }

    const TurretType* type = GetTurretType(targetTurret->type_id);
    if (!type)
    {
        has_opened_turret = false;
        return;
    }

    int w = 420;
    int h = 250;
    int x = (GetScreenWidth() - w) / 2;
    int y = (GetScreenHeight() - h) / 2;

    DrawRectangle(x, y, w, h, Color{ 22, 26, 34, 240 });
    DrawRectangleLines(x, y, w, h, SKYBLUE);

    DrawTextRu(type->name.c_str(), x + 18, y + 14, 22, WHITE);

    // Кнопка закрытия [X]
    Rectangle closeBtn = { (float)(x + w - 38), (float)(y + 12), 26.0f, 26.0f };
    DrawRectangleRec(closeBtn, MAROON);
    DrawTextRu("X", (int)closeBtn.x + 7, (int)closeBtn.y + 4, 18, WHITE);
    if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON) && CheckCollisionPointRec(GetMousePosition(), closeBtn))
    {
        has_opened_turret = false;
        return;
    }

    // Прочность и энергия
    char hpLine[96];
    std::snprintf(hpLine, sizeof(hpLine), "Прочность: %d / %d (Броня: %d)", targetTurret->hp, type->max_hp, type->defense);
    DrawTextRu(hpLine, x + 18, y + 50, 18, LIGHTGRAY);

    if (!type->uses_power)
        DrawTextRu("Питание: Автономная (энергия не требуется)", x + 18, y + 76, 18, GREEN);
    else if (targetTurret->has_power)
        DrawTextRu("Питание: Подключено к сети ЛЭП", x + 18, y + 76, 18, GREEN);
    else
        DrawTextRu("Питание: НЕТ ЭНЕРГИИ!", x + 18, y + 76, 18, RED);

    // Буфер боеприпасов + кнопка ручной загрузки из инвентаря
    if (type->ammo_item_id <= 0)
    {
        DrawTextRu("Боеприпасы: Энергетический выстрел (без патронов)", x + 18, y + 104, 18, SKYBLUE);
    }
    else
    {
        char ammoLine[96];
        std::snprintf(ammoLine, sizeof(ammoLine), "Боезапас (ID %d): %d / %d", type->ammo_item_id, targetTurret->ammo_count, type->max_ammo_buffer);
        DrawTextRu(ammoLine, x + 18, y + 104, 18, GOLD);

        Rectangle loadBtn = { (float)(x + 18), (float)(y + 132), 190.0f, 30.0f };
        bool hoverLoad = CheckCollisionPointRec(GetMousePosition(), loadBtn);
        DrawRectangleRec(loadBtn, hoverLoad ? Color{ 55, 95, 65, 255 } : Color{ 40, 70, 48, 255 });
        DrawRectangleLinesEx(loadBtn, 1.0f, GREEN);
        DrawTextRu("Загрузить патроны", (int)loadBtn.x + 12, (int)loadBtn.y + 6, 17, WHITE);

        if (hoverLoad && IsMouseButtonPressed(MOUSE_LEFT_BUTTON))
        {
            int need = type->max_ammo_buffer - targetTurret->ammo_count;
            if (need > 0 && inv.can_min_amount((unsigned)type->ammo_item_id, 1))
            {
                unsigned toTake = 1;
                while ((int)toTake < need && inv.can_min_amount((unsigned)type->ammo_item_id, toTake + 1))
                    ++toTake;
                inv.do_min_amount((unsigned)type->ammo_item_id, toTake);
                targetTurret->ammo_count += (int)toTake;
            }
        }
    }

    // Кнопка переключения режима огня (дублирует 3D-рубильник)
    Rectangle modeBtn = { (float)(x + 18), (float)(y + 176), (float)(w - 36), 44.0f };
    bool hoverMode = CheckCollisionPointRec(GetMousePosition(), modeBtn);
bool isHostileOnly = (targetTurret->target_mode == TurretTargetMode::HOSTILE_ONLY);
Color btnFill = isHostileOnly ? Color{ 35, 65, 105, 255 } : Color{ 120, 65, 25, 255 };
if (hoverMode)
{
btnFill.r = (unsigned char)std::min(255, btnFill.r + 25);
btnFill.g = (unsigned char)std::min(255, btnFill.g + 25);
btnFill.b = (unsigned char)std::min(255, btnFill.b + 25);
}
DrawRectangleRec(modeBtn, btnFill);
DrawRectangleLinesEx(modeBtn, 2.0f, isHostileOnly ? SKYBLUE : ORANGE);
const char* modeLabel = isHostileOnly
? "Режим: ТОЛЬКО ВРАГИ (нажмите для смены)"
: "Режим: ВСЕ КРОМЕ ИГРОКА (нажмите для смены)";
DrawTextRu(modeLabel, (int)modeBtn.x + 16, (int)modeBtn.y + 13, 18, WHITE);
if (hoverMode && IsMouseButtonPressed(MOUSE_LEFT_BUTTON))
{
targetTurret->target_mode = isHostileOnly
? TurretTargetMode::ALL_EXCEPT_PLAYER
: TurretTargetMode::HOSTILE_ONLY;
}
}
void TurretManager::CopyTurretsInAABB(uint32_t gridId, GridPos minCell, GridPos maxCell, std::vector<TurretBlueprintItem>& outItems) const
{
    outItems.clear();
    GridPos lo = {
        std::min(minCell.x, maxCell.x),
        std::min(minCell.y, maxCell.y),
        std::min(minCell.z, maxCell.z)
    };
    GridPos hi = {
        std::max(minCell.x, maxCell.x),
        std::max(minCell.y, maxCell.y),
        std::max(minCell.z, maxCell.z)
    };

    for (const auto& t : turrets)
    {
        if (t.grid_id != gridId)
            continue;

        const TurretType* type = GetTurretType(t.type_id);
        if (!type)
            continue;

        BlockSize sz = type->get_rotated_size(t.rotation);
        GridPos tMax = { t.anchor.x + sz.x - 1, t.anchor.y + sz.y - 1, t.anchor.z + sz.z - 1 };

        // Проверяем пересечение габарита турели с выделенным AABB
        if (tMax.x < lo.x || t.anchor.x > hi.x ||
            tMax.y < lo.y || t.anchor.y > hi.y ||
            tMax.z < lo.z || t.anchor.z > hi.z)
            continue;

        TurretBlueprintItem bp;
        // Сохраняем исходный якорь t.anchor (как в collect_power_for_blueprint):
        // bloks.cpp сам приведёт rel_pos к единому minCell всех объектов чертежа
        bp.rel_pos = t.anchor;
        bp.bounds_size = { hi.x - lo.x + 1, hi.y - lo.y + 1, hi.z - lo.z + 1 };
        bp.type_id = t.type_id;
        bp.rotation = t.rotation & 3;
        bp.target_mode = t.target_mode;
        bp.ammo_item_id = type->ammo_item_id;
        outItems.push_back(bp);
    }
}

bool TurretManager::CanPasteTurretBlueprint(uint32_t gridId, GridPos baseAnchor, uint8_t rotation, const std::vector<TurretBlueprintItem>& items) const
{
    if (items.empty())
        return true;

    auto gIt = world_grids.find(gridId);
    if (gIt == world_grids.end())
        return false;

    const BuildGrid& g = gIt->second;
    std::vector<std::pair<GridPos, BlockSize>> placedBoxes;
    placedBoxes.reserve(items.size());

    // Вычисляем габарит группы турелей (если bounds_size не был уточнён снаружи)
    int maxX = 1, maxY = 1, maxZ = 1;
    for (const auto& bp : items)
    {
        const TurretType* tType = GetTurretType(bp.type_id);
        BlockSize bSz = tType ? tType->get_rotated_size(bp.rotation) : BlockSize{ 1, 1, 1 };
        maxX = std::max({ maxX, bp.bounds_size.x, bp.rel_pos.x + bSz.x });
        maxY = std::max({ maxY, bp.bounds_size.y, bp.rel_pos.y + bSz.y });
        maxZ = std::max({ maxZ, bp.bounds_size.z, bp.rel_pos.z + bSz.z });
    }
    BlockSize effectiveBounds = { maxX, maxY, maxZ };

    for (const auto& bp : items)
    {
        const TurretType* type = GetTurretType(bp.type_id);
        if (!type)
            return false;

        uint8_t finalRot = (bp.rotation + rotation) & 3;
        BlockSize oldSz = type->get_rotated_size(bp.rotation);
        BlockSize sz = type->get_rotated_size(finalRot);
        GridPos rotRel = RotateTurretRelInBounds(bp.rel_pos, oldSz, effectiveBounds, rotation);
        GridPos targetAnchor = {
            baseAnchor.x + rotRel.x,
            baseAnchor.y + rotRel.y,
            baseAnchor.z + rotRel.z
        };

        if (!g.is_box_free(targetAnchor, sz) || !IsBoxFreeOfTurrets(gridId, targetAnchor, sz))
            return false;
        if (type->requires_foundation && !g.has_box_support(targetAnchor, sz))
            return false;

        for (const auto& prev : placedBoxes)
        {
            if (BoxesOverlap(targetAnchor, sz, prev.first, prev.second))
                return false;
        }
        placedBoxes.emplace_back(targetAnchor, sz);
    }

    return true;
}

void TurretManager::PasteTurretBlueprint(uint32_t gridId, GridPos baseAnchor, uint8_t rotation, const std::vector<TurretBlueprintItem>& items, inventori& inv)
{
    if (items.empty())
        return;

    auto gIt = world_grids.find(gridId);
    if (gIt == world_grids.end())
        return;

    BuildGrid& g = gIt->second;
    int placedCount = 0;

    int maxX = 1, maxY = 1, maxZ = 1;
    for (const auto& bp : items)
    {
        const TurretType* tType = GetTurretType(bp.type_id);
        BlockSize bSz = tType ? tType->get_rotated_size(bp.rotation) : BlockSize{ 1, 1, 1 };
        maxX = std::max({ maxX, bp.bounds_size.x, bp.rel_pos.x + bSz.x });
        maxY = std::max({ maxY, bp.bounds_size.y, bp.rel_pos.y + bSz.y });
        maxZ = std::max({ maxZ, bp.bounds_size.z, bp.rel_pos.z + bSz.z });
    }
    BlockSize effectiveBounds = { maxX, maxY, maxZ };

    for (const auto& bp : items)
    {
        const TurretType* type = GetTurretType(bp.type_id);
        if (!type || type->item_id <= 0)
            continue;

        if (!inv.can_min_amount((unsigned)type->item_id, 1))
            continue;

        uint8_t finalRot = (bp.rotation + rotation) & 3;
        BlockSize oldSz = type->get_rotated_size(bp.rotation);
        BlockSize sz = type->get_rotated_size(finalRot);
        GridPos rotRel = RotateTurretRelInBounds(bp.rel_pos, oldSz, effectiveBounds, rotation);
        GridPos targetAnchor = {
            baseAnchor.x + rotRel.x,
            baseAnchor.y + rotRel.y,
            baseAnchor.z + rotRel.z
        };

        if (!g.is_box_free(targetAnchor, sz) || !IsBoxFreeOfTurrets(gridId, targetAnchor, sz))
            continue;
        if (type->requires_foundation && !g.has_box_support(targetAnchor, sz))
            continue;

        inv.do_min_amount((unsigned)type->item_id, 1);

        TurretInstance inst;
        inst.uid = next_turret_uid++;
        inst.type_id = type->type_id;
        inst.grid_id = gridId;
        inst.anchor = targetAnchor;
        inst.rotation = finalRot;
        inst.hp = type->max_hp;
        inst.target_mode = bp.target_mode;
        inst.has_power = !type->uses_power;

        turrets.push_back(inst);
        ++placedCount;
    }

    if (placedCount > 0)
    {
        MarkGridUmbrellaDirty(gridId);
        ping_unconnected_conveyors(g);
        SyncPowerWithGrid(gridId);
        PlayRandomBuildSound();
    }
}

void TurretManager::ClearAllTurrets()
{
    turrets.clear();
    projectiles.clear();
    grid_umbrellas.clear();
    has_opened_turret = false;
}

void TurretManager::RestoreTurret(const TurretInstance& saved)
{
if (!GetTurretType(saved.type_id))
return;
TurretInstance inst = saved;
if (inst.uid == 0)
inst.uid = next_turret_uid++;
else if (inst.uid >= next_turret_uid)
next_turret_uid = inst.uid + 1;
    inst.has_active_target = false;
    inst.target_mob_uid = 0;

    turrets.push_back(inst);

MarkGridUmbrellaDirty(inst.grid_id);
}