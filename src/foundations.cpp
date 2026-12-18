#include "structurs.hpp"
#include "planets.hpp"
#include "turrets.hpp"
#include "player.hpp"
#include "engine_core.hpp"
#include "settings.hpp"
#include <sstream>

std::unordered_map<uint32_t, BuildGrid> world_grids;
uint32_t next_build_grid_id = 1;
std::vector<foundation_const_data> foundation_types;

float new_platform_yaw = 0.0f;
float new_platform_pitch = 0.0f;

const foundation_const_data* foundation_node::get_info() const
{
    if (type_id < foundation_types.size()) return &foundation_types[type_id];
    return nullptr;
}

void LoadFoundationsData()
{
    UnloadFoundationsModels();
    foundation_types.clear();

    std::ifstream file = OpenModConfig("foundations.txt");
    if (!file.is_open()) return;

    std::unordered_map<std::string, Model*> cache;
    std::string line;
    while (std::getline(file, line))
    {
        size_t f = line.find_first_not_of(" \t\r\n");
        if (f == std::string::npos) continue;
        if (line[f] == '#' || line.compare(f, 2, "//") == 0) continue;

        std::istringstream iss(line);
        unsigned item_id = 0;
        int sx = 1, sy = 1, sz = 1;
        std::string model_path = "none";
        if (!(iss >> item_id >> sx >> sy >> sz >> model_path)) continue;

        foundation_const_data info;
        info.target_id = item_id;
        info.big = bloks_const_data::pack_size(sx, sy, sz);

        int mHp = 150;
        int arm = 0;
        if (iss >> mHp && mHp > 0) info.max_hp = mHp;
        if (iss >> arm && arm >= 0) info.armor = arm;

        std::string resolved_path = (model_path != "none") ? ResolveModAssetPath(model_path) : "none";
        if (resolved_path != "none" && std::filesystem::exists(resolved_path))
        {
            if (cache.count(resolved_path)) info.model = cache[resolved_path];
            else
            {
                Model* m = new Model(LoadModel(resolved_path.c_str()));
                cache[resolved_path] = m;
                info.model = m;
            }
        }
        foundation_types.push_back(info);
    }
    file.close();
}

void UnloadFoundationsModels()
{
    std::vector<Model*> freed;
    for (size_t i = 0; i < foundation_types.size(); i++)
    {
        Model* m = foundation_types[i].model;
        if (m != nullptr)
        {
            if (std::find(freed.begin(), freed.end(), m) == freed.end())
            {
                UnloadModel(*m);
                delete m;
                freed.push_back(m);
            }
            foundation_types[i].model = nullptr;
        }
    }
}

bool can_place_foundation(unsigned item_id)
{
    if (item_id == 0) return false;
    for (size_t i = 0; i < foundation_types.size(); i++)
    {
        if (foundation_types[i].target_id == item_id) return true;
    }
    return false;
}

// Проверка отсутствия метеоритов в радиусе clearanceRadius метров перед созданием новой платформы в космосе (только по задетым чанкам)
bool is_sphere_clear_of_meteors(Vector3 worldCenter, float clearanceRadius)
{
    float searchRad = clearanceRadius + 200.0f;
    GridPos minChunk = WorldToChunkCoord({ worldCenter.x - searchRad, worldCenter.y - searchRad, worldCenter.z - searchRad });
    GridPos maxChunk = WorldToChunkCoord({ worldCenter.x + searchRad, worldCenter.y + searchRad, worldCenter.z + searchRad });

    for (int cx = minChunk.x; cx <= maxChunk.x; cx++)
    {
        for (int cy = minChunk.y; cy <= maxChunk.y; cy++)
        {
            for (int cz = minChunk.z; cz <= maxChunk.z; cz++)
            {
                GridPos chCoord = { cx, cy, cz };
                int sIdx = GetShardIndexForChunk(chCoord);
                auto chIt = shards[sIdx].chunks.find(chCoord);
                if (chIt == shards[sIdx].chunks.end()) continue;

                const auto& mList = chIt->second.meteors;
                for (size_t i = 0; i < mList.size(); i++)
                {
                    if (mList[i].hp == 0 || mList[i].radius == 0) continue;
                    Vector3 mPos = mList[i].spawn_grid.toWorld();
                    float mRad = (float)mList[i].radius * (float)radius_m;
                    float limit = clearanceRadius + mRad;

                    if (Vector3DistanceSqr(worldCenter, mPos) <= (limit * limit))
                    {
                        return false;
                    }
                }
            }
        }
    }
    return true;
}

