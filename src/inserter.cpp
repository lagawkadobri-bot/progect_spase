#include "structurs.hpp"
#include "turrets.hpp"
#include "player.hpp"
#include "engine_core.hpp"
#include "settings.hpp"
#include "rlgl.h"
#include <sstream>

std::vector<inserter_const_data> inserter_types;
GridTarget opened_inserter_target = { 0, { 0, 0, 0 } };
bool has_opened_inserter = false;

void LoadInsertersData()
{
    UnloadInsertersModels();
    inserter_types.clear();

    std::ifstream file = OpenModConfig("inserters.txt");
    if (!file.is_open()) return;

    struct CachedInserterModel
    {
        Model model{ 0 };
        ModelAnimation* anims = nullptr;
        int anim_count = 0;
    };
    std::unordered_map<std::string, CachedInserterModel> loadedModelsCache;

    std::string line;
    while (std::getline(file, line))
    {
        if (line.empty() || line.front() == '#' || line.rfind("//", 0) == 0) continue;

        std::istringstream iss(line);
        unsigned target_id = 0;
        float speed_sec = 0.6f;
        int max_stack = 1;
        float arc_h = 3.5f;
        int pwr_use = 0;
        std::string model_path = "none";

        if (!(iss >> target_id >> speed_sec >> max_stack >> arc_h >> pwr_use >> model_path)) continue;

        inserter_const_data info;
        info.power_usage = pwr_use;
        info.target_id = target_id;
        info.speed_sec = (speed_sec > 0.05f) ? speed_sec : 0.1f;
        info.max_hand_stack = (int8_t)(max_stack > 120 ? 120 : (max_stack < 1 ? 1 : max_stack));
        info.arc_height = arc_h;

        std::string resolved_path = (model_path != "none") ? ResolveModAssetPath(model_path) : "none";
        if (resolved_path != "none" && std::filesystem::exists(resolved_path))
        {
            auto cacheIt = loadedModelsCache.find(resolved_path);
            if (cacheIt != loadedModelsCache.end())
            {
                info.model = cacheIt->second.model;
                info.anims = cacheIt->second.anims;
                info.anim_count = cacheIt->second.anim_count;
            }
            else
            {
                CachedInserterModel entry;
                entry.model = LoadModel(resolved_path.c_str());
                entry.anims = LoadModelAnimations(resolved_path.c_str(), &entry.anim_count);
                loadedModelsCache.emplace(resolved_path, entry);

                info.model = entry.model;
                info.anims = entry.anims;
                info.anim_count = entry.anim_count;
            }
        }

        int mHp = 60;
        int arm = 0;
        if (iss >> mHp && mHp > 0) info.max_hp = mHp;
        if (iss >> arm && arm >= 0) info.armor = arm;

        inserter_types.push_back(info);
    }
    file.close();
}

void UnloadInsertersModels()
{
    std::vector<ModelAnimation*> freedAnims;
    std::vector<unsigned int> freedVaos;

    for (size_t i = 0; i < inserter_types.size(); i++)
    {
        if (inserter_types[i].anims != nullptr)
        {
            if (std::find(freedAnims.begin(), freedAnims.end(), inserter_types[i].anims) == freedAnims.end())
            {
                UnloadModelAnimations(inserter_types[i].anims, inserter_types[i].anim_count);
                freedAnims.push_back(inserter_types[i].anims);
            }
            inserter_types[i].anims = nullptr;
            inserter_types[i].anim_count = 0;
        }
        if (inserter_types[i].model.meshCount > 0)
        {
            unsigned int vao = (inserter_types[i].model.meshes != nullptr) ? inserter_types[i].model.meshes[0].vaoId : 0;
            if (vao == 0 || std::find(freedVaos.begin(), freedVaos.end(), vao) == freedVaos.end())
            {
                if (vao != 0) freedVaos.push_back(vao);
                UnloadModel(inserter_types[i].model);
            }
            inserter_types[i].model = { 0 };
        }
    }
}

