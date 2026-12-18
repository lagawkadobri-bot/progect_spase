#include "planets.hpp"
#include "player.hpp"
#include <sstream>

std::vector<PlanetData> world_planets;

static Model fallbackPlanetSphere = { 0 };
static Model fallbackPrismModel = { 0 };
static Texture2D fallbackGrayTex = { 0 };

static inline bool IsChunkCellSolid(const PlanetMacroChunk& mc, size_t cIdx, int layer)
{
    if (cIdx >= mc.cells.size()) return false;
    const PlanetTriFace& cell = mc.cells[cIdx];
    int surf = cell.surface_layer;
    if (layer < 0 || layer > surf) return false;

    // Если чанк ни разу не копали — буферы RLE не выделены, вся порода целая
    if (!mc.has_modifications || cIdx >= mc.min_dug_layers.size()) return true;

    int minDug = mc.min_dug_layers[cIdx];
    if (minDug < 0 || layer < minDug) return true; // Ниже максимальной глубины раскопок всегда сплошная порода

    const auto& runs = mc.rle_columns[cIdx];
    int curLayer = minDug;
    for (size_t i = 0; i < runs.size(); i++)
    {
        int nextLayer = curLayer + (int)runs[i].count;
        if (layer < nextLayer)
        {
            return runs[i].state != 0;
        }
        curLayer = nextLayer;
    }
    return true;
}

static inline bool IsCellSolid(const PlanetData& pd, uint32_t globalTriId, int layer, int surfLayer)
{
    (void)surfLayer;
    uint32_t mIdx = UnpackPlanetMacroIdx(globalTriId);
    uint32_t cIdx = UnpackPlanetCellIdx(globalTriId);
    if (mIdx >= pd.macro_chunks.size()) return false;
    return IsChunkCellSolid(pd.macro_chunks[mIdx], (size_t)cIdx, layer);
}

// Лениво выделяет RLE-структуры только при первом разрушении блока в макро-чанке и пересжимает колонку до глубины копания
static void RemoveChunkCellRle(PlanetMacroChunk& mc, size_t cIdx, int removedLayer)
{
    if (cIdx >= mc.cells.size()) return;
    int surf = mc.cells[cIdx].surface_layer;
    if (removedLayer < 0 || removedLayer > surf) return;

    if (!mc.has_modifications)
    {
        mc.has_modifications = true;
        mc.min_dug_layers.assign(mc.cells.size(), -1);
        mc.rle_columns.resize(mc.cells.size());
    }

    int oldMinDug = mc.min_dug_layers[cIdx];
    int newMinDug = (oldMinDug < 0) ? removedLayer : std::min(oldMinDug, removedLayer);
    int span = surf - newMinDug + 1;

    // Разворачиваем только затронутый отрезок [newMinDug .. surf] во временный байтовый срез
    std::vector<uint8_t> tempStates((size_t)span, 1);
    if (oldMinDug >= 0 && !mc.rle_columns[cIdx].empty())
    {
        int curL = oldMinDug;
        for (const auto& run : mc.rle_columns[cIdx])
        {
            for (uint16_t k = 0; k < run.count; k++)
            {
                int l = curL + (int)k;
                if (l >= newMinDug && l <= surf)
                {
                    tempStates[(size_t)(l - newMinDug)] = run.state;
                }
            }
            curL += (int)run.count;
        }
    }

    tempStates[(size_t)(removedLayer - newMinDug)] = 0;

    // Упаковываем обратно в RLE-сегменты (подряд идущие одинаковые состояния)
    auto& outRuns = mc.rle_columns[cIdx];
    outRuns.clear();
    uint8_t curState = tempStates[0];
    uint16_t curCount = 1;
    for (size_t i = 1; i < tempStates.size(); i++)
    {
        if (tempStates[i] == curState && curCount < 0xFFFF)
        {
            curCount++;
        }
        else
        {
            outRuns.push_back({ curCount, curState });
            curState = tempStates[i];
            curCount = 1;
        }
    }
    outRuns.push_back({ curCount, curState });
    mc.min_dug_layers[cIdx] = newMinDug;
}

static inline void SetLayerExposed(PlanetTriFace& cell, int layer, bool exposed)
{
    if (layer < 0 || layer >= (int)cell.exposed_layers.size()) return;
    cell.exposed_layers[layer] = exposed ? 1 : 0;
}

static inline bool IsLayerExposed(const PlanetTriFace& cell, int layer)
{
    if (layer < 0 || layer >= (int)cell.exposed_layers.size()) return false;
    return cell.exposed_layers[layer] != 0;
}

// Пересчитывает флаг видимости ТОЛЬКО для одного конкретного блока (mIdx, cIdx, layer)
static void UpdateSingleCellLayerExposure(PlanetData& pd, int mIdx, int cIdx, int layer)
{
    if (mIdx < 0 || mIdx >= (int)pd.macro_chunks.size()) return;
    PlanetMacroChunk& mc = pd.macro_chunks[mIdx];
    if (cIdx < 0 || cIdx >= (int)mc.cells.size()) return;

    PlanetTriFace& cell = mc.cells[cIdx];
    int surf = cell.surface_layer;
    if (layer < 0 || layer > surf || layer >= (int)cell.exposed_layers.size()) return;


    
    uint32_t gid = PackPlanetTriId((uint32_t)mIdx, (uint32_t)cIdx);
    if (!IsCellSolid(pd, gid, layer, surf))
    {
        SetLayerExposed(cell, layer, false);
        return;
    }

    bool topOpen = !IsCellSolid(pd, gid, layer + 1, surf);
    bool botOpen = (layer > 0) && !IsCellSolid(pd, gid, layer - 1, surf);
    bool sideOpen = false;

    for (int n = 0; n < 3; n++)
    {
        int nIdx = cell.neighbors[n];
        int nMacro = cell.neighbor_macros[n];
        if (nIdx < 0 || nMacro < 0)
        {
            sideOpen = true;
            break;
        }
        uint32_t nGid = PackPlanetTriId((uint32_t)nMacro, (uint32_t)nIdx);
        int nSurf = pd.macro_chunks[nMacro].cells[nIdx].surface_layer;
        if (!IsCellSolid(pd, nGid, layer, nSurf))
        {
            sideOpen = true;
            break;
        }
    }

    SetLayerExposed(cell, layer, (topOpen || botOpen || sideOpen));
}

// Вызывается ТОЛЬКО при удалении блока: обновляет флаги только у соседей удалённой плитки
static void OnPlanetCellRemoved(PlanetData& pd, int mIdx, int cIdx, int removedLayer)
{
    PlanetMacroChunk& mc = pd.macro_chunks[mIdx];
    PlanetTriFace& cell = mc.cells[cIdx];

    // 1. Убираем флаг у самой удалённой плитки
    SetLayerExposed(cell, removedLayer, false);
    mc.dirty = true;

    // 2. Обновляем плитки строго сверху и снизу в том же столбике
    UpdateSingleCellLayerExposure(pd, mIdx, cIdx, removedLayer + 1);
    UpdateSingleCellLayerExposure(pd, mIdx, cIdx, removedLayer - 1);

    // 3. Сообщаем только 3 боковым соседям на том же слое
    for (int n = 0; n < 3; n++)
    {
        int nIdx = cell.neighbors[n];
        int nMacro = cell.neighbor_macros[n];
        if (nIdx >= 0 && nMacro >= 0)
        {
            UpdateSingleCellLayerExposure(pd, nMacro, nIdx, removedLayer);
            pd.macro_chunks[nMacro].dirty = true;
        }
    }
}

struct AsyncPlanetPayload
{
    int planet_idx = -1;
    Image far_img = { 0 };
    Color avg_color = GRAY;
    Image block_img = { 0 };
    bool load_mid_model = false;
    bool load_block_model = false;
};

static std::mutex async_planet_mutex;
static std::vector<AsyncPlanetPayload> ready_planet_assets;

static void EnsurePlanetFallbacks()
{
    if (fallbackGrayTex.id == 0)
    {
        Image img = GenImageColor(16, 16, GRAY);
        fallbackGrayTex = LoadTextureFromImage(img);
        UnloadImage(img);
    }
    if (fallbackPlanetSphere.meshCount == 0)
    {
        Mesh sphere = GenMeshSphere(1.0f, 16, 16);
        fallbackPlanetSphere = LoadModelFromMesh(sphere);
        fallbackPlanetSphere.materials[0].maps[MATERIAL_MAP_DIFFUSE].texture = fallbackGrayTex;
        fallbackPlanetSphere.materials[0].maps[MATERIAL_MAP_DIFFUSE].color = GRAY;
    }

}

static Color ComputeAverageImageColor(const Image& img)
{
    if (img.data == nullptr || img.width <= 0 || img.height <= 0) return GRAY;

    Color* pixels = LoadImageColors(img);
    if (pixels == nullptr) return GRAY;

    uint64_t sumR = 0, sumG = 0, sumB = 0;
    uint64_t validCount = 0;
    int total = img.width * img.height;

    for (int i = 0; i < total; i++)
    {
        if (pixels[i].a < 15) continue;
        sumR += pixels[i].r;
        sumG += pixels[i].g;
        sumB += pixels[i].b;
        validCount++;
    }

    UnloadImageColors(pixels);

    if (validCount == 0) return GRAY;
    return Color{
        (unsigned char)(sumR / validCount),
        (unsigned char)(sumG / validCount),
        (unsigned char)(sumB / validCount),
        255
    };
}

std::vector<PlanetBlockType> planet_block_types;
std::vector<PlanetOreType> planet_ore_types;

const PlanetBlockType* GetPlanetBlockTypeById(unsigned id)
{
    for (size_t i = 0; i < planet_block_types.size(); i++)
    {
        if (planet_block_types[i].id == id) return &planet_block_types[i];
    }
    return nullptr;
}

const PlanetOreType* GetPlanetOreTypeById(unsigned id)
{
    for (size_t i = 0; i < planet_ore_types.size(); i++)
    {
        if (planet_ore_types[i].id == id) return &planet_ore_types[i];
    }
    return nullptr;
}

void UnloadAllPlanets()
{
    {
        std::lock_guard<std::mutex> lock(async_planet_mutex);
        for (auto& p : ready_planet_assets)
        {
            if (p.far_img.data != nullptr)
            {
                UnloadImage(p.far_img);
                p.far_img = { 0 };
            }
            if (p.block_img.data != nullptr)
            {
                UnloadImage(p.block_img);
                p.block_img = { 0 };
            }
        }
        ready_planet_assets.clear();
    }

    for (size_t i = 0; i < world_planets.size(); i++)
    {
        if (world_planets[i].far_2d_tex.id != 0 && world_planets[i].far_2d_tex.id != fallbackGrayTex.id)
        {
            UnloadTexture(world_planets[i].far_2d_tex);
        }
        if (world_planets[i].mid_3d_model.meshCount > 0)
        {
            UnloadModel(world_planets[i].mid_3d_model);
        }
        if (world_planets[i].block_model.meshCount > 0)
        {
            UnloadModel(world_planets[i].block_model);
        }

        world_planets[i].far_2d_tex = { 0 };
        world_planets[i].mid_3d_model = { 0 };
        world_planets[i].block_model = { 0 };
        world_planets[i].assets_loaded = false;
        world_planets[i].assets_loading = false;
    }
    world_planets.clear();

    for (size_t i = 0; i < planet_block_types.size(); i++)
    {
        if (planet_block_types[i].tex.id != 0 && planet_block_types[i].tex.id != fallbackGrayTex.id)
        {
            UnloadTexture(planet_block_types[i].tex);
        }
        planet_block_types[i].tex = { 0 };
    }
    planet_block_types.clear();

    for (size_t i = 0; i < planet_ore_types.size(); i++)
    {
        if (planet_ore_types[i].tex.id != 0 && planet_ore_types[i].tex.id != fallbackGrayTex.id)
        {
            UnloadTexture(planet_ore_types[i].tex);
        }
        if (planet_ore_types[i].model.meshCount > 0)
        {
            UnloadModel(planet_ore_types[i].model);
        }
        planet_ore_types[i].tex = { 0 };
        planet_ore_types[i].model = { 0 };
    }
    planet_ore_types.clear();

    if (fallbackPrismModel.meshCount > 0)
    {
        UnloadModel(fallbackPrismModel);
        fallbackPrismModel = { 0 };
    }
    if (fallbackPlanetSphere.meshCount > 0)
    {
        UnloadModel(fallbackPlanetSphere);
        fallbackPlanetSphere = { 0 };
    }
    if (fallbackGrayTex.id != 0)
    {
        UnloadTexture(fallbackGrayTex);
        fallbackGrayTex = { 0 };
    }
}

void LoadPlanetBlocksData()
{
    EnsurePlanetFallbacks();
    for (size_t i = 0; i < planet_block_types.size(); i++)
    {
        if (planet_block_types[i].tex.id != 0 && planet_block_types[i].tex.id != fallbackGrayTex.id)
        {
            UnloadTexture(planet_block_types[i].tex);
        }
    }
    planet_block_types.clear();

    std::ifstream file = OpenModConfig("planet_blocks.txt");
    if (!file.is_open()) return;

    std::string line;
    while (std::getline(file, line))
    {
        size_t f = line.find_first_not_of(" \t\r\n");
        if (f == std::string::npos) continue;
        if (line[f] == '#' || line.compare(f, 2, "//") == 0) continue;

        // Формат строки planet_blocks.txt:
        // id  base_hp  drop_item_id  drop_count  noise_freq  noise_mult  prevalence  tex_path
        std::istringstream iss(line);
        PlanetBlockType bt;
        unsigned dCnt = 1;
        if (!(iss >> bt.id >> bt.base_hp >> bt.drop_item_id >> dCnt
                  >> bt.noise_freq >> bt.noise_mult >> bt.prevalence >> bt.tex_path))
        {
            continue;
        }

        if (bt.base_hp == 0) bt.base_hp = 1;
        bt.drop_count = (uint8_t)(dCnt > 255 ? 255 : dCnt);

        std::string resolvedTexPath = (bt.tex_path != "none") ? ResolveModAssetPath(bt.tex_path) : "none";
        if (resolvedTexPath != "none" && std::filesystem::exists(resolvedTexPath))
        {
            bt.tex = LoadTexture(resolvedTexPath.c_str());
            if (bt.tex.id != 0)
            {
                GenTextureMipmaps(&bt.tex);
                SetTextureFilter(bt.tex, TEXTURE_FILTER_TRILINEAR);
            }
        }
        else
        {
            bt.tex = fallbackGrayTex;
        }

        planet_block_types.push_back(std::move(bt));
    }
    file.close();
}