void BuildGrid::rebuild_solid_cells_cache() const
{
    solid_cells.clear();
    auto insertBox = [&](GridPos anchor, BlockSize sz) {
        for (int x = anchor.x; x < anchor.x + sz.x; x++)
            for (int y = anchor.y; y < anchor.y + sz.y; y++)
                for (int z = anchor.z; z < anchor.z + sz.z; z++)
                    solid_cells.insert({ x, y, z });
    };

    for (const auto& pair : foundations)
    {
        const foundation_const_data* info = pair.second.get_info();
        insertBox(pair.first, info ? info->get_size() : BlockSize{ 1, 1, 1 });
    }
    for (const auto& pair : blocks)
    {
        const bloks_const_data* info = pair.second.get_info();
        insertBox(pair.first, info ? info->get_oriented_size(pair.second.dir, pair.second.roll) : BlockSize{ 1, 1, 1 });
    }
    for (const auto& pair : conveyors) solid_cells.insert(pair.first);
    for (const auto& pair : inserters) solid_cells.insert(pair.first);
    for (const auto& pair : drills)
    {
        if (pair.second.type_id >= drill_types.size()) continue;
        insertBox(pair.first, drill_types[pair.second.type_id].get_size());
    }
    for (const auto& pair : science_labs)
    {
        const lab_const_data* info = pair.second.get_info();
        insertBox(pair.first, info ? info->get_size() : BlockSize{ 1, 1, 1 });
    }
    for (const auto& pair : power_poles)
    {
        const power_const_data* info = pair.second.get_info();
        int r = info ? info->radius : 0;
        insertBox({ pair.first.x - r, pair.first.y - r, pair.first.z - r }, { r * 2 + 1, r * 2 + 1, r * 2 + 1 });
    }

    solid_cells_dirty = false;
    bounds_dirty = true;
}

void BuildGrid::get_local_bounds(GridPos& outMin, GridPos& outMax) const
{
    if (solid_cells_dirty)
    {
        rebuild_solid_cells_cache();
    }
    if (bounds_dirty)
    {
        if (solid_cells.empty())
        {
            bounds_min = { 0, 0, 0 };
            bounds_max = { 0, 0, 0 };
        }
        else
        {
            auto it = solid_cells.begin();
            bounds_min = *it;
            bounds_max = *it;
            for (++it; it != solid_cells.end(); ++it)
            {
                if (it->x < bounds_min.x) bounds_min.x = it->x;
                if (it->y < bounds_min.y) bounds_min.y = it->y;
                if (it->z < bounds_min.z) bounds_min.z = it->z;
                if (it->x > bounds_max.x) bounds_max.x = it->x;
                if (it->y > bounds_max.y) bounds_max.y = it->y;
                if (it->z > bounds_max.z) bounds_max.z = it->z;
            }
        }
        bounds_dirty = false;
    }
    outMin = bounds_min;
    outMax = bounds_max;
}

bool BuildGrid::is_cell_solid_cached(GridPos cell) const
{
    if (solid_cells_dirty)
    {
        rebuild_solid_cells_cache();
    }
    if (solid_cells.count(cell) > 0) return true;
    if (turret_manager.IsCellOccupiedByTurret(id, cell)) return true;
    return false;
}

