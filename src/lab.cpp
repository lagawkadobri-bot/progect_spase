#include "structurs.hpp"
#include "player.hpp"
#include "engine_core.hpp"
#include "settings.hpp"
#include <sstream>

std::vector<ScienceRule> science_rules;
std::vector<lab_const_data> lab_types;
std::vector<Texture2D> lab_textures;
std::unordered_map<unsigned, unsigned> science_points;

GridTarget opened_lab_target = { 0, { 0, 0, 0 } };
bool has_opened_lab = false;

const lab_const_data* lab_node::get_info() const
{
    if (type_id < lab_types.size()) return &lab_types[type_id];
    return nullptr;
}

void LoadLabTextures()
{
    for (size_t i = 1; i < lab_textures.size(); i++)
    {
        if (lab_textures[i].id != 0) UnloadTexture(lab_textures[i]);
    }
    lab_textures.clear();
    lab_textures.push_back({ 0 });

    auto loadFromFolder = [&](const std::filesystem::path& dirPath) {
        std::error_code ec;
        if (!std::filesystem::exists(dirPath, ec) || !std::filesystem::is_directory(dirPath, ec)) return;

        for (const auto& entry : std::filesystem::directory_iterator(dirPath, ec))
        {
            if (entry.is_regular_file(ec))
            {
                std::string stem = entry.path().stem().u8string();
                try
                {
                    int id = std::stoi(stem);
                    if (id > 0)
                    {
                        Texture2D newTex = LoadTextureUtf8Safe(entry.path().u8string());
                        if (newTex.id != 0)
                        {
                            if ((size_t)id >= lab_textures.size())
                            {
                                lab_textures.resize(id + 1, { 0 });
                            }
                            if (lab_textures[id].id != 0)
                            {
                                UnloadTexture(lab_textures[id]);
                            }
                            lab_textures[id] = newTex;
                        }
                    }
                }
                catch (...) {}
            }
        }
    };

    std::filesystem::path baseFolder = "assets/lab";
    loadFromFolder(baseFolder);

    if (!active_mod_dir.empty())
    {
        std::filesystem::path modFolder = active_mod_dir / "assets/lab";
        std::error_code ec;
        bool sameDir = std::filesystem::exists(baseFolder, ec) &&
                       std::filesystem::exists(modFolder, ec) &&
                       std::filesystem::equivalent(baseFolder, modFolder, ec);
        if (!sameDir)
        {
            loadFromFolder(modFolder);
        }
    }
}

void LoadScienceData()
{
    science_rules.clear();
    std::ifstream file = OpenModConfig("science.txt");
    if (!file.is_open()) return;

    std::string line;
    while (std::getline(file, line))
    {
        size_t first = line.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) continue;
        if (line[first] == '#' || line.compare(first, 2, "//") == 0) continue;

        std::istringstream iss(line);
        ScienceRule rule;
        if (!(iss >> rule.in_item_id >> rule.in_count >> rule.out_sci_id >> rule.out_sci_count))
        {
            continue;
        }

        float tSec = 1.0f;
        if (iss >> tSec && tSec >= 0.1f)
        {
            rule.time_sec = tSec;
        }
        else
        {
            rule.time_sec = 1.0f;
        }

        if (rule.in_count == 0) rule.in_count = 1;
        if (rule.out_sci_count == 0) rule.out_sci_count = 1;
        rule.unlocked = false;

        science_rules.push_back(rule);
    }
    file.close();
}

namespace
{
    struct LabModelNormCache
    {
        Matrix offsetScale = MatrixIdentity();
        bool valid = false;
    };

    std::vector<LabModelNormCache> lab_model_norm_cache;
}

