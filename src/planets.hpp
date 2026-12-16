#pragma once
#include "structurs.hpp"
#include "engine_core.hpp"
#include <mutex>
#include <memory>

// Побитовая упаковка глобального ID треугольника: верхние 12 бит — индекс макро-чанка, нижние 20 бит — индекс ячейки (до 1 048 576 ячеек на чанк)
inline uint32_t PackPlanetTriId(uint32_t macroIdx, uint32_t cellIdx)
{
    return (macroIdx << 20) | (cellIdx & 0xFFFFFu);
}

inline uint32_t UnpackPlanetMacroIdx(uint32_t globalTriId)
{
    return globalTriId >> 20;
}

inline uint32_t UnpackPlanetCellIdx(uint32_t globalTriId)
{
    return globalTriId & 0xFFFFFu;
}

struct PlanetCellCoord
{
    uint32_t tri_id = 0;
    uint16_t layer = 0;

    bool operator==(const PlanetCellCoord& other) const
    {
        return tri_id == other.tri_id && layer == other.layer;
    }
};

// RLE-сегмент колонки породы: количество подряд идущих слоёв с одинаковым состоянием (1 = порода, 0 = выкопано)
struct PlanetColumnRleRun
{
    uint16_t count = 0;
    uint8_t state = 1;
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

    // Двойная буферизация матриц инстансинга: рендер читает front_transforms, фоновый воркер пишет в back_transforms
    std::array<std::vector<Matrix>, 5> front_transforms;
    std::array<std::vector<Matrix>, 5> back_transforms;
    std::unique_ptr<std::mutex> transforms_mutex = std::make_unique<std::mutex>();
    bool dirty = true;
    bool rebuilding = false;

    // Компактное RLE-хранилище изменений (0 байт пока has_modifications == false)
    bool has_modifications = false;
    std::vector<int> min_dug_layers; // Минимальный слой (глубина), до которого докопали в каждой ячейке (-1 = не тронута)
    std::vector<std::vector<PlanetColumnRleRun>> rle_columns; // RLE-последовательность от min_dug_layers[c] до surface_layer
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
    bool surface_building = false;
    bool ores_built = false;
    std::unique_ptr<std::mutex> data_mutex = std::make_unique<std::mutex>();

    std::vector<PlanetMacroChunk> macro_chunks;
    std::unordered_map<uint32_t, std::pair<int, std::vector<PlanetColumnRleRun>>> pending_rle_mods;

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

void SavePlanetTerrainMods(const PlanetData& pd, std::ostream& out);
void LoadPlanetTerrainMods(PlanetData& pd, std::istream& in);
