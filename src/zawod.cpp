#include "structurs.hpp"
#include <sstream>
#include "planets.hpp"
#include "turrets.hpp"
#include "player.hpp"

std::vector<bloks_const_data> blocks_id;
GridTarget opened_block_target = { 0, { 0, 0, 0 } };
bool has_opened_block = false;
uint8_t build_block_rot = 0;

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

    void LoadBuildSoundsInternal()
    {
        for (int i = 0; i < 3; i++)
        {
            if (g_buildSoundsLoaded[i]) continue;
            const char* path = TextFormat("sounds/build_%d.wav", i + 1);
            if (FileExists(path))
            {
                g_buildSounds[i] = LoadSound(path);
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

    auto it = g_loopSounds.find(soundPath);
    if (it == g_loopSounds.end())
    {
        LoopSoundEntry entry;
        if (FileExists(soundPath.c_str()))
        {
            entry.sound = LoadSound(soundPath.c_str());
            entry.loaded = true;
        }
        it = g_loopSounds.emplace(soundPath, std::move(entry)).first;
    }

    if (it->second.loaded)
    {
        it->second.emitters.push_back(pos);
    }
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
    LoadBuildSoundsInternal();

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

        if (model_path != "none" && std::filesystem::exists(model_path))
        {
            if (loadedModelsCache.count(model_path))
            {
                info.model = loadedModelsCache[model_path];
            }
            else
            {
                Model* newModel = new Model(LoadModel(model_path.c_str()));
                loadedModelsCache[model_path] = newModel;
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

        blocks_id.push_back(info);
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
    build_block_rot = (build_block_rot + 3) & 0x03;
    new_platform_pitch += 15.0f * DEG2RAD;
}

void UpdateBuildRotationHold(float dt)
{
    static float rotate_hold_timer_dir = 0.1f;
    static float rotate_hold_timer_roll = 0.1f;

    if (IsActionPressed(ACT_ROTATE_DIR))
    {
        rotate_hold_timer_dir = 0.1f;
    }
    else if (IsActionDown(ACT_ROTATE_DIR))
    {
        rotate_hold_timer_dir -= dt;
        if (rotate_hold_timer_dir <= 0.0f)
        {
            RotateBuildPlacementCW();
            rotate_hold_timer_dir = 0.1f;
        }
    }
    else
    {
        rotate_hold_timer_dir = 0.1f;
    }

    if (IsActionPressed(ACT_ROTATE_ROLL))
    {
        rotate_hold_timer_roll = 0.1f;
    }
    else if (IsActionDown(ACT_ROTATE_ROLL))
    {
        rotate_hold_timer_roll -= dt;
        if (rotate_hold_timer_roll <= 0.0f)
        {
            RotateBuildPlacementCCW();
            rotate_hold_timer_roll = 0.1f;
        }
    }
    else
    {
        rotate_hold_timer_roll = 0.1f;
    }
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
            BlockSize sz = blocks_id[i].get_rotated_size(rot);
            if (!g.is_box_free(xyz, sz)) return false;
            if (blocks_id[i].requires_foundation && !g.has_box_support(xyz, sz)) return false;

            bloc.predmet -= 1;
            if (bloc.predmet == 0) bloc.id = 0;

            bloks b(i);
            b.dir = rot;
            b.roll = rot;
            b.set_grid_id(snapGridId);


            uint32_t nid = 0;
            bool pwr = false;
            attach_building_to_power(g, xyz, sz, blocks_id[i].power_usage, false, nid, pwr);
            b.set_power_state(nid, pwr);
            g.blocks.emplace(xyz, b);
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
    uint8_t rot = dir & 0x03;
    const bloks_const_data* info = get_info();
    BlockSize baseSz = info ? info->get_size() : BlockSize{ 1, 1, 1 };
    BlockSize rotSz = info ? info->get_rotated_size(rot) : baseSz;

    Vector3 localCenter = {
        (anchor.x + (rotSz.x - 1) * 0.5f) * 10.0f,
        (anchor.y + (rotSz.y - 1) * 0.5f) * 10.0f,
        (anchor.z + (rotSz.z - 1) * 0.5f) * 10.0f
    };
    Vector3 worldCenter = Vector3Add(g.origin, Vector3RotateByQuaternion(localCenter, g.rotation));

    Quaternion localRotY = QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, (float)rot * 90.0f * DEG2RAD);
    Quaternion fullRot = QuaternionMultiply(g.rotation, localRotY);

    if (info && info->model != nullptr && info->model->meshCount > 0)
    {
        float baseW = baseSz.x * 10.0f;
        float baseH = baseSz.y * 10.0f;
        float baseD = baseSz.z * 10.0f;

        BoundingBox box = GetModelBoundingBox(*info->model);
        Vector3 meshCenter = Vector3Lerp(box.min, box.max, 0.5f);
        Vector3 meshSize = Vector3Subtract(box.max, box.min);

        float scaleX = (meshSize.x > 0.001f) ? (baseW / meshSize.x) : 1.0f;
        float scaleY = (meshSize.y > 0.001f) ? (baseH / meshSize.y) : 1.0f;
        float scaleZ = (meshSize.z > 0.001f) ? (baseD / meshSize.z) : 1.0f;

        Model m = *info->model;
        Matrix matOffset = MatrixTranslate(-meshCenter.x, -meshCenter.y, -meshCenter.z);
        Matrix matScale = MatrixScale(scaleX, scaleY, scaleZ);
        Matrix matRot = QuaternionToMatrix(fullRot);
        Matrix matPos = MatrixTranslate(worldCenter.x, worldCenter.y, worldCenter.z);

        m.transform = MatrixMultiply(MatrixMultiply(MatrixMultiply(matOffset, matScale), matRot), matPos);
        DrawModel(m, { 0.0f, 0.0f, 0.0f }, 1.0f, WHITE);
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
    BlockSize sz = info.get_rotated_size(rot);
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

    Vector3 lFwd = Vector3RotateByQuaternion({ 1.0f, 0.0f, 0.0f }, QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, (float)rot * 90.0f * DEG2RAD));
    Vector3 wFwd = Vector3RotateByQuaternion(lFwd, g.rotation);
    float halfExtent = (std::fabs(lFwd.x) * sz.x + std::fabs(lFwd.z) * sz.z) * 5.0f;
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

void bloks::krawting()
{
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
            for (const auto& pair : gIt->second.blocks)
            {
                if (&pair.second == this)
                {
                    BlockSize sz = info->get_rotated_size(dir & 0x03);
                    Vector3 localCenter = {
                        (pair.first.x + (sz.x - 1) * 0.5f) * 10.0f,
                        (pair.first.y + (sz.y - 1) * 0.5f) * 10.0f,
                        (pair.first.z + (sz.z - 1) * 0.5f) * 10.0f
                    };
                    Vector3 worldCenter = Vector3Add(gIt->second.origin, Vector3RotateByQuaternion(localCenter, gIt->second.rotation));
                    RegisterActiveSoundEmitter(info->work_sound_path, worldCenter);
                    break;
                }
            }
        }
        float speedMult = (info->speed > 0) ? ((float)info->speed / 4.0f) : 1.0f;
        time -= GetFrameTime() * speedMult;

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
BlockSize sz = info ? info->get_rotated_size(pair.second.dir & 0x03) : BlockSize{ 1, 1, 1 };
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
BlockSize sz = info ? info->get_rotated_size(b.dir & 0x03) : BlockSize{ 1, 1, 1 };
auto returnItem = [&](slot s) {
if (s.id == 0 || s.predmet == 0) return;
slot rem = inv.add(s);
if (rem.id != 0 && rem.predmet > 0) SpawnItemDrop(dropPos, rem);
};
if (info && info->id_predmet != 0)
{
unsigned returnedItemId = info->id_predmet;
unsigned returnedCount = 1;
if (!AddItemPreferHotbar(returnedItemId, returnedCount))
{
SpawnItemDrop(dropPos, slot(returnedItemId, (uint8_t)returnedCount));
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
BlockSize sz = info ? info->get_rotated_size(b.dir & 0x03) : BlockSize{ 1, 1, 1 };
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
    int listW = 420;
    int listH = 340;
    int listX = panelX - listW - 15;
    if (listX < 10) listX = panelX + panelW + 15;
    int listY = panelY;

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
auto renderMachineSlot = [&](int slotUid, int sx, int sy, unsigned reqId, unsigned curCount, bool isInput, uint8_t* inputStorage, slot* outputStorage)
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
            testLocalAABB(pair.first, info ? info->get_rotated_size(pair.second.dir & 0x03) : BlockSize{ 1, 1, 1 });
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
BlockSize sz = info->get_rotated_size(dir & 0x03);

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
        BlockSize sz = info ? info->get_rotated_size(bIt->second.dir & 0x03) : BlockSize{ 1, 1, 1 };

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
                    for (auto& pair : g.conveyors)
                    {
                        if (pair.second.pool_idx == lastIdx)
                        {
                            pair.second.pool_idx = deadIdx;
                            break;
                        }
                    }
                }
                g.conv_pool.pop_back();
                g.conveyors.erase(cIt);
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