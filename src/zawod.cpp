#include "structurs.hpp"
#include <sstream>
#include "planets.hpp"
#include "turrets.hpp"
#include "player.hpp"
#include "engine_core.hpp"
#include "settings.hpp"

std::vector<bloks_const_data> blocks_id;
std::vector<Matrix> g_blockOffsetScaleMats;
GridTarget opened_block_target = { 0, { 0, 0, 0 } };
bool has_opened_block = false;
uint8_t build_block_rot = 0;
uint8_t build_block_tilt = 0;

namespace
{
    std::array<Sound, 3> g_buildSounds = {};
    std::array<bool, 3> g_buildSoundsLoaded = { false, false, false };

    struct LoopSoundEntry
    {
        Sound sound{};
        bool loaded = false;
        std::vector<Vector3> emitters;
    };

    std::unordered_map<std::string, LoopSoundEntry> g_loopSounds;

    struct DeferredSoundEvent
    {
        std::string sound_path;
        Vector3 world_pos = { 0.0f, 0.0f, 0.0f };
    };

    struct DeferredTurretAmmoEvent
    {
        uint32_t grid_id = 0;
        GridPos target_cell = { 0, 0, 0 };
        unsigned item_id = 0;
        unsigned count = 0;
    };

    ThreadScratchPool<DeferredSoundEvent> g_soundScratchPool;
    ThreadScratchPool<DeferredTurretAmmoEvent> g_turretAmmoScratchPool;

    void LoadBuildSoundsInternal()
    {
        for (int i = 0; i < 3; i++)
        {
            if (g_buildSoundsLoaded[i]) continue;
            std::string rawPath = TextFormat("sounds/build_%d.wav", i + 1);
            std::string resolvedPath = ResolveModAssetPath(rawPath);
            if (FileExists(resolvedPath.c_str()))
            {
                g_buildSounds[i] = LoadSound(resolvedPath.c_str());
                g_buildSoundsLoaded[i] = true;
            }
        }
    }

    void UnloadAllBuildingSoundsInternal()
    {
        for (int i = 0; i < 3; i++)
        {
            if (g_buildSoundsLoaded[i])
            {
                UnloadSound(g_buildSounds[i]);
                g_buildSounds[i] = Sound{};
                g_buildSoundsLoaded[i] = false;
            }
        }

        for (auto& kv : g_loopSounds)
        {
            if (kv.second.loaded)
            {
                if (IsSoundPlaying(kv.second.sound)) StopSound(kv.second.sound);
                UnloadSound(kv.second.sound);
            }
        }
        g_loopSounds.clear();
    }
}

void PlayRandomBuildSound()
{
    std::array<int, 3> validIndices = {};
    int validCount = 0;
    for (int i = 0; i < 3; i++)
    {
        if (g_buildSoundsLoaded[i])
        {
            validIndices[validCount++] = i;
        }
    }
    if (validCount == 0) return;

    int pick = validIndices[GetRandomValue(0, validCount - 1)];
    PlaySound(g_buildSounds[pick]);
}

void RegisterActiveSoundEmitter(const std::string& soundPath, Vector3 pos)
{
    if (soundPath.empty() || soundPath == "none") return;

    std::string resolvedPath = ResolveModAssetPath(soundPath);
    auto it = g_loopSounds.find(resolvedPath);
    if (it == g_loopSounds.end())
    {
        LoopSoundEntry entry;
        if (FileExists(resolvedPath.c_str()))
        {
            entry.sound = LoadSound(resolvedPath.c_str());
            entry.loaded = true;
        }
        it = g_loopSounds.emplace(resolvedPath, std::move(entry)).first;
    }

    if (it->second.loaded)
    {
        it->second.emitters.push_back(pos);
    }
}

void QueueGridSoundEmitter(size_t workerId, const std::string& soundPath, Vector3 worldPos)
{
    if (soundPath.empty() || soundPath == "none") return;
    if (workerId == SIZE_MAX)
    {
        RegisterActiveSoundEmitter(soundPath, worldPos);
        return;
    }
    g_soundScratchPool.Get(workerId).push_back({ soundPath, worldPos });
}

void QueueGridTurretAmmoInsert(size_t workerId, uint32_t gridId, GridPos targetCell, unsigned itemId, unsigned count)
{
    if (itemId == 0 || count == 0) return;
    if (workerId == SIZE_MAX)
    {
        turret_manager.InsertAmmoAt(gridId, targetCell, itemId, count);
        return;
    }
    g_turretAmmoScratchPool.Get(workerId).push_back({ gridId, targetCell, itemId, count });
}

void SimulateSingleGridTick(BuildGrid& g, float dt, size_t workerId)
{
    for (auto& pair : g.blocks)
    {
        if (!pair.second.sleeping())
        {
            pair.second.krawting(dt, workerId, pair.first);
            pair.second.push_outputs_to_neighbors(g, pair.first);
        }
    }
    tick_grid_conveyors(g, dt, workerId);
    tick_grid_inserters(g, dt, workerId);
}

void FlushGridSimulationEvents()
{
    g_soundScratchPool.ForEachCollected([](const DeferredSoundEvent& ev) {
        RegisterActiveSoundEmitter(ev.sound_path, ev.world_pos);
    });
    g_soundScratchPool.ClearAllKeepCapacity();

    g_turretAmmoScratchPool.ForEachCollected([](const DeferredTurretAmmoEvent& ev) {
        turret_manager.InsertAmmoAt(ev.grid_id, ev.target_cell, ev.item_id, ev.count);
    });
    g_turretAmmoScratchPool.ClearAllKeepCapacity();
}

void UpdateBuildingLoopSounds(const Vector3& listenerPos, float dt)
{
    (void)dt;
    constexpr float maxDist = 100.0f;
    constexpr float maxDistSq = maxDist * maxDist;

    for (auto& kv : g_loopSounds)
    {
        LoopSoundEntry& entry = kv.second;
        if (!entry.loaded)
        {
            entry.emitters.clear();
            continue;
        }

        float totalVol = 0.0f;
        for (const Vector3& pos : entry.emitters)
        {
            float distSq = Vector3DistanceSqr(listenerPos, pos);
            if (distSq >= maxDistSq) continue;

            float dist = std::sqrt(distSq);
            float factor = 1.0f - (dist / maxDist);
            totalVol += (factor * factor) * 0.45f;
        }
        entry.emitters.clear();

        float finalVol = std::min(1.0f, totalVol);
        if (finalVol > 0.001f)
        {
            SetSoundVolume(entry.sound, finalVol);
            if (!IsSoundPlaying(entry.sound))
            {
                PlaySound(entry.sound);
            }
        }
        else
        {
            if (IsSoundPlaying(entry.sound))
            {
                StopSound(entry.sound);
            }
        }
    }
}

void LoadBlocksData()
{
    UnloadBlocksModels();
    blocks_id.clear();
    g_blockOffsetScaleMats.clear();
    LoadBuildSoundsInternal();

    size_t workerCount = g_jobSystem.IsInitialized() ? g_jobSystem.GetWorkerCount() : std::max<size_t>(1, std::thread::hardware_concurrency());
    g_soundScratchPool.ResizeWorkers(workerCount);
    g_turretAmmoScratchPool.ResizeWorkers(workerCount);

    std::ifstream file = OpenModConfig("zawod.txt");
    if (!file.is_open()) return;

    std::unordered_map<std::string, Model*> loadedModelsCache;

    std::string line;
    while (std::getline(file, line))
    {
        if (line.empty() || line.front() == '#' || line.rfind("//", 0) == 0)
        {
            continue;
        }

        std::istringstream iss(line);
        unsigned item_id = 0;
        unsigned spd = 4;
        int sx = 1, sy = 1, sz = 1;
        int auto_out = 0;
        int pwr_use = 0;
        std::string model_path;
        size_t recipe_count = 0;

        if (!(iss >> item_id >> spd >> sx >> sy >> sz >> auto_out >> pwr_use >> model_path >> recipe_count))
        {
            continue;
        }

        bloks_const_data info;
        info.power_usage = pwr_use;
        info.id_predmet = item_id;
        info.speed = (uint8_t)spd;
        info.big = bloks_const_data::pack_size(sx, sy, sz);
        info.auto_output = (auto_out != 0);

        std::string resolved_path = (model_path != "none") ? ResolveModAssetPath(model_path) : "none";
        if (resolved_path != "none" && std::filesystem::exists(resolved_path))
        {
            if (loadedModelsCache.count(resolved_path))
            {
                info.model = loadedModelsCache[resolved_path];
            }
            else
            {
                Model* newModel = new Model(LoadModel(resolved_path.c_str()));
                loadedModelsCache[resolved_path] = newModel;
                info.model = newModel;
            }
        }
        else
        {
            info.model = nullptr;
        }

        for (size_t i = 0; i < recipe_count; i++)
        {
            unsigned rec_idx = 0;
            if (iss >> rec_idx)
            {
                info.allowed_recipes.push_back(rec_idx);
            }
        }

        std::string sound_path;
        if (iss >> sound_path && !sound_path.empty())
        {
            info.work_sound_path = sound_path;
        }

        int mHp = 100;
        int arm = 0;
        int reqFound = 1;
        if (iss >> mHp && mHp > 0) info.max_hp = mHp;
        if (iss >> arm && arm >= 0) info.armor = arm;
        if (iss >> reqFound) info.requires_foundation = (reqFound != 0);

        Matrix offsetScale = MatrixIdentity();
        if (info.model != nullptr && info.model->meshCount > 0)
        {
            BlockSize baseSz = info.get_size();
            float baseW = baseSz.x * 10.0f;
            float baseH = baseSz.y * 10.0f;
            float baseD = baseSz.z * 10.0f;

            BoundingBox box = GetModelBoundingBox(*info.model);
            Vector3 meshCenter = Vector3Lerp(box.min, box.max, 0.5f);
            Vector3 meshSize = Vector3Subtract(box.max, box.min);

            float scaleX = (meshSize.x > 0.001f) ? (baseW / meshSize.x) : 1.0f;
            float scaleY = (meshSize.y > 0.001f) ? (baseH / meshSize.y) : 1.0f;
            float scaleZ = (meshSize.z > 0.001f) ? (baseD / meshSize.z) : 1.0f;

            Matrix matOffset = MatrixTranslate(-meshCenter.x, -meshCenter.y, -meshCenter.z);
            Matrix matScale = MatrixScale(scaleX, scaleY, scaleZ);
            offsetScale = MatrixMultiply(matOffset, matScale);
        }

        blocks_id.push_back(info);
        g_blockOffsetScaleMats.push_back(offsetScale);
    }

    file.close();
}

void bloks::set_power_state(uint32_t nId, bool pwr)
{
    const bloks_const_data* info = get_info();
    int usage = info ? info->power_usage : 0;

    auto gIt = world_grids.find(grid_id);
    if (power_applied && net_id != 0 && gIt != world_grids.end())
    {
        update_network_power_delta(gIt->second, net_id, -usage);
        power_applied = false;
    }

    net_id = nId;
    if (net_id == 0 || gIt == world_grids.end())
    {
        has_power = false;
        return;
    }

    has_power = (usage >= 0) ? true : pwr;
    bool passiveGen = (usage > 0 && info->allowed_recipes.empty());

    if ((passiveGen || (flag_aktiw && time > 0.0f)) && usage != 0)
    {
        update_network_power_delta(gIt->second, net_id, usage);
        power_applied = true;
    }
}

void UnloadBlocksModels()
{
    UnloadAllBuildingSoundsInternal();
    std::vector<Model*> freed;
    for (size_t i = 0; i < blocks_id.size(); i++)
    {
        Model* m = blocks_id[i].model;
        if (m != nullptr)
        {
            if (std::find(freed.begin(), freed.end(), m) == freed.end())
            {
                UnloadModel(*m);
                delete m;
                freed.push_back(m);
            }
            blocks_id[i].model = nullptr;
        }
    }
}

void bloks::set_type(unsigned new_type_id)
{
    if (new_type_id < blocks_id.size())
    {
        type_id = new_type_id;
        active_recipe_idx = 0;
        flag_aktiw = false;
        time = 0.0f;
        hp = blocks_id[new_type_id].max_hp;
    }
}

void RotateBuildPlacementCW()
{
    build_conv_dir = (build_conv_dir + 1) % 6;
    build_block_rot = (build_block_rot + 1) & 0x03;
    new_platform_yaw += 15.0f * DEG2RAD;
}

void RotateBuildPlacementCCW()
{
    build_conv_roll = (build_conv_roll + 1) % 4;
    build_block_tilt = (build_block_tilt + 1) & 0x03;
    new_platform_pitch += 15.0f * DEG2RAD;
}

void UpdateBuildRotationHold(float dt)
{
    constexpr float kRotateHoldInterval = 0.3f;
    static float rotate_hold_timer_dir = kRotateHoldInterval;
    static float rotate_hold_timer_roll = kRotateHoldInterval;

    if (IsActionPressed(ACT_ROTATE_DIR))
    {
        rotate_hold_timer_dir = kRotateHoldInterval;
    }
    else if (IsActionDown(ACT_ROTATE_DIR))
    {
        rotate_hold_timer_dir -= dt;
        if (rotate_hold_timer_dir <= 0.0f)
        {
            RotateBuildPlacementCW();
            rotate_hold_timer_dir = kRotateHoldInterval;
        }
    }
    else
    {
        rotate_hold_timer_dir = kRotateHoldInterval;
    }

    if (IsActionPressed(ACT_ROTATE_ROLL))
    {
        rotate_hold_timer_roll = kRotateHoldInterval;
    }
    else if (IsActionDown(ACT_ROTATE_ROLL))
    {
        rotate_hold_timer_roll -= dt;
        if (rotate_hold_timer_roll <= 0.0f)
        {
            RotateBuildPlacementCCW();
            rotate_hold_timer_roll = kRotateHoldInterval;
        }
    }
    else
    {
        rotate_hold_timer_roll = kRotateHoldInterval;
    }
}

unsigned ResolveBlockItemId(const bloks& b)
{
    const bloks_const_data* info = b.get_info();
    if (!info) return 0;
    if (info->id_predmet != 0) return info->id_predmet;

    for (size_t i = 0; i < blocks_id.size(); i++)
    {
        if (blocks_id[i].id_predmet != 0 &&
            blocks_id[i].big == info->big &&
            blocks_id[i].model == info->model)
        {
            return blocks_id[i].id_predmet;
        }
    }

    for (size_t i = 0; i < blocks_id.size(); i++)
    {
        if (blocks_id[i].id_predmet != 0 && blocks_id[i].big == info->big)
        {
            return blocks_id[i].id_predmet;
        }
    }
    return 0;
}