// Проверяет, занята ли конкретная локальная клетка хоть каким-нибудь твёрдым объектом платформы за O(1)
static bool is_local_cell_solid(const BuildGrid& g, GridPos cell)
{
    return g.is_cell_solid_cached(cell);
}

bool BuildGrid::has_neighbor_support(GridPos cell) const
{
    if (on_planet)
    {
        // На планете обычные постройки ставятся только сверху (опора снизу -Y)
        GridPos below = { cell.x, cell.y - 1, cell.z };
        return is_local_cell_solid(*this, below);
    }

    static const std::array<GridPos, 6> dirs = {{
        { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }
    }};
    for (int i = 0; i < 6; i++)
    {
        GridPos np = { cell.x + dirs[i].x, cell.y + dirs[i].y, cell.z + dirs[i].z };
        if (is_local_cell_solid(*this, np)) return true;
    }
    return false;
}

bool BuildGrid::has_box_support(GridPos anchor, BlockSize sz) const
{
    for (int x = anchor.x; x < anchor.x + sz.x; x++)
        for (int y = anchor.y; y < anchor.y + sz.y; y++)
            for (int z = anchor.z; z < anchor.z + sz.z; z++)
                if (has_neighbor_support({ x, y, z })) return true;
    return false;
}

bool BuildGrid::is_box_free(GridPos anchor, BlockSize sz) const
{
    if (!turret_manager.IsBoxFreeOfTurrets(id, anchor, sz)) return false;

    int minX = anchor.x, maxX = anchor.x + sz.x - 1;
    int minY = anchor.y, maxY = anchor.y + sz.y - 1;
    int minZ = anchor.z, maxZ = anchor.z + sz.z - 1;

    for (int x = minX; x <= maxX; x++)
        for (int y = minY; y <= maxY; y++)
            for (int z = minZ; z <= maxZ; z++)
                if (is_local_cell_solid(*this, { x, y, z })) return false;

    // Также проверяем, не попадаем ли в луч добычи бура
    for (const auto& pair : drills)
    {
        if (pair.second.type_id >= drill_types.size()) continue;
        // Проверка пересечения с лучом бура внутри платформы
        const drill_const_data& dInfo = drill_types[pair.second.type_id];
        BlockSize dSz = dInfo.get_size();
        GridPos off = pair.second.get_dir_offset();
        int cX = pair.first.x + dSz.x / 2;
        int cY = pair.first.y + dSz.y / 2;
        int cZ = pair.first.z + dSz.z / 2;
        for (int step = 1; step <= dInfo.reach_blocks; step++)
        {
            GridPos bCell = { cX + off.x * step, cY + off.y * step, cZ + off.z * step };
            if (bCell.x >= minX && bCell.x <= maxX &&
                bCell.y >= minY && bCell.y <= maxY &&
                bCell.z >= minZ && bCell.z <= maxZ) return false;
        }
    }
    return true;
}

bool BuildGrid::is_empty() const
{
    return foundations.empty() && blocks.empty() && conveyors.empty() &&
           inserters.empty() && drills.empty() && science_labs.empty() && power_poles.empty();
}