void LoadPlanetOresData()
{
    EnsurePlanetFallbacks();
    for (size_t i = 0; i < planet_ore_types.size(); i++)
    {
        if (planet_ore_types[i].tex.id != 0 && planet_ore_types[i].tex.id != fallbackGrayTex.id)
        {
            UnloadTexture(planet_ore_types[i].tex);
        }
        if (planet_ore_types[i].model.meshCount > 0)
        {
            UnloadModel(planet_ore_types[i].model);
        }
    }
    planet_ore_types.clear();

    std::ifstream file = OpenModConfig("planet_ores.txt");
    if (!file.is_open()) return;

    std::string line;
    while (std::getline(file, line))
    {
        size_t f = line.find_first_not_of(" \t\r\n");
        if (f == std::string::npos) continue;
        if (line[f] == '#' || line.compare(f, 2, "//") == 0) continue;

        // Формат строки planet_ores.txt:
        // id  min_r_ratio max_r_ratio noise_freq vein_mult  center_rad center_hp  sat_count [rad hp dist jitter]...  drop_count [item_id cnt min_ch max_ch]...  model_path tex_path
        std::istringstream iss(line);
        PlanetOreType ot;
        size_t satCount = 0;

        if (!(iss >> ot.id >> ot.min_radius_ratio >> ot.max_radius_ratio >> ot.noise_freq >> ot.vein_mult
                  >> ot.center_radius >> ot.center_hp >> satCount))
        {
            continue;
        }

        if (ot.center_radius < 0.5f) ot.center_radius = 1.0f;
        if (ot.center_hp == 0) ot.center_hp = 1;
        if (satCount > 4) satCount = 4;

        for (size_t s = 0; s < satCount; s++)
        {
            PlanetOreSatellite sat;
            if (iss >> sat.radius >> sat.hp >> sat.dist_from_center >> sat.noise_jitter)
            {
                if (sat.radius < 0.5f) sat.radius = 1.0f;
                if (sat.hp == 0) sat.hp = 1;
                sat.dist_from_center = Clamp(sat.dist_from_center, 0.5f, ot.center_radius * 2.0f);
                sat.noise_jitter = Clamp(sat.noise_jitter, 0.0f, 10.0f);
                ot.satellites.push_back(sat);
            }
        }

        size_t dropCount = 0;
        if (!(iss >> dropCount)) continue;
        if (dropCount > 5) dropCount = 5;

        for (size_t d = 0; d < dropCount; d++)
        {
            PlanetOreDrop dr;
            unsigned cnt = 1;
            if (iss >> dr.item_id >> cnt >> dr.min_chance >> dr.max_chance)
            {
                dr.count = (uint8_t)(cnt > 255 ? 255 : (cnt == 0 ? 1 : cnt));
                ot.drops.push_back(dr);
            }
        }

        if (!(iss >> ot.model_path >> ot.tex_path))
        {
            ot.model_path = "none";
            ot.tex_path = "none";
        }

        std::string resolvedOreTexPath = (ot.tex_path != "none") ? ResolveModAssetPath(ot.tex_path) : "none";
        if (resolvedOreTexPath != "none" && std::filesystem::exists(resolvedOreTexPath))
        {
            ot.tex = LoadTexture(resolvedOreTexPath.c_str());
            if (ot.tex.id != 0)
            {
                GenTextureMipmaps(&ot.tex);
                SetTextureFilter(ot.tex, TEXTURE_FILTER_TRILINEAR);
            }
        }
        else
        {
            ot.tex = fallbackGrayTex;
        }

        std::string resolvedOreModelPath = (ot.model_path != "none") ? ResolveModAssetPath(ot.model_path) : "none";
        if (resolvedOreModelPath != "none" && std::filesystem::exists(resolvedOreModelPath))
        {
            ot.model = LoadModel(resolvedOreModelPath.c_str());
            if (ot.model.meshCount > 0 && ot.model.materials != nullptr && ot.model.materialCount > 0 && ot.tex.id != 0)
            {
                for (int m = 0; m < ot.model.materialCount; m++)
                {
                    ot.model.materials[m].maps[MATERIAL_MAP_DIFFUSE].texture = ot.tex;
                }
            }
        }

        planet_ore_types.push_back(std::move(ot));
    }
    file.close();
}

void LoadPlanetsData()
{
    UnloadAllPlanets();
    EnsurePlanetFallbacks();
    LoadPlanetBlocksData();
    LoadPlanetOresData();

    std::ifstream file = OpenModConfig("planets.txt");
    if (!file.is_open()) return;

    std::string line;
    while (std::getline(file, line))
    {
        size_t f = line.find_first_not_of(" \t\r\n");
        if (f == std::string::npos) continue;
        if (line[f] == '#' || line.compare(f, 2, "//") == 0) continue;

        // Формат строки planets.txt:
        // id  x y z  grav_r sea_r bed_r layer_h subdiv  blk1 blk2 blk3 blk4 blk5  ore_count [ore1..ore5]  far_2d mid_3d block_model
        std::istringstream iss(line);
        PlanetData pd;

        if (!(iss >> pd.id >> pd.center.x >> pd.center.y >> pd.center.z
                  >> pd.gravity_radius >> pd.sea_level_radius >> pd.bedrock_radius
                  >> pd.layer_height >> pd.subdivisions
                  >> pd.layer_block_ids[0] >> pd.layer_block_ids[1] >> pd.layer_block_ids[2]
                  >> pd.layer_block_ids[3] >> pd.layer_block_ids[4]))
        {
            continue;
        }

        size_t oreCount = 0;
        if (!(iss >> oreCount)) continue;
        if (oreCount > 5) oreCount = 5;
        for (size_t o = 0; o < oreCount; o++)
        {
            unsigned oId = 0;
            if (iss >> oId) pd.planet_ore_ids.push_back(oId);
        }

        if (!(iss >> pd.far_2d_path >> pd.mid_3d_path >> pd.block_model_path))
        {
            continue;
        }

        if (pd.sea_level_radius < 100.0f) pd.sea_level_radius = 100.0f;
        if (pd.bedrock_radius >= pd.sea_level_radius) pd.bedrock_radius = pd.sea_level_radius * 0.85f;
        if (pd.gravity_radius < pd.sea_level_radius + 200.0f) pd.gravity_radius = pd.sea_level_radius + 500.0f;
        if (pd.layer_height < 1.0f) pd.layer_height = 5.0f;
        pd.subdivisions = (int)Clamp((float)pd.subdivisions, 1.0f, 6.0f);

        std::string resolvedFar2dPath = (pd.far_2d_path != "none") ? ResolveModAssetPath(pd.far_2d_path) : "none";
        if (resolvedFar2dPath != "none" && std::filesystem::exists(resolvedFar2dPath))
        {
            Image tmpImg = LoadImage(resolvedFar2dPath.c_str());
            if (tmpImg.data != nullptr)
            {
                pd.map_avg_color = ComputeAverageImageColor(tmpImg);
                UnloadImage(tmpImg);
            }
        }
        else
        {
            pd.map_avg_color = GRAY;
        }

        world_planets.push_back(std::move(pd));
    }
    file.close();
}

int GetPlanetAtWorldPos(const Vector3& pos)
{
    for (size_t i = 0; i < world_planets.size(); i++)
    {
        float distSq = Vector3DistanceSqr(pos, world_planets[i].center);
        float gRad = world_planets[i].gravity_radius;
        if (distSq <= gRad * gRad)
        {
            return (int)i;
        }
    }
    return -1;
}

static void RequestPlanetAssetsAsync(int planetIdx)
{
    if (planetIdx < 0 || planetIdx >= (int)world_planets.size()) return;
    PlanetData& pd = world_planets[planetIdx];
    if (pd.assets_loaded || pd.assets_loading) return;

    pd.assets_loading = true;
    std::string farPath = (pd.far_2d_path != "none") ? ResolveModAssetPath(pd.far_2d_path) : "none";

    std::thread([planetIdx, farPath]() {
        AsyncPlanetPayload payload;
        payload.planet_idx = planetIdx;
        payload.avg_color = GRAY;

        if (farPath != "none" && std::filesystem::exists(farPath))
        {
            payload.far_img = LoadImage(farPath.c_str());
            if (payload.far_img.data != nullptr)
            {
                payload.avg_color = ComputeAverageImageColor(payload.far_img);
            }
        }

        std::lock_guard<std::mutex> lock(async_planet_mutex);
        ready_planet_assets.push_back(std::move(payload));
    }).detach();
}

static int current_dig_planet = -1;

static void BuildPlanetIcosphere(PlanetData& pd);
static void BuildPlanetOres(PlanetData& pd);
static void RebuildMacroChunkTransformsWorker(PlanetData& pd, size_t mIdx);

void UpdatePlanetsStreaming(const Vector3& playerPos)
{
    EnsurePlanetFallbacks();

    // 1. Загружаем готовые картинки в GPU и подгружаем 3D-модели (или серые заглушки при отсутствии)
    {
        std::lock_guard<std::mutex> lock(async_planet_mutex);
        for (auto& p : ready_planet_assets)
        {
            if (p.planet_idx >= 0 && p.planet_idx < (int)world_planets.size())
            {
                PlanetData& pd = world_planets[p.planet_idx];

                if (p.far_img.data != nullptr)
                {
                    pd.far_2d_tex = LoadTextureFromImage(p.far_img);
                    if (pd.far_2d_tex.id != 0)
                    {
                        GenTextureMipmaps(&pd.far_2d_tex);
                        SetTextureFilter(pd.far_2d_tex, TEXTURE_FILTER_TRILINEAR);
                    }
                    pd.map_avg_color = p.avg_color;
                    UnloadImage(p.far_img);
                    p.far_img = { 0 };
                }

                std::string resolvedMid3dPath = (pd.mid_3d_path != "none") ? ResolveModAssetPath(pd.mid_3d_path) : "none";
                if (resolvedMid3dPath != "none" && std::filesystem::exists(resolvedMid3dPath))
                {
                    pd.mid_3d_model = LoadModel(resolvedMid3dPath.c_str());
                }

                // Получаем текстуру верхнего слоя (или серую заглушку) — на Этапе 2 здесь будет отрисовка по всем 5 типам блоков
                const PlanetBlockType* topBlk = GetPlanetBlockTypeById(pd.layer_block_ids[0]);
                Texture2D defaultBlockTex = (topBlk && topBlk->tex.id != 0) ? topBlk->tex : fallbackGrayTex;

                std::string resolvedBlockModelPath = (pd.block_model_path != "none") ? ResolveModAssetPath(pd.block_model_path) : "none";
                if (resolvedBlockModelPath != "none" && std::filesystem::exists(resolvedBlockModelPath))
                {
                    pd.block_model = LoadModel(resolvedBlockModelPath.c_str());
                    if (pd.block_model.meshCount > 0 && pd.block_model.materials != nullptr && pd.block_model.materialCount > 0)
                    {
                        for (int m = 0; m < pd.block_model.materialCount; m++)
                        {
                            pd.block_model.materials[m].maps[MATERIAL_MAP_DIFFUSE].texture = defaultBlockTex;
                        }
                    }
                }


                pd.assets_loaded = true;
                pd.assets_loading = false;
            }
        }
        ready_planet_assets.clear();
    }

    // 2. Стриминг ассетов и генерация/выгрузка геометрии планет в зависимости от дистанции
    for (int i = 0; i < (int)world_planets.size(); i++)
    {
        PlanetData& pd = world_planets[i];
        float dist = Vector3Distance(playerPos, pd.center);

        float assetLoadDist = pd.gravity_radius * 3.0f + 5000.0f;
        float assetUnloadDist = pd.gravity_radius * 5.0f + 15000.0f;

        if (dist <= assetLoadDist)
        {
            RequestPlanetAssetsAsync(i);
        }
        else if (dist > assetUnloadDist && pd.assets_loaded && !pd.assets_loading)
        {
            if (pd.far_2d_tex.id != 0 && pd.far_2d_tex.id != fallbackGrayTex.id)
            {
                UnloadTexture(pd.far_2d_tex);
            }
            if (pd.mid_3d_model.meshCount > 0)
            {
                UnloadModel(pd.mid_3d_model);
            }
            if (pd.block_model.meshCount > 0)
            {
                UnloadModel(pd.block_model);
            }

            pd.far_2d_tex = { 0 };
            pd.mid_3d_model = { 0 };
            pd.block_model = { 0 };
            pd.assets_loaded = false;
        }

        // Фоновая генерация и полная выгрузка икосферы и рудных жил
        float detailExitDist = pd.gravity_radius + std::max(200.0f, pd.sea_level_radius * 0.05f);
        float genTriggerDist = pd.gravity_radius + std::max(1200.0f, pd.sea_level_radius * 0.25f);
        float fullUnloadDist = genTriggerDist * 1.5f;

        if (dist <= genTriggerDist)
        {
            bool needStartGen = false;
            bool isBuilt = false;
            {
                std::lock_guard<std::mutex> lock(*pd.data_mutex);
                isBuilt = pd.surface_built;
                if (!pd.surface_built && !pd.surface_building)
                {
                    pd.surface_building = true;
                    needStartGen = true;
                }
            }

            if (needStartGen)
            {
                auto genJob = [&pd]() {
                    BuildPlanetIcosphere(pd);
                    BuildPlanetOres(pd);
                    for (size_t m = 0; m < pd.macro_chunks.size(); m++)
                    {
                        RebuildMacroChunkTransformsWorker(pd, m);
                    }
                    std::lock_guard<std::mutex> lock(*pd.data_mutex);
                    pd.surface_built = true;
                    pd.surface_building = false;
                };

                if (g_jobSystem.IsInitialized())
                {
                    g_jobSystem.Enqueue([genJob](size_t) { genJob(); });
                }
                else
                {
                    genJob();
                }
            }
            else if (isBuilt)
            {
                // Фоновая пересборка только тех макро-чанков, в которых изменились блоки (dirty == true)
                for (size_t m = 0; m < pd.macro_chunks.size(); m++)
                {
                    PlanetMacroChunk& mc = pd.macro_chunks[m];
                    bool needRebuild = false;
                    {
                        std::lock_guard<std::mutex> lock(*mc.transforms_mutex);
                        if (mc.dirty && !mc.rebuilding)
                        {
                            mc.rebuilding = true;
                            needRebuild = true;
                        }
                    }

                    if (needRebuild)
                    {
                        if (g_jobSystem.IsInitialized())
                        {
                            g_jobSystem.Enqueue([&pd, m](size_t) {
                                RebuildMacroChunkTransformsWorker(pd, m);
                            });
                        }
                        else
                        {
                            RebuildMacroChunkTransformsWorker(pd, m);
                        }
                    }
                }
            }
        }
        else if (dist > fullUnloadDist)
        {
            // Полная выгрузка воксельной геометрии и руд в дальнем космосе с сохранением RLE-раскопок
            std::lock_guard<std::mutex> lock(*pd.data_mutex);
            if (pd.surface_built && !pd.surface_building)
            {
                bool anyChunkRebuilding = false;
                for (size_t m = 0; m < pd.macro_chunks.size(); m++)
                {
                    std::lock_guard<std::mutex> tLock(*pd.macro_chunks[m].transforms_mutex);
                    if (pd.macro_chunks[m].rebuilding)
                    {
                        anyChunkRebuilding = true;
                        break;
                    }
                }

                if (!anyChunkRebuilding)
                {
                    // 1. Сохраняем все выкопанные игроком тоннели обратно в pd.pending_rle_mods
                    for (size_t m = 0; m < pd.macro_chunks.size(); m++)
                    {
                        PlanetMacroChunk& mc = pd.macro_chunks[m];
                        if (!mc.has_modifications) continue;

                        for (size_t c = 0; c < mc.min_dug_layers.size(); c++)
                        {
                            if (mc.min_dug_layers[c] >= 0)
                            {
                                uint32_t gid = PackPlanetTriId((uint32_t)m, (uint32_t)c);
                                pd.pending_rle_mods[gid] = { mc.min_dug_layers[c], std::move(mc.rle_columns[c]) };
                            }
                        }
                    }

                    // 2. Полностью освобождаем память чанков и рудных узлов
                    pd.macro_chunks.clear();
                    pd.macro_chunks.shrink_to_fit();

                    pd.spawned_ores.clear();
                    pd.spawned_ores.shrink_to_fit();

                    pd.surface_built = false;
                    pd.ores_built = false;

                    if (current_dig_planet == i)
                    {
                        ResetPlanetDigTarget();
                    }
                }
            }
        }
        else if (dist > detailExitDist + 500.0f)
        {
            // Промежуточная зона: освобождаем только буферы матриц инстансинга, оставляя геометрию для быстрой пересборки
            bool isBuilt = false;
            {
                std::lock_guard<std::mutex> lock(*pd.data_mutex);
                isBuilt = pd.surface_built;
            }

            if (isBuilt)
            {
                for (size_t m = 0; m < pd.macro_chunks.size(); m++)
                {
                    PlanetMacroChunk& mc = pd.macro_chunks[m];
                    std::lock_guard<std::mutex> lock(*mc.transforms_mutex);
                    if (mc.rebuilding) continue;

                    bool hadMatrices = false;
                    for (int k = 0; k < 5; k++)
                    {
                        if (mc.front_transforms[k].capacity() > 0)
                        {
                            mc.front_transforms[k].clear();
                            mc.front_transforms[k].shrink_to_fit();
                            hadMatrices = true;
                        }
                        if (mc.back_transforms[k].capacity() > 0)
                        {
                            mc.back_transforms[k].clear();
                            mc.back_transforms[k].shrink_to_fit();
                            hadMatrices = true;
                        }
                    }
                    if (hadMatrices)
                    {
                        mc.dirty = true;
                    }
                }
            }
        }
    }
}
extern float Perlin3D(float x, float y, float z, int seed);
extern Shader instancingShader;