bool can_place_block(unsigned item_id)
{
    if (item_id == 0) return false;
    for (size_t i = 0; i < blocks_id.size(); i++)
    {
        if (blocks_id[i].id_predmet == item_id) return true;
    }
    return false;
}

bool summon_block(slot& bloc, Vector3 aimWorldPos)
{
    if (bloc.id == 0 || bloc.predmet == 0) return false;

    uint32_t snapGridId = 0;
    GridPos xyz;
    if (!find_snap_grid(aimWorldPos, 100.0f, snapGridId, xyz)) return false;

    BuildGrid& g = world_grids[snapGridId];

    for (unsigned i = 0; i < (unsigned)blocks_id.size(); i++)
    {
        if (bloc.id == blocks_id[i].id_predmet)
        {
            uint8_t rot = build_block_rot & 0x03;
            uint8_t tilt = build_block_tilt & 0x03;
            BlockSize sz = blocks_id[i].get_oriented_size(rot, tilt);
            if (!g.is_box_free(xyz, sz)) return false;
            if (blocks_id[i].requires_foundation && !g.has_box_support(xyz, sz)) return false;

            bloc.predmet -= 1;
            if (bloc.predmet == 0) bloc.id = 0;

            bloks b(i);
            b.dir = rot;
            b.roll = tilt;
            b.set_grid_id(snapGridId);


            uint32_t nid = 0;
            bool pwr = false;
            attach_building_to_power(g, xyz, sz, blocks_id[i].power_usage, false, nid, pwr);
            b.set_power_state(nid, pwr);
            g.blocks.emplace(xyz, b);
            g.mark_solid_box(xyz, sz);
            ping_unconnected_conveyors(g);
            PlayRandomBuildSound();
            return true;
        }
    }
    return false;
}

bloks::bloks(unsigned block_type_id)
{
    type_id = block_type_id;
    active_recipe_idx = 0;
    hp = (block_type_id < blocks_id.size()) ? blocks_id[block_type_id].max_hp : 100;
}

const bloks_const_data* bloks::get_info() const
{
    if (type_id < blocks_id.size()) return &blocks_id[type_id];
    return nullptr;
}

const crawt* bloks::get_recipe() const
{
    const bloks_const_data* info = get_info();
    if (!info || info->allowed_recipes.empty()) return nullptr;
    if (active_recipe_idx >= info->allowed_recipes.size()) return nullptr;

    unsigned cr_index = info->allowed_recipes[active_recipe_idx];
    if (cr_index < cr.size()) return &cr[cr_index];
    return nullptr;
}

void bloks::set_recipe(unsigned list_idx)
{
    const bloks_const_data* info = get_info();
    if (info && list_idx < info->allowed_recipes.size())
    {
        active_recipe_idx = list_idx;
        flag_aktiw = false;
        time = 0.0f;
    }
}

void bloks::draw(const BuildGrid& g, GridPos anchor) const
{
    Camera3D dummyCam{};
    dummyCam.position = { 0.0f, 0.0f, 0.0f };
    dummyCam.target = { 0.0f, 0.0f, 0.0f };
    draw(g, anchor, dummyCam);
}

void bloks::draw(const BuildGrid& g, GridPos anchor, const Camera3D& cam) const
{
    uint8_t rot = dir & 0x03;
    uint8_t tilt = roll & 0x03;
    const bloks_const_data* info = get_info();
    BlockSize baseSz = info ? info->get_size() : BlockSize{ 1, 1, 1 };
    BlockSize rotSz = info ? info->get_oriented_size(rot, tilt) : baseSz;

    Vector3 localCenter = {
        (anchor.x + (rotSz.x - 1) * 0.5f) * 10.0f,
        (anchor.y + (rotSz.y - 1) * 0.5f) * 10.0f,
        (anchor.z + (rotSz.z - 1) * 0.5f) * 10.0f
    };
    Vector3 worldCenter = Vector3Add(g.origin, Vector3RotateByQuaternion(localCenter, g.rotation));

    float boundRadius = std::sqrt((float)(rotSz.x * rotSz.x + rotSz.y * rotSz.y + rotSz.z * rotSz.z)) * 5.0f;
    if (!IsSphereInFrustum(cam, worldCenter, boundRadius)) return;

    Quaternion localYaw   = QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, (float)rot * 90.0f * DEG2RAD);
    Quaternion localPitch = QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, (float)tilt * 90.0f * DEG2RAD);
    Quaternion localOrient = QuaternionMultiply(localYaw, localPitch);
    Quaternion fullRot = QuaternionMultiply(g.rotation, localOrient);

    if (info && info->model != nullptr && info->model->meshCount > 0)
    {
        Matrix matOffsetScale = MatrixIdentity();
        if (type_id < g_blockOffsetScaleMats.size())
        {
            matOffsetScale = g_blockOffsetScaleMats[type_id];
        } 
        Matrix matRot = QuaternionToMatrix(fullRot);
        Matrix matPos = MatrixTranslate(worldCenter.x, worldCenter.y, worldCenter.z);
        Matrix fullTransform = MatrixMultiply(MatrixMultiply(matOffsetScale, matRot), matPos);
        Model* mdlPtr = info->model;
        g_instancedBatcher.Submit(mdlPtr, fullTransform, worldCenter, boundRadius, cam);
    }
    else
    {
        float worldW = rotSz.x * 10.0f;
        float worldH = rotSz.y * 10.0f;
        float worldD = rotSz.z * 10.0f;

        Vector3 axis; float angle;
        QuaternionToAxisAngle(fullRot, &axis, &angle);
        rlPushMatrix();
            rlTranslatef(worldCenter.x, worldCenter.y, worldCenter.z);
            rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
            DrawCube({ 0, 0, 0 }, worldW - 0.5f, worldH - 0.5f, worldD - 0.5f, flag_aktiw ? ORANGE : GRAY);
            DrawCubeWires({ 0, 0, 0 }, worldW, worldH, worldD, WHITE);
        rlPopMatrix();
    }
}

void draw_block_preview(const bloks_const_data& info, Vector3 aimWorldPos)
{
    uint8_t rot = build_block_rot & 0x03;
    uint8_t tilt = build_block_tilt & 0x03;
    BlockSize sz = info.get_oriented_size(rot, tilt);
    uint32_t snapGridId = 0;
    GridPos previewGrid;

    if (!find_snap_grid(aimWorldPos, 100.0f, snapGridId, previewGrid))
    {
        DrawCubeWires(aimWorldPos, sz.x * 10.0f, sz.y * 10.0f, sz.z * 10.0f, RED);
        return;
    }

    const BuildGrid& g = world_grids[snapGridId];
    bool ok = g.is_box_free(previewGrid, sz) && (!info.requires_foundation || g.has_box_support(previewGrid, sz));

    Vector3 localCenter = {
        (previewGrid.x + (sz.x - 1) * 0.5f) * 10.0f,
        (previewGrid.y + (sz.y - 1) * 0.5f) * 10.0f,
        (previewGrid.z + (sz.z - 1) * 0.5f) * 10.0f
    };
    Vector3 worldCenter = Vector3Add(g.origin, Vector3RotateByQuaternion(localCenter, g.rotation));
    Vector3 axis; float angle;
    QuaternionToAxisAngle(g.rotation, &axis, &angle);

    Quaternion localYaw   = QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, (float)rot * 90.0f * DEG2RAD);
    Quaternion localPitch = QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, (float)tilt * 90.0f * DEG2RAD);
    Vector3 lFwd = Vector3RotateByQuaternion({ 1.0f, 0.0f, 0.0f }, QuaternionMultiply(localYaw, localPitch));
    Vector3 wFwd = Vector3RotateByQuaternion(lFwd, g.rotation);
    float halfExtent = (std::fabs(lFwd.x) * sz.x + std::fabs(lFwd.y) * sz.y + std::fabs(lFwd.z) * sz.z) * 5.0f;
    Vector3 arrowStart = Vector3Add(worldCenter, Vector3Scale(wFwd, halfExtent * 0.25f));
    Vector3 arrowEnd   = Vector3Add(worldCenter, Vector3Scale(wFwd, halfExtent + 2.5f));
    Vector3 coneBase   = Vector3Subtract(arrowEnd, Vector3Scale(wFwd, 1.4f));

    rlPushMatrix();
        rlTranslatef(worldCenter.x, worldCenter.y, worldCenter.z);
        rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
        DrawCubeWires({ 0, 0, 0 }, sz.x * 10.0f, sz.y * 10.0f, sz.z * 10.0f, ok ? GREEN : RED);
    rlPopMatrix();

    DrawCylinderEx(arrowStart, coneBase, 0.22f, 0.22f, 6, GOLD);
    DrawCylinderEx(coneBase, arrowEnd, 0.65f, 0.0f, 8, GOLD);
}

bool bloks::in(slot& why)
{
    const crawt* rec = get_recipe();
    if (!rec || why.id == 0 || why.predmet == 0) return false;

    if (why.id == rec->in1.id && (in1 + why.predmet <= 100))
    {
        in1 += why.predmet;
        why = { 0, 0 };
        return true;
    }
    if (why.id == rec->in2.id && (in2 + why.predmet <= 100))
    {
        in2 += why.predmet;
        why = { 0, 0 };
        return true;
    }
    if (why.id == rec->in3.id && (in3 + why.predmet <= 100))
    {
        in3 += why.predmet;
        why = { 0, 0 };
        return true;
    }
    return false;
}