void LoadLabsData()
{
    RegisterMiningPowerBlueprintHooks();
    UnloadLabsModels();
    lab_types.clear();
    lab_model_norm_cache.clear();

    std::ifstream file = OpenModConfig("labs.txt");
    if (!file.is_open()) return;

    std::unordered_map<std::string, Model*> cache;
    std::string line;

    while (std::getline(file, line))
    {
        size_t first = line.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) continue;
        if (line[first] == '#' || line.compare(first, 2, "//") == 0) continue;

        std::istringstream iss(line);
        unsigned item_id = 0;
        unsigned spd = 4;
        int sx = 1, sy = 1, sz = 1;
        int auto_out = 0;
        int allow_ins = 1;
        int pwr_use = 0;
        std::string model_path = "none";

        if (!(iss >> item_id >> spd >> sx >> sy >> sz >> auto_out >> allow_ins >> pwr_use >> model_path))
        {
            continue;
        }

        lab_const_data info;
        info.id_predmet = item_id;
        info.speed = (uint8_t)(spd > 0 ? spd : 4);
        info.big = bloks_const_data::pack_size(sx, sy, sz);
        info.auto_output = (auto_out != 0);
        info.allow_inserter = (allow_ins != 0);
        info.power_usage = pwr_use;

        LabModelNormCache normEntry;
        std::string resolvedModelPath = (model_path != "none" && !model_path.empty()) ? ResolveModAssetPath(model_path) : "";
        if (!resolvedModelPath.empty() && FileExistsUtf8(resolvedModelPath))
        {
            if (cache.count(resolvedModelPath))
            {
                info.model = cache[resolvedModelPath];
            }
            else
            {
                Model* m = new Model(LoadModel(resolvedModelPath.c_str()));
                cache[resolvedModelPath] = m;
                info.model = m;
            }

            if (info.model != nullptr && info.model->meshCount > 0)
            {
                BlockSize baseSz = info.get_size();
                BoundingBox box = GetModelBoundingBox(*info.model);
                Vector3 meshCenter = Vector3Lerp(box.min, box.max, 0.5f);
                Vector3 meshSize = Vector3Subtract(box.max, box.min);
                float scaleX = (meshSize.x > 0.001f) ? ((baseSz.x * 10.0f) / meshSize.x) : 1.0f;
                float scaleY = (meshSize.y > 0.001f) ? ((baseSz.y * 10.0f) / meshSize.y) : 1.0f;
                float scaleZ = (meshSize.z > 0.001f) ? ((baseSz.z * 10.0f) / meshSize.z) : 1.0f;

                Matrix matOffset = MatrixTranslate(-meshCenter.x, -meshCenter.y, -meshCenter.z);
                Matrix matScale = MatrixScale(scaleX, scaleY, scaleZ);
                normEntry.offsetScale = MatrixMultiply(matOffset, matScale);
                normEntry.valid = true;
            }
        }

        lab_types.push_back(info);
        lab_model_norm_cache.push_back(normEntry);
    }
    file.close();
}

void UnloadLabsModels()
{
    std::vector<Model*> freed;
    for (size_t i = 0; i < lab_types.size(); i++)
    {
        Model* m = lab_types[i].model;
        if (m != nullptr)
        {
            if (std::find(freed.begin(), freed.end(), m) == freed.end())
            {
                UnloadModel(*m);
                delete m;
                freed.push_back(m);
            }
            lab_types[i].model = nullptr;
        }
    }
}

bool can_place_lab(unsigned item_id)
{
    if (item_id == 0) return false;
    for (size_t i = 0; i < lab_types.size(); i++)
    {
        if (lab_types[i].id_predmet == item_id) return true;
    }
    return false;
}

