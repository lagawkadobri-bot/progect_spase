#include "structurs.hpp"
#include "turrets.hpp"
#include "player.hpp"
#include "engine_core.hpp"
#include "settings.hpp"
#include <sstream>
#include <queue>



std::vector<power_const_data> power_types;

const power_const_data* power_node::get_info() const
{
    if (type_id < power_types.size()) return &power_types[type_id];
    return nullptr;
}

GridTarget inspected_power_target = { 0, { 0, 0, 0 } };
bool has_inspected_power = false;

void LoadPowerData()
{
    RegisterMiningPowerBlueprintHooks();
    UnloadPowerModels();
    power_types.clear();

    std::ifstream file = OpenModConfig("power.txt");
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
        int rad = 0;
        int sup_rad = 5;
        int link_rad = 10;
        int pwr_use = 0;
        std::string model_path = "none";

        if (!(iss >> item_id >> rad >> sup_rad >> link_rad >> pwr_use >> model_path))
        {
            continue;
        }

        int req_found = 0;
        iss >> req_found; // Опционально в конце строки power.txt (по умолчанию 0 = без фундамента)

        power_const_data info;
        info.target_id = item_id;
        info.radius = (rad >= 0) ? rad : 0;
        info.supply_radius = (sup_rad > 0) ? sup_rad : 1;
        info.link_radius = (link_rad > 0) ? link_rad : 1;
        info.power_usage = pwr_use;
        info.requires_foundation = (req_found != 0);

        if (model_path != "none" && !model_path.empty())
        {
            std::string resolvedModelPath = ResolveModAssetPath(model_path);
            if (std::filesystem::exists(resolvedModelPath))
            {
                if (cache.count(resolvedModelPath)) info.model = cache[resolvedModelPath];
                else
                {
                    Model* m = new Model(LoadModel(resolvedModelPath.c_str()));
                    cache[resolvedModelPath] = m;
                    info.model = m;
                }
            }
        }

        power_types.push_back(info);
    }
    file.close();
}

void UnloadPowerModels()
{
    std::vector<Model*> freed;
    for (size_t i = 0; i < power_types.size(); i++)
    {
        Model* m = power_types[i].model;
        if (m != nullptr)
        {
            if (std::find(freed.begin(), freed.end(), m) == freed.end())
            {
                UnloadModel(*m);
                delete m;
                freed.push_back(m);
            }
            power_types[i].model = nullptr;
        }
    }
}

bool can_place_power(unsigned item_id)
{
    if (item_id == 0) return false;
    for (size_t i = 0; i < power_types.size(); i++)
    {
        if (power_types[i].target_id == item_id) return true;
    }
    return false;
}

static bool is_box_in_supply_radius(GridPos poleCenter, const power_const_data& pInfo, GridPos targetAnchor, BlockSize targetSz)
{
    int r = pInfo.supply_radius;
    int sMinX = poleCenter.x - r, sMaxX = poleCenter.x + r;
    int sMinY = poleCenter.y - r, sMaxY = poleCenter.y + r;
    int sMinZ = poleCenter.z - r, sMaxZ = poleCenter.z + r;

    int tMinX = targetAnchor.x, tMaxX = targetAnchor.x + targetSz.x - 1;
    int tMinY = targetAnchor.y, tMaxY = targetAnchor.y + targetSz.y - 1;
    int tMinZ = targetAnchor.z, tMaxZ = targetAnchor.z + targetSz.z - 1;

    return (tMinX <= sMaxX && tMaxX >= sMinX &&
            tMinY <= sMaxY && tMaxY >= sMinY &&
            tMinZ <= sMaxZ && tMaxZ >= sMinZ);
}

static void broadcast_network_state(BuildGrid& g, uint32_t netId, bool state)
{
    for (auto& pair : g.power_poles)
    {
        if (pair.second.net_id == netId) pair.second.has_power = state;
    }
    for (auto& pair : g.blocks)
    {
        pair.second.set_power_state(netId, state);
    }
    for (auto& pair : g.conveyors)
    {
        if (pair.second.pool_idx < g.conv_pool.size() && g.conv_pool[pair.second.pool_idx].net_id == netId)
        {
            g.conv_pool[pair.second.pool_idx].has_power = state;
        }
    }
    for (auto& pair : g.inserters)
    {
        if (pair.second.net_id == netId) pair.second.has_power = state;
    }
    for (auto& pair : g.drills)
    {
        if (pair.second.net_id == netId) pair.second.has_power = state;
    }
    for (auto& pair : g.science_labs)
    {
        if (pair.second.net_id == netId) pair.second.has_power = state;
    }
}