// Поиск ближайшей платформы в радиусе maxSnapDist (100м = 10 клеток) для примагничивания
bool find_snap_grid(Vector3 aimWorldPos, float maxSnapDist, uint32_t& outGridId, GridPos& outLocalPos)
{
    outGridId = 0;
    float bestDistSq = maxSnapDist * maxSnapDist;

    for (const auto& gPair : world_grids)
    {
        const BuildGrid& g = gPair.second;

        GridPos bMin, bMax;
        g.get_local_bounds(bMin, bMax);

        // Грубый отсев далёких платформ по мировой сфере до дорогого QuaternionInvert
        Vector3 localBoundsCenter = {
            (bMin.x + bMax.x) * 5.0f,
            (bMin.y + bMax.y) * 5.0f,
            (bMin.z + bMax.z) * 5.0f
        };
        Vector3 worldBoundsCenter = Vector3Add(g.origin, Vector3RotateByQuaternion(localBoundsCenter, g.rotation));
        float spanX = (float)(bMax.x - bMin.x + 1) * 10.0f;
        float spanY = (float)(bMax.y - bMin.y + 1) * 10.0f;
        float spanZ = (float)(bMax.z - bMin.z + 1) * 10.0f;
        float broadSphereRad = std::sqrt(spanX * spanX + spanY * spanY + spanZ * spanZ) * 0.5f + maxSnapDist + 100.0f;

        if (Vector3DistanceSqr(aimWorldPos, worldBoundsCenter) > broadSphereRad * broadSphereRad) continue;

        GridPos candLocal = g.worldToGrid(aimWorldPos);

        // Мгновенный отсев по кэшированному локальному AABB с отступом 10 клеток
        if (candLocal.x < bMin.x - 10 || candLocal.x > bMax.x + 10 ||
            candLocal.y < bMin.y - 10 || candLocal.y > bMax.y + 10 ||
            candLocal.z < bMin.z - 10 || candLocal.z > bMax.z + 10)
        {
            continue;
        }

        Vector3 snappedWorld = g.gridToWorld(candLocal);
        float dSq = Vector3DistanceSqr(aimWorldPos, snappedWorld);

        if (dSq > bestDistSq) continue;

        // Проверяем, есть ли у платформы живые блоки в радиусе 10 клеток от candLocal (или сам якорь, если платформа пуста)
        bool nearExisting = false;
        if (g.is_empty())
        {
            if (std::abs(candLocal.x) <= 10 && std::abs(candLocal.y) <= 10 && std::abs(candLocal.z) <= 10)
                nearExisting = true;
        }
        else
        {
            for (int dx = -10; dx <= 10 && !nearExisting; dx++)
                for (int dy = -10; dy <= 10 && !nearExisting; dy++)
                    for (int dz = -10; dz <= 10 && !nearExisting; dz++)
                        if (is_local_cell_solid(g, { candLocal.x + dx, candLocal.y + dy, candLocal.z + dz }))
                            nearExisting = true;
        }

        if (nearExisting)
        {
            bestDistSq = dSq;
            outGridId = g.id;
            outLocalPos = candLocal;
        }
    }
    return outGridId != 0;
}

static Quaternion MakePlanetPlatformRotation(const PlanetData& pd, Vector3 worldPos, float yawRad)
{
    Vector3 radial = Vector3Subtract(worldPos, pd.center);
    Vector3 planetUp = (Vector3LengthSqr(radial) > 0.001f) ? Vector3Normalize(radial) : Vector3{ 0.0f, 1.0f, 0.0f };
    Quaternion qAlign = QuaternionFromVector3ToVector3({ 0.0f, 1.0f, 0.0f }, planetUp);
    Quaternion qYaw = QuaternionFromAxisAngle(planetUp, yawRad);
    return QuaternionMultiply(qYaw, qAlign);
}

static bool has_foundation_attach_support(const BuildGrid& g, GridPos anchor, BlockSize sz)
{
    if (!g.on_planet) return g.has_box_support(anchor, sz);

    // На планете фундаменты могут стыковаться друг к другу сбоку (по X/Z) или снизу (-Y)
    static const std::array<GridPos, 5> dirs = {{
        { 1, 0, 0 }, { -1, 0, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }
    }};
    for (int x = anchor.x; x < anchor.x + sz.x; x++)
    {
        for (int y = anchor.y; y < anchor.y + sz.y; y++)
        {
            for (int z = anchor.z; z < anchor.z + sz.z; z++)
            {
                for (int d = 0; d < 5; d++)
                {
                    GridPos np = { x + dirs[d].x, y + dirs[d].y, z + dirs[d].z };
                    if (is_local_cell_solid(g, np)) return true;
                }
            }
        }
    }
    return false;
}