void bloks::krawting(float dt, size_t workerId, GridPos anchor)
{
    if (dt < 0.0f) dt = GetFrameTime();
    const bloks_const_data* info = get_info();
    if (!info) return;

    auto gIt = world_grids.find(grid_id);

    if (info->allowed_recipes.empty())
    {
        if (info->power_usage > 0 && net_id != 0 && !power_applied && gIt != world_grids.end())
        {
            update_network_power_delta(gIt->second, net_id, info->power_usage);
            power_applied = true;
        }
        return;
    }

    const crawt* rec = get_recipe();
    if (!rec) return;

    auto setWorkingPower = [&](bool working) {
        if (working && !power_applied)
        {
            if (net_id != 0 && info->power_usage != 0 && gIt != world_grids.end())
{
update_network_power_delta(gIt->second, net_id, info->power_usage);
}
power_applied = true;
}
else if (!working && power_applied)
{
if (net_id != 0 && info->power_usage != 0 && gIt != world_grids.end())
{
update_network_power_delta(gIt->second, net_id, -info->power_usage);
}
power_applied = false;
}
};
if (info->power_usage < 0 && !has_power)
{
flag_aktiw = false;
time = 0.0f;
setWorkingPower(false);
return;
}
bool hasRes1 = (rec->in1.id == 0 || in1 >= rec->in1.predmet);
bool hasRes2 = (rec->in2.id == 0 || in2 >= rec->in2.predmet);
bool hasRes3 = (rec->in3.id == 0 || in3 >= rec->in3.predmet);
bool hasAllRes = hasRes1 && hasRes2 && hasRes3;
bool canFitOut1 = (rec->out1.id == 0) || ((unsigned)out1_slot.predmet + (unsigned)rec->out1.predmet <= 255);
bool canFitOut2 = (rec->out2.id == 0) || ((unsigned)out2_slot.predmet + (unsigned)rec->out2.predmet <= 255);
if (flag_aktiw)
{
if (!hasAllRes || !canFitOut1 || !canFitOut2)
{
flag_aktiw = false;
time = 0.0f;
setWorkingPower(false);
return;
}
        setWorkingPower(true);
        if (gIt != world_grids.end() && !info->work_sound_path.empty() && info->work_sound_path != "none")
        {
            BlockSize sz = info->get_oriented_size(dir, roll);
            Vector3 localCenter = {
                (anchor.x + (sz.x - 1) * 0.5f) * 10.0f,
                (anchor.y + (sz.y - 1) * 0.5f) * 10.0f,
                (anchor.z + (sz.z - 1) * 0.5f) * 10.0f
            };
            Vector3 worldCenter = Vector3Add(gIt->second.origin, Vector3RotateByQuaternion(localCenter, gIt->second.rotation));
            QueueGridSoundEmitter(workerId, info->work_sound_path, worldCenter);
        }
        float speedMult = (info->speed > 0) ? ((float)info->speed / 4.0f) : 1.0f;
        time -= dt * speedMult;

if (time <= 0.0f)
{
if (rec->in1.id != 0) in1 -= rec->in1.predmet;
if (rec->in2.id != 0) in2 -= rec->in2.predmet;
if (rec->in3.id != 0) in3 -= rec->in3.predmet;
if (rec->out1.id != 0 && rec->out1.predmet > 0)
{
out1_slot.id = rec->out1.id;
out1_slot.predmet += rec->out1.predmet;
}
if (rec->out2.id != 0 && rec->out2.predmet > 0)
{
out2_slot.id = rec->out2.id;
out2_slot.predmet += rec->out2.predmet;
}
time = (float)rec->time / 10.0f;
}
}
else if (hasAllRes && canFitOut1 && canFitOut2)
{
time = (float)rec->time / 10.0f;
flag_aktiw = true;
setWorkingPower(true);
}
else
{
setWorkingPower(false);
}
}
bool raycast_block(const Camera3D& cam, float maxDist, GridTarget& outTarget, float& outDist)
{
bool found = false;
float closest = maxDist;
for (const auto& gPair : world_grids)
{
const BuildGrid& g = gPair.second;
Ray localRay = MakeLocalRay(cam, g);
for (const auto& pair : g.blocks)
{
const bloks_const_data* info = pair.second.get_info();
BlockSize sz = info ? info->get_oriented_size(pair.second.dir, pair.second.roll) : BlockSize{ 1, 1, 1 };
Vector3 anchorLocal = pair.first.toWorld();

BoundingBox box;
box.min = { anchorLocal.x - 5.0f, anchorLocal.y - 5.0f, anchorLocal.z - 5.0f };
box.max = {
anchorLocal.x - 5.0f + sz.x * 10.0f,
anchorLocal.y - 5.0f + sz.y * 10.0f,
anchorLocal.z - 5.0f + sz.z * 10.0f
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

void dismantle_block(GridTarget target, inventori& inv, Vector3 dropPos)
{
auto gIt = world_grids.find(target.grid_id);
if (gIt == world_grids.end()) return;
BuildGrid& g = gIt->second;
auto it = g.blocks.find(target.pos);
if (it == g.blocks.end()) return;
bloks& b = it->second;
const bloks_const_data* info = b.get_info();
const crawt* rec = b.get_recipe();
BlockSize sz = info ? info->get_oriented_size(b.dir, b.roll) : BlockSize{ 1, 1, 1 };
unsigned returnedItemId = ResolveBlockItemId(b);
auto returnItem = [&](slot s) {
if (s.id == 0 || s.predmet == 0) return;
slot rem = inv.add(s);
if (rem.id != 0 && rem.predmet > 0) SpawnItemDrop(dropPos, rem);
};
if (returnedItemId > 0)
{
slot rem = inv.add_prefer_hotbar(slot{ returnedItemId, 1 });
if (rem.predmet > 0)
{
SpawnItemDrop(dropPos, rem);
}
}
if (rec)
{
if (rec->in1.id != 0 && b.in1 > 0) returnItem(slot((unsigned)rec->in1.id, b.in1));
if (rec->in2.id != 0 && b.in2 > 0) returnItem(slot((unsigned)rec->in2.id, b.in2));
if (rec->in3.id != 0 && b.in3 > 0) returnItem(slot((unsigned)rec->in3.id, b.in3));
}
returnItem(b.out1_slot);
returnItem(b.out2_slot);
b.set_power_state(0, false);
if (has_opened_block && opened_block_target == target)
{
has_opened_block = false;
}
g.blocks.erase(it);
g.unmark_solid_box(target.pos, sz);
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
void draw_block_hud_tooltip(const Camera3D& cam)
{
GridTarget target;
float dist = 0.0f;
if (!raycast_block(cam, 60.0f, target, dist)) return;
auto gIt = world_grids.find(target.grid_id);
if (gIt == world_grids.end()) return;
const BuildGrid& g = gIt->second;
auto it = g.blocks.find(target.pos);
if (it == g.blocks.end()) return;
const bloks& b = it->second;
const bloks_const_data* info = b.get_info();
const crawt* rec = b.get_recipe();
BlockSize sz = info ? info->get_oriented_size(b.dir, b.roll) : BlockSize{ 1, 1, 1 };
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
Color lineCol = b.is_active() ? GREEN : SKYBLUE;
DrawCircleV(startPos, 4.0f, GOLD);
DrawLineEx(startPos, kneePos, 2.0f, lineCol);
DrawLineEx(kneePos, endPos, 2.0f, lineCol);
int textX = (int)kneePos.x + 6;
int topY = (int)kneePos.y - 24;
if (rec)
{
float totalSec = (float)rec->time / 10.0f;
float doneSec = b.is_active() ? (totalSec - b.get_time_left()) : 0.0f;
if (doneSec < 0.0f) doneSec = 0.0f;
int curTick = (int)std::round(doneSec * 10.0f);
DrawTextRu(TextFormat("Tick: %d / %u  [E] Open  [X] Take", curTick, rec->time), textX, topY, 15, WHITE);
}
int botY = (int)kneePos.y + 6;
if (rec)
{
std::string infoStr = "In:";
if (rec->in1.id != 0) infoStr += TextFormat(" #%u(%u)", (unsigned)rec->in1.id, b.in1);
if (rec->in2.id != 0) infoStr += TextFormat(" #%u(%u)", (unsigned)rec->in2.id, b.in2);
if (rec->in3.id != 0) infoStr += TextFormat(" #%u(%u)", (unsigned)rec->in3.id, b.in3);
infoStr += " | Out:";
if (rec->out1.id != 0) infoStr += TextFormat(" #%u(%u)", (unsigned)rec->out1.id, (unsigned)b.out1_slot.predmet);
if (rec->out2.id != 0) infoStr += TextFormat(" #%u(%u)", (unsigned)rec->out2.id, (unsigned)b.out2_slot.predmet);
DrawTextRu(infoStr.c_str(), textX, botY, 14, LIGHTGRAY);
}
}
void draw_block_gui(inventori& inv, Vector3 dropPos)
{
if (!has_opened_block) return;
auto gIt = world_grids.find(opened_block_target.grid_id);
if (gIt == world_grids.end()) { has_opened_block = false; return; }
BuildGrid& g = gIt->second;
auto it = g.blocks.find(opened_block_target.pos);
if (it == g.blocks.end()) { has_opened_block = false; return; }
bloks& b = it->second;
const bloks_const_data* info = b.get_info();
const crawt* rec = b.get_recipe();
if (!info || !rec) return;
const int slotSize = 64;
const int pad = 16;
int invGridW = 8 * (60 + 10);
int invCenterStartX = (GetScreenWidth() - invGridW) / 2;
int panelW = 340;
int panelH = 260;
int panelX = invCenterStartX + invGridW + 25;
int panelY = GetScreenHeight() / 3 - 10;
DrawUiPanelBg(ui_textures.panel_factory, { (float)panelX, (float)panelY, (float)panelW, (float)panelH }, WHITE, Fade(BLACK, 0.88f), SKYBLUE);
DrawTextRu("FACTORY", panelX + 12, panelY + 10, 16, GOLD);
Vector2 mouse = GetMousePosition();
Rectangle btnRec = { (float)(panelX + panelW - 115), (float)(panelY + 6), 108.0f, 24.0f };
bool hoverBtn = CheckCollisionPointRec(mouse, btnRec);
DrawRectangleRec(btnRec, hoverBtn ? SKYBLUE : DARKBLUE);
DrawRectangleLinesEx(btnRec, 1.0f, WHITE);
DrawTextRu("RECIPE [v]", (int)btnRec.x + 12, (int)btnRec.y + 5, 14, WHITE);
if (hoverBtn && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
{
b.recipe_menu_open = !b.recipe_menu_open;
}
if (b.recipe_menu_open)
{
    static int factoryRecipeScroll = 0;
    int listW = std::max(panelW, 400);
    int listH = 260;
    int listX = panelX;
    if (listX + listW > GetScreenWidth() - 10) listX = GetScreenWidth() - listW - 10;
    if (listX < 10) listX = 10;
    int listY = panelY + panelH + 8;
    if (listY + listH > GetScreenHeight() - 10)
    {
        listH = std::max(140, GetScreenHeight() - listY - 10);
    }

    Rectangle listRect = { (float)listX, (float)listY, (float)listW, (float)listH };
    DrawUiPanelBg(ui_textures.panel_factory, listRect, WHITE, Fade(BLACK, 0.92f), GOLD);
    DrawTextRu("ВЫБОР РЕЦЕПТА ЗАВОДА", listX + 14, listY + 10, 16, GOLD);

    struct FactoryOption { unsigned tid; unsigned list_idx; unsigned cr_id; };
    std::vector<FactoryOption> options;

    for (unsigned tid = 0; tid < (unsigned)blocks_id.size(); tid++)
    {
        const bloks_const_data& cand = blocks_id[tid];
        if (cand.big != info->big || cand.model != info->model) continue;

        for (unsigned rIdx = 0; rIdx < (unsigned)cand.allowed_recipes.size(); rIdx++)
        {
            unsigned crId = cand.allowed_recipes[rIdx];
            if (crId >= cr.size()) continue;
            if (!cr[crId].unlocked) continue;
            options.push_back({ tid, rIdx, crId });
        }

    }

    int rowH = 54;
    int rowPad = 6;
    int visibleRows = (listH - 46) / (rowH + rowPad);
    int maxScroll = std::max(0, (int)options.size() - visibleRows);
    if (factoryRecipeScroll > maxScroll) factoryRecipeScroll = maxScroll;
    if (factoryRecipeScroll < 0) factoryRecipeScroll = 0;

    if (CheckCollisionPointRec(mouse, listRect))
    {
        float wh = GetMouseWheelMove();
        if (wh != 0.0f)
        {
            factoryRecipeScroll -= (int)wh;
            factoryRecipeScroll = (int)Clamp((float)factoryRecipeScroll, 0.0f, (float)maxScroll);
        }
    }

    auto drawIconSlot = [](slot s, int ix, int iy, int sz, Color brd) {
        Rectangle r = { (float)ix, (float)iy, (float)sz, (float)sz };
        if (s.id != 0 && CheckCollisionPointRec(GetMousePosition(), r))
        {
            hovered_tooltip_item_id = (unsigned)s.id;
        }
        DrawRectangle(ix, iy, sz, sz, Fade(BLACK, 0.55f));
        DrawRectangleLines(ix, iy, sz, sz, brd);
        unsigned id = (unsigned)s.id;
        if (id < item_textures.size() && item_textures[id].id != 0)
        {
            Texture2D tex = item_textures[id];
            DrawTexturePro(tex, { 0, 0, (float)tex.width, (float)tex.height }, { (float)ix + 2, (float)iy + 2, (float)sz - 4, (float)sz - 4 }, { 0, 0 }, 0.0f, WHITE);
        }
        else
        {
            DrawTextRu(TextFormat("#%u", id), ix + 4, iy + 8, 13, WHITE);
        }
        DrawTextRu(TextFormat("x%u", (unsigned)s.predmet), ix + 2, iy + sz - 13, 11, WHITE);
    };

    auto returnItem = [&](slot s) {
        if (s.id == 0 || s.predmet == 0) return;
        slot rem = inv.add(s);
        if (rem.id != 0 && rem.predmet > 0) SpawnItemDrop(dropPos, rem);
    };

    for (int i = 0; i < visibleRows; i++)
    {
        int idx = factoryRecipeScroll + i;
        if (idx >= (int)options.size()) break;

        const FactoryOption& opt = options[idx];
        const bloks_const_data& cand = blocks_id[opt.tid];
        const crawt& rOpt = cr[opt.cr_id];

        int rx = listX + 12;
        int ry = listY + 38 + i * (rowH + rowPad);
        int rw = listW - 24;
        Rectangle optRect = { (float)rx, (float)ry, (float)rw, (float)rowH };
        bool hoverOpt = CheckCollisionPointRec(mouse, optRect);

        DrawRectangleRec(optRect, hoverOpt ? Fade(GREEN, 0.45f) : Fade(DARKGRAY, 0.45f));
        DrawRectangleLinesEx(optRect, 1.5f, hoverOpt ? GOLD : SKYBLUE);

        int iconSz = 38;
        int iconY = ry + (rowH - iconSz) / 2;
        int curX = rx + 6;

        // Выходные предметы
        drawIconSlot(rOpt.out1, curX, iconY, iconSz, GOLD);
        curX += iconSz + 4;
        if (rOpt.out2.id != 0 && rOpt.out2.predmet > 0)
        {
            drawIconSlot(rOpt.out2, curX, iconY, iconSz, ORANGE);
            curX += iconSz + 6;
        }

        // Время с учётом скорости завода и потребление энергии
        float spdMult = (cand.speed > 0) ? ((float)cand.speed / 4.0f) : 1.0f;
        float realSec = ((float)rOpt.time / 10.0f) / spdMult;
        DrawTextRu(TextFormat("%.1fс", realSec), curX, ry + 8, 13, LIGHTGRAY);
        DrawTextRu(TextFormat("%d Вт", cand.power_usage), curX, ry + 28, 13, cand.power_usage < 0 ? YELLOW : GREEN);
        curX += 54;

        DrawTextRu("<-", curX, ry + 18, 14, WHITE);
        curX += 22;

        // Потребляемые предметы
        if (rOpt.in1.id != 0) { drawIconSlot(rOpt.in1, curX, iconY, iconSz, SKYBLUE); curX += iconSz + 4; }
        if (rOpt.in2.id != 0) { drawIconSlot(rOpt.in2, curX, iconY, iconSz, SKYBLUE); curX += iconSz + 4; }
        if (rOpt.in3.id != 0) { drawIconSlot(rOpt.in3, curX, iconY, iconSz, SKYBLUE); }

        if (hoverOpt && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        {
            if (rec->in1.id != 0 && b.in1 > 0) returnItem(slot((unsigned)rec->in1.id, b.in1));
            if (rec->in2.id != 0 && b.in2 > 0) returnItem(slot((unsigned)rec->in2.id, b.in2));
            if (rec->in3.id != 0 && b.in3 > 0) returnItem(slot((unsigned)rec->in3.id, b.in3));
            returnItem(b.out1_slot);
            returnItem(b.out2_slot);

            b.in1 = b.in2 = b.in3 = 0;
            b.out1_slot = { 0, 0 };
            b.out2_slot = { 0, 0 };

            if (opt.tid != b.get_type()) b.set_type(opt.tid);
            b.set_recipe(opt.list_idx);
            b.recipe_menu_open = false;
            break;
        }
    }
    return;
}
float totalSec = (float)rec->time / 10.0f;
float progress = (b.is_active() && totalSec > 0.0f) ? (1.0f - (b.get_time_left() / totalSec)) : 0.0f;
progress = Clamp(progress, 0.0f, 1.0f);
int barX = panelX + 30;
int barY = panelY + 120;
int barW = panelW - 60;
DrawRectangle(barX, barY, barW, 14, DARKGRAY);
DrawRectangle(barX, barY, (int)(barW * progress), 14, GREEN);
DrawRectangleLines(barX, barY, barW, 14, WHITE);
static double lastClickTime = 0.0;
static int lastClickedSlotId = -1;
bool isShiftHeld = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
auto renderMachineSlot = [&](int slotUid, int sx, int sy, unsigned reqId, unsigned curCount, bool isInput, uint16_t* inputStorage, slot* outputStorage)
{
Rectangle r = { (float)sx, (float)sy, (float)slotSize, (float)slotSize };
bool hover = CheckCollisionPointRec(mouse, r);
DrawUiPanelBg(ui_textures.slot_machine, r, hover ? GOLD : WHITE, Fade(DARKGRAY, hover ? 0.65f : 0.4f), hover ? GOLD : (isInput ? SKYBLUE : ORANGE));
bool hasTex = (reqId < item_textures.size() && item_textures[reqId].id != 0);
if (hasTex)
{
Texture2D tex = item_textures[reqId];
Rectangle src = { 0.0f, 0.0f, (float)tex.width, (float)tex.height };
Rectangle dst = { (float)sx + 4, (float)sy + 4, (float)slotSize - 8, (float)slotSize - 8 };
Color tint = (curCount > 0) ? WHITE : Color{ 255, 255, 255, 110 };
DrawTexturePro(tex, src, dst, { 0.0f, 0.0f }, 0.0f, tint);
}
else
{
Color txtCol = (curCount > 0) ? WHITE : Fade(LIGHTGRAY, 0.45f);
DrawTextRu(TextFormat("#%u", reqId), sx + 12, sy + 22, 18, txtCol);
}
if (curCount > 0) DrawTextRu(TextFormat("x%u", curCount), sx + 5, sy + slotSize - 18, 16, WHITE);
if (!hover) return;
if (reqId != 0) hovered_tooltip_item_id = reqId;
if (inv.is_dragging && IsMouseButtonReleased(MOUSE_BUTTON_LEFT))
{
if (isInput && inputStorage != nullptr && (unsigned)inv.dragged_item.id == reqId && *inputStorage < 100)
{
unsigned space = 100 - *inputStorage;
unsigned moveCnt = ((unsigned)inv.dragged_item.predmet < space) ? (unsigned)inv.dragged_item.predmet : space;
*inputStorage += (uint8_t)moveCnt;
inv.dragged_item.predmet -= (uint8_t)moveCnt;
if (inv.dragged_item.predmet == 0)
{
inv.dragged_item = { 0, 0 };
inv.is_dragging = false;
inv.drag_source_index = -1;
}
}
return;
}
if (!inv.is_dragging && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
{
double now = GetTime();
bool isDoubleClick = (lastClickedSlotId == slotUid) && ((now - lastClickTime) < 0.35);
lastClickTime = now;
lastClickedSlotId = slotUid;
if (isDoubleClick)
{
if (isInput && inputStorage != nullptr && *inputStorage > 0)
{
slot rem = inv.add(slot(reqId, *inputStorage));
*inputStorage = (uint8_t)rem.predmet;
}
else if (!isInput && outputStorage != nullptr && outputStorage->predmet > 0)
{
*outputStorage = inv.add(*outputStorage);
}
}
else if (curCount > 0 && !is_fluid_item(reqId))
{
unsigned takeCnt = (curCount > 100) ? 100 : curCount;
inv.is_dragging = true;
inv.drag_source_index = -1;
inv.dragged_item = slot(reqId, (uint8_t)takeCnt);
if (isInput && inputStorage != nullptr) *inputStorage -= (uint8_t)takeCnt;
else if (!isInput && outputStorage != nullptr)
{
outputStorage->predmet -= (uint8_t)takeCnt;
if (outputStorage->predmet == 0) outputStorage->id = 0;
}
}
else if (isInput && inputStorage != nullptr)
{
for (int k = 0; k < 40; k++)
{
if (*inputStorage >= 100) break;
if ((unsigned)inv.bacpac[k].id == reqId && inv.bacpac[k].predmet > 0)
{
unsigned space = 100 - *inputStorage;
unsigned moveCnt = ((unsigned)inv.bacpac[k].predmet < space) ? (unsigned)inv.bacpac[k].predmet : space;
*inputStorage += (uint8_t)moveCnt;
inv.bacpac[k].predmet -= (uint8_t)moveCnt;
if (inv.bacpac[k].predmet == 0) inv.bacpac[k].id = 0;
}
}
}
}
if (isShiftHeld && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))
{
if (isInput && inputStorage != nullptr && *inputStorage > 0)
{
slot rem = inv.add(slot(reqId, *inputStorage));
*inputStorage = (uint8_t)rem.predmet;
}
else if (!isInput && outputStorage != nullptr && outputStorage->predmet > 0)
{
*outputStorage = inv.add(*outputStorage);
}
}
};
int inCount = (rec->in1.id != 0 ? 1 : 0) + (rec->in2.id != 0 ? 1 : 0) + (rec->in3.id != 0 ? 1 : 0);
int outCount = (rec->out1.id != 0 ? 1 : 0) + (rec->out2.id != 0 ? 1 : 0);
int inTotalW = inCount * slotSize + (inCount > 1 ? (inCount - 1) * pad : 0);
int curInX = panelX + (panelW - inTotalW) / 2;
int inY = panelY + 42;
if (rec->in1.id != 0) { renderMachineSlot(1, curInX, inY, (unsigned)rec->in1.id, b.in1, true, &b.in1, nullptr); curInX += slotSize + pad; }
if (rec->in2.id != 0) { renderMachineSlot(2, curInX, inY, (unsigned)rec->in2.id, b.in2, true, &b.in2, nullptr); curInX += slotSize + pad; }
if (rec->in3.id != 0) { renderMachineSlot(3, curInX, inY, (unsigned)rec->in3.id, b.in3, true, &b.in3, nullptr); }
int outTotalW = outCount * slotSize + (outCount > 1 ? (outCount - 1) * pad : 0);
int curOutX = panelX + (panelW - outTotalW) / 2;
int outY = panelY + 150;
if (rec->out1.id != 0) { renderMachineSlot(4, curOutX, outY, (unsigned)rec->out1.id, (unsigned)b.out1_slot.predmet, false, nullptr, &b.out1_slot); curOutX += slotSize + pad; }
if (rec->out2.id != 0) { renderMachineSlot(5, curOutX, outY, (unsigned)rec->out2.id, (unsigned)b.out2_slot.predmet, false, nullptr, &b.out2_slot); }
}
void bloks::set_sleep(bool state)
{
if (state == is_sleeping) return;
auto gIt = world_grids.find(grid_id);
if (state)
{
if (power_applied)
{
const bloks_const_data* info = get_info();
if (info && net_id != 0 && info->power_usage != 0 && gIt != world_grids.end())
{
update_network_power_delta(gIt->second, net_id, -info->power_usage);
}
power_applied = false;
}
is_sleeping = true;
sleep_timestamp = GetTime();
}
else
{
is_sleeping = false;
double elapsed = GetTime() - sleep_timestamp;
if (elapsed > 0.0) catch_up_crafting(elapsed);
const bloks_const_data* info = get_info();
if (info && !power_applied && net_id != 0 && info->power_usage != 0 && gIt != world_grids.end())
{
bool passiveGen = (info->power_usage > 0 && info->allowed_recipes.empty());
if (passiveGen || flag_aktiw)
{
update_network_power_delta(gIt->second, net_id, info->power_usage);
power_applied = true;
}
}
}
}
void resolve_blocks_collision(Vector3& playerPos, Vector3& playerVel, int& playerHp, float playerRadius)
{
    for (const auto& gPair : world_grids)
    {
        const BuildGrid& g = gPair.second;
        if (g.is_empty()) continue;

        GridPos bMinGrid, bMaxGrid;
        g.get_local_bounds(bMinGrid, bMaxGrid);

        Vector3 localBoundsCenter = {
            (bMinGrid.x + bMaxGrid.x) * 5.0f,
            (bMinGrid.y + bMaxGrid.y) * 5.0f,
            (bMinGrid.z + bMaxGrid.z) * 5.0f
        };
        Vector3 worldBoundsCenter = Vector3Add(g.origin, Vector3RotateByQuaternion(localBoundsCenter, g.rotation));

        float spanX = (float)(bMaxGrid.x - bMinGrid.x + 1) * 10.0f;
        float spanY = (float)(bMaxGrid.y - bMinGrid.y + 1) * 10.0f + 15.0f; // запас на сваи фундаментов
        float spanZ = (float)(bMaxGrid.z - bMinGrid.z + 1) * 10.0f;
        float gridBroadRadius = std::sqrt(spanX * spanX + spanY * spanY + spanZ * spanZ) * 0.5f + playerRadius + 15.0f;

        if (Vector3DistanceSqr(playerPos, worldBoundsCenter) > gridBroadRadius * gridBroadRadius)
        {
            continue;
        }

        Quaternion invRot = QuaternionInvert(g.rotation);

        auto testLocalAABB = [&](GridPos anchor, BlockSize sz) {
            Vector3 localPlayerPos = Vector3RotateByQuaternion(Vector3Subtract(playerPos, g.origin), invRot);
            Vector3 bMin = { anchor.x * 10.0f - 5.0f, anchor.y * 10.0f - 5.0f, anchor.z * 10.0f - 5.0f };
            Vector3 bMax = {
                anchor.x * 10.0f - 5.0f + sz.x * 10.0f,
                anchor.y * 10.0f - 5.0f + sz.y * 10.0f,
                anchor.z * 10.0f - 5.0f + sz.z * 10.0f
            };
            if (localPlayerPos.x + playerRadius < bMin.x || localPlayerPos.x - playerRadius > bMax.x ||
                localPlayerPos.y + playerRadius < bMin.y || localPlayerPos.y - playerRadius > bMax.y ||
                localPlayerPos.z + playerRadius < bMin.z || localPlayerPos.z - playerRadius > bMax.z) return;

            Vector3 closest = {
                Clamp(localPlayerPos.x, bMin.x, bMax.x),
                Clamp(localPlayerPos.y, bMin.y, bMax.y),
                Clamp(localPlayerPos.z, bMin.z, bMax.z)
            };
            Vector3 diff = Vector3Subtract(localPlayerPos, closest);
            float distSq = Vector3LengthSqr(diff);
            if (distSq < playerRadius * playerRadius)
            {
                float dist = std::sqrt(distSq);
                Vector3 localNorm = (dist > 0.001f) ? Vector3Scale(diff, 1.0f / dist) : Vector3{ 0.0f, 1.0f, 0.0f };
                localPlayerPos = Vector3Add(closest, Vector3Scale(localNorm, playerRadius + 0.05f));

                playerPos = Vector3Add(g.origin, Vector3RotateByQuaternion(localPlayerPos, g.rotation));
                Vector3 worldNorm = Vector3RotateByQuaternion(localNorm, g.rotation);

                float impactSpeed = Vector3Length(playerVel);
                if (impactSpeed > 8.5f)
                {
                    int dmg = (int)((impactSpeed - 8.5f) * 8.0f);
                    if (dmg < 1) dmg = 1;
                    playerHp = (playerHp > dmg) ? (playerHp - dmg) : 0;
                }
                playerVel = Vector3Scale(worldNorm, 0.8f + impactSpeed * 0.4f);
            }
        };

        for (const auto& pair : g.blocks)
        {
            if (pair.second.sleeping()) continue;
            const bloks_const_data* info = pair.second.get_info();
            testLocalAABB(pair.first, info ? info->get_oriented_size(pair.second.dir, pair.second.roll) : BlockSize{ 1, 1, 1 });
        }

                for (const auto& pair : g.foundations)
        {
            const foundation_const_data* info = pair.second.get_info();
            BlockSize sz = info ? info->get_size() : BlockSize{ 1, 1, 1 };
            float pH = pair.second.pillar_height;

            Vector3 localPlayerPos = Vector3RotateByQuaternion(Vector3Subtract(playerPos, g.origin), invRot);
            Vector3 bMin = { pair.first.x * 10.0f - 5.0f, pair.first.y * 10.0f - 5.0f - pH, pair.first.z * 10.0f - 5.0f };
            Vector3 bMax = {
                pair.first.x * 10.0f - 5.0f + sz.x * 10.0f,
                pair.first.y * 10.0f - 5.0f + sz.y * 10.0f,
                pair.first.z * 10.0f - 5.0f + sz.z * 10.0f
            };
            if (localPlayerPos.x + playerRadius < bMin.x || localPlayerPos.x - playerRadius > bMax.x ||
                localPlayerPos.y + playerRadius < bMin.y || localPlayerPos.y - playerRadius > bMax.y ||
                localPlayerPos.z + playerRadius < bMin.z || localPlayerPos.z - playerRadius > bMax.z) continue;

            Vector3 closest = {
                Clamp(localPlayerPos.x, bMin.x, bMax.x),
                Clamp(localPlayerPos.y, bMin.y, bMax.y),
                Clamp(localPlayerPos.z, bMin.z, bMax.z)
            };
            Vector3 diff = Vector3Subtract(localPlayerPos, closest);
            float distSq = Vector3LengthSqr(diff);
            if (distSq < playerRadius * playerRadius)
            {
                float dist = std::sqrt(distSq);
                Vector3 localNorm = (dist > 0.001f) ? Vector3Scale(diff, 1.0f / dist) : Vector3{ 0.0f, 1.0f, 0.0f };
                localPlayerPos = Vector3Add(closest, Vector3Scale(localNorm, playerRadius + 0.05f));
                playerPos = Vector3Add(g.origin, Vector3RotateByQuaternion(localPlayerPos, g.rotation));
                Vector3 worldNorm = Vector3RotateByQuaternion(localNorm, g.rotation);

                float impactSpeed = Vector3Length(playerVel);
                if (impactSpeed > 8.5f)
                {
                    int dmg = (int)((impactSpeed - 8.5f) * 8.0f);
                    if (dmg < 1) dmg = 1;
                    playerHp = (playerHp > dmg) ? (playerHp - dmg) : 0;
                }
                playerVel = Vector3Scale(worldNorm, 0.8f + impactSpeed * 0.4f);
            }
        }

        for (const auto& pair : g.science_labs)
        {
            const lab_const_data* info = pair.second.get_info();
            testLocalAABB(pair.first, info ? info->get_size() : BlockSize{ 1, 1, 1 });
        }
        for (const auto& pair : g.drills)
        {
            if (pair.second.type_id >= drill_types.size()) continue;
            testLocalAABB(pair.first, drill_types[pair.second.type_id].get_size());
        }
        for (const auto& pair : g.conveyors)
        {
            testLocalAABB(pair.first, { 1, 1, 1 });
        }
        for (const auto& pair : g.inserters)
        {
            testLocalAABB(pair.first, { 1, 1, 1 });
        }
        for (const auto& pair : g.power_poles)
        {
            const power_const_data* info = pair.second.get_info();
            int r = info ? info->radius : 0;
            testLocalAABB({ pair.first.x - r, pair.first.y - r, pair.first.z - r }, { r * 2 + 1, r * 2 + 1, r * 2 + 1 });
        }
    }

    ResolvePlanetsCollision(playerPos, playerVel, playerHp, playerRadius);
}

void bloks::push_outputs_to_neighbors(BuildGrid& g, GridPos anchor)
{
const bloks_const_data* info = get_info();
if (!info || !info->auto_output) return;
if (out1_slot.predmet == 0 && out2_slot.predmet == 0) return;
BlockSize sz = info->get_oriented_size(dir, roll);

for (int x = anchor.x - 1; x <= anchor.x + sz.x; x++)
{
for (int y = anchor.y - 1; y <= anchor.y + sz.y; y++)
{
for (int z = anchor.z - 1; z <= anchor.z + sz.z; z++)
{
if (x >= anchor.x && x < anchor.x + sz.x &&
y >= anchor.y && y < anchor.y + sz.y &&
z >= anchor.z && z < anchor.z + sz.z) continue;
int outAxes = (x < anchor.x || x >= anchor.x + sz.x ? 1 : 0) +
(y < anchor.y || y >= anchor.y + sz.y ? 1 : 0) +
(z < anchor.z || z >= anchor.z + sz.z ? 1 : 0);
if (outAxes != 1) continue;
GridPos neighborPos = { x, y, z };
if (out1_slot.id != 0 && out1_slot.predmet > 0)
{
if (insert_item_to_conveyor(g, neighborPos, (unsigned)out1_slot.id, 1, false))
{
out1_slot.predmet -= 1;
if (out1_slot.predmet == 0) out1_slot.id = 0;
}
}
if (out2_slot.id != 0 && out2_slot.predmet > 0)
{
if (insert_item_to_conveyor(g, neighborPos, (unsigned)out2_slot.id, 1, false))
{
out2_slot.predmet -= 1;
if (out2_slot.predmet == 0) out2_slot.id = 0;
}
}
}
}
}
}
void bloks::catch_up_crafting(double elapsed_sec)
{
const bloks_const_data* info = get_info();
const crawt* rec = get_recipe();
if (!info || !rec) return;
float speedMult = (info->speed > 0) ? ((float)info->speed / 4.0f) : 1.0f;
double effectiveTime = elapsed_sec * (double)speedMult;
double cycleDuration = (double)rec->time / 10.0;
if (cycleDuration <= 0.001) cycleDuration = 0.1;
unsigned maxByIn1 = (rec->in1.id != 0 && rec->in1.predmet > 0) ? (in1 / rec->in1.predmet) : 999999;
unsigned maxByIn2 = (rec->in2.id != 0 && rec->in2.predmet > 0) ? (in2 / rec->in2.predmet) : 999999;
unsigned maxByIn3 = (rec->in3.id != 0 && rec->in3.predmet > 0) ? (in3 / rec->in3.predmet) : 999999;
unsigned maxInputCycles = std::min({ maxByIn1, maxByIn2, maxByIn3 });
unsigned maxByOut1 = (rec->out1.id != 0 && rec->out1.predmet > 0)
? ((255 - (unsigned)out1_slot.predmet) / rec->out1.predmet) : 999999;
unsigned maxByOut2 = (rec->out2.id != 0 && rec->out2.predmet > 0)
? ((255 - (unsigned)out2_slot.predmet) / rec->out2.predmet) : 999999;
unsigned maxOutputCycles = std::min(maxByOut1, maxByOut2);
unsigned possibleCycles = std::min(maxInputCycles, maxOutputCycles);
if (possibleCycles == 0)
{
flag_aktiw = false;
time = 0.0f;
return;
}
double totalAvailableTime = effectiveTime;
if (flag_aktiw && time > 0.0f)
{
totalAvailableTime += (cycleDuration - (double)time);
}
unsigned completedCycles = (unsigned)(totalAvailableTime / cycleDuration);
double remainderTime = std::fmod(totalAvailableTime, cycleDuration);
if (completedCycles > possibleCycles)
{
completedCycles = possibleCycles;
remainderTime = 0.0;
}
if (completedCycles > 0)
{
if (rec->in1.id != 0) in1 -= (uint8_t)(rec->in1.predmet * completedCycles);
if (rec->in2.id != 0) in2 -= (uint8_t)(rec->in2.predmet * completedCycles);
if (rec->in3.id != 0) in3 -= (uint8_t)(rec->in3.predmet * completedCycles);
if (rec->out1.id != 0 && rec->out1.predmet > 0)
{
out1_slot.id = rec->out1.id;
out1_slot.predmet += (uint8_t)(rec->out1.predmet * completedCycles);
}
if (rec->out2.id != 0 && rec->out2.predmet > 0)
{
out2_slot.id = rec->out2.id;
out2_slot.predmet += (uint8_t)(rec->out2.predmet * completedCycles);
}
}
bool canContinue = (possibleCycles > completedCycles);
if (canContinue && remainderTime > 0.001)
{
flag_aktiw = true;
time = (float)(cycleDuration - remainderTime);
}
else
{
flag_aktiw = false;
time = 0.0f;
}
}

void ApplyDamageToBuilding(uint32_t gridId, GridPos cell, int damage)
{
    if (damage <= 0) return;

    auto gIt = world_grids.find(gridId);
    if (gIt == world_grids.end()) return;
    BuildGrid& g = gIt->second;

    auto calcDamage = [](int rawDamage, int armor) -> int {
        int net = rawDamage - armor;
        return (net > 1) ? net : 1;
    };

    auto disconnectConveyorsPointingToBox = [&](GridPos boxAnchor, BlockSize boxSz) {
        for (auto& cPair : g.conveyors)
        {
            GridPos off = cPair.second.get_next_offset();
            GridPos nextPos = { cPair.first.x + off.x, cPair.first.y + off.y, cPair.first.z + off.z };
            if (nextPos.x >= boxAnchor.x && nextPos.x < boxAnchor.x + boxSz.x &&
                nextPos.y >= boxAnchor.y && nextPos.y < boxAnchor.y + boxSz.y &&
                nextPos.z >= boxAnchor.z && nextPos.z < boxAnchor.z + boxSz.z)
            {
                cPair.second.connected = 0;
            }
        }
    };

    // 1. Заводы и генераторы (g.blocks)
    for (auto bIt = g.blocks.begin(); bIt != g.blocks.end(); ++bIt)
    {
        const bloks_const_data* info = bIt->second.get_info();
        BlockSize sz = info ? info->get_oriented_size(bIt->second.dir, bIt->second.roll) : BlockSize{ 1, 1, 1 };

        if (cell.x >= bIt->first.x && cell.x < bIt->first.x + sz.x &&
            cell.y >= bIt->first.y && cell.y < bIt->first.y + sz.y &&
            cell.z >= bIt->first.z && cell.z < bIt->first.z + sz.z)
        {
            int armor = info ? info->armor : 0;
            bIt->second.hp -= calcDamage(damage, armor);
            if (bIt->second.hp <= 0)
            {
                GridPos anchor = bIt->first;
                bIt->second.set_power_state(0, false);
                if (has_opened_block && opened_block_target.grid_id == gridId && opened_block_target.pos == anchor)
                {
                    has_opened_block = false;
                }
                g.blocks.erase(bIt);
                g.unmark_solid_box(anchor, sz);
                disconnectConveyorsPointingToBox(anchor, sz);
            }
            return;
        }
    }

    // 2. Конвейеры и трубы (g.conveyors)
    auto cIt = g.conveyors.find(cell);
    if (cIt != g.conveyors.end())
    {
        conv_handle h = cIt->second;
        if (h.pool_idx < g.conv_pool.size())
        {
            int armor = (h.type_id < conv_types.size()) ? conv_types[h.type_id].armor : 0;
            int powerUsage = (h.type_id < conv_types.size()) ? conv_types[h.type_id].power_usage : 0;
            conv_payload& p = g.conv_pool[h.pool_idx];

            p.hp -= calcDamage(damage, armor);
            if (p.hp <= 0)
            {
                if (p.net_id != 0 && powerUsage != 0)
                {
                    update_network_power_delta(g, p.net_id, -powerUsage);
                }

                uint32_t deadIdx = h.pool_idx;
                uint32_t lastIdx = (uint32_t)g.conv_pool.size() - 1;
                if (deadIdx < lastIdx)
                {
                    g.conv_pool[deadIdx] = g.conv_pool[lastIdx];
                    auto movedIt = g.conveyors.find(g.conv_pool[deadIdx].owner_pos);
                    if (movedIt != g.conveyors.end())
                    {
                        movedIt->second.pool_idx = deadIdx;
                    }
                }
                g.conv_pool.pop_back();
                g.conveyors.erase(cIt);
                g.unmark_solid_box(cell, { 1, 1, 1 });
                disconnectConveyorsPointingToBox(cell, { 1, 1, 1 });
            }
        }
        return;
    }

    // 3. Манипуляторы (g.inserters)
    auto iIt = g.inserters.find(cell);
    if (iIt != g.inserters.end())
    {
        inserter_node& ins = iIt->second;
        int armor = (ins.type_id < inserter_types.size()) ? inserter_types[ins.type_id].armor : 0;
        int powerUsage = (ins.type_id < inserter_types.size()) ? inserter_types[ins.type_id].power_usage : 0;

        ins.hp -= calcDamage(damage, armor);
        if (ins.hp <= 0)
        {
            if (ins.net_id != 0 && powerUsage != 0)
            {
                update_network_power_delta(g, ins.net_id, -powerUsage);
            }
            if (has_opened_inserter && opened_inserter_target.grid_id == gridId && opened_inserter_target.pos == cell)
            {
                has_opened_inserter = false;
            }
            g.inserters.erase(iIt);
            g.unmark_solid_box(cell, { 1, 1, 1 });
            disconnectConveyorsPointingToBox(cell, { 1, 1, 1 });
        }
        return;
    }

    // 4. Фундаменты (g.foundations)
    for (auto fIt = g.foundations.begin(); fIt != g.foundations.end(); ++fIt)
    {
        const foundation_const_data* info = fIt->second.get_info();
        BlockSize sz = info ? info->get_size() : BlockSize{ 1, 1, 1 };
        if (cell.x >= fIt->first.x && cell.x < fIt->first.x + sz.x &&
            cell.y >= fIt->first.y && cell.y < fIt->first.y + sz.y &&
            cell.z >= fIt->first.z && cell.z < fIt->first.z + sz.z)
        {
            int armor = info ? info->armor : 0;
            fIt->second.hp -= calcDamage(damage, armor);
            if (fIt->second.hp <= 0)
            {
                GridPos anchor = fIt->first;
                g.foundations.erase(fIt);
                g.unmark_solid_box(anchor, sz);
                disconnectConveyorsPointingToBox(anchor, sz);

                bool hasOtherBuildings = !g.blocks.empty() || !g.conveyors.empty() || !g.inserters.empty() ||
                                         !g.drills.empty() || !g.science_labs.empty() || !g.power_poles.empty();

                   if (g.foundations.empty() && !hasOtherBuildings)
                {
                    turret_manager.RemoveTurretsOnGrid(gridId);
                    world_grids.erase(gIt);
                }
            }
            return;
        }
    }
}

namespace
{
    struct BlueprintState
    {
        bool is_selecting = false;
        uint32_t select_grid_id = 0;
        GridPos select_start = { 0, 0, 0 };
        GridPos select_end = { 0, 0, 0 };

        bool is_pasting = false;
        uint8_t paste_rotation = 0;
        float paste_distance = 40.0f;
        BlockSize bounds_size = { 1, 1, 1 };
        std::vector<BlueprintItemEntry> entries;
        std::vector<TurretBlueprintItem> turrets;
        std::vector<BlueprintExternalHooks> ext_hooks;
    };

    BlueprintState g_bp;

    unsigned CountItemInPlayerInv(const inventori& inv, unsigned itemId)
    {
        if (itemId == 0) return 0;
        unsigned total = 0;
        for (int i = 0; i < 40; i++)
        {
            if ((unsigned)inv.bacpac[i].id == itemId) total += (unsigned)inv.bacpac[i].predmet;
        }
        return total;
    }

    void ConsumeItemFromPlayerInv(inventori& inv, unsigned itemId, unsigned count)
    {
        if (itemId == 0 || count == 0) return;
        for (int i = 0; i < 40 && count > 0; i++)
        {
            if ((unsigned)inv.bacpac[i].id == itemId && inv.bacpac[i].predmet > 0)
            {
                unsigned take = ((unsigned)inv.bacpac[i].predmet < count) ? (unsigned)inv.bacpac[i].predmet : count;
                inv.bacpac[i].predmet -= (uint8_t)take;
                if (inv.bacpac[i].predmet == 0) inv.bacpac[i].id = 0;
                count -= take;
            }
        }
    }

    bool RaycastAnyGridCell(const Camera3D& cam, float maxDist, uint32_t& outGridId, GridPos& outCell)
    {
        outGridId = 0;
        float bestDist = maxDist;

        for (const auto& gPair : world_grids)
        {
            const BuildGrid& g = gPair.second;
            Ray localRay = MakeLocalRay(cam, g);

            auto testBox = [&](GridPos anchor, BlockSize sz) {
                BoundingBox box = {
                    { anchor.x * 10.0f - 5.0f, anchor.y * 10.0f - 5.0f, anchor.z * 10.0f - 5.0f },
                    { anchor.x * 10.0f - 5.0f + sz.x * 10.0f, anchor.y * 10.0f - 5.0f + sz.y * 10.0f, anchor.z * 10.0f - 5.0f + sz.z * 10.0f }
                };
                RayCollision hit = GetRayCollisionBox(localRay, box);
                if (hit.hit && hit.distance <= bestDist &&
                    Vector3DotProduct(localRay.direction, Vector3Subtract(hit.point, localRay.position)) > 0.0f)
                {
                    bestDist = hit.distance;
                    outGridId = g.id;
                    Vector3 insidePt = Vector3Add(hit.point, Vector3Scale(localRay.direction, 0.5f));
                    outCell = {
                        (int)std::round(insidePt.x / 10.0f),
                        (int)std::round(insidePt.y / 10.0f),
                        (int)std::round(insidePt.z / 10.0f)
                    };
                }
            };

            for (const auto& f : g.foundations)
            {
                const foundation_const_data* info = f.second.get_info();
                testBox(f.first, info ? info->get_size() : BlockSize{ 1, 1, 1 });
            }
            for (const auto& b : g.blocks)
            {
                const bloks_const_data* info = b.second.get_info();
                testBox(b.first, info ? info->get_oriented_size(b.second.dir, b.second.roll) : BlockSize{ 1, 1, 1 });
            }
            for (const auto& c : g.conveyors) testBox(c.first, { 1, 1, 1 });
            for (const auto& ins : g.inserters) testBox(ins.first, { 1, 1, 1 });
            for (const auto& d : g.drills)
            {
                if (d.second.type_id < drill_types.size()) testBox(d.first, drill_types[d.second.type_id].get_size());
            }
            for (const auto& l : g.science_labs)
            {
                const lab_const_data* info = l.second.get_info();
                testBox(l.first, info ? info->get_size() : BlockSize{ 1, 1, 1 });
            }
            for (const auto& p : g.power_poles) testBox(p.first, { 1, 1, 1 });
        }

        return outGridId != 0;
    }

    void CaptureBlueprintFromSelection()
    {
        g_bp.entries.clear();
        g_bp.turrets.clear();
        auto gIt = world_grids.find(g_bp.select_grid_id);
        if (gIt == world_grids.end()) return;
        const BuildGrid& g = gIt->second;

        GridPos boxMin = {
            std::min(g_bp.select_start.x, g_bp.select_end.x),
            std::min(g_bp.select_start.y, g_bp.select_end.y),
            std::min(g_bp.select_start.z, g_bp.select_end.z)
        };
        GridPos boxMax = {
            std::max(g_bp.select_start.x, g_bp.select_end.x),
            std::max(g_bp.select_start.y, g_bp.select_end.y),
            std::max(g_bp.select_start.z, g_bp.select_end.z)
        };

        auto overlaps = [&](GridPos anchor, BlockSize sz) -> bool {
            return !(anchor.x + sz.x - 1 < boxMin.x || anchor.x > boxMax.x ||
                     anchor.y + sz.y - 1 < boxMin.y || anchor.y > boxMax.y ||
                     anchor.z + sz.z - 1 < boxMin.z || anchor.z > boxMax.z);
        };

        std::vector<BlueprintItemEntry> raw;

        for (const auto& f : g.foundations)
        {
            const foundation_const_data* info = f.second.get_info();
            BlockSize sz = info ? info->get_size() : BlockSize{ 1, 1, 1 };
            if (!overlaps(f.first, sz)) continue;

            BlueprintItemEntry e;
            e.kind = BlueprintEntityKind::FOUNDATION;
            e.rel_pos = f.first;
            e.size = sz;
            e.type_id = f.second.type_id;
            e.item_id = info ? info->target_id : 0;
            e.requires_foundation = false;
            raw.push_back(e);
        }

        for (const auto& b : g.blocks)
        {
            const bloks_const_data* info = b.second.get_info();
            BlockSize sz = info ? info->get_oriented_size(b.second.dir, b.second.roll) : BlockSize{ 1, 1, 1 };
            if (!overlaps(b.first, sz)) continue;

            BlueprintItemEntry e;
            e.kind = BlueprintEntityKind::BLOCK;
            e.rel_pos = b.first;
            e.size = sz;
            e.type_id = b.second.get_type();
            e.item_id = ResolveBlockItemId(b.second);
            e.dir = b.second.dir;
            e.roll = b.second.roll;
            e.requires_foundation = info ? info->requires_foundation : true;

            if (info && !info->allowed_recipes.empty() && b.second.get_recipe_idx() < info->allowed_recipes.size())
            {
                e.has_recipe = true;
                e.recipe_cr_id = info->allowed_recipes[b.second.get_recipe_idx()];
            }
            raw.push_back(e);
        }

        for (const auto& c : g.conveyors)
        {
            if (!overlaps(c.first, { 1, 1, 1 })) continue;
            BlueprintItemEntry e;
            e.kind = BlueprintEntityKind::CONVEYOR;
            e.rel_pos = c.first;
            e.size = { 1, 1, 1 };
            e.type_id = c.second.type_id;
            e.item_id = (c.second.type_id < conv_types.size()) ? conv_types[c.second.type_id].target_id : 0;
            e.dir = c.second.dir;
            e.roll = c.second.roll;
            e.requires_foundation = true;
            raw.push_back(e);
        }

        for (const auto& ins : g.inserters)
        {
            if (!overlaps(ins.first, { 1, 1, 1 })) continue;
            BlueprintItemEntry e;
            e.kind = BlueprintEntityKind::INSERTER;
            e.rel_pos = ins.first;
            e.size = { 1, 1, 1 };
            e.type_id = ins.second.type_id;
            e.item_id = (ins.second.type_id < inserter_types.size()) ? inserter_types[ins.second.type_id].target_id : 0;
            e.dir = ins.second.dir;
            e.roll = ins.second.roll;
            e.filter_on = ins.second.filter_on;
            e.filter_item_id = ins.second.item_id;
            e.requires_foundation = true;
            raw.push_back(e);
        }

        for (const auto& hook : g_bp.ext_hooks)
        {
            if (hook.collect_fn)
            {
                hook.collect_fn(g, boxMin, boxMax, raw);
            }
        }

        std::vector<TurretBlueprintItem> rawTurrets;
        turret_manager.CopyTurretsInAABB(g.id, boxMin, boxMax, rawTurrets);

        if (raw.empty() && rawTurrets.empty()) return;

        // Сжимаем границы вплотную до крайних координат найденных объектов (включая турели)
        int minX = INT_MAX, minY = INT_MAX, minZ = INT_MAX;
        int maxX = INT_MIN, maxY = INT_MIN, maxZ = INT_MIN;

        for (const auto& e : raw)
        {
            minX = std::min(minX, e.rel_pos.x);
            minY = std::min(minY, e.rel_pos.y);
            minZ = std::min(minZ, e.rel_pos.z);
            maxX = std::max(maxX, e.rel_pos.x + e.size.x - 1);
            maxY = std::max(maxY, e.rel_pos.y + e.size.y - 1);
            maxZ = std::max(maxZ, e.rel_pos.z + e.size.z - 1);
        }

        for (const auto& t : rawTurrets)
        {
            minX = std::min(minX, t.rel_pos.x);
            minY = std::min(minY, t.rel_pos.y);
            minZ = std::min(minZ, t.rel_pos.z);
            maxX = std::max(maxX, t.rel_pos.x);
            maxY = std::max(maxY, t.rel_pos.y);
            maxZ = std::max(maxZ, t.rel_pos.z);
        }

        // Единая точка отсчёта — минимальный угол сжатого куба minCell
        GridPos minCell = { minX, minY, minZ };
        g_bp.bounds_size = { maxX - minX + 1, maxY - minY + 1, maxZ - minZ + 1 };

        for (auto& e : raw)
        {
            e.rel_pos.x -= minCell.x;
            e.rel_pos.y -= minCell.y;
            e.rel_pos.z -= minCell.z;
        }

        for (auto& t : rawTurrets)
        {
            t.rel_pos.x -= minCell.x;
            t.rel_pos.y -= minCell.y;
            t.rel_pos.z -= minCell.z;
            t.bounds_size = g_bp.bounds_size;
        }

        for (const auto& hook : g_bp.ext_hooks)
        {
            if (hook.normalize_fn)
            {
                hook.normalize_fn(minCell, raw);
            }
        }

        g_bp.entries = std::move(raw);
        g_bp.turrets = std::move(rawTurrets);
    }

    Vector3 ComputeBlueprintPasteCenter(const Camera3D& cam, Vector3 playerPos, float playerRadius)
    {
        float halfDiag = std::sqrt((float)(g_bp.bounds_size.x * g_bp.bounds_size.x +
                                           g_bp.bounds_size.y * g_bp.bounds_size.y +
                                           g_bp.bounds_size.z * g_bp.bounds_size.z)) * 5.0f;
        float minSafeDist = playerRadius + halfDiag + 8.0f;
        float maxDist = 150.0f; // 15 блоков
        if (minSafeDist > maxDist) minSafeDist = maxDist;

        g_bp.paste_distance = Clamp(g_bp.paste_distance, minSafeDist, maxDist);

        Vector3 viewDir = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
        return Vector3Add(playerPos, Vector3Scale(viewDir, g_bp.paste_distance));
    }
    const inventori* g_lastBlueprintInv = nullptr;

    unsigned GetTurretItemIdFromBp(const TurretBlueprintItem& t)
    {
        return turret_manager.GetItemIdForTurretType(t.type_id);
    }

    struct BlueprintPlacementPlan
    {
        bool valid = false;
        bool has_snap = false;
        bool is_new_grid = false;
        bool new_on_planet = false;
        int new_planet_idx = -1;
        uint32_t target_grid_id = 0;
        Vector3 center_world = { 0.0f, 0.0f, 0.0f };
        Quaternion rotation = { 0.0f, 0.0f, 0.0f, 1.0f };
        GridPos paste_origin = { 0, 0, 0 };
        std::vector<size_t> entry_order;
        std::vector<bool> entry_valid;
        std::vector<bool> turret_valid;
    };

    bool CheckWorldAreaFreeForNewGrid(Vector3 centerWorld, BlockSize rotBounds, int planetIdx)
    {
        float halfDiag = std::sqrt((float)(rotBounds.x * rotBounds.x +
                                           rotBounds.y * rotBounds.y +
                                           rotBounds.z * rotBounds.z)) * 5.0f;

        // 1. Проверка коллизий со сферами планет (если не привязаны к поверхности конкретной планеты)
        for (size_t p = 0; p < world_planets.size(); p++)
        {
            if ((int)p == planetIdx) continue;
            float minClearance = world_planets[p].gravity_radius + halfDiag + 5.0f;
            if (Vector3DistanceSqr(centerWorld, world_planets[p].center) < minClearance * minClearance)
            {
                return false;
            }
        }

        // 2. В космосе проверяем отсутствие метеоритов в габаритной сфере чертежа
        if (planetIdx < 0)
        {
            float meteorClearance = std::max(40.0f, halfDiag + 10.0f);
            if (!is_sphere_clear_of_meteors(centerWorld, meteorClearance))
            {
                return false;
            }
        }

        // 3. Проверка отсутствия пересечения с существующими BuildGrid
        for (const auto& gPair : world_grids)
        {
            const BuildGrid& og = gPair.second;
            if (og.is_empty()) continue;

            for (const auto& f : og.foundations)
            {
                if (Vector3DistanceSqr(centerWorld, og.gridToWorld(f.first)) < (halfDiag + 12.0f) * (halfDiag + 12.0f))
                    return false;
            }
            for (const auto& b : og.blocks)
            {
                if (Vector3DistanceSqr(centerWorld, og.gridToWorld(b.first)) < (halfDiag + 12.0f) * (halfDiag + 12.0f))
                    return false;
            }
        }

        return true;
    }

    BlueprintPlacementPlan EvaluateBlueprintPlacement(const Camera3D& cam)
    {
        BlueprintPlacementPlan plan;
        if (g_bp.entries.empty() && g_bp.turrets.empty()) return plan;

        uint8_t bpRot = g_bp.paste_rotation & 0x03;
        BlockSize rotBounds = RotateBlueprintSize(g_bp.bounds_size, bpRot);
        Vector3 viewDir = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
        plan.center_world = Vector3Add(cam.position, Vector3Scale(viewDir, g_bp.paste_distance));

        plan.entry_valid.assign(g_bp.entries.size(), false);
        plan.turret_valid.assign(g_bp.turrets.size(), false);

        uint32_t snapGridId = 0;
        GridPos snapCenterCell = { 0, 0, 0 };
        plan.has_snap = find_snap_grid(plan.center_world, 100.0f, snapGridId, snapCenterCell);

        if (plan.has_snap)
        {
            plan.target_grid_id = snapGridId;
            plan.rotation = world_grids[snapGridId].rotation;
            plan.paste_origin = {
                snapCenterCell.x - rotBounds.x / 2,
                snapCenterCell.y - rotBounds.y / 2,
                snapCenterCell.z - rotBounds.z / 2
            };
        }
        else
        {
            // В открытом космосе (или на планете вне сетки) разрешаем, если есть фундамент или объект с requires_foundation == false
            bool hasSelfSupporting = false;
            for (const auto& e : g_bp.entries)
            {
                if (e.kind == BlueprintEntityKind::FOUNDATION || !e.requires_foundation)
                {
                    hasSelfSupporting = true;
                    break;
                }
            }
            if (!hasSelfSupporting) return plan;

            int planetIdx = GetPlanetAtWorldPos(plan.center_world);
            if (!CheckWorldAreaFreeForNewGrid(plan.center_world, rotBounds, planetIdx)) return plan;

            plan.is_new_grid = true;
            plan.new_planet_idx = planetIdx;
            if (planetIdx >= 0)
            {
                plan.new_on_planet = true;
                Vector3 radial = Vector3Subtract(plan.center_world, world_planets[planetIdx].center);
                Vector3 planetUp = (Vector3LengthSqr(radial) > 0.001f) ? Vector3Normalize(radial) : Vector3{ 0.0f, 1.0f, 0.0f };
                Quaternion qAlign = QuaternionFromVector3ToVector3({ 0.0f, 1.0f, 0.0f }, planetUp);
                Quaternion qYaw = QuaternionFromAxisAngle(planetUp, new_platform_yaw);
                plan.rotation = QuaternionMultiply(qYaw, qAlign);
            }
            else
            {
                Quaternion qYaw = QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, new_platform_yaw);
                Quaternion qPitch = QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, new_platform_pitch);
                plan.rotation = QuaternionMultiply(qPitch, qYaw);
            }
            plan.paste_origin = { -rotBounds.x / 2, -rotBounds.y / 2, -rotBounds.z / 2 };
        }

        const BuildGrid* existingGrid = plan.has_snap ? &world_grids[plan.target_grid_id] : nullptr;
        bool onPlanet = existingGrid ? existingGrid->on_planet : plan.new_on_planet;

        // Инициализация virtualSupportSet: копируем все существующие ячейки целевой BuildGrid
        std::unordered_set<GridPos, GridPosHash> virtualSupportSet;
        if (existingGrid)
        {
            for (const auto& f : existingGrid->foundations)
            {
                const foundation_const_data* info = f.second.get_info();
                BlockSize sz = info ? info->get_size() : BlockSize{ 1, 1, 1 };
                for (int x = f.first.x; x < f.first.x + sz.x; x++)
                    for (int y = f.first.y; y < f.first.y + sz.y; y++)
                        for (int z = f.first.z; z < f.first.z + sz.z; z++)
                            virtualSupportSet.insert({ x, y, z });
            }
            for (const auto& b : existingGrid->blocks)
            {
                const bloks_const_data* info = b.second.get_info();
                BlockSize sz = info ? info->get_oriented_size(b.second.dir, b.second.roll) : BlockSize{ 1, 1, 1 };
                for (int x = b.first.x; x < b.first.x + sz.x; x++)
                    for (int y = b.first.y; y < b.first.y + sz.y; y++)
                        for (int z = b.first.z; z < b.first.z + sz.z; z++)
                            virtualSupportSet.insert({ x, y, z });
            }
            for (const auto& c : existingGrid->conveyors) virtualSupportSet.insert(c.first);
            for (const auto& ins : existingGrid->inserters) virtualSupportSet.insert(ins.first);
            for (const auto& d : existingGrid->drills)
            {
                if (d.second.type_id < drill_types.size())
                {
                    BlockSize sz = drill_types[d.second.type_id].get_size();
                    for (int x = d.first.x; x < d.first.x + sz.x; x++)
                        for (int y = d.first.y; y < d.first.y + sz.y; y++)
                            for (int z = d.first.z; z < d.first.z + sz.z; z++)
                                virtualSupportSet.insert({ x, y, z });
                }
            }
            for (const auto& l : existingGrid->science_labs)
            {
                const lab_const_data* info = l.second.get_info();
                BlockSize sz = info ? info->get_size() : BlockSize{ 1, 1, 1 };
                for (int x = l.first.x; x < l.first.x + sz.x; x++)
                    for (int y = l.first.y; y < l.first.y + sz.y; y++)
                        for (int z = l.first.z; z < l.first.z + sz.z; z++)
                            virtualSupportSet.insert({ x, y, z });
            }
            for (const auto& p : existingGrid->power_poles) virtualSupportSet.insert(p.first);
        }

        auto isBoxVirtuallyFree = [&](GridPos pos, BlockSize sz) -> bool {
            if (existingGrid && !existingGrid->is_box_free(pos, sz)) return false;
            for (int x = pos.x; x < pos.x + sz.x; x++)
                for (int y = pos.y; y < pos.y + sz.y; y++)
                    for (int z = pos.z; z < pos.z + sz.z; z++)
                        if (virtualSupportSet.count({ x, y, z }) > 0) return false;
            return true;
        };

        auto hasSupportInSet = [&](GridPos pos, BlockSize sz) -> bool {
            if (existingGrid && existingGrid->has_box_support(pos, sz)) return true;
            static const std::array<GridPos, 6> dirs = {{
                { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }
            }};
            for (int x = pos.x; x < pos.x + sz.x; x++)
            {
                for (int y = pos.y; y < pos.y + sz.y; y++)
                {
                    for (int z = pos.z; z < pos.z + sz.z; z++)
                    {
                        if (onPlanet)
                        {
                            if (virtualSupportSet.count({ x, y - 1, z }) > 0) return true;
                        }
                        else
                        {
                            for (int d = 0; d < 6; d++)
                            {
                                if (virtualSupportSet.count({ x + dirs[d].x, y + dirs[d].y, z + dirs[d].z }) > 0) return true;
                            }
                        }
                    }
                }
            }
            return false;
        };

        auto addBoxToSet = [&](GridPos pos, BlockSize sz) {
            for (int x = pos.x; x < pos.x + sz.x; x++)
                for (int y = pos.y; y < pos.y + sz.y; y++)
for (int z = pos.z; z < pos.z + sz.z; z++)
virtualSupportSet.insert({ x, y, z });
};
auto getTargetPosAndSize = [&](const BlueprintItemEntry& e, GridPos& outPos, BlockSize& outRotSz) {
outRotSz = RotateBlueprintSize(e.size, bpRot);
GridPos rotRel = RotateBlueprintRelPos(e.rel_pos, e.size, g_bp.bounds_size, bpRot);
outPos = { plan.paste_origin.x + rotRel.x, plan.paste_origin.y + rotRel.y, plan.paste_origin.z + rotRel.z };
};
std::vector placed(g_bp.entries.size(), false);
bool allEntriesOk = true;
// Фаза 1 (Независимые опоры): все фундаменты и все объекты с requires_foundation == false
for (size_t i = 0; i < g_bp.entries.size(); i++)
{
const BlueprintItemEntry& e = g_bp.entries[i];
if (e.kind != BlueprintEntityKind::FOUNDATION && e.requires_foundation) continue;
GridPos p; BlockSize rSz;
getTargetPosAndSize(e, p, rSz);
bool ok = isBoxVirtuallyFree(p, rSz);
if (ok && e.kind == BlueprintEntityKind::FOUNDATION && onPlanet)
{
int pIdx = plan.new_planet_idx;
if (existingGrid)
{
for (size_t pi = 0; pi < world_planets.size(); pi++)
{
if (world_planets[pi].id == existingGrid->planet_id) { pIdx = (int)pi; break; }
}
}
if (pIdx >= 0 && pIdx < (int)world_planets.size())
{
Vector3 localCenter = {
(p.x + (rSz.x - 1) * 0.5f) * 10.0f,
(p.y + (rSz.y - 1) * 0.5f) * 10.0f,
(p.z + (rSz.z - 1) * 0.5f) * 10.0f
};
Vector3 basePt = existingGrid ? existingGrid->origin : plan.center_world;
Vector3 wCenter = Vector3Add(basePt, Vector3RotateByQuaternion(localCenter, plan.rotation));
Vector3 lDown = Vector3RotateByQuaternion({ 0.0f, -1.0f, 0.0f }, plan.rotation);
Vector3 bCenter = Vector3Add(wCenter, Vector3Scale(lDown, rSz.y * 5.0f));
float dummyPillar = 0.0f;
ok = GetPlanetSurfaceDistanceBelow(pIdx, bCenter, 10.0f, dummyPillar);
}
}
if (ok && existingGrid)
{
for (const auto& hook : g_bp.ext_hooks)
{
if (hook.validate_fn && !hook.validate_fn(*existingGrid, e, plan.paste_origin, bpRot, p))
{
ok = false;
break;
}
}
}
if (ok)
{
placed[i] = true;
plan.entry_valid[i] = true;
plan.entry_order.push_back(i);
addBoxToSet(p, rSz);
}
else
{
allEntriesOk = false;
}
}
// Фаза 2 (Каскадная пристыковка): итеративно подключаем остальные объекты к virtualSupportSet
bool addedAny = true;
while (addedAny)
{
addedAny = false;
for (size_t i = 0; i < g_bp.entries.size(); i++)
{
if (placed[i]) continue;
const BlueprintItemEntry& e = g_bp.entries[i];
GridPos p; BlockSize rSz;
getTargetPosAndSize(e, p, rSz);
if (!isBoxVirtuallyFree(p, rSz)) continue;
if (!hasSupportInSet(p, rSz)) continue;
bool hookOk = true;
if (existingGrid)
{
for (const auto& hook : g_bp.ext_hooks)
{
if (hook.validate_fn && !hook.validate_fn(*existingGrid, e, plan.paste_origin, bpRot, p))
{
hookOk = false;
break;
}
}
}
if (!hookOk) continue;
placed[i] = true;
plan.entry_valid[i] = true;
plan.entry_order.push_back(i);
addBoxToSet(p, rSz);
addedAny = true;
}
}
for (size_t i = 0; i < g_bp.entries.size(); i++)
{
if (!placed[i]) allEntriesOk = false;
}
// Проверка турелей с учётом virtualSupportSet
bool allTurretsOk = true;
for (size_t ti = 0; ti < g_bp.turrets.size(); ti++)
{
const auto& t = g_bp.turrets[ti];
GridPos rotRel = RotateBlueprintRelPos(t.rel_pos, { 1, 1, 1 }, g_bp.bounds_size, bpRot);
GridPos tp = { plan.paste_origin.x + rotRel.x, plan.paste_origin.y + rotRel.y, plan.paste_origin.z + rotRel.z };
bool tOk = isBoxVirtuallyFree(tp, { 1, 1, 1 }) && hasSupportInSet(tp, { 1, 1, 1 });
if (tOk && existingGrid)
{
std::vector single = { t };
tOk = turret_manager.CanPasteTurretBlueprint(plan.target_grid_id, plan.paste_origin, bpRot, single);
}
plan.turret_valid[ti] = tOk;
if (tOk)
{
virtualSupportSet.insert(tp);
}
else
{
allTurretsOk = false;
}
}
plan.valid = allEntriesOk && allTurretsOk;
return plan;
}
bool TryExecuteBlueprintPaste(const Camera3D& cam, Vector3 playerPos, float playerRadius, inventori& inv)
{
if (g_bp.entries.empty() && g_bp.turrets.empty()) return false;
ComputeBlueprintPasteCenter(cam, playerPos, playerRadius);
BlueprintPlacementPlan plan = EvaluateBlueprintPlacement(cam);
if (!plan.valid) return false;
// 1. Проверяем наличие всех требуемых предметов в инвентаре игрока
std::unordered_map<unsigned, unsigned> neededItems;
for (const auto& e : g_bp.entries)
{
if (e.item_id != 0) neededItems[e.item_id] += 1;
}
for (const auto& t : g_bp.turrets)
{
unsigned tItemId = GetTurretItemIdFromBp(t);
if (tItemId != 0) neededItems[tItemId] += 1;
}
for (const auto& kv : neededItems)
{
if (CountItemInPlayerInv(inv, kv.first) < kv.second) return false;
}
// 2. Если чертёж ставится в открытом космосе / на планете вне сетки — создаём новую BuildGrid
uint32_t targetGridId = plan.target_grid_id;
bool createdNewGrid = false;
if (plan.is_new_grid)
{
BuildGrid newGrid;
newGrid.id = next_build_grid_id++;
newGrid.origin = plan.center_world;
newGrid.rotation = plan.rotation;
newGrid.on_planet = plan.new_on_planet;
if (plan.new_on_planet && plan.new_planet_idx >= 0 && plan.new_planet_idx < (int)world_planets.size())
{
newGrid.planet_id = world_planets[plan.new_planet_idx].id;
}
targetGridId = newGrid.id;
world_grids.emplace(targetGridId, std::move(newGrid));
createdNewGrid = true;
}
BuildGrid& g = world_grids[targetGridId];
uint8_t bpRot = g_bp.paste_rotation & 0x03;
if (!g_bp.turrets.empty() && !turret_manager.CanPasteTurretBlueprint(targetGridId, plan.paste_origin, bpRot, g_bp.turrets))
{
if (createdNewGrid)
{
turret_manager.RemoveTurretsOnGrid(targetGridId);
world_grids.erase(targetGridId);
}
return false;
}
// 3. Списываем ресурсы (для entries; турели списывают свои предметы внутри PasteTurretBlueprint, либо списываем тут)
for (const auto& e : g_bp.entries)
{
if (e.item_id != 0) ConsumeItemFromPlayerInv(inv, e.item_id, 1);
}
auto rotateCardinalDir = [](uint8_t d, uint8_t rot) -> uint8_t {
if (d == 2 || d == 3) return d;
static const uint8_t ring[4] = { 0, 4, 1, 5 };
int idx = 0;
for (int i = 0; i < 4; i++) { if (ring[i] == (d & 0x07)) { idx = i; break; } }
return ring[(idx + (rot & 0x03)) & 0x03];
};
// 4. Устанавливаем объекты строго в порядке их добавления в virtualSupportSet
for (size_t idx : plan.entry_order)
{
const BlueprintItemEntry& e = g_bp.entries[idx];
BlockSize rSz = RotateBlueprintSize(e.size, bpRot);
GridPos rotRel = RotateBlueprintRelPos(e.rel_pos, e.size, g_bp.bounds_size, bpRot);
GridPos p = { plan.paste_origin.x + rotRel.x, plan.paste_origin.y + rotRel.y, plan.paste_origin.z + rotRel.z };
if (e.kind == BlueprintEntityKind::FOUNDATION)
{
if (e.type_id < foundation_types.size())
{
foundation_node node;
node.type_id = e.type_id;
node.hp = foundation_types[e.type_id].max_hp;
if (g.on_planet)
{
int pIdx = -1;
for (size_t pi = 0; pi < world_planets.size(); pi++)
{
if (world_planets[pi].id == g.planet_id) { pIdx = (int)pi; break; }
}
if (pIdx >= 0)
{
Vector3 localCenter = {
(p.x + (rSz.x - 1) * 0.5f) * 10.0f,
(p.y + (rSz.y - 1) * 0.5f) * 10.0f,
(p.z + (rSz.z - 1) * 0.5f) * 10.0f
};
Vector3 wCenter = Vector3Add(g.origin, Vector3RotateByQuaternion(localCenter, g.rotation));
Vector3 lDown = Vector3RotateByQuaternion({ 0.0f, -1.0f, 0.0f }, g.rotation);
Vector3 bCenter = Vector3Add(wCenter, Vector3Scale(lDown, rSz.y * 5.0f));
GetPlanetSurfaceDistanceBelow(pIdx, bCenter, 10.0f, node.pillar_height);
}
}
g.foundations.emplace(p, node);
}
}
else if (e.kind == BlueprintEntityKind::BLOCK)
{
if (e.type_id < blocks_id.size())
{
bloks b(e.type_id);
b.dir = (e.dir + bpRot) & 0x03;
b.roll = e.roll & 0x03;
b.set_grid_id(g.id);
if (e.has_recipe)
{
const bloks_const_data* bInfo = b.get_info();
if (bInfo)
{
for (unsigned rIdx = 0; rIdx < (unsigned)bInfo->allowed_recipes.size(); rIdx++)
{
if (bInfo->allowed_recipes[rIdx] == e.recipe_cr_id)
{
b.set_recipe(rIdx);
break;
}
}
}
}
uint32_t nid = 0;
bool pwr = false;
attach_building_to_power(g, p, rSz, blocks_id[e.type_id].power_usage, false, nid, pwr);
b.set_power_state(nid, pwr);
g.blocks.emplace(p, b);
}
}
else if (e.kind == BlueprintEntityKind::CONVEYOR)
{
if (e.type_id < conv_types.size())
{
conv_handle h;
h.pool_idx = (uint32_t)g.conv_pool.size();
h.type_id = e.type_id;
h.dir = rotateCardinalDir(e.dir, bpRot);
h.roll = e.roll & 0x03;
h.connected = 0;
                    conv_payload payload{};
                    payload.hp = conv_types[e.type_id].max_hp;
                    payload.owner_pos = p;
                    attach_building_to_power(g, p, { 1, 1, 1 }, conv_types[e.type_id].power_usage, true, payload.net_id, payload.has_power);
                    g.conv_pool.push_back(payload);
                    g.conveyors.emplace(p, h);

}
}
else if (e.kind == BlueprintEntityKind::INSERTER)
{
if (e.type_id < inserter_types.size())
{
inserter_node node;
node.type_id = e.type_id;
node.dir = rotateCardinalDir(e.dir, bpRot);
node.roll = e.roll & 0x03;
node.filter_on = e.filter_on;
node.item_id = e.filter_item_id;
node.hp = inserter_types[e.type_id].max_hp;
attach_building_to_power(g, p, { 1, 1, 1 }, inserter_types[e.type_id].power_usage, true, node.net_id, node.has_power);
g.inserters.emplace(p, node);
}
}
else
{
for (const auto& hook : g_bp.ext_hooks)
{
if (hook.place_fn) hook.place_fn(g, e, plan.paste_origin, bpRot, p);
}
}
}
        if (!g_bp.turrets.empty())
        {
            turret_manager.PasteTurretBlueprint(targetGridId, plan.paste_origin, bpRot, g_bp.turrets, inv);
        }

        g.invalidate_solid_cache();
        ping_unconnected_conveyors(g);
        PlayRandomBuildSound();

return true;
}
}
void RegisterBlueprintExternalHooks(const BlueprintExternalHooks& hooks)
{
g_bp.ext_hooks.push_back(hooks);
}
bool IsBlueprintPasteActive()
{
return g_bp.is_pasting && (!g_bp.entries.empty() || !g_bp.turrets.empty());
}
void CancelBlueprintMode()
{
g_bp.is_selecting = false;
g_bp.is_pasting = false;
}
void UpdateBlueprintSystem(const Camera3D& cam, Vector3 playerPos, float playerRadius, inventori& inv, bool anyMenuOpen)
{
g_lastBlueprintInv = &inv;
if (anyMenuOpen)
{
g_bp.is_selecting = false;
g_bp.is_pasting = false;
return;
}
bool ctrlDown = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
// Копирование: Ctrl + C (зажатие -> растягивание рамки -> отпускание -> запись в буфер)
if (ctrlDown && IsKeyPressed(KEY_C))
{
uint32_t gid = 0;
GridPos startCell;
if (RaycastAnyGridCell(cam, 120.0f, gid, startCell))
{
g_bp.is_pasting = false;
g_bp.is_selecting = true;
g_bp.select_grid_id = gid;
g_bp.select_start = startCell;
g_bp.select_end = startCell;
}
}
if (g_bp.is_selecting)
{
if (IsKeyDown(KEY_C))
{
auto gIt = world_grids.find(g_bp.select_grid_id);
if (gIt != world_grids.end())
{
uint32_t hitGid = 0;
GridPos hitCell;
if (RaycastAnyGridCell(cam, 120.0f, hitGid, hitCell) && hitGid == g_bp.select_grid_id)
{
g_bp.select_end = hitCell;
}
else
{
Vector3 aimPt = Vector3Add(cam.position, Vector3Scale(Vector3Normalize(Vector3Subtract(cam.target, cam.position)), 40.0f));
g_bp.select_end = gIt->second.worldToGrid(aimPt);
}
}
else
{
g_bp.is_selecting = false;
}
}
else
{
g_bp.is_selecting = false;
CaptureBlueprintFromSelection();
}
}
// Вставка: Ctrl + V
if (ctrlDown && IsKeyPressed(KEY_V) && (!g_bp.entries.empty() || !g_bp.turrets.empty()))
{
g_bp.is_selecting = false;
g_bp.is_pasting = !g_bp.is_pasting;
if (g_bp.is_pasting)
{
g_bp.paste_rotation = 0;
ComputeBlueprintPasteCenter(cam, playerPos, playerRadius);
}
}
if (g_bp.is_pasting)
{
if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) || IsKeyPressed(KEY_ESCAPE))
{
g_bp.is_pasting = false;
return;
}
if (IsActionPressed(ACT_ROTATE_DIR))
{
g_bp.paste_rotation = (g_bp.paste_rotation + 1) & 0x03;
}
if (IsActionPressed(ACT_ROTATE_ROLL))
{
g_bp.paste_rotation = (g_bp.paste_rotation + 3) & 0x03;
}
float wheel = GetMouseWheelMove();
if (wheel != 0.0f)
{
g_bp.paste_distance += wheel * 10.0f;
ComputeBlueprintPasteCenter(cam, playerPos, playerRadius);
}
if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsActionPressed(ACT_BUILD))
{
TryExecuteBlueprintPaste(cam, playerPos, playerRadius, inv);
}
}
}
void DrawBlueprint3D(const Camera3D& cam)
{
if (g_bp.is_selecting)
{
auto gIt = world_grids.find(g_bp.select_grid_id);
if (gIt != world_grids.end())
{
const BuildGrid& g = gIt->second;
int minX = std::min(g_bp.select_start.x, g_bp.select_end.x);
int minY = std::min(g_bp.select_start.y, g_bp.select_end.y);
int minZ = std::min(g_bp.select_start.z, g_bp.select_end.z);
int sx = std::abs(g_bp.select_end.x - g_bp.select_start.x) + 1;
int sy = std::abs(g_bp.select_end.y - g_bp.select_start.y) + 1;
int sz = std::abs(g_bp.select_end.z - g_bp.select_start.z) + 1;
Vector3 localCenter = {
(minX + (sx - 1) * 0.5f) * 10.0f,
(minY + (sy - 1) * 0.5f) * 10.0f,
(minZ + (sz - 1) * 0.5f) * 10.0f
};
Vector3 worldCenter = Vector3Add(g.origin, Vector3RotateByQuaternion(localCenter, g.rotation));
Vector3 axis; float angle;
QuaternionToAxisAngle(g.rotation, &axis, &angle);
rlPushMatrix();
rlTranslatef(worldCenter.x, worldCenter.y, worldCenter.z);
rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
DrawCube({ 0, 0, 0 }, sx * 10.0f, sy * 10.0f, sz * 10.0f, Fade(SKYBLUE, 0.18f));
DrawCubeWires({ 0, 0, 0 }, sx * 10.0f + 0.4f, sy * 10.0f + 0.4f, sz * 10.0f + 0.4f, GOLD);
rlPopMatrix();
}
}
if (g_bp.is_pasting && (!g_bp.entries.empty() || !g_bp.turrets.empty
()))
{
uint8_t bpRot = g_bp.paste_rotation & 0x03;
BlueprintPlacementPlan plan = EvaluateBlueprintPlacement(cam);
bool hasEnoughItems = true;
if (g_lastBlueprintInv != nullptr)
{
std::unordered_map<unsigned, unsigned> needed;
for (const auto& e : g_bp.entries) if (e.item_id != 0) needed[e.item_id] += 1;
for (const auto& t : g_bp.turrets)
{
unsigned tItemId = GetTurretItemIdFromBp(t);
if (tItemId != 0) needed[tItemId] += 1;
}
for (const auto& kv : needed)
{
if (CountItemInPlayerInv(*g_lastBlueprintInv, kv.first) < kv.second)
{
hasEnoughItems = false;
break;
}
}
}
Vector3 axis; float angle;
QuaternionToAxisAngle(plan.rotation, &axis, &angle);
auto cellToWorld = [&](GridPos gp, BlockSize sz) -> Vector3 {
Vector3 localOff = {
(gp.x + (sz.x - 1) * 0.5f) * 10.0f,
(gp.y + (sz.y - 1) * 0.5f) * 10.0f,
(gp.z + (sz.z - 1) * 0.5f) * 10.0f
};
return plan.has_snap
? Vector3Add(world_grids[plan.target_grid_id].origin, Vector3RotateByQuaternion(localOff, plan.rotation))
: Vector3Add(plan.center_world, Vector3RotateByQuaternion(localOff, plan.rotation));
};
for (size_t i = 0; i < g_bp.entries.size(); i++)
{
const BlueprintItemEntry& e = g_bp.entries[i];
BlockSize rSz = RotateBlueprintSize(e.size, bpRot);
GridPos rotRel = RotateBlueprintRelPos(e.rel_pos, e.size, g_bp.bounds_size, bpRot);
GridPos p = { plan.paste_origin.x + rotRel.x, plan.paste_origin.y + rotRel.y, plan.paste_origin.z + rotRel.z };
Vector3 itemWorld = cellToWorld(p, rSz);
bool itemOk = plan.valid && hasEnoughItems && (i < plan.entry_valid.size() && plan.entry_valid[i]);
Color ghostCol = !itemOk ? RED : ((e.kind == BlueprintEntityKind::FOUNDATION) ? SKYBLUE : GREEN);
rlPushMatrix();
rlTranslatef(itemWorld.x, itemWorld.y, itemWorld.z);
rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
DrawCube({ 0, 0, 0 }, rSz.x * 9.6f, rSz.y * 9.6f, rSz.z * 9.6f, Fade(ghostCol, 0.28f));
DrawCubeWires({ 0, 0, 0 }, rSz.x * 10.0f, rSz.y * 10.0f, rSz.z * 10.0f, ghostCol);
rlPopMatrix();
}
for (size_t ti = 0; ti < g_bp.turrets.size(); ti++)
{
const auto& t = g_bp.turrets[ti];
GridPos rotRel = RotateBlueprintRelPos(t.rel_pos, { 1, 1, 1 }, g_bp.bounds_size, bpRot);
GridPos tp = { plan.paste_origin.x + rotRel.x, plan.paste_origin.y + rotRel.y, plan.paste_origin.z + rotRel.z };
Vector3 itemWorld = cellToWorld(tp, { 1, 1, 1 });
bool tOk = plan.valid && hasEnoughItems && (ti < plan.turret_valid.size() && plan.turret_valid[ti]);
Color ghostCol = !tOk ? RED : ORANGE;
rlPushMatrix();
rlTranslatef(itemWorld.x, itemWorld.y, itemWorld.z);
rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
DrawCube({ 0, 0, 0 }, 9.6f, 9.6f, 9.6f, Fade(ghostCol, 0.28f));
DrawCubeWires({ 0, 0, 0 }, 10.0f, 10.0f, 10.0f, ghostCol);
rlPopMatrix();
}
}
}
void DrawBlueprintHUD(const inventori* invPtr)
{
int screenW = GetScreenWidth();
int screenH = GetScreenHeight();
if (g_bp.is_selecting)
{
DrawTextRu("КОПИРОВАНИЕ [Ctrl+C]: наведите на край области и отпустите C", 14, screenH - 120, 16, GOLD);
return;
}
if (!g_bp.is_pasting || (g_bp.entries.empty() && g_bp.turrets.empty())) return;
const inventori* inv = (invPtr != nullptr) ? invPtr : g_lastBlueprintInv;
std::vector<std::pair<unsigned, unsigned>> reqList;
auto addReq = [&](unsigned itemId) {
if (itemId == 0) return;
for (size_t i = 0; i < reqList.size(); i++)
{
if (reqList[i].first == itemId)
{
reqList[i].second += 1;
return;
}
}
reqList.push_back({ itemId, 1 });
};
for (const auto& e : g_bp.entries) addReq(e.item_id);
for (const auto& t : g_bp.turrets) addReq(GetTurretItemIdFromBp(t));
const int slotSize = 48;
const int slotGap = 8;
const int padX = 14;
const int headerH = 24;
const int countH = 18;
const int padY = 8;
int itemsCount = std::max(1, (int)reqList.size());
int contentW = itemsCount * slotSize + (itemsCount - 1) * slotGap;
int panelW = std::max(380, contentW + padX * 2);
int panelH = padY + headerH + slotSize + countH + padY;
// Размещаем аккуратно над хотбаром по центру экрана
int panelX = (screenW - panelW) / 2;
int panelY = screenH - 96 - panelH;
Rectangle panelRect = { (float)panelX, (float)panelY, (float)panelW, (float)panelH };
DrawUiPanelBg(ui_textures.hud_research, panelRect, WHITE, Fade(Color{ 14, 18, 28, 255 }, 0.88f), SKYBLUE);
DrawTextRu(TextFormat("ЧЕРТЁЖ | [ЛКМ/F] Построить  [R/T] Поворот  [Колёсико] %.0fм  [ПКМ/ESC] Отмена", g_bp.paste_distance),
panelX + padX, panelY + padY, 13, GOLD);
int startX = panelX + (panelW - contentW) / 2;
int iconY = panelY + padY + headerH;
for (size_t i = 0; i < reqList.size(); i++)
{
unsigned itemId = reqList[i].first;
unsigned reqCnt = reqList[i].second;
unsigned haveCnt = (inv != nullptr) ? CountItemInPlayerInv(*inv, itemId) : 0;
bool enough = (inv != nullptr) ? (haveCnt >= reqCnt) : true;
int sx = startX + (int)i * (slotSize + slotGap);
Rectangle r = { (float)sx, (float)iconY, (float)slotSize, (float)slotSize };
if (CheckCollisionPointRec(GetMousePosition(), r))
{
hovered_tooltip_item_id = itemId;
}
Color brdCol = enough ? GREEN : RED;
DrawRectangle(sx, iconY, slotSize, slotSize, Fade(BLACK, 0.65f));
DrawRectangleLines(sx, iconY, slotSize, slotSize, brdCol);
if (itemId < item_textures.size() && item_textures[itemId].id != 0)
{
Texture2D tex = item_textures[itemId];
DrawTexturePro(tex,
{ 0.0f, 0.0f, (float)tex.width, (float)tex.height },
{ (float)sx + 4.0f, (float)iconY + 4.0f, (float)slotSize - 8.0f, (float)slotSize - 8.0f },
{ 0.0f, 0.0f }, 0.0f, WHITE);
}
else
{
DrawTextRu(TextFormat("#%u", itemId), sx + 6, iconY + 15, 13, WHITE);
}
const char* cntText = (inv != nullptr)
? TextFormat("%u/%u", haveCnt, reqCnt)
: TextFormat("?/%u", reqCnt);
DrawTextRu(cntText, sx + 2, iconY + slotSize + 2, 13, enough ? GREEN : RED);
}
}