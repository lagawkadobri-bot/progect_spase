#pragma once
#include "structurs.hpp"
#include <mutex>

struct PlanetCellCoord
{
    uint32_t tri_id = 0;
    uint16_t layer = 0;

    bool operator==(const PlanetCellCoord& other) const
    {
        return tri_id == other.tri_id && layer == other.layer;
    }
};

struct PlanetCellHash
{
    size_t operator()(const PlanetCellCoord& c) const
    {
        return ((size_t)c.tri_id * 73856093) ^ ((size_t)c.layer * 19349663);
    }
};

struct PlanetTriFace
{
    Vector3 v0;
    Vector3 v1;
    Vector3 v2;
    Vector3 normal;
    int surface_layer = 0;
    std::array<int, 3> neighbors = { -1, -1, -1 };
    std::array<int, 3> neighbor_macros = { -1, -1, -1 };
    std::vector<uint8_t> exposed_layers; // Флаг видимости для каждого слоя (0 = скрыт, 1 = граничит с воздухом)
};

struct PlanetMacroChunk
{
    Vector3 center_dir = { 0.0f, 1.0f, 0.0f };
    float angular_radius = 0.2f;
    std::vector<PlanetTriFace> cells;
    std::array<std::vector<Matrix>, 5> layer_transforms;
    bool dirty = true;
};

struct PlanetBlockType
{
    unsigned id = 0;
    unsigned base_hp = 5;
    unsigned drop_item_id = 0;
    uint8_t drop_count = 1;

    // 3 гибких коэффициента шума (плавность/частота, множитель амплитуды/ХП, распространённость/порог)
    float noise_freq = 1.0f;
    float noise_mult = 1.0f;
    float prevalence = 0.5f;

    std::string tex_path = "none";
    Texture2D tex = { 0 };
};

struct PlanetOreDrop
{
    unsigned item_id = 0;
    uint8_t count = 1;
    int min_chance = 1;
    int max_chance = 100;
};

struct PlanetOreSatellite
{
    float radius = 2.0f;
    unsigned hp = 10;
    float dist_from_center = 4.0f; // Отдалённость от центра 1-го шара (метры)
    float noise_jitter = 1.0f;     // Допустимое смещение от шума (0..5 м)
};

struct PlanetOreType
{
    unsigned id = 0;

    // Настройки глубинного 3D-шума спавна жилы
    float min_radius_ratio = 0.0f; // Мин. высота от бедрока (0.0 .. 1.0 от толщины коры)
    float max_radius_ratio = 1.0f; // Макс. высота от бедрока
    float noise_freq = 0.05f;      // Частота спавна
    float vein_mult = 1.0f;        // Множитель жилы / порог

    // Центральный (1-й) шар
    float center_radius = 4.0f;
    unsigned center_hp = 20;

    // До 4 орбитальных шаров со случайными углами при детерминированном спавне
    std::vector<PlanetOreSatellite> satellites;

    // До 5 выпадающих предметов и их вероятности
    std::vector<PlanetOreDrop> drops;

    std::string model_path = "none";
    std::string tex_path = "none";
    Model model = { 0 };
    Texture2D tex = { 0 };
};

struct PlanetOreNode
{
    uint32_t node_id = 0;
    unsigned ore_type_id = 0;
    Vector3 world_pos = { 0.0f, 0.0f, 0.0f };
    float radius = 4.0f;
    unsigned hp = 20;
    unsigned max_hp = 20;
};

struct PlanetData
{
    int id = 0;
    Vector3 center = { 0.0f, 0.0f, 0.0f };
    float gravity_radius = 12000.0f;
    float sea_level_radius = 6000.0f;
    float bedrock_radius = 5500.0f;
    float layer_height = 8.0f;
    int subdivisions = 3;

    // 5 ID блоков слоёв: [0]=верхний дёрн, [1]=3-4 блока земли, [2]=основной камень, [3]=уплотнённый у бедрока (~15 блоков), [4]=вкрапления
    std::array<unsigned, 5> layer_block_ids = { 0, 0, 0, 0, 0 };

    // От 1 до 5 ID руд планеты
    std::vector<unsigned> planet_ore_ids;

    std::string far_2d_path = "none";
    std::string mid_3d_path = "none";
    std::string block_model_path = "none";

    Texture2D far_2d_tex = { 0 };
    Model mid_3d_model = { 0 };
    Model block_model = { 0 };

    Color map_avg_color = GRAY;
    bool assets_loaded = false;
    bool assets_loading = false;

    bool surface_built = false;
    bool ores_built = false;
    std::vector<PlanetMacroChunk> macro_chunks;
    std::unordered_set<PlanetCellCoord, PlanetCellHash> removed_cells;

    std::vector<PlanetOreNode> spawned_ores;
    std::unordered_set<uint32_t> removed_ores;
};

extern std::vector<PlanetBlockType> planet_block_types;
extern std::vector<PlanetOreType> planet_ore_types;
extern std::vector<PlanetData> world_planets;

void LoadPlanetBlocksData();
void LoadPlanetOresData();
void LoadPlanetsData();
void UnloadAllPlanets();

const PlanetBlockType* GetPlanetBlockTypeById(unsigned id);
const PlanetOreType* GetPlanetOreTypeById(unsigned id);

int GetPlanetAtWorldPos(const Vector3& pos);
void UpdatePlanetsStreaming(const Vector3& playerPos);
void DrawPlanetsFarAndMid(const Camera3D& cam);
void DrawPlanetsOnSpaceMap();
void AlignPlayerToPlanetHorizon(data_gg& pData);

void ResolvePlanetsCollision(Vector3& playerPos, Vector3& playerVel, int& playerHp, float playerRadius);
bool TryMinePlanetBlock(const Camera3D& cam, data_gg& pData, inventori& inv);
void DrawPlanetMiningHud(const Camera3D& cam, const data_gg& pData);
bool GetPlanetSurfaceDistanceBelow(int planetIdx, Vector3 worldPoint, float maxDropDist, float& outDropDist);
void ResetPlanetDigTarget();