static bool check_planet_foundation_pillar(int planetIdx, Vector3 worldCenter, Quaternion rot, BlockSize sz, float& outPillarH)
{
    outPillarH = 0.0f;
    if (planetIdx < 0 || planetIdx >= (int)world_planets.size()) return false;

    Vector3 localDown = Vector3RotateByQuaternion({ 0.0f, -1.0f, 0.0f }, rot);
    Vector3 bottomCenter = Vector3Add(worldCenter, Vector3Scale(localDown, sz.y * 5.0f));

    // Проверяем дистанцию от нижней грани плиты до поверхности планеты (максимум 10 метров)
    return GetPlanetSurfaceDistanceBelow(planetIdx, bottomCenter, 10.0f, outPillarH);
}

bool summon_foundation(slot& hand, Vector3 aimWorldPos)
{
    if (hand.id == 0 || hand.predmet == 0) return false;

    int foundType = -1;
    for (int i = 0; i < (int)foundation_types.size(); i++)
    {
        if (foundation_types[i].target_id == (unsigned)hand.id) { foundType = i; break; }
    }
    if (foundType == -1) return false;

    const foundation_const_data& info = foundation_types[foundType];
    BlockSize sz = info.get_size();

    uint32_t snapGridId = 0;
    GridPos localPos;

    // 1. Примагничивание к существующей платформе
    if (find_snap_grid(aimWorldPos, 100.0f, snapGridId, localPos))
    {
        BuildGrid& g = world_grids[snapGridId];
        if (!g.is_box_free(localPos, sz)) return false;
        if (!g.is_empty() && !has_foundation_attach_support(g, localPos, sz)) return false;

        float pillarH = 0.0f;
        if (g.on_planet)
        {
            int pIdx = -1;
            for (size_t p = 0; p < world_planets.size(); p++)
            {
                if (world_planets[p].id == g.planet_id) { pIdx = (int)p; break; }
            }
            Vector3 localCenter = {
                (localPos.x + (sz.x - 1) * 0.5f) * 10.0f,
                (localPos.y + (sz.y - 1) * 0.5f) * 10.0f,
                (localPos.z + (sz.z - 1) * 0.5f) * 10.0f
            };
            Vector3 worldCenter = Vector3Add(g.origin, Vector3RotateByQuaternion(localCenter, g.rotation));
            if (!check_planet_foundation_pillar(pIdx, worldCenter, g.rotation, sz, pillarH)) return false;
        }

        hand.predmet -= 1;
        if (hand.predmet == 0) hand.id = 0;

        foundation_node node;
        node.type_id = (uint32_t)foundType;
        node.pillar_height = pillarH;
        node.hp = info.max_hp;
        g.foundations.emplace(localPos, node);
        g.mark_solid_box(localPos, sz);
        ResetPlanetDigTarget();
        PlayRandomBuildSound();
        return true;
    }

    // 2. Создание НОВОЙ платформы: проверяем, находимся ли в зоне влияния планеты
    int planetIdx = GetPlanetAtWorldPos(aimWorldPos);
    if (planetIdx >= 0)
    {
        Quaternion platRot = MakePlanetPlatformRotation(world_planets[planetIdx], aimWorldPos, new_platform_yaw);
        float pillarH = 0.0f;
        if (!check_planet_foundation_pillar(planetIdx, aimWorldPos, platRot, sz, pillarH)) return false;

        hand.predmet -= 1;
        if (hand.predmet == 0) hand.id = 0;

        BuildGrid newGrid;
        newGrid.id = next_build_grid_id++;
        newGrid.origin = aimWorldPos;
        newGrid.rotation = platRot;
        newGrid.on_planet = true;
        newGrid.planet_id = world_planets[planetIdx].id;

        foundation_node node;
        node.type_id = (uint32_t)foundType;
        node.pillar_height = pillarH;
        node.hp = info.max_hp;
        newGrid.foundations.emplace(GridPos{ 0, 0, 0 }, node);
        world_grids.emplace(newGrid.id, std::move(newGrid));
        ResetPlanetDigTarget();
        PlayRandomBuildSound();
        return true;
    }

    // 3. В открытом космосе: проверяем чистое пространство 40м от метеоритов
    if (!is_sphere_clear_of_meteors(aimWorldPos, 40.0f)) return false;

    hand.predmet -= 1;
    if (hand.predmet == 0) hand.id = 0;

    Quaternion qYaw   = QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, new_platform_yaw);
    Quaternion qPitch = QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, new_platform_pitch);

    BuildGrid newGrid;
    newGrid.id = next_build_grid_id++;
    newGrid.origin = aimWorldPos;
    newGrid.rotation = QuaternionMultiply(qPitch, qYaw);

    foundation_node node;
    node.type_id = (uint32_t)foundType;
    node.hp = info.max_hp;
    newGrid.foundations.emplace(GridPos{ 0, 0, 0 }, node);
    world_grids.emplace(newGrid.id, std::move(newGrid));
    PlayRandomBuildSound();
    return true;
}