bool can_place_inserter(unsigned item_id)
{
    if (item_id == 0) return false;
    for (size_t i = 0; i < inserter_types.size(); i++)
    {
        if (inserter_types[i].target_id == item_id) return true;
    }
    return false;
}

bool summon_inserter(slot& hand, Vector3 aimWorldPos, uint8_t dir, uint8_t roll)
{
    if (hand.id == 0 || hand.predmet == 0) return false;

    uint32_t snapGridId = 0;
    GridPos xyz;
    if (!find_snap_grid(aimWorldPos, 100.0f, snapGridId, xyz)) return false;

    BuildGrid& g = world_grids[snapGridId];
    if (!g.is_box_free(xyz, { 1, 1, 1 }) || !g.has_neighbor_support(xyz)) return false;

    int foundType = -1;
    for (int i = 0; i < (int)inserter_types.size(); i++)
    {
        if (inserter_types[i].target_id == (unsigned)hand.id)
        {
            foundType = i;
            break;
        }
    }
    if (foundType == -1) return false;

    hand.predmet -= 1;
    if (hand.predmet == 0) hand.id = 0;

    inserter_node node;
    node.item_id = 0;
    node.type_id = (uint32_t)foundType;
    node.filter_on = 0;
    node.moving = 0;
    node.count = 0;
    node.dir = dir & 0x07;
    node.roll = roll & 0x03;
    node.timer = 0.0f;
    node.hp = inserter_types[foundType].max_hp;

    attach_building_to_power(g, xyz, { 1, 1, 1 }, inserter_types[foundType].power_usage, true, node.net_id, node.has_power);

    g.inserters.emplace(xyz, node);
    g.mark_solid_box(xyz, { 1, 1, 1 });
    ping_unconnected_conveyors(g);
    PlayRandomBuildSound();
    return true;
}

