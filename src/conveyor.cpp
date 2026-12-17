#include "structurs.hpp"
#include "turrets.hpp"
#include "player.hpp"
#include "engine_core.hpp"
#include "settings.hpp"
#include "rlgl.h"
#include <unordered_set>
#include <sstream>

std::vector<conv_const_data> conv_types;
uint8_t build_conv_dir = 0;
uint8_t build_conv_roll = 0;

static std::unordered_set<unsigned> fluid_items;

void LoadFluidsData()
{
    fluid_items.clear();
    std::ifstream file = OpenModConfig("fluids.txt");
    if (!file.is_open()) return;

    std::string line;
    while (std::getline(file, line))
    {
        if (line.empty() || line.front() == '#' || line.rfind("//", 0) == 0) continue;
        std::istringstream iss(line);
        unsigned id = 0;
        if (iss >> id && id > 0) fluid_items.insert(id);
    }
    file.close();
}

void RegisterFluidItem(unsigned item_id)
{
    if (item_id > 0) fluid_items.insert(item_id);
}

bool is_fluid_item(unsigned item_id)
{
    if (item_id == 0) return false;
    return fluid_items.count(item_id) > 0;
}

static bool can_conveyor_carry(const conv_const_data& info, unsigned item_id)
{
    if (item_id == 0) return false;
    bool isFluid = is_fluid_item(item_id);
    if (info.fluid_mode == FLUID_EXCLUDE) return !isFluid;
    if (info.fluid_mode == FLUID_ONLY)    return isFluid;
    return true;
}

void LoadConveyorsData()
{
    UnloadConveyorsModels();
    conv_types.clear();

    std::ifstream file = OpenModConfig("conv.txt");
    if (!file.is_open()) return;

    std::unordered_map<std::string, Model*> loadedModelsCache;
    std::string line;

    while (std::getline(file, line))
    {
        if (line.empty() || line.front() == '#' || line.rfind("//", 0) == 0) continue;

        std::istringstream iss(line);
        unsigned target_id = 0;
        float speed_sec = 1.0f;
        int lanes = 1;
        int fluid_mode = 0;
        int stack_mode = 0;
        unsigned max_stack = 1;
        int allow_ins = 1;
        int dir_fac = 0;
        float y_offset = 1.5f;
        int pwr_use = 0;

        if (!(iss >> target_id >> speed_sec >> lanes >> fluid_mode >> stack_mode >> max_stack >> allow_ins >> dir_fac >> y_offset >> pwr_use))
        {
            continue;
        }

        conv_const_data info;
        info.power_usage = pwr_use;
        info.target_id = target_id;
        info.speed_sec = (speed_sec > 0.01f) ? speed_sec : 0.05f;
        info.lanes = (lanes == 2) ? 2 : 1;
        info.fluid_mode = (uint8_t)fluid_mode;
        info.use_stack_counts = (stack_mode != 0);
        info.max_stack = (max_stack > 0) ? max_stack : 1;
        info.allow_inserter = (allow_ins != 0);
        info.direct_factory = (dir_fac != 0);
        info.item_y_offset = y_offset;

        for (int m = 0; m < CONV_MODEL_COUNT; m++)
        {
            std::string mPath = "none";
            if (!(iss >> mPath)) mPath = "none";

            if (mPath != "none" && std::filesystem::exists(mPath))
            {
                if (loadedModelsCache.count(mPath))
                {
                    info.models[m] = loadedModelsCache[mPath];
                }
                else
                {
                    Model* newModel = new Model(LoadModel(mPath.c_str()));
                    loadedModelsCache[mPath] = newModel;
                    info.models[m] = newModel;
                }
            }
            else
            {
                info.models[m] = (m > 0) ? info.models.front() : nullptr;
            }
        }

        int mHp = 60;
        int arm = 0;
        if (iss >> mHp && mHp > 0) info.max_hp = mHp;
        if (iss >> arm && arm >= 0) info.armor = arm;

        conv_types.push_back(info);
    }
    file.close();
}

void UnloadConveyorsModels()
{
    std::vector<Model*> freed;
    for (size_t i = 0; i < conv_types.size(); i++)
    {
        for (int m = 0; m < CONV_MODEL_COUNT; m++)
        {
            Model* ptr = conv_types[i].models[m];
            if (ptr != nullptr)
            {
                if (std::find(freed.begin(), freed.end(), ptr) == freed.end())
                {
                    UnloadModel(*ptr);
                    delete ptr;
                    freed.push_back(ptr);
                }
                conv_types[i].models[m] = nullptr;
            }
        }
    }
}

bool can_place_conveyor(unsigned item_id)
{
    if (item_id == 0) return false;
    for (size_t i = 0; i < conv_types.size(); i++)
    {
        if (conv_types[i].target_id == item_id) return true;
    }
    return false;
}

bool can_place_conveyor_at(const BuildGrid& g, GridPos target)
{
    return g.is_box_free(target, { 1, 1, 1 });
}