bool summon_lab(slot& hand, Vector3 aimWorldPos, uint8_t rotation)
{
    (void)rotation;
    uint8_t rot = build_block_rot & 0x03;

    if (hand.id == 0 || hand.predmet == 0) return false;

    uint32_t snapGridId = 0;
    GridPos anchor;
    if (!find_snap_grid(aimWorldPos, 100.0f, snapGridId, anchor)) return false;

    BuildGrid& g = world_grids[snapGridId];

    for (unsigned i = 0; i < (unsigned)lab_types.size(); i++)
    {
        if (lab_types[i].id_predmet == (unsigned)hand.id)
        {
            BlockSize sz = lab_types[i].get_size();
            if ((rot % 2) == 1) std::swap(sz.x, sz.z);
            if (!g.is_box_free(anchor, sz) || !g.has_box_support(anchor, sz)) return false;

            hand.predmet -= 1;
            if (hand.predmet == 0) hand.id = 0;

            lab_node node;
            node.type_id = i;
            node.rotation = rot;
            attach_building_to_power(g, anchor, sz, lab_types[i].power_usage, true, node.net_id, node.has_power);
            g.science_labs.emplace(anchor, node);
            ping_unconnected_conveyors(g);
            PlayRandomBuildSound();
            return true;
        }
    }
    return false;
}

bool insert_item_to_lab(BuildGrid& g, GridPos targetPos, unsigned itemId, unsigned count)
{
    if (itemId == 0 || count == 0) return false;

    for (auto& pair : g.science_labs)
    {
        const lab_const_data* info = pair.second.get_info();
        BlockSize sz = info ? info->get_size() : BlockSize{ 1, 1, 1 };
        if ((pair.second.rotation & 0x03) % 2 == 1) std::swap(sz.x, sz.z);

        if (targetPos.x >= pair.first.x && targetPos.x < pair.first.x + sz.x &&
            targetPos.y >= pair.first.y && targetPos.y < pair.first.y + sz.y &&
            targetPos.z >= pair.first.z && targetPos.z < pair.first.z + sz.z)
        {
            lab_node& lab = pair.second;
            if (lab.in_slot.id == 0 || lab.in_slot.predmet == 0)
            {
                lab.in_slot.id = itemId;
                lab.in_slot.predmet = (uint8_t)(count > 100 ? 100 : count);
                return true;
            }
            if ((unsigned)lab.in_slot.id == itemId && (unsigned)lab.in_slot.predmet + count <= 100)
            {
                lab.in_slot.predmet += (uint8_t)count;
                return true;
            }
            return false;
        }
    }
    return false;
}

static const ScienceRule* find_unlocked_science_rule(unsigned itemId)
{
    if (itemId == 0) return nullptr;
    for (size_t i = 0; i < science_rules.size(); i++)
    {
        if (science_rules[i].unlocked && science_rules[i].in_item_id == itemId)
        {
            return &science_rules[i];
        }
    }
    return nullptr;
}

namespace
{
    struct LabScienceEvent
    {
        unsigned sci_id = 0;
        unsigned sci_amount = 0;
    };

    ThreadScratchPool<LabScienceEvent> g_labScienceEvents;
}

void SimulateSingleGridLabs(BuildGrid& g, float dt, size_t workerId)
{
    if (g.science_labs.empty()) return;

    size_t slotId = (workerId == SIZE_MAX) ? 0 : workerId;
    auto& evBuf = g_labScienceEvents.Get(slotId);

    for (auto& pair : g.science_labs)
    {
        lab_node& lab = pair.second;
        const lab_const_data* info = lab.get_info();
        if (!info) continue;

        if (info->power_usage < 0 && !lab.has_power) continue;

        if (lab.in_slot.id == 0 || lab.in_slot.predmet == 0)
        {
            lab.in_slot = { 0, 0 };
            lab.is_researching = false;
            lab.timer = 0.0f;
            continue;
        }

        const ScienceRule* rule = find_unlocked_science_rule((unsigned)lab.in_slot.id);
        if (rule == nullptr)
        {
            lab.is_researching = false;
            lab.timer = 0.0f;
            continue;
        }

        if (!active_tech_needs_science(rule->out_sci_id) || (unsigned)lab.in_slot.predmet < rule->in_count)
        {
            lab.is_researching = false;
            lab.timer = 0.0f;
            continue;
        }

        if (!lab.is_researching)
        {
            lab.is_researching = true;
            lab.timer = rule->time_sec;
        }

        float speedMult = (info->speed > 0) ? ((float)info->speed / 4.0f) : 1.0f;
        lab.timer -= dt * speedMult;

        if (lab.timer <= 0.0f)
        {
            lab.in_slot.predmet -= (uint8_t)rule->in_count;
            if (lab.in_slot.predmet == 0) lab.in_slot.id = 0;

            evBuf.push_back({ rule->out_sci_id, rule->out_sci_count });

            lab.is_researching = false;
            lab.timer = 0.0f;
        }
    }
}