void update_network_power_delta(BuildGrid& g, uint32_t net_id, int delta)
{
    if (net_id == 0 || net_id >= g.power_grids.size()) return;
    g.power_grids[net_id].net_power += delta;
}

void attach_building_to_power(BuildGrid& g, GridPos anchor, BlockSize sz, int power_usage, bool is_working, uint32_t& out_net_id, bool& out_has_power)
{
    out_net_id = 0;
    out_has_power = (power_usage >= 0);

    for (const auto& pair : g.power_poles)
    {
        const power_const_data* pInfo = pair.second.get_info();
        if (!pInfo || pair.second.net_id == 0) continue;

        if (is_box_in_supply_radius(pair.first, *pInfo, anchor, sz))
        {
            out_net_id = pair.second.net_id;
            if (out_net_id < g.power_grids.size())
            {
                if (is_working && power_usage != 0)
                {
                    g.power_grids[out_net_id].net_power += power_usage;
                }
                out_has_power = (power_usage >= 0) ? true : g.power_grids[out_net_id].powered;
            }
            return;
        }
    }
}

void rebuild_power_networks(BuildGrid& g)
{
    std::vector<PowerGrid> oldGrids = g.power_grids;
    std::unordered_map<GridPos, uint32_t, GridPosHash> oldPoleNet;
    for (const auto& pair : g.power_poles)
    {
        oldPoleNet[pair.first] = pair.second.net_id;
    }

    g.power_grids.clear();
    g.power_grids.push_back(PowerGrid{ 0, 0.0f, false });

    std::vector<GridPos> poleKeys;
    poleKeys.reserve(g.power_poles.size());
    for (auto& pair : g.power_poles)
    {
        pair.second.net_id = 0;
        poleKeys.push_back(pair.first);
    }

    for (size_t i = 0; i < poleKeys.size(); i++)
    {
        GridPos startPos = poleKeys[i];
        if (g.power_poles[startPos].net_id != 0) continue;

        uint32_t newNetId = (uint32_t)g.power_grids.size();
        PowerGrid grid;
        grid.net_power = 0;
        grid.reserve = 0.0f;
        grid.powered = false;

        std::vector<uint32_t> mergedOldNets;
        auto inheritFromPole = [&](GridPos pPos) {
            auto oldIt = oldPoleNet.find(pPos);
            if (oldIt != oldPoleNet.end() && oldIt->second > 0 && oldIt->second < oldGrids.size())
            {
                uint32_t oId = oldIt->second;
                if (std::find(mergedOldNets.begin(), mergedOldNets.end(), oId) == mergedOldNets.end())
                {
                    mergedOldNets.push_back(oId);
                    grid.reserve += oldGrids[oId].reserve;
                    if (grid.reserve > 1000.0f) grid.reserve = 1000.0f;
                    if (oldGrids[oId].powered) grid.powered = true;
                }
            }
        };

        inheritFromPole(startPos);
        g.power_grids.push_back(grid);

        std::queue<GridPos> q;
        q.push(startPos);
        g.power_poles[startPos].net_id = newNetId;

        while (!q.empty())
        {
            GridPos cur = q.front();
            q.pop();

            const power_const_data* curInfo = g.power_poles[cur].get_info();
            if (!curInfo) continue;

            g.power_grids[newNetId].net_power += curInfo->power_usage;

            for (size_t j = 0; j < poleKeys.size(); j++)
            {
                GridPos other = poleKeys[j];
                if (g.power_poles[other].net_id != 0) continue;

                const power_const_data* otherInfo = g.power_poles[other].get_info();
                if (!otherInfo) continue;

                int maxLink = std::max(curInfo->link_radius, otherInfo->link_radius);
                if (std::abs(cur.x - other.x) <= maxLink &&
                    std::abs(cur.y - other.y) <= maxLink &&
                    std::abs(cur.z - other.z) <= maxLink)
                {
                    inheritFromPole(other);
                    g.power_poles[other].net_id = newNetId;
                    q.push(other);
                }
            }
        }

        if (g.power_grids[newNetId].net_power > 0 || g.power_grids[newNetId].reserve >= 400.0f)
        {
            g.power_grids[newNetId].powered = true;
        }
        if (g.power_grids[newNetId].reserve <= 0.0f && g.power_grids[newNetId].net_power <= 0)
        {
            g.power_grids[newNetId].powered = false;
        }
    }

    for (auto& pair : g.power_poles)
    {
        uint32_t nid = pair.second.net_id;
        pair.second.has_power = (nid > 0 && nid < g.power_grids.size()) ? g.power_grids[nid].powered : false;
    }

    auto findNetForBox = [&](GridPos anchor, BlockSize sz) -> uint32_t {
        for (const auto& pair : g.power_poles)
        {
            const power_const_data* pInfo = pair.second.get_info();
            if (!pInfo || pair.second.net_id == 0) continue;
            if (is_box_in_supply_radius(pair.first, *pInfo, anchor, sz)) return pair.second.net_id;
        }
        return 0;
    };

    for (auto& pair : g.blocks)
    {
        const bloks_const_data* info = pair.second.get_info();
        BlockSize sz = info ? info->get_size() : BlockSize{ 1, 1, 1 };
        uint32_t nid = findNetForBox(pair.first, sz);
        bool pwr = (nid > 0 && nid < g.power_grids.size()) ? g.power_grids[nid].powered : false;
        pair.second.set_power_state(nid, pwr);
    }
    for (auto& pair : g.conveyors)
    {
        const conv_handle& h = pair.second;
        if (h.type_id >= conv_types.size() || h.pool_idx >= g.conv_pool.size()) continue;
        int pwrUse = conv_types[h.type_id].power_usage;
        uint32_t nid = findNetForBox(pair.first, { 1, 1, 1 });
        g.conv_pool[h.pool_idx].net_id = nid;
        if (nid > 0 && nid < g.power_grids.size())
        {
            g.power_grids[nid].net_power += pwrUse;
            g.conv_pool[h.pool_idx].has_power = (pwrUse >= 0) ? true : g.power_grids[nid].powered;
        }
        else g.conv_pool[h.pool_idx].has_power = (pwrUse >= 0);
    }
for (auto& pair : g.inserters)
{
inserter_node& ins = pair.second;
if (ins.type_id >= inserter_types.size()) continue;
int pwrUse = inserter_types[ins.type_id].power_usage;
uint32_t nid = findNetForBox(pair.first, { 1, 1, 1 });
ins.net_id = nid;
if (nid > 0 && nid < g.power_grids.size())
{
g.power_grids[nid].net_power += pwrUse;
ins.has_power = (pwrUse >= 0) ? true : g.power_grids[nid].powered;
}
else ins.has_power = (pwrUse >= 0);
}
for (auto& pair : g.drills)
{
drill_node& d = pair.second;
if (d.type_id >= drill_types.size()) continue;
const drill_const_data& info = drill_types[d.type_id];
uint32_t nid = findNetForBox(pair.first, info.get_size());
d.net_id = nid;
if (nid > 0 && nid < g.power_grids.size())
{
g.power_grids[nid].net_power += info.power_usage;
d.has_power = (info.power_usage >= 0) ? true : g.power_grids[nid].powered;
}
else d.has_power = (info.power_usage >= 0);
}
for (auto& pair : g.science_labs)
{
lab_node& lab = pair.second;
const lab_const_data* info = lab.get_info();
if (!info) continue;
BlockSize lSz = info->get_size();
if ((lab.rotation & 0x03) % 2 == 1) std::swap(lSz.x, lSz.z);
uint32_t nid = findNetForBox(pair.first, lSz);
lab.net_id = nid;
if (nid > 0 && nid < g.power_grids.size())
{
g.power_grids[nid].net_power += info->power_usage;
lab.has_power = (info->power_usage >= 0) ? true : g.power_grids[nid].powered;
}
else lab.has_power = (info->power_usage >= 0);
}
turret_manager.SyncPowerWithGrid(g.id);
}
void SimulateSinglePowerGridTick(BuildGrid& g, float dt)
{
    for (uint32_t id = 1; id < (uint32_t)g.power_grids.size(); id++)
    {
        PowerGrid& grid = g.power_grids[id];
        if (grid.net_power > 0)
        {
            if (grid.reserve < 1000.0f)
            {
                grid.reserve += (float)grid.net_power * dt;
                if (grid.reserve > 1000.0f) grid.reserve = 1000.0f;
            }
            if (!grid.powered)
            {
                grid.powered = true;
                broadcast_network_state(g, id, true);
            }
        }
        else if (grid.net_power == 0)
        {
            if (!grid.powered && grid.reserve >= 400.0f)
            {
                grid.powered = true;
                broadcast_network_state(g, id, true);
            }
        }
        else
        {
            if (grid.reserve > 0.0f)
            {
                grid.reserve += (float)grid.net_power * dt;
                if (grid.reserve <= 0.0f)
                {
                    grid.reserve = 0.0f;
                    if (grid.powered)
                    {
                        grid.powered = false;
                        broadcast_network_state(g, id, false);
                    }
                }
            }
            else if (grid.powered)
            {
                grid.powered = false;
                broadcast_network_state(g, id, false);
            }
        }
    }
}