bool raycast_foundation(const Camera3D& cam, float maxDist, GridTarget& outTarget, float& outDist)
{
    Ray ray = { cam.position, Vector3Normalize(Vector3Subtract(cam.target, cam.position)) };
    bool found = false;
    float closest = maxDist;

    for (const auto& gPair : world_grids)
    {
        const BuildGrid& g = gPair.second;
        Quaternion invRot = QuaternionInvert(g.rotation);

        Ray localRay;
        localRay.position = Vector3RotateByQuaternion(Vector3Subtract(ray.position, g.origin), invRot);
        localRay.direction = Vector3Normalize(Vector3RotateByQuaternion(ray.direction, invRot));

        for (const auto& fPair : g.foundations)
        {
            const foundation_const_data* info = fPair.second.get_info();
            BlockSize sz = info ? info->get_size() : BlockSize{ 1, 1, 1 };

            // Raycast попадает только в саму плиту фундамента (сваю сломать отдельно нельзя)
            BoundingBox box = {
                { fPair.first.x * 10.0f - 5.0f, fPair.first.y * 10.0f - 5.0f, fPair.first.z * 10.0f - 5.0f },
                { fPair.first.x * 10.0f - 5.0f + sz.x * 10.0f, fPair.first.y * 10.0f - 5.0f + sz.y * 10.0f, fPair.first.z * 10.0f - 5.0f + sz.z * 10.0f }
            };

            RayCollision hit = GetRayCollisionBox(localRay, box);
            if (hit.hit && hit.distance <= closest)
            {
                if (Vector3DotProduct(localRay.direction, Vector3Subtract(hit.point, localRay.position)) > 0.0f)
                {
                    closest = hit.distance;
                    outTarget = { g.id, fPair.first };
                    outDist = hit.distance;
                    found = true;
                }
            }
        }
    }
    return found;
}

void dismantle_foundation(GridTarget target, inventori& inv, Vector3 dropPos)
{
    auto gIt = world_grids.find(target.grid_id);
    if (gIt == world_grids.end()) return;
    BuildGrid& g = gIt->second;
    auto fIt = g.foundations.find(target.pos);
    if (fIt == g.foundations.end()) return;

    bool hasOtherBuildings = !g.blocks.empty() || !g.conveyors.empty() || !g.inserters.empty() ||
                             !g.drills.empty() || !g.science_labs.empty() || !g.power_poles.empty();

    if (g.foundations.size() == 1 && hasOtherBuildings)
    {
        return;
    }

    const foundation_const_data* info = fIt->second.get_info();
    BlockSize fSz = info ? info->get_size() : BlockSize{ 1, 1, 1 };
    unsigned returnedItemId = info ? info->target_id : 0;
    if (returnedItemId > 0)
    {
        slot rem = inv.add_prefer_hotbar(slot{ returnedItemId, 1 });
        if (rem.predmet > 0)
        {
            SpawnItemDrop(dropPos, rem);
        }
    }
    g.foundations.erase(fIt);
    g.unmark_solid_box(target.pos, fSz);

    if (g.foundations.empty() && !hasOtherBuildings)
    {
        uint32_t deadGridId = g.id;
        turret_manager.RemoveTurretsOnGrid(deadGridId);
        world_grids.erase(gIt);
    }
}