void FlushLabScienceEvents()
{
    g_labScienceEvents.ForEachCollected([](const LabScienceEvent& ev) {
        add_science_to_active_tech(ev.sci_id, ev.sci_amount);
    });
    g_labScienceEvents.ClearAllKeepCapacity();
}

void tick_all_labs()
{
    float dt = GetFrameTime();
    for (auto& gPair : world_grids)
    {
        SimulateSingleGridLabs(gPair.second, dt, SIZE_MAX);
    }
    FlushLabScienceEvents();
}

bool raycast_lab(const Camera3D& cam, float maxDist, GridTarget& outTarget, float& outDist)
{
    bool found = false;
    float closest = maxDist;

    for (const auto& gPair : world_grids)
    {
        const BuildGrid& g = gPair.second;
        Ray localRay = MakeLocalRay(cam, g);

        for (const auto& pair : g.science_labs)
        {
            const lab_const_data* info = pair.second.get_info();
            BlockSize sz = info ? info->get_size() : BlockSize{ 1, 1, 1 };
            if ((pair.second.rotation & 0x03) % 2 == 1) std::swap(sz.x, sz.z);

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
void dismantle_lab(GridTarget target, inventori& inv, Vector3 dropPos)
{
    auto gIt = world_grids.find(target.grid_id);
    if (gIt == world_grids.end()) return;
    BuildGrid& g = gIt->second;

    auto it = g.science_labs.find(target.pos);
    if (it == g.science_labs.end()) return;
    lab_node& lab = it->second;

    const lab_const_data* info = lab.get_info();
    BlockSize sz = info ? info->get_size() : BlockSize{ 1, 1, 1 };
    if ((lab.rotation & 0x03) % 2 == 1) std::swap(sz.x, sz.z);

    if (info)
    {
        // 1. Возврат самой лаборатории в хотбар (или рюкзак / дроп)
        if (info->id_predmet > 0)
        {
            slot rem = inv.add_prefer_hotbar(slot(info->id_predmet, 1));
            if (rem.id != 0 && rem.predmet > 0) SpawnItemDrop(dropPos, rem);
        }

        // 2. Возврат колб из входного буфера в общий инвентарь
        if (lab.in_slot.id != 0 && lab.in_slot.predmet > 0)
        {
            slot rem = inv.add(lab.in_slot);
            if (rem.id != 0 && rem.predmet > 0) SpawnItemDrop(dropPos, rem);
        }

        // 3. Отключение от энергосети
        if (lab.net_id != 0 && info->power_usage != 0)
        {
            update_network_power_delta(g, lab.net_id, -info->power_usage);
        }
    }

    // 4. Закрытие GUI, удаление и сброс стыковки соседних конвейеров
    if (has_opened_lab && opened_lab_target == target) has_opened_lab = false;
    g.science_labs.erase(it);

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
void draw_lab_preview(const lab_const_data& info, Vector3 aimWorldPos, uint8_t rotation)
{
(void)rotation;
uint8_t rot = build_block_rot & 0x03;
BlockSize sz = info.get_size();
if ((rot % 2) == 1) std::swap(sz.x, sz.z);
uint32_t snapGridId = 0;

GridPos previewGrid;
if (!find_snap_grid(aimWorldPos, 100.0f, snapGridId, previewGrid))
{
DrawCubeWires(aimWorldPos, sz.x * 10.0f, sz.y * 10.0f, sz.z * 10.0f, RED);
return;
}
const BuildGrid& g = world_grids[snapGridId];
bool ok = g.is_box_free(previewGrid, sz) && g.has_box_support(previewGrid, sz);
Vector3 localCenter = {
(previewGrid.x + (sz.x - 1) * 0.5f) * 10.0f,
(previewGrid.y + (sz.y - 1) * 0.5f) * 10.0f,
(previewGrid.z + (sz.z - 1) * 0.5f) * 10.0f
};
Vector3 worldCenter = Vector3Add(g.origin, Vector3RotateByQuaternion(localCenter, g.rotation));
Vector3 axis; float angle;
QuaternionToAxisAngle(g.rotation, &axis, &angle);
rlPushMatrix();
rlTranslatef(worldCenter.x, worldCenter.y, worldCenter.z);
rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
DrawCubeWires({ 0, 0, 0 }, sz.x * 10.0f, sz.y * 10.0f, sz.z * 10.0f, ok ? GREEN : RED);
rlPopMatrix();
}
void draw_lab_hud_tooltip(const Camera3D& cam)
{
GridTarget target;
float dist = 0.0f;
if (!raycast_lab(cam, 60.0f, target, dist)) return;
auto gIt = world_grids.find(target.grid_id);
if (gIt == world_grids.end()) return;
const BuildGrid& g = gIt->second;
auto it = g.science_labs.find(target.pos);
if (it == g.science_labs.end()) return;
const lab_node& lab = it->second;
const lab_const_data* info = lab.get_info();
BlockSize sz = info ? info->get_size() : BlockSize{ 1, 1, 1 };
if ((lab.rotation & 0x03) % 2 == 1) std::swap(sz.x, sz.z);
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
Vector2 endPos = { kneePos.x + 220.0f, kneePos.y };
bool isBlocked = (lab.in_slot.id != 0 && find_unlocked_science_rule((unsigned)lab.in_slot.id) == nullptr);
Color lineCol = lab.is_researching ? PURPLE : (isBlocked ? RED : SKYBLUE);
const char* statusStr = lab.is_researching ? "RESEARCHING" : (isBlocked ? "JAMMED" : (research_queue.empty() ? "NO TECH" : "IDLE"));
DrawCircleV(startPos, 4.0f, GOLD);
DrawLineEx(startPos, kneePos, 2.0f, lineCol);
DrawLineEx(kneePos, endPos, 2.0f, lineCol);
DrawTextRu(TextFormat("SCIENCE LAB | %s | [E] Open [X] Del", statusStr), (int)kneePos.x + 6, (int)kneePos.y - 22, 14, WHITE);
if (lab.is_researching)
{
DrawTextRu(TextFormat("In: #%u(x%u) | Left: %.1fs", (unsigned)lab.in_slot.id, (unsigned)lab.in_slot.predmet, lab.timer), (int)kneePos.x + 6, (int)kneePos.y + 6, 13, LIGHTGRAY);
}
else
{
DrawTextRu(TextFormat("In: #%u(x%u)", (unsigned)lab.in_slot.id, (unsigned)lab.in_slot.predmet), (int)kneePos.x + 6, (int)kneePos.y + 6, 13, LIGHTGRAY);
}
}
void draw_lab_gui(inventori& inv, Vector3 dropPos)
{
if (!has_opened_lab) return;
auto gIt = world_grids.find(opened_lab_target.grid_id);
if (gIt == world_grids.end()) { has_opened_lab = false; return; }
BuildGrid& g = gIt->second;
auto it = g.science_labs.find(opened_lab_target.pos);
if (it == g.science_labs.end()) { has_opened_lab = false; return; }
lab_node& lab = it->second;
const lab_const_data* info = lab.get_info();
if (!info) return;
const int slotSize = 64;
int invGridW = 8 * (60 + 10);
int invCenterStartX = (GetScreenWidth() - invGridW) / 2;
int panelW = 300;
int panelH = 210;
int panelX = invCenterStartX + invGridW + 25;
int panelY = GetScreenHeight() / 3;
DrawUiPanelBg(ui_textures.panel_lab, { (float)panelX, (float)panelY, (float)panelW, (float)panelH }, WHITE, Fade(BLACK, 0.88f), PURPLE);
DrawTextRu("SCIENCE LAB", panelX + 14, panelY + 12, 16, GOLD);
Vector2 mouse = GetMousePosition();
bool isShiftHeld = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
int slotX = panelX + (panelW - slotSize) / 2;
int inY = panelY + 50;
const ScienceRule* rule = find_unlocked_science_rule((unsigned)lab.in_slot.id);
float progress = 0.0f;
if (lab.is_researching && rule && rule->time_sec > 0.0f)
{
progress = 1.0f - (lab.timer / rule->time_sec);
progress = Clamp(progress, 0.0f, 1.0f);
}
int barX = panelX + 30;
int barY = panelY + 135;
int barW = panelW - 60;
DrawRectangle(barX, barY, barW, 16, DARKGRAY);
DrawRectangle(barX, barY, (int)(barW * progress), 16, PURPLE);
DrawRectangleLines(barX, barY, barW, 16, WHITE);
if (lab.in_slot.id != 0 && rule == nullptr)
{
DrawTextRu("INVALID ITEM - REMOVE TO UNJAM", panelX + 28, panelY + 162, 13, RED);
}
else if (research_queue.empty())
{
DrawTextRu("NO ACTIVE RESEARCH IN QUEUE [K]", panelX + 26, panelY + 162, 13, ORANGE);
}
else if (rule != nullptr)
{
bool needed = active_tech_needs_science(rule->out_sci_id);
DrawTextRu(needed ? TextFormat("Researching Sci #%u (%.1fs)", rule->out_sci_id, rule->time_sec)
: "Current tech doesn't need this sci",
panelX + 28, panelY + 162, 13, needed ? SKYBLUE : GRAY);
}
Rectangle inRect = { (float)slotX, (float)inY, (float)slotSize, (float)slotSize };
bool hoverIn = CheckCollisionPointRec(mouse, inRect);
DrawUiPanelBg(ui_textures.slot_machine, inRect, hoverIn ? GOLD : WHITE, Fade(DARKGRAY, hoverIn ? 0.7f : 0.45f), hoverIn ? GOLD : SKYBLUE);
if (lab.in_slot.id != 0 && lab.in_slot.predmet > 0)
{
unsigned id = (unsigned)lab.in_slot.id;
if (id < item_textures.size() && item_textures[id].id != 0)
{
Texture2D tex = item_textures[id];
DrawTexturePro(tex, { 0, 0, (float)tex.width, (float)tex.height }, { (float)slotX + 4, (float)inY + 4, (float)slotSize - 8, (float)slotSize - 8 }, { 0, 0 }, 0.0f, WHITE);
}
else DrawTextRu(TextFormat("#%u", id), slotX + 12, inY + 20, 18, WHITE);
DrawTextRu(TextFormat("x%u", (unsigned)lab.in_slot.predmet), slotX + 5, inY + slotSize - 18, 15, WHITE);
}
if (hoverIn)
{
if (inv.is_dragging && IsMouseButtonReleased(MOUSE_BUTTON_LEFT) && inv.dragged_item.id != 0)
{
if (lab.in_slot.id == 0 || lab.in_slot.predmet == 0)
{
lab.in_slot = inv.dragged_item;
inv.dragged_item = { 0, 0 };
inv.is_dragging = false;
inv.drag_source_index = -1;
}
else if (lab.in_slot.id == inv.dragged_item.id && lab.in_slot.predmet < 100)
{
unsigned space = 100 - lab.in_slot.predmet;
unsigned move = ((unsigned)inv.dragged_item.predmet < space) ? (unsigned)inv.dragged_item.predmet : space;
lab.in_slot.predmet += (uint8_t)move;
inv.dragged_item.predmet -= (uint8_t)move;
if (inv.dragged_item.predmet == 0)
{
inv.dragged_item = { 0, 0 };
inv.is_dragging = false;
inv.drag_source_index = -1;
}
}
}
else if (!inv.is_dragging && lab.in_slot.predmet > 0 && (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || (isShiftHeld && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))))
{
slot rem = inv.add(lab.in_slot);
lab.in_slot = rem;
if (lab.in_slot.predmet == 0) lab.in_slot.id = 0;
}
}
}
void draw_all_labs(const Camera3D* cam)
{
    for (const auto& gPair : world_grids)
    {
        const BuildGrid& g = gPair.second;
        Vector3 axis; float angle;
        QuaternionToAxisAngle(g.rotation, &axis, &angle);

        for (const auto& pair : g.science_labs)
        {
            const lab_node& lab = pair.second;
            const lab_const_data* info = lab.get_info();
            uint8_t rot = lab.rotation & 0x03;
            BlockSize baseSz = info ? info->get_size() : BlockSize{ 1, 1, 1 };
            BlockSize sz = ((rot % 2) == 1) ? BlockSize{ baseSz.z, baseSz.y, baseSz.x } : baseSz;

            Vector3 localCenter = {
                (pair.first.x + (sz.x - 1) * 0.5f) * 10.0f,
                (pair.first.y + (sz.y - 1) * 0.5f) * 10.0f,
                (pair.first.z + (sz.z - 1) * 0.5f) * 10.0f
            };
            Vector3 worldCenter = Vector3Add(g.origin, Vector3RotateByQuaternion(localCenter, g.rotation));
            float worldW = sz.x * 10.0f;
            float worldH = sz.y * 10.0f;
            float worldD = sz.z * 10.0f;
            float boundingRadius = std::sqrt(worldW * worldW + worldH * worldH + worldD * worldD) * 0.5f;

            if (info && info->model != nullptr && info->model->meshCount > 0)
            {
                if (cam != nullptr && !IsSphereInFrustum(*cam, worldCenter, boundingRadius)) continue;

                Matrix matOffsetScale = MatrixIdentity();
                if (lab_model_norm_cache.size() > lab.type_id && lab_model_norm_cache[lab.type_id].valid)
                {
                    matOffsetScale = lab_model_norm_cache[lab.type_id].offsetScale;
                }
                else
                {
                    BoundingBox box = GetModelBoundingBox(*info->model);
                    Vector3 meshCenter = Vector3Lerp(box.min, box.max, 0.5f);
                    Vector3 meshSize = Vector3Subtract(box.max, box.min);
                    float scaleX = (meshSize.x > 0.001f) ? ((baseSz.x * 10.0f) / meshSize.x) : 1.0f;
                    float scaleY = (meshSize.y > 0.001f) ? ((baseSz.y * 10.0f) / meshSize.y) : 1.0f;
                    float scaleZ = (meshSize.z > 0.001f) ? ((baseSz.z * 10.0f) / meshSize.z) : 1.0f;
                    matOffsetScale = MatrixMultiply(MatrixTranslate(-meshCenter.x, -meshCenter.y, -meshCenter.z),
                                                    MatrixScale(scaleX, scaleY, scaleZ));
                }

                Quaternion qLocalRot = QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, -(float)rot * 90.0f * DEG2RAD);
                Quaternion qFinalRot = QuaternionMultiply(g.rotation, qLocalRot);

                Matrix matRot = QuaternionToMatrix(qFinalRot);
                Matrix matPos = MatrixTranslate(worldCenter.x, worldCenter.y, worldCenter.z);
                Matrix transform = MatrixMultiply(MatrixMultiply(matOffsetScale, matRot), matPos);

                g_instancedBatcher.SubmitPreCulled(info->model, transform);
            }
            else if (cam == nullptr || IsSphereInFrustum(*cam, worldCenter, boundingRadius))
            {
                rlPushMatrix();
                rlTranslatef(worldCenter.x, worldCenter.y, worldCenter.z);
                rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
                DrawCube({ 0, 0, 0 }, worldW - 0.5f, worldH - 0.5f, worldD - 0.5f, lab.is_researching ? PURPLE : DARKBLUE);
                DrawCubeWires({ 0, 0, 0 }, worldW, worldH, worldD, SKYBLUE);
                rlPopMatrix();
            }
        }
    }
}

void collect_labs_for_blueprint(const BuildGrid& g, GridPos boxMin, GridPos boxMax, std::vector<BlueprintItemEntry>& outEntries)
{
    for (const auto& pair : g.science_labs)
    {
        const GridPos& anchor = pair.first;
        const lab_node& lab = pair.second;
        const lab_const_data* info = lab.get_info();
        if (!info) continue;

        uint8_t rot = lab.rotation & 0x03;
        BlockSize sz = info->get_size();
        if ((rot % 2) == 1) std::swap(sz.x, sz.z);

        bool overlaps = !(anchor.x + sz.x - 1 < boxMin.x || anchor.x > boxMax.x ||
                          anchor.y + sz.y - 1 < boxMin.y || anchor.y > boxMax.y ||
                          anchor.z + sz.z - 1 < boxMin.z || anchor.z > boxMax.z);
        if (!overlaps) continue;

        BlueprintItemEntry entry;
        entry.kind = BlueprintEntityKind::LAB;
        entry.rel_pos = anchor; // Сырая координата сетки; ядро чертежей само вычтет minCell и повернёт anchor с учётом size
        entry.size = sz;
        entry.type_id = lab.type_id;
        entry.item_id = info->id_predmet;
        entry.dir = rot;
        entry.roll = 0;
        entry.requires_foundation = true;
        outEntries.push_back(entry);
    }
}

bool validate_lab_blueprint(const BuildGrid& g, const BlueprintItemEntry& entry, GridPos pasteOrigin, uint8_t blueprintRotation, GridPos targetPos)
{
    (void)g; (void)pasteOrigin; (void)blueprintRotation; (void)targetPos;
    if (entry.type_id < lab_types.size() && (entry.item_id == 0 || lab_types[entry.type_id].id_predmet == entry.item_id))
    {
        return true;
    }
    for (size_t i = 0; i < lab_types.size(); i++)
    {
        if (lab_types[i].id_predmet == entry.item_id) return true;
    }
    return false;
}

void place_lab_from_blueprint(BuildGrid& g, const BlueprintItemEntry& entry, GridPos pasteOrigin, uint8_t blueprintRotation, GridPos targetPos)
{
    (void)pasteOrigin;
    int foundType = -1;
    if (entry.type_id < lab_types.size() && (entry.item_id == 0 || lab_types[entry.type_id].id_predmet == entry.item_id))
    {
        foundType = (int)entry.type_id;
    }
    else
    {
        for (int i = 0; i < (int)lab_types.size(); i++)
        {
            if (lab_types[i].id_predmet == entry.item_id)
            {
                foundType = i;
                break;
            }
        }
    }
    if (foundType < 0) return;

    uint8_t rot = (entry.dir + blueprintRotation) & 0x03;
    BlockSize sz = lab_types[foundType].get_size();
    if ((rot % 2) == 1) std::swap(sz.x, sz.z);

    lab_node node;
    node.type_id = (uint32_t)foundType;
    node.rotation = rot;
    attach_building_to_power(g, targetPos, sz, lab_types[foundType].power_usage, true, node.net_id, node.has_power);

    g.science_labs.emplace(targetPos, node);
    ping_unconnected_conveyors(g);
}