void SimulateGridMiningPowerLab(BuildGrid& g, float dt, size_t workerId)
{
    SimulateSinglePowerGridTick(g, dt);
    SimulateSingleGridDrills(g, dt, workerId);
    SimulateSingleGridLabs(g, dt, workerId);
}

void FlushMiningPowerLabEvents()
{
    FlushDrillMiningEvents();
    FlushLabScienceEvents();
}

void tick_power_grids()
{
    float dt = GetFrameTime();
    for (auto& gPair : world_grids)
    {
        SimulateSinglePowerGridTick(gPair.second, dt);
    }
}
bool summon_power(slot& hand, Vector3 aimWorldPos)
{
if (hand.id == 0 || hand.predmet == 0) return false;
uint32_t snapGridId = 0;
GridPos anchor;
if (!find_snap_grid(aimWorldPos, 100.0f, snapGridId, anchor)) return false;
BuildGrid& g = world_grids[snapGridId];
for (unsigned i = 0; i < (unsigned)power_types.size(); i++)
{
if (power_types[i].target_id == (unsigned)hand.id)
{
int r = power_types[i].radius;
GridPos boxMin = { anchor.x - r, anchor.y - r, anchor.z - r };
BlockSize sz = { r * 2 + 1, r * 2 + 1, r * 2 + 1 };
if (!g.is_box_free(boxMin, sz)) return false;
if (power_types[i].requires_foundation && !g.has_box_support(boxMin, sz)) return false;
hand.predmet -= 1;
if (hand.predmet == 0) hand.id = 0;
power_node node;
node.type_id = i;
g.power_poles.emplace(anchor, node);
rebuild_power_networks(g);
ping_unconnected_conveyors(g);
PlayRandomBuildSound();
return true;
}
}
return false;
}
void dismantle_power(GridTarget target, inventori& inv, Vector3 dropPos)
{
    auto gIt = world_grids.find(target.grid_id);
    if (gIt == world_grids.end()) return;
    BuildGrid& g = gIt->second;

    auto it = g.power_poles.find(target.pos);
    if (it == g.power_poles.end()) return;

    const power_const_data* info = it->second.get_info();
    if (info && info->target_id > 0)
    {
        slot rem = inv.add_prefer_hotbar(slot(info->target_id, 1));
        if (rem.id != 0 && rem.predmet > 0) SpawnItemDrop(dropPos, rem);
    }

    if (has_inspected_power && inspected_power_target == target) has_inspected_power = false;
    g.power_poles.erase(it);
    rebuild_power_networks(g);
}
bool raycast_power(const Camera3D& cam, float maxDist, GridTarget& outTarget, float& outDist)
{
bool found = false;
float closest = maxDist;
for (const auto& gPair : world_grids)
{
const BuildGrid& g = gPair.second;
Ray localRay = MakeLocalRay(cam, g);
for (const auto& pair : g.power_poles)
{
const power_const_data* info = pair.second.get_info();
int r = info ? info->radius : 0;
float halfExtent = (r + 0.5f) * 10.0f;
Vector3 center = pair.first.toWorld();
BoundingBox box = {
{ center.x - halfExtent, center.y - halfExtent, center.z - halfExtent },
{ center.x + halfExtent, center.y + halfExtent, center.z + halfExtent }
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
void draw_power_preview(const power_const_data& info, Vector3 aimWorldPos)
{
uint32_t snapGridId = 0;
GridPos anchor;
if (!find_snap_grid(aimWorldPos, 100.0f, snapGridId, anchor))
{
float bodySize = (info.radius * 2 + 1) * 10.0f;
DrawCubeWires(aimWorldPos, bodySize, bodySize, bodySize, RED);
return;
}
const BuildGrid& g = world_grids[snapGridId];
int r = info.radius;
GridPos boxMin = { anchor.x - r, anchor.y - r, anchor.z - r };
BlockSize sz = { r * 2 + 1, r * 2 + 1, r * 2 + 1 };
bool canPlace = g.is_box_free(boxMin, sz) && (!info.requires_foundation || g.has_box_support(boxMin, sz));
Vector3 centerWorld = g.gridToWorld(anchor);
Vector3 axis; float angle;
QuaternionToAxisAngle(g.rotation, &axis, &angle);
float bodySize = (info.radius * 2 + 1) * 10.0f;
float supSize = (info.supply_radius * 2 + 1) * 10.0f;
rlPushMatrix();
rlTranslatef(centerWorld.x, centerWorld.y, centerWorld.z);
rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
DrawCubeWires({ 0, 0, 0 }, bodySize, bodySize, bodySize, canPlace ? GREEN : RED);
DrawCubeWires({ 0, 0, 0 }, supSize, supSize, supSize, Fade(YELLOW, 0.55f));
rlPopMatrix();
// Лучи коннекта только с ЛЭП этой же платформы g
for (const auto& otherPair : g.power_poles)
{
const power_const_data* otherInfo = otherPair.second.get_info();
if (!otherInfo) continue;
int maxLink = std::max(info.link_radius, otherInfo->link_radius);
if (std::abs(anchor.x - otherPair.first.x) <= maxLink &&
std::abs(anchor.y - otherPair.first.y) <= maxLink &&
std::abs(anchor.z - otherPair.first.z) <= maxLink)
{
Vector3 otherWorld = g.gridToWorld(otherPair.first);
DrawLine3D(centerWorld, otherWorld, SKYBLUE);
DrawSphere(otherWorld, 0.7f, BLUE);
}
}
}
void draw_power_hud_tooltip(const Camera3D& cam)
{
GridTarget target;
float dist = 0.0f;
if (!raycast_power(cam, 60.0f, target, dist)) return;
auto gIt = world_grids.find(target.grid_id);
if (gIt == world_grids.end()) return;
const BuildGrid& g = gIt->second;
auto it = g.power_poles.find(target.pos);
if (it == g.power_poles.end()) return;
const power_node& pole = it->second;
Vector3 centerWorld = g.gridToWorld(target.pos);
Vector3 camDir = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
if (Vector3DotProduct(camDir, Vector3Subtract(centerWorld, cam.position)) <= 0.0f) return;
Vector2 startPos = GetWorldToScreen(centerWorld, cam);
Vector2 kneePos = { startPos.x + 45.0f, startPos.y - 45.0f };
Vector2 endPos = { kneePos.x + 240.0f, kneePos.y };
int netBal = 0;
float resVal = 0.0f;
bool isPwr = false;
if (pole.net_id > 0 && pole.net_id < g.power_grids.size())
{
netBal = g.power_grids[pole.net_id].net_power;
resVal = g.power_grids[pole.net_id].reserve;
isPwr = g.power_grids[pole.net_id].powered;
}
Color lineCol = isPwr ? YELLOW : RED;
DrawCircleV(startPos, 4.0f, GOLD);
DrawLineEx(startPos, kneePos, 2.0f, lineCol);
DrawLineEx(kneePos, endPos, 2.0f, lineCol);
DrawTextRu(TextFormat("POWER GRID #%u | %s | [E] Radius [X] Del", pole.net_id, isPwr ? "ONLINE" : "BLACKOUT"), (int)kneePos.x + 6, (int)kneePos.y - 22, 15, WHITE);
DrawTextRu(TextFormat("Balance: %s%d | Reserve: %.0f/1000", (netBal > 0 ? "+" : ""), netBal, resVal), (int)kneePos.x + 6, (int)kneePos.y + 6, 14, LIGHTGRAY);
}
void draw_all_power_poles(const Camera3D* cam)
{
    for (const auto& gPair : world_grids)
    {
        const BuildGrid& g = gPair.second;
        Vector3 axis; float angle;
        QuaternionToAxisAngle(g.rotation, &axis, &angle);

        for (const auto& pair : g.power_poles)
        {
            const power_node& pole = pair.second;
            const power_const_data* info = pole.get_info();
            int r = info ? info->radius : 0;
            Vector3 centerPos = g.gridToWorld(pair.first);
            float worldSize = (r * 2 + 1) * 10.0f;
            float boundingRadius = worldSize * 0.8660254f; // 0.5 * sqrt(3) * worldSize

            // 1. Корпус опоры ЛЭП через GPU-батчер инстансинга
            if (info && info->model != nullptr && info->model->meshCount > 0)
            {
                if (cam == nullptr || IsSphereInFrustum(*cam, centerPos, boundingRadius))
                {
                    BoundingBox box = GetModelBoundingBox(*info->model);
                    Vector3 meshCenter = Vector3Lerp(box.min, box.max, 0.5f);
                    Vector3 meshSize = Vector3Subtract(box.max, box.min);
                    float scaleX = (meshSize.x > 0.001f) ? (worldSize / meshSize.x) : 1.0f;
                    float scaleY = (meshSize.y > 0.001f) ? (worldSize / meshSize.y) : 1.0f;
                    float scaleZ = (meshSize.z > 0.001f) ? (worldSize / meshSize.z) : 1.0f;

                    Matrix matOffset = MatrixTranslate(-meshCenter.x, -meshCenter.y, -meshCenter.z);
                    Matrix matScale = MatrixScale(scaleX, scaleY, scaleZ);
                    Matrix matRot = QuaternionToMatrix(g.rotation);
                    Matrix matPos = MatrixTranslate(centerPos.x, centerPos.y, centerPos.z);
                    Matrix transform = MatrixMultiply(MatrixMultiply(MatrixMultiply(matOffset, matScale), matRot), matPos);

                    g_instancedBatcher.SubmitPreCulled(info->model, transform);
                }
            }
            else if (cam == nullptr || IsSphereInFrustum(*cam, centerPos, boundingRadius))
            {
                rlPushMatrix();
                rlTranslatef(centerPos.x, centerPos.y, centerPos.z);
                rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
                DrawCube({ 0, 0, 0 }, worldSize * 0.45f, worldSize - 0.5f, worldSize * 0.45f, pole.has_power ? GOLD : DARKGRAY);
                DrawCubeWires({ 0, 0, 0 }, worldSize, worldSize, worldSize, pole.has_power ? YELLOW : RED);
                rlPopMatrix();
            }
if (has_inspected_power && inspected_power_target.grid_id == g.id && inspected_power_target.pos == pair.first && info)
{
float supSize = (info->supply_radius * 2 + 1) * 10.0f;
rlPushMatrix();
rlTranslatef(centerPos.x, centerPos.y, centerPos.z);
rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
DrawCube({ 0, 0, 0 }, supSize, supSize, supSize, Fade(SKYBLUE, 0.12f));
DrawCubeWires({ 0, 0, 0 }, supSize, supSize, supSize, SKYBLUE);
rlPopMatrix();
}
if (info)
{
for (const auto& otherPair : g.power_poles)
{
if (otherPair.second.net_id != pole.net_id || pole.net_id == 0) continue;
if (otherPair.first.x < pair.first.x ||
(otherPair.first.x == pair.first.x && otherPair.first.y < pair.first.y) ||
(otherPair.first.x == pair.first.x && otherPair.first.y == pair.first.y && otherPair.first.z <= pair.first.z))
{
continue;
}
const power_const_data* otherInfo = otherPair.second.get_info();
if (!otherInfo) continue;
int maxLink = std::max(info->link_radius, otherInfo->link_radius);
if (std::abs(pair.first.x - otherPair.first.x) <= maxLink &&
std::abs(pair.first.y - otherPair.first.y) <= maxLink &&
std::abs(pair.first.z - otherPair.first.z) <= maxLink)
{
DrawLine3D(centerPos, g.gridToWorld(otherPair.first), pole.has_power ? YELLOW : DARKGRAY);
}
}
}
}
}
}

void collect_power_for_blueprint(const BuildGrid& g, GridPos boxMin, GridPos boxMax, std::vector<BlueprintItemEntry>& outEntries)
{
    for (const auto& pair : g.power_poles)
    {
        const GridPos& center = pair.first;
        const power_node& pole = pair.second;
        const power_const_data* info = pole.get_info();
        if (!info) continue;

        int r = info->radius;
        GridPos pMin = { center.x - r, center.y - r, center.z - r };
        BlockSize sz = { r * 2 + 1, r * 2 + 1, r * 2 + 1 };

        bool overlaps = !(pMin.x + sz.x - 1 < boxMin.x || pMin.x > boxMax.x ||
                          pMin.y + sz.y - 1 < boxMin.y || pMin.y > boxMax.y ||
                          pMin.z + sz.z - 1 < boxMin.z || pMin.z > boxMax.z);
        if (!overlaps) continue;

        BlueprintItemEntry entry;
        entry.kind = BlueprintEntityKind::POWER_POLE;
        entry.rel_pos = pMin; // Минимальный угол AABB опоры (для r=0 совпадает с center)
        entry.size = sz;
        entry.type_id = pole.type_id;
        entry.item_id = info->target_id;
        entry.dir = 0;
        entry.roll = 0;
        entry.requires_foundation = info->requires_foundation;
        outEntries.push_back(entry);
    }
}

bool validate_power_blueprint(const BuildGrid& g, const BlueprintItemEntry& entry, GridPos pasteOrigin, uint8_t blueprintRotation, GridPos targetPos)
{
    (void)g; (void)pasteOrigin; (void)blueprintRotation; (void)targetPos;
    if (entry.type_id < power_types.size() && (entry.item_id == 0 || power_types[entry.type_id].target_id == entry.item_id))
    {
        return true;
    }
    for (size_t i = 0; i < power_types.size(); i++)
    {
        if (power_types[i].target_id == entry.item_id) return true;
    }
    return false;
}

void place_power_from_blueprint(BuildGrid& g, const BlueprintItemEntry& entry, GridPos pasteOrigin, uint8_t blueprintRotation, GridPos targetPos)
{
    (void)pasteOrigin; (void)blueprintRotation;
    int foundType = -1;
    if (entry.type_id < power_types.size() && (entry.item_id == 0 || power_types[entry.type_id].target_id == entry.item_id))
    {
        foundType = (int)entry.type_id;
    }
    else
    {
        for (int i = 0; i < (int)power_types.size(); i++)
        {
            if (power_types[i].target_id == entry.item_id)
            {
                foundType = i;
                break;
            }
        }
    }
    if (foundType < 0) return;

    int r = power_types[foundType].radius;
    GridPos centerPos = { targetPos.x + r, targetPos.y + r, targetPos.z + r };

    power_node node;
    node.type_id = (uint32_t)foundType;
    g.power_poles.emplace(centerPos, node);
    rebuild_power_networks(g);
    ping_unconnected_conveyors(g);
}

void RegisterMiningPowerBlueprintHooks()
{
    static bool hooksRegistered = false;
    if (hooksRegistered) return;
    hooksRegistered = true;

    BlueprintExternalHooks hooks;
    hooks.collect_fn = [](const BuildGrid& g, GridPos boxMin, GridPos boxMax, std::vector<BlueprintItemEntry>& outEntries) {
        collect_drills_for_blueprint(g, boxMin, boxMax, outEntries);
        collect_labs_for_blueprint(g, boxMin, boxMax, outEntries);
        collect_power_for_blueprint(g, boxMin, boxMax, outEntries);
    };
    hooks.validate_fn = [](const BuildGrid& g, const BlueprintItemEntry& entry, GridPos pasteOrigin, uint8_t blueprintRotation, GridPos targetPos) -> bool {
        if (entry.kind == BlueprintEntityKind::DRILL) return validate_drill_blueprint(g, entry, pasteOrigin, blueprintRotation, targetPos);
        if (entry.kind == BlueprintEntityKind::LAB) return validate_lab_blueprint(g, entry, pasteOrigin, blueprintRotation, targetPos);
        if (entry.kind == BlueprintEntityKind::POWER_POLE) return validate_power_blueprint(g, entry, pasteOrigin, blueprintRotation, targetPos);
        return true;
    };
    hooks.place_fn = [](BuildGrid& g, const BlueprintItemEntry& entry, GridPos pasteOrigin, uint8_t blueprintRotation, GridPos targetPos) {
        if (entry.kind == BlueprintEntityKind::DRILL) place_drill_from_blueprint(g, entry, pasteOrigin, blueprintRotation, targetPos);
        else if (entry.kind == BlueprintEntityKind::LAB) place_lab_from_blueprint(g, entry, pasteOrigin, blueprintRotation, targetPos);
        else if (entry.kind == BlueprintEntityKind::POWER_POLE) place_power_from_blueprint(g, entry, pasteOrigin, blueprintRotation, targetPos);
    };
    RegisterBlueprintExternalHooks(hooks);
}

void RegisterPowerMiningScienceBlueprintHooks()
{
    RegisterMiningPowerBlueprintHooks();
}