void draw_foundation_preview(const foundation_const_data& info, Vector3 aimWorldPos)
{
    BlockSize sz = info.get_size();
    uint32_t snapGridId = 0;
    GridPos localPos;

    if (find_snap_grid(aimWorldPos, 100.0f, snapGridId, localPos))
    {
        const BuildGrid& g = world_grids[snapGridId];
        bool ok = g.is_box_free(localPos, sz) && (g.is_empty() || has_foundation_attach_support(g, localPos, sz));

        Vector3 localCenter = {
            (localPos.x + (sz.x - 1) * 0.5f) * 10.0f,
            (localPos.y + (sz.y - 1) * 0.5f) * 10.0f,
            (localPos.z + (sz.z - 1) * 0.5f) * 10.0f
        };
        Vector3 worldCenter = Vector3Add(g.origin, Vector3RotateByQuaternion(localCenter, g.rotation));

        float pillarH = 0.0f;
        if (ok && g.on_planet)
        {
            int pIdx = -1;
            for (size_t p = 0; p < world_planets.size(); p++)
            {
                if (world_planets[p].id == g.planet_id) { pIdx = (int)p; break; }
            }
            ok = check_planet_foundation_pillar(pIdx, worldCenter, g.rotation, sz, pillarH);
        }

        Vector3 axis; float angle;
        QuaternionToAxisAngle(g.rotation, &axis, &angle);
        rlPushMatrix();
            rlTranslatef(worldCenter.x, worldCenter.y, worldCenter.z);
            rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
            DrawCubeWires({ 0, 0, 0 }, sz.x * 10.0f, sz.y * 10.0f, sz.z * 10.0f, ok ? GREEN : RED);
            if (ok && pillarH > 0.05f)
            {
                DrawCubeWires({ 0, -sz.y * 5.0f - pillarH * 0.5f, 0 }, sz.x * 9.8f, pillarH, sz.z * 9.8f, Fade(GREEN, 0.7f));
            }
        rlPopMatrix();
        return;
    }

    int planetIdx = GetPlanetAtWorldPos(aimWorldPos);
    if (planetIdx >= 0)
    {
        Quaternion q = MakePlanetPlatformRotation(world_planets[planetIdx], aimWorldPos, new_platform_yaw);
        float pillarH = 0.0f;
bool ok = check_planet_foundation_pillar(planetIdx, aimWorldPos, q, sz, pillarH);
Vector3 axis; float angle;
QuaternionToAxisAngle(q, &axis, &angle);
rlPushMatrix();
rlTranslatef(aimWorldPos.x, aimWorldPos.y, aimWorldPos.z);
rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
DrawCubeWires({ 0, 0, 0 }, sz.x * 10.0f, sz.y * 10.0f, sz.z * 10.0f, ok ? GREEN : RED);
if (ok && pillarH > 0.05f)
{
DrawCubeWires({ 0, -sz.y * 5.0f - pillarH * 0.5f, 0 }, sz.x * 9.8f, pillarH, sz.z * 9.8f, Fade(GREEN, 0.7f));
}
rlPopMatrix();
return;
}
bool clearMeteors = is_sphere_clear_of_meteors(aimWorldPos, 40.0f);
Quaternion qYaw   = QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, new_platform_yaw);
Quaternion qPitch = QuaternionFromAxisAngle({ 1.0f, 0.0f, 0.0f }, new_platform_pitch);
Quaternion q      = QuaternionMultiply(qPitch, qYaw);
Vector3 axis; float angle;
QuaternionToAxisAngle(q, &axis, &angle);
rlPushMatrix();
rlTranslatef(aimWorldPos.x, aimWorldPos.y, aimWorldPos.z);
rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
DrawCubeWires({ 0, 0, 0 }, sz.x * 10.0f, sz.y * 10.0f, sz.z * 10.0f, clearMeteors ? SKYBLUE : RED);
rlPopMatrix();
}
void draw_all_foundations()
{
    Camera3D dummyCam{};
    dummyCam.position = { 0.0f, 0.0f, 0.0f };
    dummyCam.target = { 0.0f, 0.0f, 0.0f };
    draw_all_foundations(dummyCam);
}