static PlanetCellCoord current_dig_target = { 0xFFFFFFFF, 0xFFFF };

static void EnsurePrismFallback()
{
    if (fallbackPrismModel.meshCount > 0) return;

    Mesh mesh = { 0 };
    mesh.triangleCount = 8;
    mesh.vertexCount = 24;
    mesh.vertices = (float*)MemAlloc(mesh.vertexCount * 3 * sizeof(float));
    mesh.normals = (float*)MemAlloc(mesh.vertexCount * 3 * sizeof(float));
    mesh.texcoords = (float*)MemAlloc(mesh.vertexCount * 2 * sizeof(float));

    // Правильный равносторонний треугольник с центром в (0, 0, 0): сумма X = 1.0 - 0.5 - 0.5 = 0!
    std::array<Vector3, 3> p = {{
        {  1.0f, 0.0f,  0.0f },
        { -0.5f, 0.0f,  0.8660254f },
        { -0.5f, 0.0f, -0.8660254f }
    }};
    std::array<Vector3, 3> b = {{
        { p[0].x, -0.5f, p[0].z }, { p[1].x, -0.5f, p[1].z }, { p[2].x, -0.5f, p[2].z }
    }};
    std::array<Vector3, 3> t = {{
        { p[0].x,  0.5f, p[0].z }, { p[1].x,  0.5f, p[1].z }, { p[2].x,  0.5f, p[2].z }
    }};

    int vIdx = 0;
    auto pushTri = [&](Vector3 a, Vector3 c1, Vector3 c2, Vector3 n) {
        std::array<Vector3, 3> pts = {{ a, c1, c2 }};
        for (int k = 0; k < 3; k++)
        {
            mesh.vertices[vIdx * 3 + 0] = pts[k].x;
            mesh.vertices[vIdx * 3 + 1] = pts[k].y;
            mesh.vertices[vIdx * 3 + 2] = pts[k].z;
            mesh.normals[vIdx * 3 + 0] = n.x;
            mesh.normals[vIdx * 3 + 1] = n.y;
            mesh.normals[vIdx * 3 + 2] = n.z;
            mesh.texcoords[vIdx * 2 + 0] = (k == 1) ? 1.0f : 0.0f;
            mesh.texcoords[vIdx * 2 + 1] = (k == 2) ? 1.0f : 0.0f;
            vIdx++;
        }
    };

    pushTri(t[0], t[1], t[2], { 0.0f, 1.0f, 0.0f });
    pushTri(b[0], b[2], b[1], { 0.0f, -1.0f, 0.0f });
    for (int s = 0; s < 3; s++)
    {
        int next = (s + 1) % 3;
        Vector3 sideN = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(b[next], b[s]), Vector3Subtract(t[s], b[s])));
        pushTri(b[s], b[next], t[next], sideN);
        pushTri(b[s], t[next], t[s], sideN);
    }

    UploadMesh(&mesh, false);
    fallbackPrismModel = LoadModelFromMesh(mesh);
    fallbackPrismModel.materials[0].maps[MATERIAL_MAP_DIFFUSE].texture = fallbackGrayTex;
    fallbackPrismModel.materials[0].maps[MATERIAL_MAP_DIFFUSE].color = GRAY;
}

static void SubdivideIco(const Vector3& a, const Vector3& b, const Vector3& c, int depth, std::vector<PlanetTriFace>& outFaces)
{
    if (depth <= 0)
    {
        PlanetTriFace f;
        f.v0 = a;
        f.v1 = b;
        f.v2 = c;
        f.normal = Vector3Normalize(Vector3Add(Vector3Add(a, b), c));
        outFaces.push_back(f);
        return;
    }

    Vector3 ab = Vector3Normalize(Vector3Scale(Vector3Add(a, b), 0.5f));
    Vector3 bc = Vector3Normalize(Vector3Scale(Vector3Add(b, c), 0.5f));
    Vector3 ca = Vector3Normalize(Vector3Scale(Vector3Add(c, a), 0.5f));

    SubdivideIco(a, ab, ca, depth - 1, outFaces);
    SubdivideIco(b, bc, ab, depth - 1, outFaces);
    SubdivideIco(c, ca, bc, depth - 1, outFaces);
    SubdivideIco(ab, bc, ca, depth - 1, outFaces);
}

static int ComputePlanetSurfaceLayerAtDir(const PlanetData& pd, Vector3 dir)
{
    int baseLayers = std::max(1, (int)std::round((pd.sea_level_radius - pd.bedrock_radius) / pd.layer_height));
    const PlanetBlockType* surfBlk = GetPlanetBlockTypeById(pd.layer_block_ids[0]);
    float surfFreq = surfBlk ? std::max(0.2f, surfBlk->noise_freq) : 1.0f;
    float surfMult = surfBlk ? std::max(0.2f, surfBlk->noise_mult) : 1.0f;

    int seed = world_seed + pd.id * 131;
    float f1 = 1.35f * surfFreq;
    float n1 = Perlin3D(dir.x * f1, dir.y * f1, dir.z * f1, seed);
    float n2 = Perlin3D(dir.x * f1 * 2.1f, dir.y * f1 * 2.1f, dir.z * f1 * 2.1f, seed + 71);

    float ridge = 1.0f - std::fabs(n2);
    float combined = n1 * 0.70f + (ridge - 0.5f) * 0.60f;
    int deltaLayers = (int)std::round(combined * 5.0f * surfMult);

    return std::max(1, baseLayers + deltaLayers);
}

