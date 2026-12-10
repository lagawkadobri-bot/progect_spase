#pragma once
#include "core_types.hpp"
#include "mobs.hpp"

constexpr int NUM_SHARDS = 4;
constexpr float CHUNK_SIZE_METERS = 4000.0f;
constexpr int CHUNK_SIZE_GRID = 400;

struct OreDropRule
{
    unsigned item_id = 0;
    uint8_t count = 1;
    int min_chance = 1;
    int max_chance = 100;
};

struct OreType
{
    unsigned id = 0;
    int spawn_min = 0;
    int spawn_max = 0;
    float hp_mult = 1.0f;
    float radius_mult = 1.0f;
    float scan_time = 2.0f;
    unsigned scan_points = 1;
    std::string texture_path;
    std::string tex3d_path;
    std::string tex2d_path;
    Texture2D tex3d = { 0 };
    Texture2D tex2d = { 0 };
    bool tex_loaded = false;
    bool tex_loading = false;
    std::vector<OreDropRule> drops;
};

struct BiomeMeteorRule
{
    uint16_t ore_idx = 0;
    int chance_min = 0;
    int chance_max = 0;
};

struct BiomeType
{
    unsigned id = 0;
    std::string name;
    float radius = 1000.0f;
    float noise_freq = 0.001f;
    float noise_min = -1.0f;
    float noise_max = 1.0f;
    float spawn_threshold = 0.0f;
    int priority = 0;
    std::string skybox_path;
    std::string music_paths[3] = { "none", "none", "none" };
    Texture2D skybox_tex = { 0 };
    bool is_loaded = false;
    bool is_loading = false;
    std::vector<BiomeMeteorRule> meteors;
};

extern std::vector<OreType> ore_types;
extern std::vector<BiomeType> biome_types;
extern int current_biome_idx;

void LoadOresData();
void UnloadOresData();
void LoadBiomesData();
void UnloadAllBiomesAndOres();
int GetBiomeAtWorldPos(const Vector3& pos);
void UpdateBiomeStreamingAndSkybox(const Vector3& playerPos);
void UpdateBiomeMusic(float dt, bool isInGameplay = true);
void UnloadBiomeMusic();
void DrawBiomeSkybox(const Camera3D& cam);
int FindOreTypeByRoll(int roll);

struct meteor
{
    Model* model = nullptr;
    GridPos spawn_grid;
    uint32_t hp : 16;
    uint32_t radius : 16;
    uint16_t ore_idx = 0;
    bool scanned = false;

    meteor(int gx = 0, int gy = 0, int gz = 0, unsigned base_diam = 10, uint16_t ore_type_index = 0);
    const OreType& get_ore_info() const;
    out_3slot mine(unsigned dmg);
};

struct MeteorChunk
{
    GridPos coord;
    std::vector<meteor> meteors;
    bool render_visible = true; // false для логических чанков баз вне дистанции отрисовки
};

struct MeteorShard
{
    std::unordered_map<GridPos, MeteorChunk, GridPosHash> chunks;
    std::vector<meteor> meteors;
    std::vector<std::vector<Matrix>> transforms3D;
    std::vector<std::vector<Matrix>> transforms2D;
    bool dirty = true;
};

struct KnownMeteor
{
    GridPos pos;
    uint32_t hp = 0;
    uint32_t radius = 0;
    uint16_t ore_idx = 0;
    bool scanned = false;
};

struct MapMarker
{
    Vector3 pos = { 0.0f, 0.0f, 0.0f };
    char text[65] = "Marker";
    Color color = GOLD;
    bool track_on_hud = true;
};

extern std::array<MeteorShard, NUM_SHARDS> shards;
extern std::unordered_set<GridPos, GridPosHash> visited_chunks;
extern std::unordered_map<GridPos, KnownMeteor, GridPosHash> modified_meteors;
extern std::unordered_map<GridPos, std::vector<MobInstance>, GridPosHash> saved_chunk_mobs;
extern std::vector<MapMarker> map_markers;
extern bool has_opened_map;

inline GridPos WorldToChunkCoord(const Vector3& pos)
{
    return {
        (int)std::floor(pos.x / CHUNK_SIZE_METERS),
        (int)std::floor(pos.y / CHUNK_SIZE_METERS),
        (int)std::floor(pos.z / CHUNK_SIZE_METERS)
    };
}

inline Vector3 ChunkCoordToCenterWorld(GridPos c)
{
    return {
        (c.x + 0.5f) * CHUNK_SIZE_METERS,
        (c.y + 0.5f) * CHUNK_SIZE_METERS,
        (c.z + 0.5f) * CHUNK_SIZE_METERS
    };
}

inline int GetShardIndexForChunk(GridPos c)
{
    size_t h = GridPosHash{}(c);
    return (int)(h % NUM_SHARDS);
}

class gg;

struct MeteorSparkParticle
{
    Vector3 pos = { 0.0f, 0.0f, 0.0f };
    Vector3 vel = { 0.0f, 0.0f, 0.0f };
    Color color = ORANGE;
    float life = 0.0f;
    float max_life = 0.35f;
    float size = 0.18f;
};

void SpawnMeteorSparks(Vector3 hitPos, Vector3 normal, Color baseColor = ORANGE, int count = 14);
void UpdateMeteorSparks(float dt);
void DrawMeteorSparks();
void ClearMeteorSparks();

std::vector<meteor> GenerateChunkMeteors(GridPos chunkCoord);
void SpawnMeteors(const Vector3& playerPos, bool forceUpdate = false);
void update_known_meteor_hp(GridPos pos, unsigned new_hp, bool is_scanned, uint32_t radius = 0, uint16_t ore_idx = 0);
void SyncShardMeteors(int shardIdx);
bool DamageOrDestroyMeteor(GridPos meteorGridPos, unsigned dmg, out_3slot* outLoot = nullptr, bool* outDestroyed = nullptr);
bool MarkMeteorScanned(GridPos meteorGridPos);
void DrawSpaceMap3D(const gg& player);