void draw_all_foundations(const Camera3D& cam)
{
for (const auto& gPair : world_grids)
{
const BuildGrid& g = gPair.second;
Vector3 axis; float angle;
QuaternionToAxisAngle(g.rotation, &axis, &angle);
if (g.is_empty())
{
DrawCubeWires(g.origin, 3.0f, 3.0f, 3.0f, Fade(SKYBLUE, 0.65f));
continue;
}
for (const auto& fPair : g.foundations)
{
const foundation_const_data* info = fPair.second.get_info();
BlockSize sz = info ? info->get_size() : BlockSize{ 1, 1, 1 };
float pillarH = fPair.second.pillar_height;
Vector3 localCenter = {
(fPair.first.x + (sz.x - 1) * 0.5f) * 10.0f,
(fPair.first.y + (sz.y - 1) * 0.5f) * 10.0f,
(fPair.first.z + (sz.z - 1) * 0.5f) * 10.0f
};
Vector3 worldCenter = Vector3Add(g.origin, Vector3RotateByQuaternion(localCenter, g.rotation));
float boundRadius = std::sqrt((float)(sz.x * sz.x + sz.y * sz.y + sz.z * sz.z)) * 5.0f + pillarH * 0.5f;
if (!IsSphereInFrustum(cam, worldCenter, boundRadius)) continue;

if (info && info->model != nullptr && info->model->meshCount > 0)
{
Matrix matRot = QuaternionToMatrix(g.rotation);
Matrix matTrans = MatrixTranslate(worldCenter.x, worldCenter.y, worldCenter.z);
g_instancedBatcher.Submit(info->model, MatrixMultiply(matRot, matTrans), worldCenter, boundRadius, cam);

if (pillarH > 0.05f)
{
Vector3 lDown = Vector3RotateByQuaternion({ 0.0f, -1.0f, 0.0f }, g.rotation);
Vector3 pCenter = Vector3Add(worldCenter, Vector3Scale(lDown, sz.y * 5.0f + pillarH * 0.5f));
Matrix pScale = MatrixScale(1.0f, pillarH / (sz.y * 10.0f), 1.0f);
Matrix pTrans = MatrixTranslate(pCenter.x, pCenter.y, pCenter.z);
g_instancedBatcher.Submit(info->model, MatrixMultiply(MatrixMultiply(pScale, matRot), pTrans), pCenter, boundRadius, cam);
}
}
else
{
rlPushMatrix();
rlTranslatef(worldCenter.x, worldCenter.y, worldCenter.z);
rlRotatef(angle * RAD2DEG, axis.x, axis.y, axis.z);
DrawCube({ 0, 0, 0 }, sz.x * 10.0f - 0.3f, sz.y * 10.0f - 0.3f, sz.z * 10.0f - 0.3f, Color{ 55, 65, 82, 255 });
DrawCubeWires({ 0, 0, 0 }, sz.x * 10.0f, sz.y * 10.0f, sz.z * 10.0f, SKYBLUE);
if (pillarH > 0.05f)
{
DrawCube({ 0, -sz.y * 5.0f - pillarH * 0.5f, 0 }, sz.x * 9.8f, pillarH, sz.z * 9.8f, Color{ 42, 48, 60, 255 });
DrawCubeWires({ 0, -sz.y * 5.0f - pillarH * 0.5f, 0 }, sz.x * 9.8f, pillarH, sz.z * 9.8f, DARKGRAY);
}
rlPopMatrix();
}
}
}
}