static void BuildPlanetIcosphere(PlanetData& pd)
{
    if (pd.surface_built) return;
    pd.macro_chunks.clear();

    const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;
    std::array<Vector3, 12> baseV = {{
        Vector3Normalize({ -1,  t,  0 }), Vector3Normalize({  1,  t,  0 }), Vector3Normalize({ -1, -t,  0 }), Vector3Normalize({  1, -t,  0 }),
        Vector3Normalize({  0, -1,  t }), Vector3Normalize({  0,  1,  t }), Vector3Normalize({  0, -1, -t }), Vector3Normalize({  0,  1, -t }),
        Vector3Normalize({  t,  0, -1 }), Vector3Normalize({  t,  0,  1 }), Vector3Normalize({ -t,  0, -1 }), Vector3Normalize({ -t,  0,  1 })
    }};

    static const std::array<std::array<int, 3>, 20> baseIdx = {{
        {0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11},
        {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
        {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9},
        {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}
    }};

    std::vector<PlanetTriFace> macroFaces;
    for (int i = 0; i < 20; i++)
    {
        SubdivideIco(baseV[baseIdx[i][0]], baseV[baseIdx[i][1]], baseV[baseIdx[i][2]], 1, macroFaces);
    }

    int baseLayers = std::max(1, (int)std::round((pd.sea_level_radius - pd.bedrock_radius) / pd.layer_height));
    int detailDepth = std::max(1, pd.subdivisions) + 1;

    pd.macro_chunks.resize(macroFaces.size());
    for (size_t m = 0; m < macroFaces.size(); m++)
    {
        PlanetMacroChunk& mc = pd.macro_chunks[m];
        mc.center_dir = macroFaces[m].normal;
        float d0 = Vector3DotProduct(mc.center_dir, macroFaces[m].v0);
        float d1 = Vector3DotProduct(mc.center_dir, macroFaces[m].v1);
        float d2 = Vector3DotProduct(mc.center_dir, macroFaces[m].v2);
        float minDot = std::min({ d0, d1, d2 });
        mc.angular_radius = std::acos(Clamp(minDot, -1.0f, 1.0f)) + 0.06f;

        SubdivideIco(macroFaces[m].v0, macroFaces[m].v1, macroFaces[m].v2, detailDepth, mc.cells);

        const PlanetBlockType* surfBlk = GetPlanetBlockTypeById(pd.layer_block_ids[0]);
        float surfFreq = surfBlk ? std::max(0.2f, surfBlk->noise_freq) : 1.0f;
        float surfMult = surfBlk ? std::max(0.2f, surfBlk->noise_mult) : 1.0f;

        for (size_t c = 0; c < mc.cells.size(); c++)
        {
            Vector3 n = mc.cells[c].normal;
            int seed = world_seed + pd.id * 131;

            // Широкие плавные горные массивы (низкая пространственная частота без мелкозернистого шума)
            float f1 = 1.35f * surfFreq;
            float n1 = Perlin3D(n.x * f1, n.y * f1, n.z * f1, seed);
            float n2 = Perlin3D(n.x * f1 * 2.1f, n.y * f1 * 2.1f, n.z * f1 * 2.1f, seed + 71);

            // Плавное возвышение хребтов (без резких скачков между соседними треугольниками)
            float ridge = 1.0f - std::fabs(n2);
            float combined = n1 * 0.70f + (ridge - 0.5f) * 0.60f;

            int deltaLayers = (int)std::round(combined * 5.0f * surfMult);
            mc.cells[c].surface_layer = std::max(1, baseLayers + deltaLayers);
        }



    }

    // Единое связывание всех 3 боковых соседей по всей планете (включая стыки макро-чанков)
    struct EdgeKey
    {
        int64_t x, y, z;
        bool operator==(const EdgeKey& o) const { return x == o.x && y == o.y && z == o.z; }
    };
    struct EdgeKeyHash
    {
        size_t operator()(const EdgeKey& k) const
        {
            return ((size_t)k.x * 73856093u) ^ ((size_t)k.y * 19349663u) ^ ((size_t)k.z * 83492791u);
        }
    };
    auto makeEdgeKey = [](const Vector3& a, const Vector3& b) -> EdgeKey {
        Vector3 mid = Vector3Scale(Vector3Add(a, b), 0.5f);
        return { (int64_t)std::llround(mid.x * 100000.0), (int64_t)std::llround(mid.y * 100000.0), (int64_t)std::llround(mid.z * 100000.0) };
    };

    std::unordered_map<EdgeKey, std::pair<int, int>, EdgeKeyHash> edgeOwners;
    for (size_t m = 0; m < pd.macro_chunks.size(); m++)
    {
        PlanetMacroChunk& mc = pd.macro_chunks[m];
        for (size_t c = 0; c < mc.cells.size(); c++)
        {
            PlanetTriFace& cell = mc.cells[c];
            std::array<Vector3, 3> verts = {{ cell.v0, cell.v1, cell.v2 }};
            for (int e = 0; e < 3; e++)
            {
                EdgeKey ek = makeEdgeKey(verts[e], verts[(e + 1) % 3]);
                auto it = edgeOwners.find(ek);
                if (it == edgeOwners.end())
                {
                    edgeOwners[ek] = { (int)m, (int)c };
                }
                else
                {
                    int om = it->second.first;
                    int oc = it->second.second;
                    cell.neighbor_macros[e] = om;
                    cell.neighbors[e] = oc;

                    PlanetTriFace& otherCell = pd.macro_chunks[om].cells[oc];
                    for (int oe = 0; oe < 3; oe++)
                    {
                        if (otherCell.neighbors[oe] == -1)
                        {
                            std::array<Vector3, 3> overts = {{ otherCell.v0, otherCell.v1, otherCell.v2 }};
                            if (makeEdgeKey(overts[oe], overts[(oe + 1) % 3]) == ek)
                            {
                                otherCell.neighbor_macros[oe] = (int)m;
                                otherCell.neighbors[oe] = (int)c;
                                break;
                            }
                        }
                    }
                }
            }
        }
    }

        // Лёгкое сглаживание высот по 3 соседям, чтобы убрать одиночные торчащие пики и сделать склоны плавными
    std::vector<std::vector<int>> smoothedHeights(pd.macro_chunks.size());
    for (size_t m = 0; m < pd.macro_chunks.size(); m++)
    {
        PlanetMacroChunk& mc = pd.macro_chunks[m];
        smoothedHeights[m].resize(mc.cells.size());
        for (size_t c = 0; c < mc.cells.size(); c++)
        {
            const PlanetTriFace& cell = mc.cells[c];
            int sum = cell.surface_layer * 2;
            int weight = 2;
            for (int n = 0; n < 3; n++)
            {
                int nIdx = cell.neighbors[n];
                int nMacro = cell.neighbor_macros[n];
                if (nIdx >= 0 && nMacro >= 0)
                {
                    sum += pd.macro_chunks[nMacro].cells[nIdx].surface_layer;
                    weight += 1;
                }
            }
            smoothedHeights[m][c] = (int)std::round((float)sum / (float)weight);
        }
    }
    for (size_t m = 0; m < pd.macro_chunks.size(); m++)
    {
        for (size_t c = 0; c < pd.macro_chunks[m].cells.size(); c++)
        {
            pd.macro_chunks[m].cells[c].surface_layer = smoothedHeights[m][c];
        }
    }
    for (auto& kv : pd.pending_rle_mods)
    {
     uint32_t mIdx = UnpackPlanetMacroIdx(kv.first);
     uint32_t cIdx = UnpackPlanetCellIdx(kv.first);

        if (mIdx < pd.macro_chunks.size() && cIdx < pd.macro_chunks[mIdx].cells.size())
        {
            PlanetMacroChunk& mc = pd.macro_chunks[mIdx];
            if (!mc.has_modifications)
            {
                mc.has_modifications = true;
                mc.min_dug_layers.assign(mc.cells.size(), -1);
                mc.rle_columns.resize(mc.cells.size());
            }
            mc.min_dug_layers[cIdx] = kv.second.first;
            mc.rle_columns[cIdx] = std::move(kv.second.second);
        }
    }
    pd.pending_rle_mods.clear();

    // Первичная расстановка флагов exposed_layers для ВСЕХ дышащих слоёв (верхняя крышка + все открытые боковые обрывы)
    for (size_t m = 0; m < pd.macro_chunks.size(); m++)
    {
        PlanetMacroChunk& mc = pd.macro_chunks[m];
        for (size_t c = 0; c < mc.cells.size(); c++)
        {
            PlanetTriFace& cell = mc.cells[c];
            int surf = cell.surface_layer;
            cell.exposed_layers.assign((size_t)(surf + 1), 0);

            // Самый верхний слой всегда контактирует с воздухом
            SetLayerExposed(cell, surf, true);

            // Находим минимальную высоту среди 3 боковых соседей — все слои от surf вниз до minNeighborSurf дышат сбоку
            int minNeighborSurf = surf;
            for (int n = 0; n < 3; n++)
            {
                int nIdx = cell.neighbors[n];
                int nMacro = cell.neighbor_macros[n];
                if (nIdx >= 0 && nMacro >= 0)
                {
                    int nSurf = pd.macro_chunks[nMacro].cells[nIdx].surface_layer;
                    if (nSurf < minNeighborSurf) minNeighborSurf = nSurf;
                }
                else
                {
                    minNeighborSurf = 0;
                }
            }

            // Проверяем все потенциально дышащие слои на склоне (с запасом -1 слой на кривизну сферы)
            int endL = std::max(0, minNeighborSurf - 1);
            for (int l = surf - 1; l >= endL; l--)
            {
                UpdateSingleCellLayerExposure(pd, (int)m, (int)c, l);
            }
        }
        mc.dirty = true;
    }

}

static Matrix MakePlanetCellMatrix(const PlanetData& pd, const PlanetTriFace& cell, int layer)
{
    float innerR = pd.bedrock_radius + (float)layer * pd.layer_height;
    float outerR = innerR + pd.layer_height;

    // Растягиваем высоту блока в 2 раза вниз от верхней крышки outerR (убирает зазоры по высоте)
    float cosSlope = Clamp(Vector3DotProduct(cell.normal, cell.v0), 0.5f, 1.0f);
    float visualHeight = pd.layer_height * 2.0f;
    float radialHeight = (visualHeight / cosSlope) * 1.02f;

    Vector3 w0 = Vector3Scale(cell.v0, outerR);
    Vector3 w1 = Vector3Scale(cell.v1, outerR);
    Vector3 w2 = Vector3Scale(cell.v2, outerR);

    Vector3 topCentroid = Vector3Scale(Vector3Add(Vector3Add(w0, w1), w2), 1.0f / 3.0f);

    const float scale = 1.02f;

    Vector3 rawX = Vector3Scale(Vector3Subtract(w0, topCentroid), scale);
    Vector3 rawZ = Vector3Scale(Vector3Subtract(w1, w2), 0.577350269f * scale);

    // Поворот на -30° для точного совпадения вершин призм с треугольной сеткой икосферы
    const float c30 = 0.8660254f;
    const float s30 = 0.5f;
    Vector3 axisX = Vector3Subtract(Vector3Scale(rawX, c30), Vector3Scale(rawZ, s30));
    Vector3 axisZ = Vector3Add(Vector3Scale(rawZ, c30), Vector3Scale(rawX, s30));
    Vector3 axisY = Vector3Scale(cell.normal, radialHeight);

    // Опускаем центр на половину растянутой высоты (visualHeight * 0.5 = pd.layer_height),
    // чтобы верхняя крышка призмы осталась строго на outerR
    Vector3 midCenterOffset = Vector3Subtract(topCentroid, Vector3Scale(cell.normal, visualHeight * 0.5f));
    Vector3 worldPos = Vector3Add(pd.center, midCenterOffset);

    Matrix mat = {
        axisX.x, axisY.x, axisZ.x, worldPos.x,
        axisX.y, axisY.y, axisZ.y, worldPos.y,
        axisX.z, axisY.z, axisZ.z, worldPos.z,
        0.0f,    0.0f,    0.0f,    1.0f
    };

    return mat;
}

static int ResolvePlanetCellLayerSlot(const PlanetData& pd, const PlanetTriFace& cell, int layer, int surfLayer)
{
    int depthFromSurface = surfLayer - layer;
    if (depthFromSurface == 0) return 0; // 1) Самый верхний слой (дёрн)

    // 2) 3-4 блока под ним (земля) с учётом коэффициента шума
    const PlanetBlockType* dirtType = GetPlanetBlockTypeById(pd.layer_block_ids.at(1));
    float dirtFreq = dirtType ? dirtType->noise_freq : 1.0f;
    float dirtNoise = Perlin3D(cell.normal.x * 12.0f * dirtFreq, cell.normal.y * 12.0f * dirtFreq, cell.normal.z * 12.0f * dirtFreq, world_seed + 11);
    int dirtThickness = (dirtNoise > 0.0f) ? 4 : 3;
    if (depthFromSurface <= dirtThickness) return 1;

    // 4) Уплотнённый камень перед бедроком (~15 блоков до бедрока)
    const PlanetBlockType* deepType = GetPlanetBlockTypeById(pd.layer_block_ids.at(3));
    float deepFreq = deepType ? deepType->noise_freq : 1.0f;
    float deepNoise = Perlin3D(cell.normal.x * 8.0f * deepFreq, cell.normal.y * 8.0f * deepFreq, cell.normal.z * 8.0f * deepFreq, world_seed + 22);
    int deepThickness = 15 + (int)std::round(deepNoise * 2.0f);
    if (layer < deepThickness) return 3;

    // 5) Редкие вкрапления в толще камня (по 3D-шуму и коэффициенту распространённости prevalence)
    const PlanetBlockType* inclType = GetPlanetBlockTypeById(pd.layer_block_ids.at(4));
    if (inclType != nullptr && inclType->id != 0 && inclType->prevalence > 0.001f)
    {
        float f = std::max(0.1f, inclType->noise_freq) * 0.04f;
        float r = pd.bedrock_radius + ((float)layer + 0.5f) * pd.layer_height;
        Vector3 wp = Vector3Scale(cell.normal, r);
        float nVal = (Perlin3D(wp.x * f, wp.y * f, wp.z * f, world_seed + 33) + 1.0f) * 0.5f; // 0..1
        if (nVal > (1.0f - Clamp(inclType->prevalence, 0.0f, 1.0f)))
        {
            return 4;
        }
    }

    // 3) Остальной обычный камень
    return 2;
}

static void RebuildMacroChunkTransformsWorker(PlanetData& pd, size_t mIdx)
{
    PlanetMacroChunk& mc = pd.macro_chunks[mIdx];
    for (int k = 0; k < 5; k++) mc.back_transforms[k].clear();

    for (size_t c = 0; c < mc.cells.size(); c++)
    {
        const PlanetTriFace& cell = mc.cells[c];
        if (cell.exposed_layers.empty()) continue;

        int surf = cell.surface_layer;
        for (int l = 0; l < (int)cell.exposed_layers.size(); l++)
        {
            if (cell.exposed_layers[l] == 0) continue;

            int slotIdx = ResolvePlanetCellLayerSlot(pd, cell, l, surf);
            mc.back_transforms[slotIdx].push_back(MakePlanetCellMatrix(pd, cell, l));
        }
    }

    // Короткий swap буферов для потокобезопасной передачи данных в рендер
    {
        std::lock_guard<std::mutex> lock(*mc.transforms_mutex);
        for (int k = 0; k < 5; k++)
        {
            mc.front_transforms[k].swap(mc.back_transforms[k]);
        }
        mc.dirty = false;
        mc.rebuilding = false;
    }
}

static uint32_t PlanetHashU32(int x, int y, int z, int seed)
{
    uint32_t h = (uint32_t)(x * 374761393 + y * 668265263 + z * 2147483647 + seed * 1274126177);
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static void BuildPlanetOres(PlanetData& pd)
{
    if (pd.ores_built) return;
    pd.spawned_ores.clear();

    if (pd.planet_ore_ids.empty()) return;

    float crustThickness = pd.sea_level_radius - pd.bedrock_radius;
    if (crustThickness <= 10.0f) return;

    // Шаг сетки 160м, чтобы жилы гарантированно попадались при раскопках в коре планеты
    const float gridStep = 160.0f;
    int maxSteps = (int)std::ceil(pd.sea_level_radius / gridStep);
    uint32_t nextNodeId = 1;

    for (int gx = -maxSteps; gx <= maxSteps; gx++)
    {
        for (int gy = -maxSteps; gy <= maxSteps; gy++)
        {
            for (int gz = -maxSteps; gz <= maxSteps; gz++)
            {
                Vector3 localPos = { gx * gridStep, gy * gridStep, gz * gridStep };
                float rDist = Vector3Length(localPos);
                if (rDist <= pd.bedrock_radius + 4.0f || rDist >= pd.sea_level_radius - 2.0f) continue;

                float rRatio = (rDist - pd.bedrock_radius) / crustThickness;

                for (size_t oIdx = 0; oIdx < pd.planet_ore_ids.size(); oIdx++)
                {
                    const PlanetOreType* oreInfo = GetPlanetOreTypeById(pd.planet_ore_ids[oIdx]);
                    if (!oreInfo) continue;
                    if (rRatio < oreInfo->min_radius_ratio || rRatio > oreInfo->max_radius_ratio) continue;

                    float f = std::max(0.001f, oreInfo->noise_freq) * 0.015f;
                    float nVal = Perlin3D(localPos.x * f, localPos.y * f, localPos.z * f, world_seed + pd.id * 977 + (int)oreInfo->id * 53);
                    float score = ((nVal + 1.0f) * 0.5f) * oreInfo->vein_mult;

                    if (score < 0.55f) continue;

                    uint32_t baseHash = PlanetHashU32(gx, gy, gz, world_seed + (int)oreInfo->id * 719);
                    if ((baseHash % 100u) > 45u) continue;

                    // Детерминированное смещение центра 1-го шара внутри ячейки сетки
                    float jx = ((float)(PlanetHashU32(gx, gy, gz, 101) % 1000u) / 1000.0f - 0.5f) * (gridStep * 0.6f);
                    float jy = ((float)(PlanetHashU32(gx, gy, gz, 202) % 1000u) / 1000.0f - 0.5f) * (gridStep * 0.6f);
                    float jz = ((float)(PlanetHashU32(gx, gy, gz, 303) % 1000u) / 1000.0f - 0.5f) * (gridStep * 0.6f);
                    Vector3 centerWorld = Vector3Add(pd.center, Vector3Add(localPos, { jx, jy, jz }));

                    // 1. Центральный шар
                    uint32_t cId = nextNodeId++;
                    if (pd.removed_ores.find(cId) == pd.removed_ores.end())
                    {
                        pd.spawned_ores.push_back({ cId, oreInfo->id, centerWorld, oreInfo->center_radius, oreInfo->center_hp, oreInfo->center_hp });
                    }

                    // 2. До 4 орбитальных шаров со случайными детерминированными углами по всем осям
                    for (size_t s = 0; s < oreInfo->satellites.size(); s++)
                    {
                        const PlanetOreSatellite& sat = oreInfo->satellites[s];
                        uint32_t sId = nextNodeId++;
                        if (pd.removed_ores.find(sId) != pd.removed_ores.end()) continue;

                        uint32_t hAng1 = PlanetHashU32(gx + (int)s * 13, gy, gz, world_seed + 404);
                        uint32_t hAng2 = PlanetHashU32(gx, gy + (int)s * 17, gz, world_seed + 505);
                        uint32_t hJit  = PlanetHashU32(gx, gy, gz + (int)s * 19, world_seed + 606);

                        float yaw = ((float)(hAng1 % 3600u) / 3600.0f) * 2.0f * PI;
                        float pitch = (((float)(hAng2 % 2000u) / 1000.0f) - 1.0f) * (PI * 0.5f);
                        float jitter = (((float)(hJit % 2000u) / 1000.0f) - 1.0f) * sat.noise_jitter;
                        float dist = std::max(0.5f, sat.dist_from_center + jitter);

                        Vector3 dir = {
                            std::cos(pitch) * std::cos(yaw),
                            std::sin(pitch),
                            std::cos(pitch) * std::sin(yaw)
                        };
                        Vector3 satPos = Vector3Add(centerWorld, Vector3Scale(dir, dist));

                        pd.spawned_ores.push_back({ sId, oreInfo->id, satPos, sat.radius, sat.hp, sat.hp });
                    }

                    break; // Одна жила на ячейку сетки
                }
            }
        }
    }
}

void DrawPlanetsFarAndMid(const Camera3D& cam)
{
    EnsurePlanetFallbacks();
    EnsurePrismFallback();
    Vector3 camForward = Vector3Normalize(Vector3Subtract(cam.target, cam.position));

    const float maxFarPlanetDist = 100000000.0f; // 100 000 км = 100 000 000 м

    Vector3 camRight = Vector3Normalize(Vector3CrossProduct(camForward, cam.up));
    Vector3 camUp = Vector3CrossProduct(camRight, camForward);

    for (size_t i = 0; i < world_planets.size(); i++)
    {
        PlanetData& pd = world_planets[i];
        Vector3 toCenter = Vector3Subtract(pd.center, cam.position);
        float dist = Vector3Length(toCenter);

        if (dist > maxFarPlanetDist + pd.sea_level_radius) continue;
        if (dist > pd.sea_level_radius && Vector3DotProduct(camForward, toCenter) < -pd.sea_level_radius) continue;

        // Граница перехода из вокселей в 3D-модель (~200м+ за зоной влияния в зависимости от размера планеты)
        float detailExitDist = pd.gravity_radius + std::max(200.0f, pd.sea_level_radius * 0.05f);
        // Граница перехода из 3D-модели в 2D-картинку (зона влияния * 2)
        float midModelExitDist = pd.gravity_radius * 2.0f;

        // Уровень 1 (Дальний: от gravity_radius * 2 до 100 000 км): 2D-спрайт по осям камеры (не плющится при любом наклоне!)
        if (dist > midModelExitDist)
        {
            Texture2D tex = (pd.assets_loaded && pd.far_2d_tex.id != 0) ? pd.far_2d_tex : fallbackGrayTex;
            Color tint = (tex.id == fallbackGrayTex.id) ? GRAY : WHITE;

            Vector3 toCamDir = Vector3Normalize(Vector3Subtract(cam.position, pd.center));
            Vector3 qRight = Vector3Normalize(Vector3CrossProduct(cam.up, toCamDir));
            if (Vector3LengthSqr(qRight) < 0.001f) qRight = camRight;
            Vector3 qUp = Vector3Normalize(Vector3CrossProduct(toCamDir, qRight));

            float halfSize = pd.sea_level_radius;
            Vector3 v0 = Vector3Add(Vector3Subtract(pd.center, Vector3Scale(qRight, halfSize)), Vector3Scale(qUp, -halfSize));
            Vector3 v1 = Vector3Add(Vector3Add(pd.center, Vector3Scale(qRight, halfSize)), Vector3Scale(qUp, -halfSize));
            Vector3 v2 = Vector3Add(Vector3Add(pd.center, Vector3Scale(qRight, halfSize)), Vector3Scale(qUp, halfSize));
            Vector3 v3 = Vector3Add(Vector3Subtract(pd.center, Vector3Scale(qRight, halfSize)), Vector3Scale(qUp, halfSize));

            rlDisableBackfaceCulling();
            rlSetTexture(tex.id);
            rlBegin(RL_QUADS);
                rlColor4ub(tint.r, tint.g, tint.b, tint.a);
                rlTexCoord2f(0.0f, 1.0f); rlVertex3f(v0.x, v0.y, v0.z);
                rlTexCoord2f(1.0f, 1.0f); rlVertex3f(v1.x, v1.y, v1.z);
                rlTexCoord2f(1.0f, 0.0f); rlVertex3f(v2.x, v2.y, v2.z);
                rlTexCoord2f(0.0f, 0.0f); rlVertex3f(v3.x, v3.y, v3.z);
            rlEnd();
            rlSetTexture(0);
            rlEnableBackfaceCulling();
        }
        // Уровень 2 (Средний: от detailExitDist до gravity_radius * 2): заготовленная 3D-модель планеты
        else if (dist > detailExitDist)
        {
            if (pd.assets_loaded && pd.mid_3d_model.meshCount > 0)
            {
                BoundingBox bb = GetModelBoundingBox(pd.mid_3d_model);
                float maxExtent = std::max({ bb.max.x - bb.min.x, bb.max.y - bb.min.y, bb.max.z - bb.min.z });
                float modelScale = (maxExtent > 0.0001f) ? ((pd.sea_level_radius * 2.0f) / maxExtent) : pd.sea_level_radius;
                DrawModel(pd.mid_3d_model, pd.center, modelScale, WHITE);
            }
            else if (fallbackPlanetSphere.meshCount > 0)
            {
                DrawModel(fallbackPlanetSphere, pd.center, pd.sea_level_radius, GRAY);
            }
        }
        // Уровень 3 (Детальный: внутри зоны влияния + ~200м): только чтение готовых буферов без генерации в главном потоке
        else
        {
            if (fallbackPlanetSphere.meshCount > 0)
            {
                DrawModel(fallbackPlanetSphere, pd.center, pd.bedrock_radius, DARKGRAY);
            }

            bool isBuilt = false;
            {
                std::lock_guard<std::mutex> lock(*pd.data_mutex);
                isBuilt = pd.surface_built;
            }
            if (!isBuilt) continue;

            Vector3 playerDir = (dist > 0.001f) ? Vector3Scale(Vector3Subtract(cam.position, pd.center), 1.0f / dist) : Vector3{ 0.0f, 1.0f, 0.0f };
            float ratio = Clamp(pd.bedrock_radius / std::max(pd.bedrock_radius, dist), 0.0f, 1.0f);
            float horizonAngle = std::acos(ratio) + 0.15f;

            float aspect = (GetScreenHeight() > 0) ? ((float)GetScreenWidth() / (float)GetScreenHeight()) : 1.77f;
            float halfFovRad = (cam.fovy * 0.5f * DEG2RAD) * std::max(1.0f, aspect) + 0.12f;

            Model activeBlockModel = (pd.assets_loaded && pd.block_model.meshCount > 0 && pd.block_model.meshes != nullptr && pd.block_model.materials != nullptr && pd.block_model.materialCount > 0)
                ? pd.block_model
                : fallbackPrismModel;

            if (activeBlockModel.meshCount == 0 || activeBlockModel.meshes == nullptr || activeBlockModel.materials == nullptr) continue;

            // Готовим 5 материалов — по одному на каждый из 5 слоёв породы (с серой заглушкой при отсутствии текстуры)
            std::array<Material, 5> layerMats;
            for (int k = 0; k < 5; k++)
            {
                layerMats[k] = activeBlockModel.materials[0];
                if (instancingShader.id != 0) layerMats[k].shader = instancingShader;
                const PlanetBlockType* bt = GetPlanetBlockTypeById(pd.layer_block_ids[k]);
                Texture2D layerTex = (bt && bt->tex.id != 0) ? bt->tex : fallbackGrayTex;
                layerMats[k].maps[MATERIAL_MAP_DIFFUSE].texture = layerTex;
                layerMats[k].maps[MATERIAL_MAP_DIFFUSE].color = (layerTex.id == fallbackGrayTex.id) ? Color{ (unsigned char)(110 + k * 15), (unsigned char)(110 + k * 15), (unsigned char)(115 + k * 15), 255 } : WHITE;
            }

            if (instancingShader.id != 0)
            {
                int locPos = GetShaderLocation(instancingShader, "camPos");
                int locDir = GetShaderLocation(instancingShader, "camDir");
                if (locPos != -1) SetShaderValue(instancingShader, locPos, &cam.position, SHADER_UNIFORM_VEC3);
                if (locDir != -1) SetShaderValue(instancingShader, locDir, &camForward, SHADER_UNIFORM_VEC3);
            }

            float effectiveRenderDist = std::min((float)game_settings.chunk_render_radius * CHUNK_SIZE_METERS, 1500.0f);

            rlEnableBackfaceCulling();

            for (size_t m = 0; m < pd.macro_chunks.size(); m++)
            {
                PlanetMacroChunk& mc = pd.macro_chunks[m];

                // 1) Отсечение за горизонтом планеты
                float dot = Clamp(Vector3DotProduct(playerDir, mc.center_dir), -1.0f, 1.0f);
                float angle = std::acos(dot);
                if (angle > horizonAngle + mc.angular_radius) continue;

                Vector3 chunkWorldPos = Vector3Add(pd.center, Vector3Scale(mc.center_dir, pd.sea_level_radius));
                Vector3 toChunk = Vector3Subtract(chunkWorldPos, cam.position);
                float distToChunk = Vector3Length(toChunk);
                float chunkRadius = pd.sea_level_radius * mc.angular_radius * 1.15f;

                // 2) Отсечение по дальности прорисовки
                if (distToChunk > effectiveRenderDist + chunkRadius) continue;

                // 3) Отсечение всего, что находится за спиной камеры
                float forwardProj = Vector3DotProduct(camForward, toChunk);
                if (forwardProj < -chunkRadius) continue;

                // 4) Отсечение по бокам (за пределами конуса обзора камеры)
                if (distToChunk > chunkRadius)
                {
                    float viewDot = Clamp(forwardProj / distToChunk, -1.0f, 1.0f);
                    float viewAngle = std::acos(viewDot);
                    float angularSize = std::atan2(chunkRadius, distToChunk);
                    if (viewAngle > halfFovRad + angularSize) continue;
                }

                std::lock_guard<std::mutex> lock(*mc.transforms_mutex);
                for (int k = 0; k < 5; k++)
                {
                    if (!mc.front_transforms[k].empty())
                    {
                        DrawMeshInstanced(*activeBlockModel.meshes, layerMats[k], mc.front_transforms[k].data(), (int)mc.front_transforms[k].size());
                    }
                }
            }

            // Отрисовка рудных сфер в пределах дальности прорисовки и конуса камеры
            float oreMaxDist = std::min(effectiveRenderDist, 1500.0f);
            for (size_t o = 0; o < pd.spawned_ores.size(); o++)
            {
                const PlanetOreNode& node = pd.spawned_ores[o];
                if (node.hp == 0) continue;

                Vector3 toOre = Vector3Subtract(node.world_pos, cam.position);
                float dOre = Vector3Length(toOre);
                if (dOre > oreMaxDist + node.radius) continue;
                if (dOre > node.radius && Vector3DotProduct(camForward, toOre) < -node.radius) continue;

                const PlanetOreType* oreInfo = GetPlanetOreTypeById(node.ore_type_id);
                if (oreInfo && oreInfo->model.meshCount > 0)
                {
                    DrawModel(oreInfo->model, node.world_pos, node.radius, WHITE);
                }
                else if (fallbackPlanetSphere.meshCount > 0)
                {
                    bool hasCustomTex = (oreInfo && oreInfo->tex.id != 0 && oreInfo->tex.id != fallbackGrayTex.id);
                    fallbackPlanetSphere.materials[0].maps[MATERIAL_MAP_DIFFUSE].texture = hasCustomTex ? oreInfo->tex : fallbackGrayTex;
                    DrawModel(fallbackPlanetSphere, node.world_pos, node.radius, hasCustomTex ? WHITE : GOLD);
                    fallbackPlanetSphere.materials[0].maps[MATERIAL_MAP_DIFFUSE].texture = fallbackGrayTex;
                }
            }
        }

}
}

static const PlanetBlockType* ResolvePlanetCellBlockType(const PlanetData& pd, const PlanetTriFace& cell, int layer, int surfLayer);

void ResolvePlanetsCollision(Vector3& playerPos, Vector3& playerVel, int& playerHp, float playerRadius)
{
    for (size_t i = 0; i < world_planets.size(); i++)
    {
        PlanetData& pd = world_planets[i];
        Vector3 rel = Vector3Subtract(playerPos, pd.center);
        float dist = Vector3Length(rel);
        if (dist > pd.gravity_radius) continue;

        bool isSurfaceReady = false;
        bool areOresReady = false;
        {
            std::lock_guard<std::mutex> lock(*pd.data_mutex);
            isSurfaceReady = pd.surface_built;
            areOresReady = pd.ores_built;
        }

        Vector3 radialDir = (dist > 0.001f) ? Vector3Scale(rel, 1.0f / dist) : Vector3{ 0.0f, 1.0f, 0.0f };

        bool bounced = false;
        bool debrisSpawned = false;

        auto getBlockVisuals = [&](const PlanetTriFace* hitCell, int hitLayer, Texture2D& outTex, Color& outTint) {
            outTex = fallbackGrayTex;
            outTint = WHITE;
            if (hitCell != nullptr)
            {
                int clampedL = std::max(0, std::min(hitLayer, hitCell->surface_layer));
                const PlanetBlockType* bt = ResolvePlanetCellBlockType(pd, *hitCell, clampedL, hitCell->surface_layer);
                if (bt && bt->tex.id != 0)
                {
                    outTex = bt->tex;
                }
                else
                {
                    int slotIdx = ResolvePlanetCellLayerSlot(pd, *hitCell, clampedL, hitCell->surface_layer);
                    outTint = Color{ (unsigned char)(110 + slotIdx * 15), (unsigned char)(110 + slotIdx * 15), (unsigned char)(115 + slotIdx * 15), 255 };
                }
            }
            else
            {
                const PlanetBlockType* deepBt = GetPlanetBlockTypeById(pd.layer_block_ids[3]);
                if (deepBt && deepBt->tex.id != 0) outTex = deepBt->tex;
                else outTint = DARKGRAY;
            }
        };

        auto applyImpactAndBounce = [&](const Vector3& normalDir, float impactSpeed, const Vector3& hitPoint, Texture2D surfaceTex, Color surfaceTint) {
            if (impactSpeed >= 1.5f && !debrisSpawned)
            {
                SpawnImpactDebris(hitPoint, normalDir, surfaceTex, surfaceTint, impactSpeed);
                debrisSpawned = true;
            }
            if (impactSpeed > 2.5f)
            {
                int dmg = (int)((impactSpeed - 2.0f) * 8.0f);
                if (dmg < 1) dmg = 1;
                playerHp = (playerHp > dmg) ? (playerHp - dmg) : 0;
            }
            if (!bounced)
            {
                Vector3 invVel = Vector3Scale(playerVel, -0.5f);
                if (Vector3DotProduct(invVel, normalDir) <= 0.05f)
                {
                    float vn = Vector3DotProduct(playerVel, normalDir);
                    invVel = Vector3Scale(Vector3Subtract(playerVel, Vector3Scale(normalDir, 2.0f * vn)), 0.5f);
                    if (Vector3LengthSqr(invVel) < 0.25f)
                    {
                        invVel = Vector3Scale(normalDir, 1.2f);
                    }
                }
                playerVel = invVel;
                bounced = true;
            }
        };

        // Фоллбэк: пока воксельная икосфера генерируется в фоне, мягко удерживаем игрока на базовой сфере планеты
        if (!isSurfaceReady)
        {
            float fallbackSphereR = pd.sea_level_radius + playerRadius;
            if (dist < fallbackSphereR)
            {
                float impactSpeed = Vector3Length(playerVel);
                Vector3 hitPt = Vector3Add(pd.center, Vector3Scale(radialDir, pd.sea_level_radius));
                Texture2D surfTex = fallbackGrayTex;
                Color surfTint = WHITE;
                const PlanetBlockType* topBt = GetPlanetBlockTypeById(pd.layer_block_ids[0]);
                if (topBt && topBt->tex.id != 0) surfTex = topBt->tex;

                playerPos = Vector3Add(pd.center, Vector3Scale(radialDir, fallbackSphereR + 0.05f));
                applyImpactAndBounce(radialDir, impactSpeed, hitPt, surfTex, surfTint);
            }
            continue;
        }

        // 0. Коллизия с рудными жилами планеты (и спавн осколков руды при ударе >= 1.5 м/с)
        if (areOresReady)
        for (size_t o = 0; o < pd.spawned_ores.size(); o++)
        {
            const PlanetOreNode& ore = pd.spawned_ores[o];
            if (ore.hp == 0) continue;

            float hitR = ore.radius + playerRadius;
            float dSq = Vector3DistanceSqr(playerPos, ore.world_pos);
            if (dSq < hitR * hitR)
            {
                float dOre = std::sqrt(dSq);
                Vector3 oreNormal = (dOre > 0.0001f)
                    ? Vector3Scale(Vector3Subtract(playerPos, ore.world_pos), 1.0f / dOre)
                    : radialDir;
                Vector3 hitPt = Vector3Add(ore.world_pos, Vector3Scale(oreNormal, ore.radius));
                float impactSpeed = Vector3Length(playerVel);

                Texture2D oreTex = fallbackGrayTex;
                Color oreTint = GOLD;
                const PlanetOreType* oreInfo = GetPlanetOreTypeById(ore.ore_type_id);
                if (oreInfo && oreInfo->tex.id != 0 && oreInfo->tex.id != fallbackGrayTex.id)
                {
                    oreTex = oreInfo->tex;
                    oreTint = WHITE;
                }

                playerPos = Vector3Add(ore.world_pos, Vector3Scale(oreNormal, hitR + 0.05f));
                applyImpactAndBounce(oreNormal, impactSpeed, hitPt, oreTex, oreTint);

                rel = Vector3Subtract(playerPos, pd.center);
                dist = Vector3Length(rel);
                radialDir = (dist > 0.001f) ? Vector3Scale(rel, 1.0f / dist) : Vector3{ 0.0f, 1.0f, 0.0f };
            }
        }

        // 1. Жёсткая коллизия с ядром бедрока
        float minBedrockDist = pd.bedrock_radius + playerRadius;
        if (dist < minBedrockDist)
        {
            float impactSpeed = Vector3Length(playerVel);
            Vector3 hitPt = Vector3Add(pd.center, Vector3Scale(radialDir, pd.bedrock_radius));
            Texture2D bedTex = fallbackGrayTex;
            Color bedTint = DARKGRAY;
            getBlockVisuals(nullptr, 0, bedTex, bedTint);

            playerPos = Vector3Add(pd.center, Vector3Scale(radialDir, minBedrockDist + 0.08f));
            applyImpactAndBounce(radialDir, impactSpeed, hitPt, bedTex, bedTint);

            rel = Vector3Subtract(playerPos, pd.center);
            dist = Vector3Length(rel);
            radialDir = (dist > 0.001f) ? Vector3Scale(rel, 1.0f / dist) : Vector3{ 0.0f, 1.0f, 0.0f };
        }

        // 2. Находим макро-чанк и треугольный столбик под текущей позицией игрока
        int bestMacro = -1;
        float bestMacroDot = -2.0f;
        for (size_t m = 0; m < pd.macro_chunks.size(); m++)
        {
            float d = Vector3DotProduct(radialDir, pd.macro_chunks[m].center_dir);
            if (d > bestMacroDot) { bestMacroDot = d; bestMacro = (int)m; }
        }
        if (bestMacro < 0) continue;

        const PlanetMacroChunk& mc = pd.macro_chunks[bestMacro];
        int bestCell = -1;
        float bestCellDot = -2.0f;
        for (size_t c = 0; c < mc.cells.size(); c++)
        {
            float d = Vector3DotProduct(radialDir, mc.cells[c].normal);
            if (d > bestCellDot) { bestCellDot = d; bestCell = (int)c; }
        }
        if (bestCell < 0) continue;

        uint32_t gid = PackPlanetTriId((uint32_t)bestMacro, (uint32_t)bestCell);
        const PlanetTriFace& cell = mc.cells[bestCell];
        int surf = cell.surface_layer;

        // 3. Радиальная коллизия с полом и потолком текущего столбика (без ложного затягивания к бедроку!)
        for (int l = surf; l >= 0; l--)
        {
            if (!IsCellSolid(pd, gid, l, surf)) continue;

            float botR = pd.bedrock_radius + (float)l * pd.layer_height - 0.15f;
            float topR = pd.bedrock_radius + (float)(l + 1) * pd.layer_height + 0.15f;

            if (dist - playerRadius < topR && dist + playerRadius > botR)
            {
                float midLayerR = (botR + topR) * 0.5f;
                float radVel = Vector3DotProduct(playerVel, radialDir);
                float impactSpeed = Vector3Length(playerVel);

                // Толкаем вниз (от потолка) ТОЛЬКО если игрок летит вверх и его центр реально ниже середины слоя
                bool hitCeiling = (dist < midLayerR) && (radVel > 0.15f) && !IsCellSolid(pd, gid, l - 1, surf);

                Texture2D blkTex = fallbackGrayTex;
                Color blkTint = WHITE;
                getBlockVisuals(&cell, l, blkTex, blkTint);

                if (!hitCeiling)
                {
                    Vector3 hitPt = Vector3Add(pd.center, Vector3Scale(radialDir, topR));
                    float push = (topR - (dist - playerRadius)) + 0.05f;
                    playerPos = Vector3Add(playerPos, Vector3Scale(radialDir, push));
                    applyImpactAndBounce(radialDir, impactSpeed, hitPt, blkTex, blkTint);
                }
                else
                {
                    Vector3 downNormal = Vector3Negate(radialDir);
                    Vector3 hitPt = Vector3Add(pd.center, Vector3Scale(radialDir, botR));
                    float push = ((dist + playerRadius) - botR) + 0.05f;
                    playerPos = Vector3Subtract(playerPos, Vector3Scale(radialDir, push));
                    applyImpactAndBounce(downNormal, impactSpeed, hitPt, blkTex, blkTint);
                }

                rel = Vector3Subtract(playerPos, pd.center);
                dist = Vector3Length(rel);
                radialDir = (dist > 0.001f) ? Vector3Scale(rel, 1.0f / dist) : radialDir;
            }
        }

        // 4. Боковая коллизия по всем 3 рёбрам и вершинам со всеми соседними столбцами в радиусе игрока
        // (закрывает углы между 6 треугольниками и исключает пролёт сквозь стенку шахты)
        int curLayer = (int)std::floor((dist - pd.bedrock_radius) / pd.layer_height);
        float wallPad = playerRadius + 0.35f; // Увеличенный запас хитбокса стенки от проскакивания

        std::vector<int> macrosToCheck = { bestMacro };
        for (int n = 0; n < 3; n++)
        {
            int nm = cell.neighbor_macros[n];
            if (nm >= 0 && std::find(macrosToCheck.begin(), macrosToCheck.end(), nm) == macrosToCheck.end())
            {
                macrosToCheck.push_back(nm);
            }
        }

        float cellEdgeWorld = Vector3Distance(cell.v0, cell.v1) * dist;
        float searchHorizSq = (cellEdgeWorld + wallPad + 5.0f) * (cellEdgeWorld + wallPad + 5.0f);

        for (int mIdx : macrosToCheck)
        {
            const PlanetMacroChunk& checkMc = pd.macro_chunks[mIdx];

            for (size_t cIdx = 0; cIdx < checkMc.cells.size(); cIdx++)
            {
                if (mIdx == bestMacro && (int)cIdx == bestCell) continue;

                const PlanetTriFace& nCell = checkMc.cells[cIdx];
                Vector3 nApproxPos = Vector3Add(pd.center, Vector3Scale(nCell.normal, dist));
                if (Vector3DistanceSqr(playerPos, nApproxPos) > searchHorizSq) continue;

                uint32_t nGid = PackPlanetTriId((uint32_t)mIdx, (uint32_t)cIdx);
                int nSurf = nCell.surface_layer;


                int hitWallLayer = -1;
                for (int checkL = curLayer - 1; checkL <= curLayer + 1; checkL++)
                {
                    if (!IsCellSolid(pd, nGid, checkL, nSurf)) continue;

                    float botR = pd.bedrock_radius + (float)checkL * pd.layer_height - 0.15f;
                    float topR = pd.bedrock_radius + (float)(checkL + 1) * pd.layer_height + 0.15f;
                    if (dist - playerRadius < topR - 0.25f && dist + playerRadius > botR + 0.25f)
                    {
                        hitWallLayer = checkL;
                        break;
                    }
                }
                if (hitWallLayer < 0) continue;

                // Проверяем расстояние от игрока до ближайшей точки на треугольнике nCell на высоте dist
                std::array<Vector3, 3> tv = {{
                    Vector3Add(pd.center, Vector3Scale(nCell.v0, dist)),
                    Vector3Add(pd.center, Vector3Scale(nCell.v1, dist)),
                    Vector3Add(pd.center, Vector3Scale(nCell.v2, dist))
                }};

                Vector3 bestClosest = tv[0];
                float minEdgeDistSq = 1e30f;

                for (int e = 0; e < 3; e++)
                {
                    Vector3 a = tv[e];
                    Vector3 b = tv[(e + 1) % 3];
                    Vector3 ab = Vector3Subtract(b, a);
                    float lenSq = Vector3LengthSqr(ab);
                    float tProj = (lenSq > 1e-6f) ? Clamp(Vector3DotProduct(Vector3Subtract(playerPos, a), ab) / lenSq, 0.0f, 1.0f) : 0.0f;
                    Vector3 pt = Vector3Add(a, Vector3Scale(ab, tProj));
                    float dSq = Vector3DistanceSqr(playerPos, pt);
                    if (dSq < minEdgeDistSq)
                    {
                        minEdgeDistSq = dSq;
                        bestClosest = pt;
                    }
                }

                Vector3 fromWall = Vector3Subtract(playerPos, bestClosest);
                fromWall = Vector3Subtract(fromWall, Vector3Scale(radialDir, Vector3DotProduct(fromWall, radialDir)));
                float wallDist = Vector3Length(fromWall);

                if (wallDist < wallPad)
                {
                    float impactSpeed = Vector3Length(playerVel);
                    Vector3 pushDir = (wallDist > 0.0001f)
                        ? Vector3Scale(fromWall, 1.0f / wallDist)
                        : Vector3Normalize(Vector3Subtract(cell.normal, nCell.normal));
                    Texture2D wallTex = fallbackGrayTex;
                    Color wallTint = WHITE;
                    getBlockVisuals(&nCell, hitWallLayer, wallTex, wallTint);

                    playerPos = Vector3Add(playerPos, Vector3Scale(pushDir, (wallPad - wallDist) + 0.05f));
                    applyImpactAndBounce(pushDir, impactSpeed, bestClosest, wallTex, wallTint);

                    rel = Vector3Subtract(playerPos, pd.center);
                    dist = Vector3Length(rel);
                    radialDir = (dist > 0.001f) ? Vector3Scale(rel, 1.0f / dist) : radialDir;
                }
            }
        }
    }
}

static bool RaycastPlanetSurface(const Camera3D& cam, float maxDist, int& outPlanetIdx, int& outMacroIdx, uint32_t& outGlobalTriId, int& outLayer, float& outHitDist)
{
    int pIdx = GetPlanetAtWorldPos(cam.position);
    if (pIdx < 0) return false;

    PlanetData& pd = world_planets[pIdx];
    {
        std::lock_guard<std::mutex> lock(*pd.data_mutex);
        if (!pd.surface_built) return false;
    }

    Vector3 rayDir = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
    Ray ray = { cam.position, rayDir };

    Vector3 camRel = Vector3Subtract(cam.position, pd.center);
    float camDistFromCenter = Vector3Length(camRel);
    Vector3 camDirFromCenter = (camDistFromCenter > 0.001f) ? Vector3Scale(camRel, 1.0f / camDistFromCenter) : Vector3{ 0.0f, 1.0f, 0.0f };

    // Определяем текущий макро-чанк игрока (и граничащие с ним на случай копания через стык)
    int playerMacro = -1;
    float bestMacroDot = -2.0f;
    for (size_t m = 0; m < pd.macro_chunks.size(); m++)
    {
        float d = Vector3DotProduct(camDirFromCenter, pd.macro_chunks[m].center_dir);
        if (d > bestMacroDot) { bestMacroDot = d; playerMacro = (int)m; }
    }
    if (playerMacro < 0) return false;

    std::vector<int> targetMacros = { playerMacro };
    float safeR = std::max(pd.bedrock_radius, camDistFromCenter);
    float reachAngle = std::atan2(maxDist + 20.0f, safeR);
    for (size_t m = 0; m < pd.macro_chunks.size(); m++)
    {
        if ((int)m == playerMacro) continue;
        float dot = Clamp(Vector3DotProduct(camDirFromCenter, pd.macro_chunks[m].center_dir), -1.0f, 1.0f);
        if (std::acos(dot) <= pd.macro_chunks[m].angular_radius + reachAngle)
        {
            targetMacros.push_back((int)m);
        }
    }

    float bestDist = maxDist;
    bool found = false;

    auto testTriBothSides = [&](const Vector3& a, const Vector3& b, const Vector3& c, float& hitDistOut) -> bool {
        RayCollision h = GetRayCollisionTriangle(ray, a, b, c);
        if (!h.hit) h = GetRayCollisionTriangle(ray, a, c, b);
        if (h.hit && h.distance > 0.0f && h.distance <= bestDist)
        {
            hitDistOut = h.distance;
            return true;
        }
        return false;
    };

 for (int m : targetMacros)
 {
     const PlanetMacroChunk& mc = pd.macro_chunks[m];

     for (size_t c = 0; c < mc.cells.size(); c++)
     {
         const PlanetTriFace& cell = mc.cells[c];
         if (cell.exposed_layers.empty()) continue;

         uint32_t gid = PackPlanetTriId((uint32_t)m, (uint32_t)c);

            int surf = cell.surface_layer;

            float midColumnR = pd.bedrock_radius + (float)(surf + 1) * 0.5f * pd.layer_height;
            Vector3 colApprox = Vector3Add(pd.center, Vector3Scale(cell.normal, midColumnR));
            Vector3 toCol = Vector3Subtract(colApprox, cam.position);
            float proj = Vector3DotProduct(toCol, rayDir);
            float colHalfH = (float)(surf + 2) * pd.layer_height * 0.5f + 50.0f;
            if (proj < -colHalfH || proj > bestDist + colHalfH) continue;

            float perpSq = Vector3LengthSqr(toCol) - proj * proj;
            float cellEdgeEst = Vector3Distance(cell.v0, cell.v1) * (pd.sea_level_radius + 100.0f);
            float colBoundR = colHalfH + cellEdgeEst + 20.0f;
            if (perpSq > colBoundR * colBoundR) continue;

            for (int l = (int)cell.exposed_layers.size() - 1; l >= 0; l--)
            {
                if (cell.exposed_layers[l] == 0) continue;

                float topR = pd.bedrock_radius + (float)(l + 1) * pd.layer_height;
                float botR = std::max(pd.bedrock_radius, topR - pd.layer_height * 2.0f);

                Vector3 t0 = Vector3Add(pd.center, Vector3Scale(cell.v0, topR));
                Vector3 t1 = Vector3Add(pd.center, Vector3Scale(cell.v1, topR));
                Vector3 t2 = Vector3Add(pd.center, Vector3Scale(cell.v2, topR));

                Vector3 b0 = Vector3Add(pd.center, Vector3Scale(cell.v0, botR));
                Vector3 b1 = Vector3Add(pd.center, Vector3Scale(cell.v1, botR));
                Vector3 b2 = Vector3Add(pd.center, Vector3Scale(cell.v2, botR));

                float hitDist = 0.0f;
                bool cellHit = false;

                if (testTriBothSides(t0, t1, t2, hitDist)) cellHit = true;
                if (testTriBothSides(b0, b2, b1, hitDist)) cellHit = true;

                if (testTriBothSides(b0, b1, t1, hitDist)) cellHit = true;
                if (testTriBothSides(b0, t1, t0, hitDist)) cellHit = true;

                if (testTriBothSides(b1, b2, t2, hitDist)) cellHit = true;
                if (testTriBothSides(b1, t2, t1, hitDist)) cellHit = true;

                if (testTriBothSides(b2, b0, t0, hitDist)) cellHit = true;
                if (testTriBothSides(b2, t0, t2, hitDist)) cellHit = true;

                if (cellHit)
                {
                    bestDist = hitDist;
                    outPlanetIdx = pIdx;
                    outMacroIdx = (int)m;
                    outGlobalTriId = gid;
                    outLayer = l;
                    outHitDist = hitDist;
                    found = true;
                }
            }
        }
    }
    return found;
}

static const PlanetBlockType* ResolvePlanetCellBlockType(const PlanetData& pd, const PlanetTriFace& cell, int layer, int surfLayer)
{
    int slotIdx = ResolvePlanetCellLayerSlot(pd, cell, layer, surfLayer);
    const PlanetBlockType* res = GetPlanetBlockTypeById(pd.layer_block_ids.at(slotIdx));
    if (!res) res = GetPlanetBlockTypeById(pd.layer_block_ids.at(2));
    return res;
}

static bool IsPlanetCellProtectedByFoundation(int planetId, Vector3 cellWorldCenter, float cellHorizRadius)
{
    for (const auto& gPair : world_grids)
    {
        const BuildGrid& g = gPair.second;
        if (!g.on_planet || g.planet_id != planetId || g.foundations.empty()) continue;

        Quaternion invRot = QuaternionInvert(g.rotation);
        Vector3 localPt = Vector3RotateByQuaternion(Vector3Subtract(cellWorldCenter, g.origin), invRot);

        for (const auto& fPair : g.foundations)
        {
            const foundation_const_data* info = fPair.second.get_info();
            BlockSize sz = info ? info->get_size() : BlockSize{ 1, 1, 1 };
            float pH = fPair.second.pillar_height;

            float pad = cellHorizRadius * 0.75f + 2.0f;
            float bMinX = fPair.first.x * 10.0f - 5.0f - pad;
            float bMaxX = fPair.first.x * 10.0f - 5.0f + sz.x * 10.0f + pad;
            float bMinY = fPair.first.y * 10.0f - 5.0f - pH - 8.0f;
            float bMaxY = fPair.first.y * 10.0f - 5.0f + sz.y * 10.0f + 2.0f;
            float bMinZ = fPair.first.z * 10.0f - 5.0f - pad;
            float bMaxZ = fPair.first.z * 10.0f - 5.0f + sz.z * 10.0f + pad;

            if (localPt.x >= bMinX && localPt.x <= bMaxX &&
                localPt.y >= bMinY && localPt.y <= bMaxY &&
                localPt.z >= bMinZ && localPt.z <= bMaxZ)
            {
                return true;
            }
        }
    }
    return false;
}

static bool current_dig_blocked = false;
static uint32_t current_dig_ore_node_id = 0;

void ResetPlanetDigTarget()
{
    current_dig_planet = -1;
    current_dig_target = { 0xFFFFFFFF, 0xFFFF };
    current_dig_blocked = false;
    current_dig_ore_node_id = 0;
}

bool TryMinePlanetBlock(const Camera3D& cam, data_gg& pData, inventori& inv)
{
    int pIdx = GetPlanetAtWorldPos(cam.position);
    if (pIdx < 0)
    {
        ResetPlanetDigTarget();
        pData.dig_progress = 0;
        pData.dig_tick_timer = 0.0f;
        return false;
    }

    PlanetData& pd = world_planets[pIdx];
    bool isSurfaceReady = false;
    bool areOresReady = false;
    {
        std::lock_guard<std::mutex> lock(*pd.data_mutex);
        isSurfaceReady = pd.surface_built;
        areOresReady = pd.ores_built;
    }
    if (!isSurfaceReady) return false;

    Vector3 rayDir = Vector3Normalize(Vector3Subtract(cam.target, cam.position));

    // 1. Сначала проверяем наведение на рудную сферу планеты (в радиусе 100м)
    int hitOreIdx = -1;
    float bestOreDist = 100.0f;
    if (areOresReady)
    for (size_t o = 0; o < pd.spawned_ores.size(); o++)
    {
        const PlanetOreNode& node = pd.spawned_ores[o];
        if (node.hp == 0) continue;
        if (Vector3DistanceSqr(cam.position, node.world_pos) > (100.0f + node.radius) * (100.0f + node.radius)) continue;

        RayCollision col = GetRayCollisionSphere({ cam.position, rayDir }, node.world_pos, node.radius);
        if (col.hit && col.distance <= bestOreDist)
        {
            if (Vector3DotProduct(rayDir, Vector3Subtract(col.point, cam.position)) > 0.0f)
            {
                bestOreDist = col.distance;
                hitOreIdx = (int)o;
            }
        }
    }

    if (hitOreIdx != -1)
    {
        PlanetOreNode& oreNode = pd.spawned_ores[hitOreIdx];
        if (current_dig_planet != pIdx || current_dig_ore_node_id != oreNode.node_id)
        {
            current_dig_planet = pIdx;
            current_dig_ore_node_id = oreNode.node_id;
            current_dig_target = { 0xFFFFFFFF, 0xFFFF };
            current_dig_blocked = false;
            pData.dig_progress = 0;
            pData.dig_tick_timer = 0.0f;
        }

        if (!IsActionDown(ACT_MINE) || pData.energy_locked || pData.energy <= 0) return true;

        pData.dig_tick_timer += GetFrameTime();
        if (pData.dig_tick_timer >= 0.25f)
        {
            pData.dig_tick_timer -= 0.25f;
            unsigned stepDmg = (pData.dmg > 0) ? pData.dmg : 1;

            if (oreNode.hp <= stepDmg)
            {
                oreNode.hp = 0;
                pd.removed_ores.insert(oreNode.node_id);

                // Выдаём до 5 предметов из таблицы дропа этой руды по броску 1..100
                const PlanetOreType* oreInfo = GetPlanetOreTypeById(oreNode.ore_type_id);
                if (oreInfo && !oreInfo->drops.empty())
                {
                    int roll = GetRandomValue(1, 100);
                    for (size_t d = 0; d < oreInfo->drops.size(); d++)
                    {
                        const PlanetOreDrop& dr = oreInfo->drops[d];
                        if (dr.item_id != 0 && roll >= dr.min_chance && roll <= dr.max_chance)
                        {
                            slot rem = inv.add(slot(dr.item_id, dr.count));
                            if (rem.id != 0 && rem.predmet > 0)
                            {
                                SpawnItemDrop(GetPlayerSafeDropPos(pData), rem);
                            }
                        }
                    }
                }

                ResetPlanetDigTarget();
                pData.dig_progress = 0;
                pData.dig_tick_timer = 0.0f;
            }
            else
            {
                oreNode.hp -= stepDmg;
            }
        }
        return true;
    }

    current_dig_ore_node_id = 0;

    // 2. Иначе проверяем треугольный блок породы планеты
    int hitP = -1, mIdx = -1, layer = -1;
    uint32_t gid = 0;
    float hitDist = 0.0f;

    if (!RaycastPlanetSurface(cam, 100.0f, hitP, mIdx, gid, layer, hitDist))
    {
        ResetPlanetDigTarget();
        pData.dig_progress = 0;
        pData.dig_tick_timer = 0.0f;
        return false;
    }

    PlanetCellCoord hitCell = { gid, (uint16_t)layer };

    if (pIdx != current_dig_planet || !(hitCell == current_dig_target) || IsActionPressed(ACT_MINE))
    {
        if (pIdx != current_dig_planet || !(hitCell == current_dig_target))
        {
            pData.dig_progress = 0;
            pData.dig_tick_timer = 0.0f;
        }
        current_dig_planet = pIdx;
        current_dig_target = hitCell;

        uint32_t localIdx = UnpackPlanetCellIdx(gid);
        const PlanetTriFace& cell = pd.macro_chunks.at(mIdx).cells.at(localIdx);
        float topR = pd.bedrock_radius + (float)(layer + 1) * pd.layer_height;
        Vector3 topPos = Vector3Add(pd.center, Vector3Scale(cell.normal, topR));
        float edgeR = Vector3Distance(cell.v0, cell.v1) * topR * 0.5f;

        current_dig_blocked = IsPlanetCellProtectedByFoundation(pd.id, topPos, edgeR);
    }

    if (current_dig_blocked || !IsActionDown(ACT_MINE) || pData.energy_locked || pData.energy <= 0)
    {
        return true;
    }

    uint32_t localIdx = gid % 100000;
    const PlanetTriFace& cell = pd.macro_chunks.at(mIdx).cells.at(localIdx);
    const PlanetBlockType* blkType = ResolvePlanetCellBlockType(pd, cell, layer, cell.surface_layer);
    unsigned maxHp = blkType ? (unsigned)std::max(1.0f, std::round((float)blkType->base_hp * blkType->noise_mult)) : 5;

    pData.dig_tick_timer += GetFrameTime();

    if (pData.dig_tick_timer >= 0.25f)
    {
        pData.dig_tick_timer -= 0.25f;
        unsigned stepDmg = (pData.dmg > 0) ? pData.dmg : 1;
        unsigned nextProg = (unsigned)pData.dig_progress + stepDmg;

        if (nextProg >= maxHp)
        {
            RemoveChunkCellRle(pd.macro_chunks[mIdx], (size_t)localIdx, layer);
            OnPlanetCellRemoved(pd, mIdx, (int)localIdx, layer);

            if (blkType && blkType->drop_item_id != 0 && blkType->drop_count > 0)
            {
                slot rem = inv.add(slot(blkType->drop_item_id, blkType->drop_count));
                if (rem.id != 0 && rem.predmet > 0)
                {
                    SpawnItemDrop(GetPlayerSafeDropPos(pData), rem);
                }
            }

            ResetPlanetDigTarget();
            pData.dig_progress = 0;
            pData.dig_tick_timer = 0.0f;
        }

        else
        {
            pData.dig_progress = (uint8_t)nextProg;
        }
    }

    return true;
}

void DrawPlanetMiningHud(const Camera3D& cam, const data_gg& pData)
{
    if (current_dig_planet < 0 || current_dig_planet >= (int)world_planets.size()) return;

    int cx = GetScreenWidth() / 2;
    int cy = GetScreenHeight() / 2;
    const PlanetData& pd = world_planets[current_dig_planet];

    if (current_dig_ore_node_id != 0)
    {
        for (size_t o = 0; o < pd.spawned_ores.size(); o++)
        {
            if (pd.spawned_ores[o].node_id == current_dig_ore_node_id && pd.spawned_ores[o].hp > 0)
            {
                DrawTextRu(TextFormat("Рудная жила (ХП: %u / %u)", pd.spawned_ores[o].hp, pd.spawned_ores[o].max_hp), cx - 95, cy + 48, 16, GOLD);
                return;
            }
        }
        return;
    }

    if (current_dig_target.tri_id == 0xFFFFFFFF) return;

    if (current_dig_blocked)
    {
        DrawTextRu("Нельзя копать под фундаментом!", cx - 105, cy + 48, 16, RED);
        return;
    }

    uint32_t mIdx = UnpackPlanetMacroIdx(current_dig_target.tri_id);
    uint32_t localIdx = UnpackPlanetCellIdx(current_dig_target.tri_id);
    if (mIdx >= pd.macro_chunks.size() || localIdx >= pd.macro_chunks[mIdx].cells.size()) return;

    const PlanetTriFace& cell = pd.macro_chunks.at(mIdx).cells.at(localIdx);
    const PlanetBlockType* blkType = ResolvePlanetCellBlockType(pd, cell, (int)current_dig_target.layer, cell.surface_layer);
    unsigned maxHp = blkType ? (unsigned)std::max(1.0f, std::round((float)blkType->base_hp * blkType->noise_mult)) : 5;

    if (pData.dig_progress > 0 && maxHp > 0)
    {
        int pct = (int)((pData.dig_progress * 100) / maxHp);
        if (pct > 100) pct = 100;
        DrawTextRu(TextFormat("Добыча породы: %d%%", pct), cx - 65, cy + 48, 16, GOLD);
    }
    else
    {
        DrawTextRu(TextFormat("Порода планеты (ХП: %u)", maxHp), cx - 75, cy + 48, 15, SKYBLUE);
    }
}

void DrawPlanetsOnSpaceMap()
{
for (size_t i = 0; i < world_planets.size(); i++)
{
const PlanetData& pd = world_planets[i];
DrawSphere(pd.center, pd.sea_level_radius, pd.map_avg_color);
DrawSphereWires(pd.center, pd.gravity_radius, 16, 16, Fade(pd.map_avg_color, 0.25f));
}
}

void AlignPlayerToPlanetHorizon(data_gg& pData)
{
    int pIdx = GetPlanetAtWorldPos(pData.xyz);
    if (pIdx < 0) return;

    const PlanetData& pd = world_planets[pIdx];
    Vector3 radialVec = Vector3Subtract(pData.xyz, pd.center);
    if (Vector3LengthSqr(radialVec) < 0.001f) return;

    // 1. Нормаль от центра планеты к игроку
    Vector3 planetUp = Vector3Normalize(radialVec);

    // Выравниваем вектор взгляда в плоскость горизонта
    float upDot = Vector3DotProduct(pData.view_dir, planetUp);
    Vector3 tangentFwd = Vector3Subtract(pData.view_dir, Vector3Scale(planetUp, upDot));
    if (Vector3LengthSqr(tangentFwd) < 0.0001f)
    {
        Vector3 arbitrary = (std::fabs(planetUp.y) < 0.9f) ? Vector3{ 0.0f, 1.0f, 0.0f } : Vector3{ 1.0f, 0.0f, 0.0f };
        tangentFwd = Vector3CrossProduct(arbitrary, planetUp);
    }
    pData.view_dir = Vector3Normalize(tangentFwd);

    // 2. Ортогонализируем camera.up относительно pData.view_dir
    Vector3 right = Vector3CrossProduct(pData.view_dir, planetUp);
    if (Vector3LengthSqr(right) < 0.0001f)
    {
        Vector3 arbitrary = (std::fabs(planetUp.y) < 0.9f) ? Vector3{ 0.0f, 1.0f, 0.0f } : Vector3{ 1.0f, 0.0f, 0.0f };
        right = Vector3CrossProduct(arbitrary, planetUp);
    }
    right = Vector3Normalize(right);
    pData.camera.up = Vector3Normalize(Vector3CrossProduct(right, pData.view_dir));
    pData.camera.target = Vector3Add(pData.camera.position, pData.view_dir);

    // 3. Синхронизируем параметры стабилизации крена
    pData.psi = 0.0f;
    pData.roll_velocity = 0.0f;
}

bool GetPlanetSurfaceDistanceBelow(int planetIdx, Vector3 worldPoint, float maxDropDist, float& outDropDist)
{
    if (planetIdx < 0 || planetIdx >= (int)world_planets.size()) return false;

    const PlanetData& pd = world_planets[planetIdx];

    Vector3 rel = Vector3Subtract(worldPoint, pd.center);
    float pointRadius = Vector3Length(rel);
    if (pointRadius <= pd.bedrock_radius) return false; // Уже внутри бедрока

    Vector3 radialDir = Vector3Scale(rel, 1.0f / pointRadius);

    // Фоллбэк на аналитический/шумовой радиус поверхности, если воксельная икосфера ещё не построена
    if (!pd.surface_built || pd.macro_chunks.empty())
    {
        int analyticalSurf = ComputePlanetSurfaceLayerAtDir(pd, radialDir);
        float analyticalGroundR = pd.bedrock_radius + (float)(analyticalSurf + 1) * pd.layer_height;
        float dropDist = pointRadius - analyticalGroundR;
        if (dropDist < -0.5f || dropDist > maxDropDist) return false;

        outDropDist = std::max(0.0f, dropDist);
        return true;
    }

    // Поиск по всем 80 макро-чанкам икосферы (работает по всей планете, включая радиус до 180 м и далее от игрока)
    int bestMacro = -1;
    float bestMacroDot = -2.0f;
    for (size_t m = 0; m < pd.macro_chunks.size(); m++)
    {
        float d = Vector3DotProduct(radialDir, pd.macro_chunks[m].center_dir);
        if (d > bestMacroDot) { bestMacroDot = d; bestMacro = (int)m; }
    }
    if (bestMacro < 0) return false;

    const PlanetMacroChunk& mc = pd.macro_chunks[bestMacro];
    if (mc.cells.empty())
    {
        int analyticalSurf = ComputePlanetSurfaceLayerAtDir(pd, radialDir);
        float analyticalGroundR = pd.bedrock_radius + (float)(analyticalSurf + 1) * pd.layer_height;
        float dropDist = pointRadius - analyticalGroundR;
        if (dropDist < -0.5f || dropDist > maxDropDist) return false;

        outDropDist = std::max(0.0f, dropDist);
        return true;
    }

    int bestCell = -1;
    float bestCellDot = -2.0f;
    for (size_t c = 0; c < mc.cells.size(); c++)
    {
        float d = Vector3DotProduct(radialDir, mc.cells[c].normal);
        if (d > bestCellDot) { bestCellDot = d; bestCell = (int)c; }
    }
    if (bestCell < 0) return false;

    uint32_t gid = PackPlanetTriId((uint32_t)bestMacro, (uint32_t)bestCell);
    int surf = mc.cells[bestCell].surface_layer;

    // Ищем первый твёрдый слой ниже или на уровне точки worldPoint, чтобы мобы не спавнились под землёй
    int pointLayer = (int)std::floor((pointRadius - pd.bedrock_radius) / pd.layer_height);
    int startSearchLayer = std::min(surf, std::max(0, pointLayer));

    float groundRadius = pd.bedrock_radius;
    for (int l = startSearchLayer; l >= 0; l--)
    {
        if (IsCellSolid(pd, gid, l, surf))
        {
            groundRadius = pd.bedrock_radius + (float)(l + 1) * pd.layer_height;
            break;
        }
    }

    // Если точка worldPoint оказалась чуть ниже крышки верхнего блока на стыке склона, проверяем верхнюю поверхность
    float topSurfaceRadius = pd.bedrock_radius;
    for (int l = surf; l >= 0; l--)
    {
        if (IsCellSolid(pd, gid, l, surf))
        {
            topSurfaceRadius = pd.bedrock_radius + (float)(l + 1) * pd.layer_height;
            break;
        }
    }

    // Если над точкой сплошная порода (нет выкопанной пещеры), берём верхнюю поверхность, чтобы не заспавнить моба в текстуре
    if (groundRadius < topSurfaceRadius && IsCellSolid(pd, gid, startSearchLayer + 1, surf))
    {
        groundRadius = topSurfaceRadius;
    }

    float dropDist = pointRadius - groundRadius;
    if (dropDist < -0.5f || dropDist > maxDropDist) return false;

    outDropDist = std::max(0.0f, dropDist);
    return true;
}
void SavePlanetTerrainMods(const PlanetData& pd, std::ostream& out)
{
    uint32_t colCount = (uint32_t)pd.pending_rle_mods.size();
    for (size_t m = 0; m < pd.macro_chunks.size(); m++)
    {
        const PlanetMacroChunk& mc = pd.macro_chunks[m];
        if (!mc.has_modifications) continue;
        for (size_t c = 0; c < mc.min_dug_layers.size(); c++)
        {
            if (mc.min_dug_layers[c] >= 0) colCount++;
        }
    }

    out.write(reinterpret_cast<const char*>(&colCount), sizeof(colCount));

    auto writeEntry = [&](uint32_t gid, int minDug, const std::vector<PlanetColumnRleRun>& runs) {
        uint16_t runCnt = (uint16_t)runs.size();
        out.write(reinterpret_cast<const char*>(&gid), sizeof(gid));
        out.write(reinterpret_cast<const char*>(&minDug), sizeof(minDug));
        out.write(reinterpret_cast<const char*>(&runCnt), sizeof(runCnt));
        if (runCnt > 0)
        {
            out.write(reinterpret_cast<const char*>(runs.data()), runCnt * sizeof(PlanetColumnRleRun));
        }
    };

    for (const auto& kv : pd.pending_rle_mods)
    {
        writeEntry(kv.first, kv.second.first, kv.second.second);
    }

    for (size_t m = 0; m < pd.macro_chunks.size(); m++)
    {
        const PlanetMacroChunk& mc = pd.macro_chunks[m];
        if (!mc.has_modifications) continue;
        for (size_t c = 0; c < mc.min_dug_layers.size(); c++)
        {
            if (mc.min_dug_layers[c] >= 0)
            {
                writeEntry(PackPlanetTriId((uint32_t)m, (uint32_t)c), mc.min_dug_layers[c], mc.rle_columns[c]);
            }
        }
    }
}

void LoadPlanetTerrainMods(PlanetData& pd, std::istream& in)
{
    pd.pending_rle_mods.clear();
    uint32_t colCount = 0;
    if (!in.read(reinterpret_cast<char*>(&colCount), sizeof(colCount))) return;

    for (uint32_t i = 0; i < colCount; i++)
    {
        uint32_t gid = 0;
        int minDug = -1;
        uint16_t runCnt = 0;
        in.read(reinterpret_cast<char*>(&gid), sizeof(gid));
        in.read(reinterpret_cast<char*>(&minDug), sizeof(minDug));
        in.read(reinterpret_cast<char*>(&runCnt), sizeof(runCnt));

        std::vector<PlanetColumnRleRun> runs(runCnt);
        if (runCnt > 0)
        {
            in.read(reinterpret_cast<char*>(runs.data()), runCnt * sizeof(PlanetColumnRleRun));
        }

        uint32_t mIdx = UnpackPlanetMacroIdx(gid);
        uint32_t cIdx = UnpackPlanetCellIdx(gid);
        if (pd.surface_built && mIdx < pd.macro_chunks.size() && cIdx < pd.macro_chunks[mIdx].cells.size())
        {
            PlanetMacroChunk& mc = pd.macro_chunks[mIdx];
            if (!mc.has_modifications)
            {
                mc.has_modifications = true;
                mc.min_dug_layers.assign(mc.cells.size(), -1);
                mc.rle_columns.resize(mc.cells.size());
            }
            mc.min_dug_layers[cIdx] = minDug;
            mc.rle_columns[cIdx] = std::move(runs);
            mc.dirty = true;
        }
        else
        {
            pd.pending_rle_mods[gid] = { minDug, std::move(runs) };
        }
    }
}