// Попытка забрать предмет сзади строго внутри своей платформы g
static bool try_grab_from_behind(BuildGrid& g, GridPos backPos, inserter_node& ins, int8_t maxGrab)
{
    unsigned requiredId = (ins.filter_on == 1) ? (unsigned)ins.item_id : 0;

    // 1. Проверяем конвейер сзади
    auto cIt = g.conveyors.find(backPos);
    if (cIt != g.conveyors.end())
    {
        const conv_handle& h = cIt->second;
        if (h.type_id < conv_types.size() && h.pool_idx < g.conv_pool.size())
        {
            const conv_const_data& cInfo = conv_types[h.type_id];
            if (!cInfo.allow_inserter) return false;

            conv_payload& p = g.conv_pool[h.pool_idx];

            auto takeFromConvSlot = [&](uint32_t& sItem, uint32_t* sCount) -> bool {
                if (sItem == 0) return false;
                if (requiredId != 0 && sItem != requiredId) return false;

                if (sCount != nullptr)
                {
                    if (*sCount == 0) return false;
                    int8_t take = (*sCount < (uint32_t)maxGrab) ? (int8_t)*sCount : maxGrab;
                    ins.item_id = sItem;
                    ins.count = take;
                    *sCount -= (uint32_t)take;
                    if (*sCount == 0) sItem = 0;
                    return true;
                }
                else
                {
                    ins.item_id = sItem;
                    ins.count = 1;
                    sItem = 0;
                    return true;
                }
            };

            if (cInfo.use_stack_counts)
            {
                if (takeFromConvSlot(p.s1, &p.s3)) return true;
                if (takeFromConvSlot(p.s2, &p.s4)) return true;
            }
            else
            {
                if (takeFromConvSlot(p.s1, nullptr)) return true;
                if (takeFromConvSlot(p.s3, nullptr)) return true;
                if (takeFromConvSlot(p.s2, nullptr)) return true;
                if (takeFromConvSlot(p.s4, nullptr)) return true;
            }
        }
        return false;
    }

    // 2. Проверяем завод сзади
    for (auto& bPair : g.blocks)
    {
        const bloks_const_data* bInfo = bPair.second.get_info();
        BlockSize sz = bInfo ? bInfo->get_oriented_size(bPair.second.dir, bPair.second.roll) : BlockSize{ 1, 1, 1 };
        if (backPos.x >= bPair.first.x && backPos.x < bPair.first.x + sz.x &&
            backPos.y >= bPair.first.y && backPos.y < bPair.first.y + sz.y &&
            backPos.z >= bPair.first.z && backPos.z < bPair.first.z + sz.z)
        {
            bloks& b = bPair.second;
            auto takeFromOut = [&](slot& outS) -> bool {
                if (outS.id == 0 || outS.predmet == 0) return false;
                if (requiredId != 0 && (unsigned)outS.id != requiredId) return false;

                int8_t take = (outS.predmet < maxGrab) ? (int8_t)outS.predmet : maxGrab;
                ins.item_id = outS.id;
                ins.count = take;
                outS.predmet -= (uint8_t)take;
                if (outS.predmet == 0) outS.id = 0;
                return true;
            };

            if (takeFromOut(b.out1_slot)) return true;
            if (takeFromOut(b.out2_slot)) return true;
            return false;
        }
    }

    // 3. Проверяем бур сзади
    for (auto& dPair : g.drills)
    {
        drill_node& d = dPair.second;
        if (d.type_id >= drill_types.size()) continue;
        const drill_const_data& dInfo = drill_types[d.type_id];
        if (!dInfo.allow_inserter) continue;

        BlockSize sz = dInfo.get_size();
        if (backPos.x >= dPair.first.x && backPos.x < dPair.first.x + sz.x &&
            backPos.y >= dPair.first.y && backPos.y < dPair.first.y + sz.y &&
            backPos.z >= dPair.first.z && backPos.z < dPair.first.z + sz.z)
        {
            for (int s = 0; s < dInfo.slot_count; s++)
            {
                if (d.storage[s].id == 0 || d.storage[s].count == 0) continue;
                if (requiredId != 0 && d.storage[s].id != requiredId) continue;

                uint16_t take = (d.storage[s].count < (uint16_t)maxGrab) ? d.storage[s].count : (uint16_t)maxGrab;
                ins.item_id = d.storage[s].id;
                ins.count = (int8_t)take;
                d.storage[s].count -= take;
                if (d.storage[s].count == 0) d.storage[s].id = 0;
                return true;
            }
            return false;
        }
    }

    // 4. Проверяем научную станцию сзади
    for (auto& lPair : g.science_labs)
    {
        lab_node& lab = lPair.second;
        const lab_const_data* lInfo = lab.get_info();
        if (!lInfo || !lInfo->allow_inserter) continue;

        BlockSize sz = lInfo->get_size();
        if (backPos.x >= lPair.first.x && backPos.x < lPair.first.x + sz.x &&
            backPos.y >= lPair.first.y && backPos.y < lPair.first.y + sz.y &&
            backPos.z >= lPair.first.z && backPos.z < lPair.first.z + sz.z)
        {
            if (lab.in_slot.id == 0 || lab.in_slot.predmet == 0) return false;
            if (requiredId != 0 && (unsigned)lab.in_slot.id != requiredId) return false;

            uint8_t available = lab.in_slot.predmet;
            if (lab.is_researching)
            {
                if (available <= 1) return false;
                available -= 1;
            }

            int8_t take = (available < maxGrab) ? (int8_t)available : maxGrab;
            ins.item_id = lab.in_slot.id;
            ins.count = take;
            lab.in_slot.predmet -= (uint8_t)take;
            if (lab.in_slot.predmet == 0) lab.in_slot.id = 0;
            return true;
        }
    }

    return false;
}