bool insert_item_to_conveyor(BuildGrid& g, GridPos pos, unsigned item_id, unsigned count, bool from_inserter, GridPos fromPos)
{
    if (item_id == 0 || count == 0) return false;
    auto it = g.conveyors.find(pos);
    if (it == g.conveyors.end()) return false;

    const conv_handle& h = it->second;
    if (h.type_id >= conv_types.size() || h.pool_idx >= g.conv_pool.size()) return false;

    const conv_const_data& info = conv_types[h.type_id];
    if (from_inserter && !info.allow_inserter) return false;
    if (!can_conveyor_carry(info, item_id)) return false;

    conv_payload& p = g.conv_pool[h.pool_idx];

    auto tryPutLane1 = [&]() -> bool {
        if (info.use_stack_counts)
        {
            if (count > info.max_stack) return false;
            if (p.s1 == 0 || (p.s1 == item_id && (p.s3 + count) <= info.max_stack))
            {
                p.s1 = item_id;
                p.s3 += count;
                return true;
            }
            return false;
        }
        else
        {
            if (p.s3 == 0) { p.s3 = item_id; return true; }
            return false;
        }
    };

    auto tryPutLane2 = [&]() -> bool {
        if (info.lanes != 2) return false;
        if (info.use_stack_counts)
        {
            if (count > info.max_stack) return false;
            if (p.s2 == 0 || (p.s2 == item_id && (p.s4 + count) <= info.max_stack))
            {
                p.s2 = item_id;
                p.s4 += count;
                return true;
            }
            return false;
        }
        else
        {
            if (p.s4 == 0) { p.s4 = item_id; return true; }
            return false;
        }
    };

    if (info.lanes == 2 && fromPos.x != 999999)
    {
        Vector3 dirVec, rightVec, upVec;
        h.get_basis(dirVec, rightVec, upVec);

        Vector3 incomingVec = { (float)(fromPos.x - pos.x), (float)(fromPos.y - pos.y), (float)(fromPos.z - pos.z) };
        float sideDot = Vector3DotProduct(incomingVec, rightVec);

        if (sideDot < -0.5f) return tryPutLane1();
        if (sideDot > 0.5f)  return tryPutLane2();
    }

    if (tryPutLane1()) return true;
    if (tryPutLane2()) return true;
    return false;
}

static ConvShapeModel compute_conveyor_shape_model(const BuildGrid& g, GridPos pos, const conv_handle& h)
{
    if (h.dir == 2 || h.dir == 3) return CONV_MODEL_VERTICAL;
    Vector3 dirVec, rightVec, normalVec;
    h.get_basis(dirVec, rightVec, normalVec);
    GridPos backPos  = { pos.x - (int)std::round(dirVec.x),   pos.y - (int)std::round(dirVec.y),   pos.z - (int)std::round(dirVec.z) };
    GridPos rightPos = { pos.x + (int)std::round(rightVec.x), pos.y + (int)std::round(rightVec.y), pos.z + (int)std::round(rightVec.z) };
    GridPos leftPos  = { pos.x - (int)std::round(rightVec.x), pos.y - (int)std::round(rightVec.y), pos.z - (int)std::round(rightVec.z) };

    auto feedsIntoMe = [&](GridPos neighborPos) -> bool {
        auto it = g.conveyors.find(neighborPos);
        if (it == g.conveyors.end()) return false;
        GridPos nOff = it->second.get_next_offset();
        return (neighborPos.x + nOff.x == pos.x && neighborPos.y + nOff.y == pos.y && neighborPos.z + nOff.z == pos.z);
    };

    bool inBack  = feedsIntoMe(backPos);
    bool inLeft  = feedsIntoMe(leftPos);
    bool inRight = feedsIntoMe(rightPos);
    if (inBack && inLeft && inRight) return CONV_MODEL_CROSS;
    if (inBack && inLeft)            return CONV_MODEL_T_LEFT;
    if (inBack && inRight)           return CONV_MODEL_T_RIGHT;
    if (inLeft && inRight)           return CONV_MODEL_T_SIDES;
    if (inLeft && !inBack)           return CONV_MODEL_TURN_L;
    if (inRight && !inBack)          return CONV_MODEL_TURN_R;
    return CONV_MODEL_STRAIGHT;
}

void ping_unconnected_conveyors(BuildGrid& g)
{
    static const std::array<GridPos, 6> dirs = {{
        { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }
    }};

    for (auto& pair : g.conveyors)
    {
        conv_handle& h = pair.second;
        if (h.type_id >= conv_types.size()) continue;

        h.cached_shape = (uint32_t)compute_conveyor_shape_model(g, pair.first, h);

        if (h.connected == 1) continue;

        const conv_const_data& info = conv_types[h.type_id];
        if (info.fluid_mode == FLUID_ONLY)
        {
            for (int d = 0; d < 6; d++)
            {
                GridPos np = { pair.first.x + dirs[d].x, pair.first.y + dirs[d].y, pair.first.z + dirs[d].z };
                if (!can_place_conveyor_at(g, np) || turret_manager.IsCellOccupiedByTurret(g.id, np))
                {
                    h.connected = 1;
                    break;
                }
            }
        }
        else
        {
            GridPos off = h.get_next_offset();
            GridPos np = { pair.first.x + off.x, pair.first.y + off.y, pair.first.z + off.z };
            if (!can_place_conveyor_at(g, np) || turret_manager.IsCellOccupiedByTurret(g.id, np))
            {
                h.connected = 1;
            }
        }
    }
}

bool summon_conveyor(slot& hand, Vector3 aimWorldPos, uint8_t dir, uint8_t roll)
{
    if (hand.id == 0 || hand.predmet == 0) return false;

    uint32_t gridId = 0;
    GridPos xyz;
    if (!find_snap_grid(aimWorldPos, 100.0f, gridId, xyz)) return false;

    BuildGrid& g = world_grids[gridId];
    if (!can_place_conveyor_at(g, xyz) || !g.has_neighbor_support(xyz)) return false;

    int foundType = -1;
    for (int i = 0; i < (int)conv_types.size(); i++)
    {
        if (conv_types[i].target_id == (unsigned)hand.id)
        {
            foundType = i;
            break;
        }
    }
    if (foundType == -1) return false;

    hand.predmet -= 1;
    if (hand.predmet == 0) hand.id = 0;

    conv_handle h;
    h.pool_idx = (uint32_t)g.conv_pool.size();
    h.type_id = (uint32_t)foundType;
    h.dir = dir & 0x07;
    h.roll = roll & 0x03;
    h.connected = 0;

    conv_payload payload{};
    payload.hp = conv_types[foundType].max_hp;
    payload.owner_pos = xyz;
    attach_building_to_power(g, xyz, { 1, 1, 1 }, conv_types[foundType].power_usage, true, payload.net_id, payload.has_power);

    g.conv_pool.push_back(payload);
    g.conveyors.emplace(xyz, h);
    g.mark_solid_box(xyz, { 1, 1, 1 });

    ping_unconnected_conveyors(g);
    PlayRandomBuildSound();
    return true;
}