// Попытка выгрузить предмет вперёд строго внутри своей платформы g
static bool try_drop_in_front(BuildGrid& g, GridPos insPos, GridPos frontPos, inserter_node& ins, size_t workerId = SIZE_MAX)
{
    if (ins.item_id == 0 || ins.count <= 0) return false;

    // 1. В конвейер спереди
    if (insert_item_to_conveyor(g, frontPos, (unsigned)ins.item_id, (unsigned)ins.count, true, insPos))
    {
        ins.count = 0;
        if (ins.filter_on == 0) ins.item_id = 0;
        return true;
    }

    // 2. Во входной слот завода спереди
    for (auto& bPair : g.blocks)
    {
        const bloks_const_data* bInfo = bPair.second.get_info();
        BlockSize sz = bInfo ? bInfo->get_oriented_size(bPair.second.dir, bPair.second.roll) : BlockSize{ 1, 1, 1 };

        if (frontPos.x >= bPair.first.x && frontPos.x < bPair.first.x + sz.x &&
            frontPos.y >= bPair.first.y && frontPos.y < bPair.first.y + sz.y &&
            frontPos.z >= bPair.first.z && frontPos.z < bPair.first.z + sz.z)
        {
slot transfer((uint32_t)ins.item_id, (uint8_t)ins.count);
if (bPair.second.in(transfer))
{
ins.count = 0;
if (ins.filter_on == 0) ins.item_id = 0;
return true;
}
break;
}
}
    // 3. В научную станцию спереди
    if (insert_item_to_lab(g, frontPos, (unsigned)ins.item_id, (unsigned)ins.count))
    {
        ins.count = 0;
        if (ins.filter_on == 0) ins.item_id = 0;
        return true;
    }

    // 4. В турель спереди
    if (turret_manager.CanInsertAmmoAt(g.id, frontPos, (unsigned)ins.item_id))
    {
        if (workerId == SIZE_MAX)
        {
            if (turret_manager.InsertAmmoAt(g.id, frontPos, (unsigned)ins.item_id, (unsigned)ins.count))
            {
                ins.count = 0;
                if (ins.filter_on == 0) ins.item_id = 0;
                return true;
            }
        }
        else
        {
            QueueGridTurretAmmoInsert(workerId, g.id, frontPos, (unsigned)ins.item_id, (unsigned)ins.count);
            ins.count = 0;
            if (ins.filter_on == 0) ins.item_id = 0;
            return true;
        }
    }

    return false;

}
void tick_grid_inserters(BuildGrid& g, float dt, size_t workerId)
{
for (auto& pair : g.inserters)
{
inserter_node& ins = pair.second;
if (ins.type_id >= inserter_types.size()) continue;
const inserter_const_data& info = inserter_types[ins.type_id];
if (info.power_usage < 0 && !ins.has_power) continue;
GridPos off = ins.get_forward_offset();
GridPos frontPos = { pair.first.x + off.x, pair.first.y + off.y, pair.first.z + off.z };
GridPos backPos  = { pair.first.x - off.x, pair.first.y - off.y, pair.first.z - off.z };
if (ins.count <= 0)
{
ins.moving = 0;
ins.timer = 0.0f;
if (try_grab_from_behind(g, backPos, ins, info.max_hand_stack))
{
ins.moving = 1;
ins.timer = info.speed_sec;
}
continue;
}
if (ins.timer > 0.0f)
{
ins.timer -= dt;
if (ins.timer < 0.0f) ins.timer = 0.0f;
continue;
}
if (try_drop_in_front(g, pair.first, frontPos, ins, workerId))
{
ins.moving = 0;
}
}
}
void tick_all_inserters()
{
float dt = GetFrameTime();
for (auto& gPair : world_grids)
{
tick_grid_inserters(gPair.second, dt, SIZE_MAX);
}
}
bool raycast_inserter(const Camera3D& cam, float maxDist, GridTarget& outTarget, float& outDist)
{
bool found = false;
float closest = maxDist;
for (const auto& gPair : world_grids)
{
const BuildGrid& g = gPair.second;
Ray localRay = MakeLocalRay(cam, g);
for (const auto& pair : g.inserters)
{
Vector3 center = pair.first.toWorld();
BoundingBox box = {
{ center.x - 5.0f, center.y - 5.0f, center.z - 5.0f },
{ center.x + 5.0f, center.y + 5.0f, center.z + 5.0f }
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
void dismantle_inserter(GridTarget target, inventori& inv, Vector3 dropPos)
{
auto gIt = world_grids.find(target.grid_id);
if (gIt == world_grids.end()) return;
BuildGrid& g = gIt->second;
auto it = g.inserters.find(target.pos);
if (it == g.inserters.end()) return;
const inserter_node& ins = it->second;
auto returnItem = [&](slot s) {
if (s.id == 0 || s.predmet == 0) return;
slot rem = inv.add(s);
if (rem.id != 0 && rem.predmet > 0) droped.push_back(drop(dropPos, rem));
};
if (ins.type_id < inserter_types.size())
{
if (ins.net_id != 0 && inserter_types[ins.type_id].power_usage != 0)
{
update_network_power_delta(g, ins.net_id, -inserter_types[ins.type_id].power_usage);
}
unsigned returnedItemId = inserter_types[ins.type_id].target_id;
if (returnedItemId > 0)
{
slot rem = inv.add_prefer_hotbar(slot{ returnedItemId, 1 });
if (rem.predmet > 0)
{
SpawnItemDrop(dropPos, rem);
}
}
}

if (ins.item_id != 0 && ins.count > 0)
{
returnItem(slot((uint32_t)ins.item_id, (uint8_t)ins.count));
}
if (has_opened_inserter && opened_inserter_target == target)
{
has_opened_inserter = false;
}
g.inserters.erase(it);
g.unmark_solid_box(target.pos, { 1, 1, 1 });
for (auto& pair : g.conveyors)
{
GridPos off = pair.second.get_next_offset();
GridPos nextPos = { pair.first.x + off.x, pair.first.y + off.y, pair.first.z + off.z };
if (nextPos == target.pos) pair.second.connected = 0;
}
}
void draw_inserter_preview(Vector3 aimWorldPos, uint8_t dir, uint8_t roll)
{
uint32_t gridId = 0;
GridPos targetGrid;
if (!find_snap_grid(aimWorldPos, 100.0f, gridId, targetGrid))
{
DrawCubeWires(aimWorldPos, 10.0f, 10.0f, 10.0f, RED);
return;
}
const BuildGrid& g = world_grids[gridId];
Vector3 center = g.gridToWorld(targetGrid);
bool canPlace = g.is_box_free(targetGrid, { 1, 1, 1 }) && g.has_neighbor_support(targetGrid);
Color frameCol = canPlace ? GREEN : RED;
Vector3 axis; float angle;
QuaternionToAxisAngle(g.rotation, &axis, &angle);
rlPushMatrix();
rlTranslatef(center.x, center.y, center.z);
rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
DrawCubeWires({ 0, 0, 0 }, 10.0f, 10.0f, 10.0f, frameCol);
rlPopMatrix();
inserter_node temp;
temp.dir = dir & 0x07;
temp.roll = roll & 0x03;
Vector3 lFwd, lRight, lUp;
temp.get_basis(lFwd, lRight, lUp);
Vector3 fwd = Vector3RotateByQuaternion(lFwd, g.rotation);
Vector3 up  = Vector3RotateByQuaternion(lUp, g.rotation);
Vector3 pTop     = Vector3Add(center, Vector3Scale(up, 3.2f));
Vector3 inStart  = Vector3Subtract(center, Vector3Scale(fwd, 6.2f));
Vector3 inEnd    = Vector3Subtract(center, Vector3Scale(fwd, 1.5f));
Vector3 inBase   = Vector3Subtract(inEnd, Vector3Scale(fwd, 1.2f));
Vector3 outStart = Vector3Add(center, Vector3Scale(fwd, 1.5f));
Vector3 outEnd   = Vector3Add(center, Vector3Scale(fwd, 6.2f));
Vector3 outBase  = Vector3Subtract(outEnd, Vector3Scale(fwd, 1.2f));

DrawLine3D(inEnd, pTop, SKYBLUE);
DrawLine3D(pTop, outStart, GOLD);

DrawCylinderEx(inStart, inBase, 0.22f, 0.22f, 6, SKYBLUE);
DrawCylinderEx(inBase, inEnd, 0.65f, 0.0f, 8, SKYBLUE);

DrawCylinderEx(outStart, outBase, 0.22f, 0.22f, 6, ORANGE);
DrawCylinderEx(outBase, outEnd, 0.65f, 0.0f, 8, ORANGE);
}
void draw_inserter_hud_tooltip(const Camera3D& cam)
{
GridTarget target;
float dist = 0.0f;
if (!raycast_inserter(cam, 60.0f, target, dist)) return;
auto gIt = world_grids.find(target.grid_id);
if (gIt == world_grids.end()) return;
const BuildGrid& g = gIt->second;
auto it = g.inserters.find(target.pos);
if (it == g.inserters.end()) return;
const inserter_node& ins = it->second;
Vector3 centerWorld = g.gridToWorld(target.pos);
Vector3 camDir = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
if (Vector3DotProduct(camDir, Vector3Subtract(centerWorld, cam.position)) <= 0.0f) return;
Vector2 startPos = GetWorldToScreen(centerWorld, cam);
Vector2 kneePos = { startPos.x + 40.0f, startPos.y - 40.0f };
Vector2 endPos = { kneePos.x + 210.0f, kneePos.y };
Color lineCol = (ins.filter_on == 1) ? PURPLE : (ins.count > 0 ? GREEN : SKYBLUE);
DrawCircleV(startPos, 4.0f, GOLD);
DrawLineEx(startPos, kneePos, 2.0f, lineCol);
DrawLineEx(kneePos, endPos, 2.0f, lineCol);
static const std::array<const char*, 6> dirNames = { "+X", "-X", "+Y", "-Y", "+Z", "-Z" };
const char* dirStr = (ins.dir < 6) ? dirNames[ins.dir] : "?";
DrawTextRu(TextFormat("INSERTER [%s] | [E] Filter [X] Del", dirStr), (int)kneePos.x + 6, (int)kneePos.y - 22, 14, WHITE);
if (ins.filter_on == 1)
DrawTextRu(TextFormat("Filter: #%u | Hand: %d", (unsigned)ins.item_id, (int)ins.count), (int)kneePos.x + 6, (int)kneePos.y + 6, 13, VIOLET);
else
DrawTextRu(TextFormat("Filter: OFF | Hand: #%u (x%d)", (unsigned)ins.item_id, (int)ins.count), (int)kneePos.x + 6, (int)kneePos.y + 6, 13, LIGHTGRAY);
}
void draw_inserter_filter_gui(inventori& inv, Vector3 dropPos)
{
if (!has_opened_inserter) return;
auto gIt = world_grids.find(opened_inserter_target.grid_id);
if (gIt == world_grids.end()) { has_opened_inserter = false; return; }
BuildGrid& g = gIt->second;
auto it = g.inserters.find(opened_inserter_target.pos);
if (it == g.inserters.end()) { has_opened_inserter = false; return; }
inserter_node& ins = it->second;
int invGridW = 8 * (60 + 10);
int invCenterStartX = (GetScreenWidth() - invGridW) / 2;
int panelW = 260;
int panelH = 160;
int panelX = invCenterStartX + invGridW + 25;
int panelY = GetScreenHeight() / 3;
DrawUiPanelBg(ui_textures.panel_inserter, { (float)panelX, (float)panelY, (float)panelW, (float)panelH }, WHITE, Fade(BLACK, 0.88f), PURPLE);
DrawTextRu("INSERTER FILTER", panelX + 14, panelY + 12, 16, GOLD);
DrawTextRu("Drop item or click to clear", panelX + 14, panelY + 34, 13, LIGHTGRAY);
int slotSize = 64;
int sx = panelX + (panelW - slotSize) / 2;
int sy = panelY + 62;
Rectangle slotRect = { (float)sx, (float)sy, (float)slotSize, (float)slotSize };
Vector2 mouse = GetMousePosition();
bool hover = CheckCollisionPointRec(mouse, slotRect);
DrawUiPanelBg(ui_textures.slot_machine, slotRect, hover ? GOLD : WHITE, Fade(DARKGRAY, hover ? 0.7f : 0.45f), hover ? GOLD : PURPLE);
if (ins.filter_on == 1 && ins.item_id != 0)
{
unsigned fId = (unsigned)ins.item_id;
if (fId < item_textures.size() && item_textures[fId].id != 0)
{
Texture2D tex = item_textures[fId];
Rectangle src = { 0.0f, 0.0f, (float)tex.width, (float)tex.height };
Rectangle dst = { (float)sx + 4, (float)sy + 4, (float)slotSize - 8, (float)slotSize - 8 };
DrawTexturePro(tex, src, dst, { 0.0f, 0.0f }, 0.0f, WHITE);
}
else
{
DrawTextRu(TextFormat("#%u", fId), sx + 12, sy + 22, 18, WHITE);
}
}
else
{
DrawTextRu("ANY", sx + 16, sy + 24, 15, GRAY);
}
if (hover)
{
if (inv.is_dragging && IsMouseButtonReleased(MOUSE_BUTTON_LEFT))
{
if (inv.dragged_item.id != 0)
{
if (ins.count > 0 && ins.item_id != 0)
{
slot rem = inv.add(slot((uint32_t)ins.item_id, (uint8_t)ins.count));
if (rem.id != 0 && rem.predmet > 0) droped.push_back(drop(dropPos, rem));
ins.count = 0;
ins.moving = 0;
ins.timer = 0.0f;
}
ins.item_id = inv.dragged_item.id;
ins.filter_on = 1;
}
if (inv.drag_source_index >= 0)
{
inv.bacpac[inv.drag_source_index] = inv.dragged_item;
}
else
{
slot rem = inv.add(inv.dragged_item);
if (rem.id != 0 && rem.predmet > 0) droped.push_back(drop(dropPos, rem));
}
inv.dragged_item = { 0, 0 };
inv.is_dragging = false;
inv.drag_source_index = -1;
}
else if (!inv.is_dragging && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
{
ins.filter_on = 0;
if (ins.count <= 0) ins.item_id = 0;
}
}
}
void draw_all_inserters(const Camera3D& cam)
{
float detailDistSq = game_settings.logistics_detail_dist * game_settings.logistics_detail_dist;
for (const auto& gPair : world_grids)
{
const BuildGrid& g = gPair.second;
Vector3 axis; float angle;
QuaternionToAxisAngle(g.rotation, &axis, &angle);
for (const auto& pair : g.inserters)
{
const inserter_node& ins = pair.second;
if (ins.type_id >= inserter_types.size()) continue;
inserter_const_data& info = inserter_types[ins.type_id];
Vector3 worldPos = g.gridToWorld(pair.first);
if (!IsSphereInFrustum(cam, worldPos, 8.7f)) continue;

bool isDetailed = Vector3DistanceSqr(cam.position, worldPos) <= detailDistSq;

Vector3 lFwd, lRight, lUp;
ins.get_basis(lFwd, lRight, lUp);
Vector3 fwd   = Vector3RotateByQuaternion(lFwd, g.rotation);
Vector3 right = Vector3RotateByQuaternion(lRight, g.rotation);
Vector3 up    = Vector3RotateByQuaternion(lUp, g.rotation);
float t = 0.0f;
if (isDetailed && ins.moving == 1 && info.speed_sec > 0.0f)
{
t = Clamp(1.0f - (ins.timer / info.speed_sec), 0.0f, 1.0f);
}
float angleRad = PI * (1.0f - t);
float alongDist = std::cos(angleRad) * 5.0f;
float arcUp = std::sin(angleRad) * info.arc_height;
Vector3 handPos = Vector3Add(worldPos, Vector3Scale(fwd, alongDist));
handPos = Vector3Add(handPos, Vector3Scale(up, arcUp));
if (info.model.meshCount > 0)
{
Matrix matRot = {
fwd.x,   up.x, right.x, 0.0f,
fwd.y,   up.y, right.y, 0.0f,
fwd.z,   up.z, right.z, 0.0f,
0.0f,    0.0f, 0.0f,    1.0f
};
Matrix matTrans = MatrixTranslate(worldPos.x, worldPos.y, worldPos.z);
Matrix fullTransform = MatrixMultiply(matRot, matTrans);
if (isDetailed && info.anims != nullptr && info.anim_count > 0 && ins.moving == 1)
{
int frame = (int)(t * (float)(info.anims->keyframeCount - 1));
UpdateModelAnimation(info.model, *info.anims, frame);
Model m = info.model;
m.transform = fullTransform;
DrawModel(m, { 0.0f, 0.0f, 0.0f }, 1.0f, WHITE);
}
else
{
g_instancedBatcher.Submit(&info.model, fullTransform, worldPos, 8.7f, cam);
}
}
else
{
rlPushMatrix();
rlTranslatef(worldPos.x, worldPos.y, worldPos.z);
rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
DrawCube({ 0, 0, 0 }, 2.4f, 2.4f, 2.4f, DARKGRAY);
DrawCubeWires({ 0, 0, 0 }, 2.5f, 2.5f, 2.5f, (ins.filter_on == 1) ? PURPLE : GOLD);
rlPopMatrix();
if (isDetailed)
{
DrawLine3D(worldPos, handPos, SKYBLUE);
DrawSphere(handPos, 0.45f, GOLD);
}
}
if (!isDetailed) continue;
if (ins.count > 0 && ins.item_id != 0)
{
unsigned itemId = (unsigned)ins.item_id;
if (itemId < item_textures.size() && item_textures[itemId].id != 0)
{
Texture2D tex = item_textures[itemId];
float halfSize = 1.3f;
Vector3 pCenter = Vector3Add(handPos, Vector3Scale(up, 0.1f));
Vector3 v0 = Vector3Add(Vector3Subtract(pCenter, Vector3Scale(right, halfSize)), Vector3Scale(fwd, -halfSize));
Vector3 v1 = Vector3Add(Vector3Add(pCenter, Vector3Scale(right, halfSize)), Vector3Scale(fwd, -halfSize));
Vector3 v2 = Vector3Add(Vector3Add(pCenter, Vector3Scale(right, halfSize)), Vector3Scale(fwd, halfSize));
Vector3 v3 = Vector3Add(Vector3Subtract(pCenter, Vector3Scale(right, halfSize)), Vector3Scale(fwd, halfSize));
rlSetTexture(tex.id);
rlBegin(RL_QUADS);
rlColor4ub(255, 255, 255, 255);
rlNormal3f(up.x, up.y, up.z);
rlTexCoord2f(0.0f, 1.0f); rlVertex3f(v0.x, v0.y, v0.z);
rlTexCoord2f(1.0f, 1.0f); rlVertex3f(v1.x, v1.y, v1.z);
rlTexCoord2f(1.0f, 0.0f); rlVertex3f(v2.x, v2.y, v2.z);
rlTexCoord2f(0.0f, 0.0f); rlVertex3f(v3.x, v3.y, v3.z);
rlNormal3f(-up.x, -up.y, -up.z);
rlTexCoord2f(0.0f, 1.0f); rlVertex3f(v0.x, v0.y, v0.z);
rlTexCoord2f(0.0f, 0.0f); rlVertex3f(v3.x, v3.y, v3.z);
rlTexCoord2f(1.0f, 0.0f); rlVertex3f(v2.x, v2.y, v2.z);
rlTexCoord2f(1.0f, 1.0f); rlVertex3f(v1.x, v1.y, v1.z);
rlEnd();
rlSetTexture(0);
}
else
{
DrawCube(handPos, 1.4f, 1.4f, 1.4f, ORANGE);
}
}
}
}
}

void draw_all_inserters()
{
    Camera3D dummyCam{};
    dummyCam.position = { 0.0f, 0.0f, 0.0f };
    draw_all_inserters(dummyCam);
}