namespace
{
    struct ConvLineBuildState
    {
        bool active = false;
        uint32_t grid_id = 0;
        unsigned item_id = 0;
        int conv_type_idx = -1;
        uint8_t dir = 0;
        uint8_t roll = 0;
        GridPos start_cell = { 0, 0, 0 };
        std::vector<GridPos> ghost_cells;
    };

    ConvLineBuildState g_convLine;

    unsigned GetTotalItemCountInInv(const inventori& inv, unsigned itemId)
    {
        if (itemId == 0) return 0;
        unsigned total = 0;
        for (int i = 0; i < 40; i++)
        {
            if ((unsigned)inv.bacpac[i].id == itemId) total += (unsigned)inv.bacpac[i].predmet;
        }
        return total;
    }

    void ConsumeItemCountInInv(inventori& inv, unsigned itemId, unsigned count)
    {
        if (itemId == 0 || count == 0) return;
        slot& active = inv.get_active_slot();
        if ((unsigned)active.id == itemId && active.predmet > 0)
        {
            unsigned take = ((unsigned)active.predmet < count) ? (unsigned)active.predmet : count;
            active.predmet -= (uint8_t)take;
            if (active.predmet == 0) active.id = 0;
            count -= take;
        }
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
}

bool IsConveyorLineBuilding()
{
    return g_convLine.active;
}

void CancelConveyorLineBuild()
{
    g_convLine.active = false;
    g_convLine.ghost_cells.clear();
}

void UpdateConveyorLineBuild(bool buildDown, bool buildReleased, bool cancelOrMenuOpen, inventori& inv, Vector3 aimWorldPos, uint8_t dir, uint8_t roll)
{
    const slot& hand = inv.get_active_slot();
    if (cancelOrMenuOpen || hand.id == 0 || hand.predmet == 0 || !can_place_conveyor((unsigned)hand.id))
    {
        CancelConveyorLineBuild();
        return;
    }

    if (g_convLine.active && (unsigned)hand.id != g_convLine.item_id)
    {
        CancelConveyorLineBuild();
        return;
    }

    if (buildDown && !g_convLine.active)
    {
        uint32_t gid = 0;
        GridPos startCell;
        if (find_snap_grid(aimWorldPos, 100.0f, gid, startCell))
        {
            int foundType = -1;
            for (int i = 0; i < (int)conv_types.size(); i++)
            {
                if (conv_types[i].target_id == (unsigned)hand.id) { foundType = i; break; }
            }
            if (foundType != -1)
            {
                g_convLine.active = true;
                g_convLine.grid_id = gid;
                g_convLine.item_id = (unsigned)hand.id;
                g_convLine.conv_type_idx = foundType;
                g_convLine.dir = dir & 0x07;
                g_convLine.roll = roll & 0x03;
                g_convLine.start_cell = startCell;
                g_convLine.ghost_cells.clear();
            }
        }
    }

    if (!g_convLine.active) return;

    auto gIt = world_grids.find(g_convLine.grid_id);
    if (gIt == world_grids.end())
    {
        CancelConveyorLineBuild();
        return;
    }

    BuildGrid& g = gIt->second;
    g_convLine.dir = dir & 0x07;
    g_convLine.roll = roll & 0x03;

    if (buildDown)
    {
        g_convLine.ghost_cells.clear();
        GridPos curCell = g.worldToGrid(aimWorldPos);

        int dx = curCell.x - g_convLine.start_cell.x;
        int dy = curCell.y - g_convLine.start_cell.y;
        int dz = curCell.z - g_convLine.start_cell.z;

        int absX = std::abs(dx);
        int absY = std::abs(dy);
        int absZ = std::abs(dz);

        GridPos step = { 0, 0, 0 };
        int steps = 0;
        if (absX >= absY && absX >= absZ)
        {
            step.x = (dx >= 0) ? 1 : -1;
            steps = absX;
        }
        else if (absY >= absX && absY >= absZ)
        {
            step.y = (dy >= 0) ? 1 : -1;
            steps = absY;
        }
        else
        {
            step.z = (dz >= 0) ? 1 : -1;
            steps = absZ;
        }

        unsigned maxAvailable = GetTotalItemCountInInv(inv, g_convLine.item_id);
        if (maxAvailable == 0)
        {
            CancelConveyorLineBuild();
            return;
        }

        auto isWithinGridBounds = [&](GridPos p) -> bool {
            if (g.is_empty())
            {
                return std::abs(p.x) <= 64 && std::abs(p.y) <= 64 && std::abs(p.z) <= 64;
            }
            for (int dx = -10; dx <= 10; dx++)
                for (int dy = -10; dy <= 10; dy++)
                    for (int dz = -10; dz <= 10; dz++)
                        if (!can_place_conveyor_at(g, { p.x + dx, p.y + dy, p.z + dz }))
                            return true;
            return false;
        };

        auto hasLineSupport = [&](GridPos p, bool hasPrevGhost) -> bool {
            if (g.has_neighbor_support(p)) return true;
            // За пределами фундамента (в космосе) предыдущий валидный призрак конвейера является соседней опорой
            if (!g.on_planet && hasPrevGhost && isWithinGridBounds(p)) return true;
            return false;
        };

        int maxSteps = std::min(steps, (int)maxAvailable - 1);
        for (int i = 0; i <= maxSteps; i++)
        {
            GridPos p = {
                g_convLine.start_cell.x + step.x * i,
                g_convLine.start_cell.y + step.y * i,
                g_convLine.start_cell.z + step.z * i
            };
            bool hasPrevGhost = !g_convLine.ghost_cells.empty();
            if (!can_place_conveyor_at(g, p) || !hasLineSupport(p, hasPrevGhost))
            {
                break;
            }
            g_convLine.ghost_cells.push_back(p);
        }
    }

    if (buildReleased)
    {
        unsigned builtCount = 0;
        unsigned available = GetTotalItemCountInInv(inv, g_convLine.item_id);

        for (size_t i = 0; i < g_convLine.ghost_cells.size() && builtCount < available; i++)
        {
            GridPos p = g_convLine.ghost_cells[i];
            if (!can_place_conveyor_at(g, p)) break;
            if (!g.has_neighbor_support(p) && (g.on_planet || builtCount == 0)) break;

            conv_handle h;
            h.pool_idx = (uint32_t)g.conv_pool.size();
            h.type_id = (uint32_t)g_convLine.conv_type_idx;
            h.dir = g_convLine.dir;
            h.roll = g_convLine.roll;
            h.connected = 0;

            conv_payload payload{};
            payload.hp = conv_types[g_convLine.conv_type_idx].max_hp;
            payload.owner_pos = p;
            attach_building_to_power(g, p, { 1, 1, 1 }, conv_types[g_convLine.conv_type_idx].power_usage, true, payload.net_id, payload.has_power);

            g.conv_pool.push_back(payload);
            g.conveyors.emplace(p, h);
            g.mark_solid_box(p, { 1, 1, 1 });
            builtCount++;
        }

        if (builtCount > 0)
        {
            ConsumeItemCountInInv(inv, g_convLine.item_id, builtCount);
            ping_unconnected_conveyors(g);
            PlayRandomBuildSound();
        }

        CancelConveyorLineBuild();
    }
}

void draw_conveyor_line_preview()
{
    if (!g_convLine.active || g_convLine.ghost_cells.empty()) return;
    auto gIt = world_grids.find(g_convLine.grid_id);
    if (gIt == world_grids.end()) return;

    const BuildGrid& g = gIt->second;
    Vector3 axis; float angle;
    QuaternionToAxisAngle(g.rotation, &axis, &angle);

    conv_handle temp;
    temp.dir = g_convLine.dir;
    temp.roll = g_convLine.roll;
    Vector3 lDir, lRight, lUp;
    temp.get_basis(lDir, lRight, lUp);
    Vector3 dirVec = Vector3RotateByQuaternion(lDir, g.rotation);
Vector3 upVec  = Vector3RotateByQuaternion(lUp, g.rotation);
for (size_t i = 0; i < g_convLine.ghost_cells.size(); i++)
{
Vector3 center = g.gridToWorld(g_convLine.ghost_cells[i]);
rlPushMatrix();
rlTranslatef(center.x, center.y, center.z);
rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
DrawCube({ 0, 0, 0 }, 9.6f, 9.6f, 9.6f, Fade(GREEN, 0.22f));
DrawCubeWires({ 0, 0, 0 }, 10.0f, 10.0f, 10.0f, GREEN);
rlPopMatrix();
Vector3 beltCenter = Vector3Add(center, Vector3Scale(upVec, 1.5f));
Vector3 outStart = Vector3Subtract(beltCenter, Vector3Scale(dirVec, 2.5f));
Vector3 outEnd   = Vector3Add(beltCenter, Vector3Scale(dirVec, 4.5f));
Vector3 outBase  = Vector3Subtract(outEnd, Vector3Scale(dirVec, 1.2f));
DrawCylinderEx(outStart, outBase, 0.18f, 0.18f, 6, GOLD);
DrawCylinderEx(outBase, outEnd, 0.55f, 0.0f, 8, GOLD);
}
}
bool TryRotatePlacedLogisticsAtLook(const Camera3D& cam, bool ccw)
{
GridTarget convTarget;
float convDist = 1e9f;
bool hitConv = raycast_conveyor(cam, 60.0f, convTarget, convDist);
GridTarget insTarget;
float insDist = 1e9f;
bool hitIns = raycast_inserter(cam, 60.0f, insTarget, insDist);
if (!hitConv && !hitIns) return false;
if (hitConv && (!hitIns || convDist <= insDist))
{
auto gIt = world_grids.find(convTarget.grid_id);
if (gIt == world_grids.end()) return false;
BuildGrid& g = gIt->second;
auto it = g.conveyors.find(convTarget.pos);
if (it == g.conveyors.end()) return false;
if (!ccw) it->second.dir = (it->second.dir + 1) % 6;
else      it->second.roll = (it->second.roll + 1) % 4;
it->second.connected = 0;
for (auto& pair : g.conveyors)
{
GridPos off = pair.second.get_next_offset();
GridPos nextPos = { pair.first.x + off.x, pair.first.y + off.y, pair.first.z + off.z };
if (nextPos == convTarget.pos) pair.second.connected = 0;
}
ping_unconnected_conveyors(g);
return true;
}
if (hitIns)
{
auto gIt = world_grids.find(insTarget.grid_id);
if (gIt == world_grids.end()) return false;
BuildGrid& g = gIt->second;
auto it = g.inserters.find(insTarget.pos);
if (it == g.inserters.end()) return false;
if (!ccw) it->second.dir = (it->second.dir + 1) % 6;
else      it->second.roll = (it->second.roll + 1) % 4;
ping_unconnected_conveyors(g);
return true;
}
return false;
}
static bool try_send_to_target(BuildGrid& g, GridPos senderPos, GridPos targetPos, unsigned itemId, unsigned count, bool allowDirectFactory, size_t workerId = SIZE_MAX)
{
if (itemId == 0 || count == 0) return false;
if (insert_item_to_conveyor(g, targetPos, itemId, count, false, senderPos))
{
return true;
}
if (allowDirectFactory)
{
for (auto& bPair : g.blocks)
{
const bloks_const_data* bInfo = bPair.second.get_info();
BlockSize sz = bInfo ? bInfo->get_oriented_size(bPair.second.dir, bPair.second.roll) : BlockSize{ 1, 1, 1 };

if (targetPos.x >= bPair.first.x && targetPos.x < bPair.first.x + sz.x &&
                targetPos.y >= bPair.first.y && targetPos.y < bPair.first.y + sz.y &&
                targetPos.z >= bPair.first.z && targetPos.z < bPair.first.z + sz.z)
            {
                slot transfer((uint32_t)itemId, (uint8_t)(count > 255 ? 255 : count));
                if (bPair.second.in(transfer))
                {
                    return true;
                }
                break;
            }
        }

        if (turret_manager.CanInsertAmmoAt(g.id, targetPos, itemId))
        {
            if (workerId == SIZE_MAX)
            {
                if (turret_manager.InsertAmmoAt(g.id, targetPos, itemId, count))
                {
                    return true;
                }
            }
            else
            {
                QueueGridTurretAmmoInsert(workerId, g.id, targetPos, itemId, count);
                return true;
            }
        }
    }

    return false;
}

void tick_grid_conveyors(BuildGrid& g, float dt, size_t workerId)
{
    static const std::array<GridPos, 6> allDirs = {{
        { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }
    }};
for (auto& pair : g.conveyors)
{
conv_handle& h = pair.second;
if (h.type_id >= conv_types.size() || h.pool_idx >= g.conv_pool.size()) continue;
const conv_const_data& info = conv_types[h.type_id];
conv_payload& p = g.conv_pool[h.pool_idx];
if (info.power_usage < 0 && !p.has_power) continue;
bool hasLane1 = (p.s1 != 0 || p.s3 != 0);
bool hasLane2 = (info.lanes == 2) && (p.s2 != 0 || p.s4 != 0);
if (!hasLane1 && !hasLane2)
{
p.timer_lane1 = info.speed_sec;
p.timer_lane2 = info.speed_sec;
continue;
}
if (info.fluid_mode == FLUID_ONLY)
{
if (p.timer_lane1 > 0.0f)
{
p.timer_lane1 -= dt;
continue;
}
if (p.s1 != 0 && p.s3 > 0)
{
bool sentAny = false;
for (int d = 0; d < 6; d++)
{
if (p.s3 == 0) break;
GridPos np = { pair.first.x + allDirs[d].x, pair.first.y + allDirs[d].y, pair.first.z + allDirs[d].z };
auto nConv = g.conveyors.find(np);
if (nConv != g.conveyors.end())
{
const conv_payload& npPayload = g.conv_pool[nConv->second.pool_idx];
if (npPayload.s1 == p.s1 && npPayload.s3 + 1 >= p.s3) continue;
}
if (try_send_to_target(g, pair.first, np, p.s1, 1, info.direct_factory, workerId))
{
p.s3 -= 1;
if (p.s3 == 0) p.s1 = 0;
sentAny = true;
}
}
if (sentAny) p.timer_lane1 = info.speed_sec;
}
continue;
}
GridPos off = h.get_next_offset();
GridPos nextPos = { pair.first.x + off.x, pair.first.y + off.y, pair.first.z + off.z };
if (hasLane1)
{
if (p.timer_lane1 > 0.0f) p.timer_lane1 -= dt;
else if (info.use_stack_counts)
{
if (h.connected == 1 && p.s1 != 0 && p.s3 > 0 && try_send_to_target(g, pair.first, nextPos, p.s1, p.s3, info.direct_factory, workerId))
{
p.s1 = 0; p.s3 = 0; p.timer_lane1 = info.speed_sec;
}
}
else
{
if (p.s1 != 0 && h.connected == 1 && try_send_to_target(g, pair.first, nextPos, p.s1, 1, info.direct_factory, workerId))
p.s1 = 0;
if (p.s1 == 0 && p.s3 != 0)
{
p.s1 = p.s3; p.s3 = 0; p.timer_lane1 = info.speed_sec;
}
}
}
else p.timer_lane1 = info.speed_sec;
if (info.lanes == 2)
{
if (hasLane2)
{
if (p.timer_lane2 > 0.0f) p.timer_lane2 -= dt;
else if (info.use_stack_counts)
{
if (h.connected == 1 && p.s2 != 0 && p.s4 > 0 && try_send_to_target(g, pair.first, nextPos, p.s2, p.s4, info.direct_factory, workerId))
{
p.s2 = 0; p.s4 = 0; p.timer_lane2 = info.speed_sec;
}
}
else
{
if (p.s2 != 0 && h.connected == 1 && try_send_to_target(g, pair.first, nextPos, p.s2, 1, info.direct_factory, workerId))
p.s2 = 0;
if (p.s2 == 0 && p.s4 != 0)
{
p.s2 = p.s4; p.s4 = 0; p.timer_lane2 = info.speed_sec;
}
}
}
else p.timer_lane2 = info.speed_sec;
}
}
}

void tick_all_conveyors()
{
    float dt = GetFrameTime();
    for (auto& gPair : world_grids)
    {
        tick_grid_conveyors(gPair.second, dt, SIZE_MAX);
    }
}
bool raycast_conveyor(const Camera3D& cam, float maxDist, GridTarget& outTarget, float& outDist)
{
bool found = false;
float closest = maxDist;
for (const auto& gPair : world_grids)
{
const BuildGrid& g = gPair.second;
Ray localRay = MakeLocalRay(cam, g);
for (const auto& pair : g.conveyors)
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
void dismantle_conveyor(GridTarget target, inventori& inv, Vector3 dropPos)
{
auto gIt = world_grids.find(target.grid_id);
if (gIt == world_grids.end()) return;
BuildGrid& g = gIt->second;
auto it = g.conveyors.find(target.pos);
if (it == g.conveyors.end()) return;
conv_handle h = it->second;
auto returnItem = [&](slot s) {
if (s.id == 0 || s.predmet == 0) return;
slot rem = inv.add(s);
if (rem.id != 0 && rem.predmet > 0) droped.push_back(drop(dropPos, rem));
};
if (h.type_id < conv_types.size())
{
const conv_const_data& info = conv_types[h.type_id];
unsigned returnedItemId = info.target_id;
if (returnedItemId > 0)
{
slot rem = inv.add_prefer_hotbar(slot{ returnedItemId, 1 });
if (rem.predmet > 0)
{
SpawnItemDrop(dropPos, rem);
}
}

if (h.pool_idx < g.conv_pool.size())
{
const conv_payload& p = g.conv_pool[h.pool_idx];
if (p.net_id != 0 && info.power_usage != 0)
{
update_network_power_delta(g, p.net_id, -info.power_usage);
}
if (info.use_stack_counts)
{
if (p.s1 != 0 && p.s3 > 0) returnItem(slot(p.s1, (uint8_t)(p.s3 > 255 ? 255 : p.s3)));
if (p.s2 != 0 && p.s4 > 0) returnItem(slot(p.s2, (uint8_t)(p.s4 > 255 ? 255 : p.s4)));
}
else
{
if (p.s1 != 0) returnItem(slot(p.s1, 1));
if (p.s2 != 0) returnItem(slot(p.s2, 1));
if (p.s3 != 0) returnItem(slot(p.s3, 1));
if (p.s4 != 0) returnItem(slot(p.s4, 1));
}
}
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
g.conveyors.erase(it);
g.unmark_solid_box(target.pos, { 1, 1, 1 });
for (auto& pair : g.conveyors)
{
GridPos off = pair.second.get_next_offset();
GridPos nextPos = { pair.first.x + off.x, pair.first.y + off.y, pair.first.z + off.z };
if (nextPos == target.pos) pair.second.connected = 0;
}
ping_unconnected_conveyors(g);
}
void draw_conveyor_hud_tooltip(const Camera3D& cam)
{
GridTarget target;
float dist = 0.0f;
if (!raycast_conveyor(cam, 60.0f, target, dist)) return;
auto gIt = world_grids.find(target.grid_id);
if (gIt == world_grids.end()) return;
const BuildGrid& g = gIt->second;
auto it = g.conveyors.find(target.pos);
if (it == g.conveyors.end()) return;
const conv_handle& h = it->second;
if (h.type_id >= conv_types.size() || h.pool_idx >= g.conv_pool.size()) return;
const conv_const_data& info = conv_types[h.type_id];
const conv_payload& p = g.conv_pool[h.pool_idx];
Vector3 centerWorld = g.gridToWorld(target.pos);
Vector3 camDir = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
if (Vector3DotProduct(camDir, Vector3Subtract(centerWorld, cam.position)) <= 0.0f) return;
Vector2 startPos = GetWorldToScreen(centerWorld, cam);
Vector2 kneePos = { startPos.x + 40.0f, startPos.y - 40.0f };
Vector2 endPos = { kneePos.x + 220.0f, kneePos.y };
Color lineCol = (h.connected == 1) ? GREEN : ORANGE;
DrawCircleV(startPos, 4.0f, GOLD);
DrawLineEx(startPos, kneePos, 2.0f, lineCol);
DrawLineEx(kneePos, endPos, 2.0f, lineCol);
static const std::array<const char*, 6> dirNames = { "+X", "-X", "+Y", "-Y", "+Z", "-Z" };
const char* dirStr = (h.dir < 6) ? dirNames[h.dir] : "?";
DrawTextRu(TextFormat("CONV [%s | R:%d°] | Lanes:%u | Spd:%.2fs", dirStr, (int)h.roll * 90, (unsigned)info.lanes, info.speed_sec), (int)kneePos.x + 6, (int)kneePos.y - 22, 14, WHITE);
if (info.use_stack_counts)
DrawTextRu(TextFormat("L1: #%u(x%u) | L2: #%u(x%u) [Q][X]", p.s1, p.s3, p.s2, p.s4), (int)kneePos.x + 6, (int)kneePos.y + 6, 13, LIGHTGRAY);
else
DrawTextRu(TextFormat("S1:%u S3:%u | S2:%u S4:%u [E][X]", p.s1, p.s3, p.s2, p.s4), (int)kneePos.x + 6, (int)kneePos.y + 6, 13, LIGHTGRAY);
}
void draw_conveyor_preview(Vector3 aimWorldPos, uint8_t dir, uint8_t roll)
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
bool canPlace = can_place_conveyor_at(g, targetGrid) && g.has_neighbor_support(targetGrid);
Color frameCol = canPlace ? GREEN : RED;
conv_handle temp;
temp.dir = dir & 0x07;
temp.roll = roll & 0x03;
Vector3 lDir, lRight, lUp;
temp.get_basis(lDir, lRight, lUp);
Vector3 dirVec   = Vector3RotateByQuaternion(lDir, g.rotation);
Vector3 rightVec = Vector3RotateByQuaternion(lRight, g.rotation);
Vector3 upVec    = Vector3RotateByQuaternion(lUp, g.rotation);
Vector3 axis; float angle;
QuaternionToAxisAngle(g.rotation, &axis, &angle);
rlPushMatrix();
rlTranslatef(center.x, center.y, center.z);
rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
DrawCubeWires({ 0, 0, 0 }, 10.0f, 10.0f, 10.0f, frameCol);
rlPopMatrix();
Vector3 beltCenter = Vector3Add(center, Vector3Scale(upVec, 1.5f));
Vector3 p1 = Vector3Add(Vector3Subtract(beltCenter, Vector3Scale(rightVec, 4.0f)), Vector3Scale(dirVec, -4.0f));
Vector3 p2 = Vector3Add(Vector3Add(beltCenter, Vector3Scale(rightVec, 4.0f)), Vector3Scale(dirVec, -4.0f));
Vector3 p3 = Vector3Add(Vector3Add(beltCenter, Vector3Scale(rightVec, 4.0f)), Vector3Scale(dirVec, 4.0f));
Vector3 p4 = Vector3Add(Vector3Subtract(beltCenter, Vector3Scale(rightVec, 4.0f)), Vector3Scale(dirVec, 4.0f));
DrawLine3D(p1, p2, SKYBLUE);
DrawLine3D(p2, p3, SKYBLUE);
DrawLine3D(p3, p4, SKYBLUE);
DrawLine3D(p4, p1, SKYBLUE);
Vector3 inArrowStart = Vector3Subtract(beltCenter, Vector3Scale(dirVec, 5.8f));
Vector3 inArrowEnd   = Vector3Subtract(beltCenter, Vector3Scale(dirVec, 2.2f));
Vector3 inConeBase   = Vector3Subtract(inArrowEnd, Vector3Scale(dirVec, 1.1f));
DrawCylinderEx(inArrowStart, inConeBase, 0.18f, 0.18f, 6, SKYBLUE);
DrawCylinderEx(inConeBase, inArrowEnd, 0.55f, 0.0f, 8, SKYBLUE);

Vector3 outArrowStart = Vector3Add(beltCenter, Vector3Scale(dirVec, 0.5f));
Vector3 outArrowEnd   = Vector3Add(beltCenter, Vector3Scale(dirVec, 5.8f));
Vector3 outConeBase   = Vector3Subtract(outArrowEnd, Vector3Scale(dirVec, 1.3f));
DrawCylinderEx(outArrowStart, outConeBase, 0.22f, 0.22f, 6, GOLD);
DrawCylinderEx(outConeBase, outArrowEnd, 0.65f, 0.0f, 8, GOLD);
}
// Форма конвейера кэшируется в conv_handle::cached_shape при вызове ping_unconnected_conveyors(g)
void draw_all_conveyors(const Camera3D& cam)
{
auto drawFlatItem = [](unsigned itemId, Vector3 itemPos, Vector3 dirVec, Vector3 rightVec, Vector3 normalVec, float halfSize)
{
if (itemId == 0) return;
if (itemId < item_textures.size() && item_textures[itemId].id != 0)
{
Texture2D tex = item_textures[itemId];
Vector3 pCenter = Vector3Add(itemPos, Vector3Scale(normalVec, 0.08f));
Vector3 v0 = Vector3Add(Vector3Subtract(pCenter, Vector3Scale(rightVec, halfSize)), Vector3Scale(dirVec, -halfSize));
Vector3 v1 = Vector3Add(Vector3Add(pCenter, Vector3Scale(rightVec, halfSize)), Vector3Scale(dirVec, -halfSize));
Vector3 v2 = Vector3Add(Vector3Add(pCenter, Vector3Scale(rightVec, halfSize)), Vector3Scale(dirVec, halfSize));
Vector3 v3 = Vector3Add(Vector3Subtract(pCenter, Vector3Scale(rightVec, halfSize)), Vector3Scale(dirVec, halfSize));
rlSetTexture(tex.id);
rlBegin(RL_QUADS);
rlColor4ub(255, 255, 255, 255);
rlNormal3f(normalVec.x, normalVec.y, normalVec.z);
rlTexCoord2f(0.0f, 1.0f); rlVertex3f(v0.x, v0.y, v0.z);
rlTexCoord2f(1.0f, 1.0f); rlVertex3f(v1.x, v1.y, v1.z);
rlTexCoord2f(1.0f, 0.0f); rlVertex3f(v2.x, v2.y, v2.z);
rlTexCoord2f(0.0f, 0.0f); rlVertex3f(v3.x, v3.y, v3.z);
rlNormal3f(-normalVec.x, -normalVec.y, -normalVec.z);
rlTexCoord2f(0.0f, 1.0f); rlVertex3f(v0.x, v0.y, v0.z);
rlTexCoord2f(0.0f, 0.0f); rlVertex3f(v3.x, v3.y, v3.z);
rlTexCoord2f(1.0f, 0.0f); rlVertex3f(v2.x, v2.y, v2.z);
rlTexCoord2f(1.0f, 1.0f); rlVertex3f(v1.x, v1.y, v1.z);
rlEnd();
rlSetTexture(0);
}
else
{
DrawCube(itemPos, halfSize, 0.8f, halfSize, ORANGE);
}
};
for (const auto& gPair : world_grids)
{
const BuildGrid& g = gPair.second;
for (const auto& pair : g.conveyors)
{
const conv_handle& h = pair.second;
if (h.type_id >= conv_types.size() || h.pool_idx >= g.conv_pool.size()) continue;
const conv_const_data& info = conv_types[h.type_id];
const conv_payload& p = g.conv_pool[h.pool_idx];
Vector3 worldPos = g.gridToWorld(pair.first);
if (!IsSphereInFrustum(cam, worldPos, 8.7f)) continue;

float detailDistSq = game_settings.logistics_detail_dist * game_settings.logistics_detail_dist;
float camDistSq = Vector3DistanceSqr(cam.position, worldPos);

Vector3 lDir, lRight, lNorm;
h.get_basis(lDir, lRight, lNorm);
Vector3 dirVec    = Vector3RotateByQuaternion(lDir, g.rotation);
Vector3 rightVec  = Vector3RotateByQuaternion(lRight, g.rotation);
Vector3 normalVec = Vector3RotateByQuaternion(lNorm, g.rotation);
ConvShapeModel shapeIdx = (h.cached_shape < CONV_MODEL_COUNT) ? (ConvShapeModel)h.cached_shape : CONV_MODEL_STRAIGHT;
Model* activeModel = info.models[shapeIdx];
if (activeModel == nullptr) activeModel = info.models.front();
if (activeModel != nullptr && activeModel->meshCount > 0)
{
Matrix matRot = {
dirVec.x,   normalVec.x, rightVec.x, 0.0f,
dirVec.y,   normalVec.y, rightVec.y, 0.0f,
dirVec.z,   normalVec.z, rightVec.z, 0.0f,
0.0f,       0.0f,        0.0f,       1.0f
};
Matrix matTrans = MatrixTranslate(worldPos.x, worldPos.y, worldPos.z);
g_instancedBatcher.Submit(activeModel, MatrixMultiply(matRot, matTrans), worldPos, 8.7f, cam);
}
else
{
Vector3 axis; float angle;
QuaternionToAxisAngle(g.rotation, &axis, &angle);
Vector3 boxSize = {
std::fabs(lDir.x) * 9.6f + std::fabs(lRight.x) * 9.6f + std::fabs(lNorm.x) * 2.0f,
std::fabs(lDir.y) * 9.6f + std::fabs(lRight.y) * 9.6f + std::fabs(lNorm.y) * 2.0f,
std::fabs(lDir.z) * 9.6f + std::fabs(lRight.z) * 9.6f + std::fabs(lNorm.z) * 2.0f
};
rlPushMatrix();
rlTranslatef(worldPos.x, worldPos.y, worldPos.z);
rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
DrawCube({ 0, 0, 0 }, boxSize.x, boxSize.y, boxSize.z, DARKGRAY);
DrawCubeWires({ 0, 0, 0 }, boxSize.x + 0.2f, boxSize.y + 0.2f, boxSize.z + 0.2f, h.connected ? GREEN : SKYBLUE);
rlPopMatrix();
Vector3 arrowStart = Vector3Add(Vector3Subtract(worldPos, Vector3Scale(dirVec, 3.0f)), Vector3Scale(normalVec, 1.2f));
Vector3 arrowEnd   = Vector3Add(Vector3Add(worldPos, Vector3Scale(dirVec, 4.0f)), Vector3Scale(normalVec, 1.2f));
DrawLine3D(arrowStart, arrowEnd, GOLD);
}
if (camDistSq > detailDistSq) continue;
float laneShift = (info.lanes == 2) ? -2.0f : 0.0f;
float t1 = Clamp(1.0f - (p.timer_lane1 / info.speed_sec), 0.0f, 1.0f);
if (info.use_stack_counts)
{
if (p.s1 != 0)
{
Vector3 pos1 = Vector3Add(worldPos, Vector3Scale(normalVec, info.item_y_offset));
pos1 = Vector3Add(pos1, Vector3Scale(rightVec, laneShift));
pos1 = Vector3Add(pos1, Vector3Scale(dirVec, -4.0f + t1 * 8.0f));
drawFlatItem(p.s1, pos1, dirVec, rightVec, normalVec, 1.4f);
}
if (info.lanes == 2 && p.s2 != 0)
{
float t2 = Clamp(1.0f - (p.timer_lane2 / info.speed_sec), 0.0f, 1.0f);
Vector3 pos2 = Vector3Add(worldPos, Vector3Scale(normalVec, info.item_y_offset));
pos2 = Vector3Add(pos2, Vector3Scale(rightVec, 2.0f));
pos2 = Vector3Add(pos2, Vector3Scale(dirVec, -4.0f + t2 * 8.0f));
drawFlatItem(p.s2, pos2, dirVec, rightVec, normalVec, 1.4f);
}
}
else
{
if (p.s1 != 0)
{
Vector3 pos1 = Vector3Add(worldPos, Vector3Scale(normalVec, info.item_y_offset));
pos1 = Vector3Add(pos1, Vector3Scale(rightVec, laneShift));
pos1 = Vector3Add(pos1, Vector3Scale(dirVec, 0.2f + t1 * 4.3f));
drawFlatItem(p.s1, pos1, dirVec, rightVec, normalVec, 1.3f);
}
if (p.s3 != 0)
{
Vector3 pos3 = Vector3Add(worldPos, Vector3Scale(normalVec, info.item_y_offset));
pos3 = Vector3Add(pos3, Vector3Scale(rightVec, laneShift));
pos3 = Vector3Add(pos3, Vector3Scale(dirVec, -4.5f + t1 * 4.3f));
drawFlatItem(p.s3, pos3, dirVec, rightVec, normalVec, 1.3f);
}
if (info.lanes == 2)
{
float t2 = Clamp(1.0f - (p.timer_lane2 / info.speed_sec), 0.0f, 1.0f);
if (p.s2 != 0)
{
Vector3 pos2 = Vector3Add(worldPos, Vector3Scale(normalVec, info.item_y_offset));
pos2 = Vector3Add(pos2, Vector3Scale(rightVec, 2.0f));
pos2 = Vector3Add(pos2, Vector3Scale(dirVec, 0.2f + t2 * 4.3f));
drawFlatItem(p.s2, pos2, dirVec, rightVec, normalVec, 1.3f);
}
if (p.s4 != 0)
{
Vector3 pos4 = Vector3Add(worldPos, Vector3Scale(normalVec, info.item_y_offset));
pos4 = Vector3Add(pos4, Vector3Scale(rightVec, 2.0f));
pos4 = Vector3Add(pos4, Vector3Scale(dirVec, -4.5f + t2 * 4.3f));
drawFlatItem(p.s4, pos4, dirVec, rightVec, normalVec, 1.3f);
}
}
}
}
}
}
