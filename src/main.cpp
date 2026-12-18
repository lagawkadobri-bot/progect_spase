
#include "structurs.hpp"
#include "engine_core.hpp"
#include "buildings.hpp"
#include "logistics.hpp"
#include "mining_power.hpp"
#include "crawt.hpp"
#include "science_ui.hpp"
#include "planets.hpp"
#include "player.hpp"
#include "equipment.hpp"
#include "mobs.hpp"
#include "turrets.hpp"
#include "rlgl.h"


extern MobManager mob_manager;
extern void UpdateBuildingLoopSounds(const Vector3& listenerPos, float dt);
static uint8_t build_turret_rotation = 0;


void DrawWorld3D(const gg& player);
void DrawMeteorsInstanced(const Camera3D& camera);
void InitGame();
void DrawUI(gg& player);
void UpdateWorld(gg& player);

unsigned hovered_tooltip_item_id = 0;


float radius_m = 1.0f;
// Глобальные ресурсы и списки мира
Model meteor3d;
Model dropModel;
Model laserModel;
Model laserBoomModel;
Texture2D inventori_texture;
Texture2D inventori_crawt;
Texture2D inventori_crawt_slot;
Texture2D hot;
std::vector<drop> droped;
std::vector<Texture2D> item_textures;
std::vector<Texture2D> drop_textures;
int world_seed = 0;
std::unordered_set<GridPos, GridPosHash> visited_chunks;
std::unordered_set<GridPos, GridPosHash> mob_populated_chunks;
std::unordered_map<GridPos, KnownMeteor, GridPosHash> modified_meteors;
std::unordered_map<GridPos, std::vector<MobInstance>, GridPosHash> saved_chunk_mobs;
std::vector<MapMarker> map_markers;
bool has_opened_map = false;
std::vector<Texture2D> meteor_textures;

int RunMainMenuLoop(bool hasActiveSession);
int DrawPauseMenuOverlay();
std::filesystem::path GetSelectedSaveToLoad();

bool is_game_paused = false;
static bool skip_first_physics_tick = false;

void update_known_meteor_hp(GridPos pos, unsigned new_hp, bool is_scanned, uint32_t radius, uint16_t ore_idx)
{
    auto it = modified_meteors.find(pos);
    if (it == modified_meteors.end())
    {
        modified_meteors.emplace(pos, KnownMeteor{ pos, new_hp, radius, ore_idx, is_scanned });
    }
    else
    {
        it->second.hp = new_hp;
        if (radius > 0) it->second.radius = radius;
        it->second.scanned = it->second.scanned || is_scanned;
    }
}
Texture2D laser_texture;

//uint8_t build_conv_dir; 
//uint8_t build_conv_roll;
// 4 независимых шарда для многопоточной обработки метеоритов
std::array<MeteorShard, NUM_SHARDS> shards;

// Динамические материалы под каждый тип руды из ores.txt
std::vector<Material> meteorMaterials;
std::vector<Material> farMeteorMaterials;

Shader instancingShader;
int locCamPos3D = -1, locCamDir3D = -1;

Mesh farQuadMesh = { 0 };
Shader farShader2D;
int locCamPos2D = -1, locCamDir2D = -1, locCamRight2D = -1, locCamUp2D = -1;

// Шейдер ближнего 3D-слоя с отсечением за спиной на GPU
const char* vsInstancing3D = R"(
#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in mat4 instanceTransform;

uniform mat4 mvp;
uniform vec3 camPos;
uniform vec3 camDir;

out vec2 fragTexCoord;

void main()
{
    vec3 objPos = instanceTransform[3].xyz;
    float radius = length(instanceTransform[0].xyz);
    if (dot(camDir, objPos - camPos) < -radius)
    {
        gl_Position = vec4(2.0, 2.0, 2.0, 0.0);
        return;
    }
    fragTexCoord = vertexTexCoord;
    gl_Position = mvp * instanceTransform * vec4(vertexPosition, 1.0);
}
)";

// Шейдер дальнего 2D-слоя (Billboard: автоповорот к камере + отсечение за спиной на GPU)
const char* vsInstancing2D = R"(
#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in mat4 instanceTransform;

uniform mat4 mvp;
uniform vec3 camPos;
uniform vec3 camDir;
uniform vec3 camRight;
uniform vec3 camUp;

out vec2 fragTexCoord;

void main()
{
    vec3 objPos = instanceTransform[3].xyz;
    float radius = length(instanceTransform[0].xyz);
    if (dot(camDir, objPos - camPos) < -radius)
    {
        gl_Position = vec4(2.0, 2.0, 2.0, 0.0);
        return;
    }

    vec3 worldPos = objPos
                  + camRight * (vertexPosition.x * radius * 2.0)
                  + camUp    * (vertexPosition.y * radius * 2.0);

    fragTexCoord = vertexTexCoord;
    gl_Position = mvp * vec4(worldPos, 1.0);
}
)";

const char* vsMapInstancing = R"(
#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in mat4 instanceTransform;

uniform mat4 mvp;
uniform vec3 camRight;
uniform vec3 camUp;

out vec2 fragTexCoord;
out vec4 fragColor;

void main()
{
    vec3 objPos = instanceTransform[3].xyz;
    float rawScale = instanceTransform[0].x;
    bool isScanned = rawScale > 0.0;
    float radius = abs(rawScale);

    // Frustum culling на GPU
    vec4 clipCenter = mvp * vec4(objPos, 1.0);
    float margin = radius * 3.0;
    if (clipCenter.w <= 0.0 ||
        abs(clipCenter.x) > clipCenter.w + margin ||
        abs(clipCenter.y) > clipCenter.w + margin)
    {
        gl_Position = vec4(2.0, 2.0, 2.0, 0.0);
        return;
    }

    vec3 worldPos = objPos
                  + camRight * (vertexPosition.x * radius * 2.0)
                  + camUp    * (vertexPosition.y * radius * 2.0);

    fragTexCoord = vertexTexCoord;
    fragColor = isScanned ? vec4(0.2, 1.0, 0.3, 1.0) : vec4(0.3, 0.75, 1.0, 1.0);
    gl_Position = mvp * vec4(worldPos, 1.0);
}
)";

const char* fsMapInstancing = R"(
#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

void main()
{
    // Процедурный круг без зависимости от внешних текстур
    vec2 uv = fragTexCoord * 2.0 - 1.0;
    float distSq = dot(uv, uv);
    if (distSq > 1.0) discard;

    float edge = smoothstep(1.0, 0.75, distSq);
    finalColor = vec4(fragColor.rgb * (0.7 + 0.3 * edge), 1.0);
}
)";



// Общий фрагментный шейдер без discard (для быстрой работы Early-Z на видеокарте)
const char* fsInstancing = R"(
#version 330
in vec2 fragTexCoord;
uniform sampler2D texture0;
uniform vec4 colDiffuse;
out vec4 finalColor;

void main()
{
    finalColor = texture(texture0, fragTexCoord) * colDiffuse;
}
)";

Font gameFont = { 0 };

void LoadGameFont()
{
    if (gameFont.texture.id != 0)
    {
        UnloadFont(gameFont);
        gameFont = { 0 };
    }

    // Формируем список кодов символов: английский (32..126) + кириллица (1024..1279)
    int codepoints[512];
    int count = 0;
    for (int i = 32; i <= 126; i++) codepoints[count++] = i;
    for (int i = 1024; i <= 1279; i++) codepoints[count++] = i;

    std::string resolvedFont = ResolveModAssetPath("assets/font.ttf");
    const char* fontPath = (!resolvedFont.empty() && std::filesystem::exists(resolvedFont))
        ? resolvedFont.c_str()
        : "C:/Windows/Fonts/arial.ttf";

    gameFont = LoadFontEx(fontPath, 32, codepoints, count);
    SetTextureFilter(gameFont.texture, TEXTURE_FILTER_BILINEAR);
}

void LoadMeteorTextures()
{
    for (size_t i = 1; i < meteor_textures.size(); i++)
    {
        if (meteor_textures[i].id != 0) UnloadTexture(meteor_textures[i]);
    }
    meteor_textures.clear();
    meteor_textures.push_back({ 0 });

    std::string folderPath = ResolveModAssetPath("assets/meteor");
    if (folderPath.empty() || !std::filesystem::exists(folderPath)) return;

    for (const auto& entry : std::filesystem::directory_iterator(folderPath))
    {
        if (entry.is_regular_file())
        {
            std::string stem = entry.path().stem().string();
            try
            {
                int id = std::stoi(stem);
                if (id > 0)
                {
                    if ((size_t)id >= meteor_textures.size())
                    {
                        meteor_textures.resize(id + 1, { 0 });
                    }
                    meteor_textures[id] = LoadTexture(entry.path().string().c_str());
                }
            }
            catch (...) {}
        }
    }
}

void LoadDropTextures()
{
    for (size_t i = 1; i < drop_textures.size(); i++)
    {
        if (drop_textures[i].id != 0) UnloadTexture(drop_textures[i]);
    }
    drop_textures.clear();
    drop_textures.push_back({ 0 });

    std::string folderPath = ResolveModAssetPath("assets/drop");
    if (folderPath.empty() || !std::filesystem::exists(folderPath)) return;

    for (const auto& entry : std::filesystem::directory_iterator(folderPath))
    {
        if (entry.is_regular_file())
        {
            std::string stem = entry.path().stem().string();
            try
            {
                int id = std::stoi(stem);
                if (id > 0)
                {
                    if ((size_t)id >= drop_textures.size())
                    {
                        drop_textures.resize(id + 1, { 0 });
                    }
                    drop_textures[id] = LoadTexture(entry.path().string().c_str());
                    if (drop_textures[id].id != 0)
                    {
                        GenTextureMipmaps(&drop_textures[id]);
                        SetTextureFilter(drop_textures[id], TEXTURE_FILTER_BILINEAR);
                    }
                }
            }
            catch (...) {}
        }
    }
}

std::vector<std::string> item_names;
std::vector<uint16_t> item_max_stacks;
extern std::vector<std::string> item_pickup_sound_paths;
extern std::vector<std::string> item_place_sound_paths;

const std::string& GetItemDisplayName(unsigned itemId)
{
    static const std::string unknown = "Неизвестный предмет";
    if (itemId < item_names.size() && !item_names[itemId].empty())
    {
        return item_names[itemId];
    }
    return unknown;
}

unsigned GetItemMaxStack(unsigned itemId)
{
    if (itemId < item_max_stacks.size() && item_max_stacks[itemId] > 0)
    {
        return (unsigned)item_max_stacks[itemId];
    }
    return 100u;
}

void LoadItemsData()
{
    ClearFluidItems();

    for (size_t i = 1; i < item_textures.size(); i++)
    {
        if (item_textures[i].id != 0) UnloadTexture(item_textures[i]);
    }
    item_textures.clear();
    item_textures.push_back({ 0 });

    item_names.clear();
    item_names.push_back("");

    item_max_stacks.clear();
    item_max_stacks.push_back(100);

    item_pickup_sound_paths.clear();
    item_pickup_sound_paths.push_back("");

    item_place_sound_paths.clear();
    item_place_sound_paths.push_back("");

    std::ifstream file = OpenModConfig("items.txt");
    if (!file.is_open()) return;

    std::string line;
    while (std::getline(file, line))
    {
        size_t f = line.find_first_not_of(" \t\r\n");
        if (f == std::string::npos) continue;
        if (line[f] == '#' || line.compare(f, 2, "//") == 0) continue;

        std::istringstream iss(line);
        unsigned id = 0;
        std::string texPath;
        if (!(iss >> id >> texPath) || id == 0) continue;

        std::string pickupSound = "none";
        std::string placeSound = "none";
        int isFluidFlag = 0;
        unsigned maxSt = 100;
        iss >> pickupSound >> placeSound >> isFluidFlag >> maxSt;

        if (id > 100000) continue;
        if ((size_t)id >= item_textures.size())
        {
            item_textures.resize((size_t)id + 1, { 0 });
            item_names.resize((size_t)id + 1, "");
            item_max_stacks.resize((size_t)id + 1, 100);
            item_pickup_sound_paths.resize((size_t)id + 1, "");
            item_place_sound_paths.resize((size_t)id + 1, "");
        }

        if (isFluidFlag != 0)
        {
            RegisterFluidItem(id);
        }

        unsigned clampedStack = std::clamp(maxSt, 1u, 65535u);
        item_max_stacks[id] = (uint16_t)clampedStack;

        item_pickup_sound_paths[id] = (pickupSound != "none") ? pickupSound : "";
        item_place_sound_paths[id]  = (placeSound != "none")  ? placeSound  : "";

        // Извлекаем имя файла без пути и без расширения, заменяем '_' на ' '
        std::string resolvedTexPath = ResolveModAssetPath(texPath);
        std::filesystem::path p = std::filesystem::u8path(resolvedTexPath);
        std::string displayName = p.stem().u8string();
        for (size_t k = 0; k < displayName.size(); k++)
        {
            if (displayName[k] == '_') displayName[k] = ' ';
        }
        item_names[id] = displayName;

        if (!resolvedTexPath.empty() && std::filesystem::exists(p))
        {
            // Читаем байты файла через std::ifstream(p) — он корректно открывает русские пути в UTF-8 на Windows!
            std::ifstream imgFile(p, std::ios::binary | std::ios::ate);
            if (imgFile.is_open())
            {
                std::streamsize size = imgFile.tellg();
                imgFile.seekg(0, std::ios::beg);
                std::vector<unsigned char> buffer((size_t)size);
                if (imgFile.read((char*)buffer.data(), size))
                {
                    std::string ext = p.extension().string();
                    Image img = LoadImageFromMemory(ext.c_str(), buffer.data(), (int)size);
                    if (img.data != nullptr)
                    {
                        item_textures[id] = LoadTextureFromImage(img);
                        UnloadImage(img);
                        if (item_textures[id].id != 0)
                        {
                            GenTextureMipmaps(&item_textures[id]);
                            SetTextureFilter(item_textures[id], TEXTURE_FILTER_BILINEAR);
                        }
                    }

                }
            }
        }
    }
    file.close();
}

// Рисует плашку с именем предмета рядом с курсором при наведении
void DrawItemHoverTooltip(unsigned itemId)
{
    if (itemId == 0) return;

    const std::string& name = GetItemDisplayName(itemId);
    const char* txt = name.c_str();
    int fontSize = 16;

    Vector2 txtSz = (gameFont.texture.id != 0)
        ? MeasureTextEx(gameFont, txt, (float)fontSize, 1.0f)
        : Vector2{ (float)MeasureText(txt, fontSize), (float)fontSize };

    Vector2 mouse = GetMousePosition();
    float padX = 10.0f;
    float padY = 6.0f;
    float boxW = txtSz.x + padX * 2.0f;
    float boxH = txtSz.y + padY * 2.0f;

    float bx = mouse.x + 16.0f;
    float by = mouse.y + 16.0f;
    if (bx + boxW > GetScreenWidth() - 8.0f)  bx = mouse.x - boxW - 10.0f;
    if (by + boxH > GetScreenHeight() - 8.0f) by = mouse.y - boxH - 10.0f;

    Rectangle rect = { bx, by, boxW, boxH };
    DrawUiPanelBg(ui_textures.hud_research, rect, WHITE, Color{ 225, 230, 238, 245 }, BLACK);
    DrawTextRu(txt, (int)(bx + padX), (int)(by + padY), fontSize, BLACK);
}

// --- ДЕТЕРМИНИРОВАННЫЙ 3D ШУМ ПЕРЛИНА ---
static float FadePerlin(float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }
static float LerpPerlin(float t, float a, float b) { return a + t * (b - a); }

static int Hash3D(int x, int y, int z, int seed)
{
    int h = x * 374761393 + y * 668265263 + z * 2147483647 + seed * 1274126177;
    h = (h ^ (h >> 13)) * 1274126177;
    return h ^ (h >> 16);
}

static float Grad3D(int hash, float x, float y, float z)
{
    int h = hash & 15;
    float u = h < 8 ? x : y;
    float v = h < 4 ? y : (h == 12 || h == 14 ? x : z);
    return ((h & 1) == 0 ? u : -u) + ((h & 2) == 0 ? v : -v);
}

float Perlin3D(float x, float y, float z, int seed)
{
    int X = (int)std::floor(x);
    int Y = (int)std::floor(y);
    int Z = (int)std::floor(z);

    x -= std::floor(x);
    y -= std::floor(y);
    z -= std::floor(z);

    float u = FadePerlin(x);
    float v = FadePerlin(y);
    float w = FadePerlin(z);

    int A = Hash3D(X, Y, Z, seed);
    int AA = Hash3D(X, Y, Z + 1, seed);
    int AB = Hash3D(X, Y + 1, Z, seed);
    int ABA = Hash3D(X, Y + 1, Z + 1, seed);
    int B = Hash3D(X + 1, Y, Z, seed);
    int BA = Hash3D(X + 1, Y, Z + 1, seed);
    int BB = Hash3D(X + 1, Y + 1, Z, seed);
    int BBA = Hash3D(X + 1, Y + 1, Z + 1, seed);

    float res = LerpPerlin(w,
        LerpPerlin(v,
            LerpPerlin(u, Grad3D(A, x, y, z), Grad3D(B, x - 1, y, z)),
            LerpPerlin(u, Grad3D(AB, x, y - 1, z), Grad3D(BB, x - 1, y - 1, z))),
        LerpPerlin(v,
            LerpPerlin(u, Grad3D(AA, x, y, z - 1), Grad3D(BA, x - 1, y, z - 1)),
            LerpPerlin(u, Grad3D(ABA, x, y - 1, z - 1), Grad3D(BBA, x - 1, y - 1, z - 1))));

    return res;
}

Mesh CreateBillboardQuadMesh()
{
    Mesh mesh = { 0 };
    mesh.triangleCount = 2;
    mesh.vertexCount = 6;

    mesh.vertices = (float*)MemAlloc(6 * 3 * sizeof(float));
    mesh.texcoords = (float*)MemAlloc(6 * 2 * sizeof(float));

    std::array<float, 18> verts = {
        -0.5f, -0.5f, 0.0f,   0.5f, -0.5f, 0.0f,   0.5f,  0.5f, 0.0f,
        -0.5f, -0.5f, 0.0f,   0.5f,  0.5f, 0.0f,  -0.5f,  0.5f, 0.0f
    };
    std::array<float, 12> uvs = {
        0.0f, 1.0f,   1.0f, 1.0f,   1.0f, 0.0f,
        0.0f, 1.0f,   1.0f, 0.0f,   0.0f, 0.0f
    };

    for (size_t i = 0; i < verts.size(); i++) mesh.vertices[i] = verts[i];
    for (size_t i = 0; i < uvs.size(); i++) mesh.texcoords[i] = uvs[i];

    UploadMesh(&mesh, false);
    return mesh;
}

static bool gameplay_assets_loaded = false;

static void ReloadGameplayVisualAssets()
{
    if (inventori_texture.id != 0) { UnloadTexture(inventori_texture); inventori_texture = { 0 }; }
    if (inventori_crawt.id != 0) { UnloadTexture(inventori_crawt); inventori_crawt = { 0 }; }
    if (inventori_crawt_slot.id != 0) { UnloadTexture(inventori_crawt_slot); inventori_crawt_slot = { 0 }; }
    if (hot.id != 0) { UnloadTexture(hot); hot = { 0 }; }
    if (laser_texture.id != 0) { UnloadTexture(laser_texture); laser_texture = { 0 }; }

    if (dropModel.meshCount > 0) { UnloadModel(dropModel); dropModel = { 0 }; }
    if (meteor3d.meshCount > 0) { UnloadModel(meteor3d); meteor3d = { 0 }; }
    if (laserModel.meshCount > 0) { UnloadModel(laserModel); laserModel = { 0 }; }
    if (laserBoomModel.meshCount > 0) { UnloadModel(laserBoomModel); laserBoomModel = { 0 }; }

    inventori_texture = LoadTexture(ResolveModAssetPath("assets/inventori.png").c_str());
    inventori_crawt = LoadTexture(ResolveModAssetPath("assets/inventori_crawt.png").c_str());
    inventori_crawt_slot = LoadTexture(ResolveModAssetPath("assets/inventori_crawt_slot.png").c_str());
    hot = LoadTexture(ResolveModAssetPath("assets/hot.png").c_str());

    LoadDropTextures();
    LoadLabTextures();
    LoadUiTextures();

    dropModel = LoadModel(ResolveModAssetPath("assets/meteor.glb").c_str());
    meteor3d = LoadModel(ResolveModAssetPath("assets/meteor.glb").c_str());

    laser_texture = LoadTexture(ResolveModAssetPath("assets/laser.png").c_str());
    laserModel = LoadModel(ResolveModAssetPath("assets/laser.glb").c_str());
    if (laser_texture.id != 0)
    {
        for (int i = 0; i < laserModel.materialCount; i++)
            laserModel.materials[i].maps[MATERIAL_MAP_DIFFUSE].texture = laser_texture;
    }

    laserBoomModel = LoadModel(ResolveModAssetPath("assets/laser_bom.glb").c_str());
    if (laser_texture.id != 0)
    {
        for (int i = 0; i < laserBoomModel.materialCount; i++)
            laserBoomModel.materials[i].maps[MATERIAL_MAP_DIFFUSE].texture = laser_texture;
    }
}

void EnsureGameplayAssetsLoaded()
{
    if (gameplay_assets_loaded) return;
    gameplay_assets_loaded = true;

    ReloadGameplayVisualAssets();

    instancingShader = LoadShaderFromMemory(vsInstancing3D, fsInstancing);
    instancingShader.locs[SHADER_LOC_MATRIX_MVP] = GetShaderLocation(instancingShader, "mvp");
    *(instancingShader.locs + 10) = GetShaderLocationAttrib(instancingShader, "instanceTransform");
    locCamPos3D = GetShaderLocation(instancingShader, "camPos");
    locCamDir3D = GetShaderLocation(instancingShader, "camDir");
    g_instancedBatcher.Init(instancingShader, locCamPos3D, locCamDir3D);

    farQuadMesh = CreateBillboardQuadMesh();
    farShader2D = LoadShaderFromMemory(vsInstancing2D, fsInstancing);
    farShader2D.locs[SHADER_LOC_MATRIX_MVP] = GetShaderLocation(farShader2D, "mvp");
    *(farShader2D.locs + 10) = GetShaderLocationAttrib(farShader2D, "instanceTransform");
    locCamPos2D = GetShaderLocation(farShader2D, "camPos");
    locCamDir2D = GetShaderLocation(farShader2D, "camDir");
    locCamRight2D = GetShaderLocation(farShader2D, "camRight");
    locCamUp2D = GetShaderLocation(farShader2D, "camUp");

    ReloadAllModConfigs();
}

void ResetWorldForNewGame(gg& player)
{
    world_seed = GetRandomValue(1, 99999999);
    for (int s = 0; s < NUM_SHARDS; s++)
    {
        shards[s].chunks.clear();
        shards[s].transforms3D.clear();
        shards[s].transforms2D.clear();
        shards[s].dirty = true;
    }
    visited_chunks.clear();
    mob_populated_chunks.clear();
    modified_meteors.clear();
    saved_chunk_mobs.clear();
    map_markers.clear();
    droped.clear();
    shots.clear();
    potok_cr.clear();
    ClearMeteorSparks();
    mob_manager.ClearAllMobs();
    turret_manager.ClearAllTurrets();

    world_grids.clear();
    next_build_grid_id = 1;
    research_queue.clear();

    for (size_t i = 0; i < tech_tree.size(); i++)
    {
        tech_tree[i].completed = tech_tree[i].req_lines.empty();
        for (size_t r = 0; r < tech_tree[i].req_lines.size(); r++)
        {
            tech_tree[i].req_lines[r].current = 0;
        }
    }
    sync_unlocked_recipes();

    has_opened_block = false;
    has_opened_inserter = false;
    has_opened_drill = false;
    has_opened_lab = false;
    has_opened_tech_tree = false;
    has_opened_map = false;
    is_game_paused = false;

    player = gg(0.0f, 2.0f, 0.0f);
    player.ApplyRulesDefaults();
    player.reset_physics();
    SpawnMeteors(player.data.xyz, true); // <-- ОБЯЗАТЕЛЬНО true для сброса кэша!


}

UiTextures ui_textures;

static std::string completed_tech_popup_name;
static float completed_tech_popup_timer = 0.0f;

void LoadUiTextures()
{
    UnloadUiTextures();
    auto tryLoad = [](const char* path) -> Texture2D {
        std::string resolved = ResolveModAssetPath(path);
        if (!resolved.empty() && std::filesystem::exists(resolved)) return LoadTexture(resolved.c_str());
        return { 0 };
    };
    ui_textures.panel_factory  = tryLoad("assets/ui/panel_factory.png");
    ui_textures.panel_lab      = tryLoad("assets/ui/panel_lab.png");
    ui_textures.panel_drill    = tryLoad("assets/ui/panel_drill.png");
    ui_textures.panel_inserter = tryLoad("assets/ui/panel_inserter.png");
    ui_textures.slot_machine   = tryLoad("assets/ui/slot_machine.png");
    ui_textures.tech_bg        = tryLoad("assets/ui/tech_bg.png");
    ui_textures.tech_card      = tryLoad("assets/ui/tech_card.png");
    ui_textures.tech_queue     = tryLoad("assets/ui/tech_queue.png");
    ui_textures.hud_research   = tryLoad("assets/ui/hud_research.png");
}

void UnloadUiTextures()
{
    if (ui_textures.panel_factory.id != 0)  { UnloadTexture(ui_textures.panel_factory);  ui_textures.panel_factory = { 0 }; }
    if (ui_textures.panel_lab.id != 0)      { UnloadTexture(ui_textures.panel_lab);      ui_textures.panel_lab = { 0 }; }
    if (ui_textures.panel_drill.id != 0)    { UnloadTexture(ui_textures.panel_drill);    ui_textures.panel_drill = { 0 }; }
    if (ui_textures.panel_inserter.id != 0) { UnloadTexture(ui_textures.panel_inserter); ui_textures.panel_inserter = { 0 }; }
    if (ui_textures.slot_machine.id != 0)   { UnloadTexture(ui_textures.slot_machine);   ui_textures.slot_machine = { 0 }; }
    if (ui_textures.tech_bg.id != 0)        { UnloadTexture(ui_textures.tech_bg);        ui_textures.tech_bg = { 0 }; }
    if (ui_textures.tech_card.id != 0)      { UnloadTexture(ui_textures.tech_card);      ui_textures.tech_card = { 0 }; }
    if (ui_textures.tech_queue.id != 0)     { UnloadTexture(ui_textures.tech_queue);     ui_textures.tech_queue = { 0 }; }
    if (ui_textures.hud_research.id != 0)   { UnloadTexture(ui_textures.hud_research);   ui_textures.hud_research = { 0 }; }
}


void DrawUiPanelBg(Texture2D tex, Rectangle rect, Color tint, Color fallbackFill, Color fallbackBorder)
{
    if (tex.id != 0)
    {
        DrawTexturePro(tex, { 0.0f, 0.0f, (float)tex.width, (float)tex.height }, rect, { 0.0f, 0.0f }, 0.0f, tint);
    }
    else
    {
        DrawRectangleRec(rect, fallbackFill);
        DrawRectangleLinesEx(rect, 1.5f, fallbackBorder);
    }
}

void TriggerTechCompletedPopup(const std::string& techName)
{
    completed_tech_popup_name = techName;
    completed_tech_popup_timer = 5.0f; // Показываем баннер 5 секунд
}

// Виджет активного исследования в правом верхнем углу HUD (как в Factorio) + всплывающее уведомление
void DrawActiveResearchHud()
{
    int screenW = GetScreenWidth();
    float dt = GetFrameTime();

    // 1. Всплывающее сообщение при достижении 100%
    if (completed_tech_popup_timer > 0.0f)
    {
        completed_tech_popup_timer -= dt;
        float alphaRatio = (completed_tech_popup_timer > 1.0f) ? 1.0f : completed_tech_popup_timer;
        unsigned char a = (unsigned char)(alphaRatio * 245.0f);

        float popW = 460.0f;
        float popH = 68.0f;
        float popX = (screenW - popW) * 0.5f;
        float popY = 48.0f;

        DrawUiPanelBg(ui_textures.hud_research, { popX, popY, popW, popH }, { 255, 255, 255, a }, { 20, 45, 28, a }, { 255, 215, 0, a });
        DrawTextRu("ИССЛЕДОВАНИЕ ЗАВЕРШЕНО!", (int)popX + 20, (int)popY + 10, 18, { 255, 215, 0, a });
        DrawTextRu(completed_tech_popup_name.c_str(), (int)popX + 20, (int)popY + 36, 16, { 120, 255, 140, a });
    }

    // 2. Плашка текущего исследования в правом верхнем углу (под счётчиком FPS)
    if (research_queue.empty()) return;

    unsigned activeId = research_queue.front();
    const TechNode* activeNode = nullptr;
    for (size_t i = 0; i < tech_tree.size(); i++)
    {
        if (tech_tree[i].id == activeId) { activeNode = &tech_tree[i]; break; }
    }
    if (!activeNode) return;

    // Складываем все требуемые параметры (100%) и все выполненные (округляем в меньшую сторону)
    uint64_t totalReq = 0;
    uint64_t totalCur = 0;
    for (size_t r = 0; r < activeNode->req_lines.size(); r++)
    {
        totalReq += activeNode->req_lines[r].required;
        totalCur += std::min(activeNode->req_lines[r].current, activeNode->req_lines[r].required);
    }

    int pct = (totalReq > 0) ? (int)((totalCur * 100ULL) / totalReq) : 100;
    if (pct > 100) pct = 100;
    if (pct == 100 && !activeNode->completed) pct = 99; // Гарантия, что раньше времени 100% не покажет

    float boxW = 290.0f;
    float boxH = 66.0f;
    float boxX = (float)screenW - boxW - 14.0f;
    float boxY = 38.0f;

    DrawUiPanelBg(ui_textures.hud_research, { boxX, boxY, boxW, boxH }, WHITE, Fade(Color{ 14, 18, 28, 255 }, 0.86f), PURPLE);
    DrawTextRu(activeNode->title_desc.c_str(), (int)boxX + 12, (int)boxY + 8, 15, GOLD);

    // Полоса прогресса (без показа наград)
    float barX = boxX + 12.0f;
    float barY = boxY + 34.0f;
    float barW = boxW - 24.0f;
    float barH = 20.0f;

    DrawRectangle((int)barX, (int)barY, (int)barW, (int)barH, Fade(BLACK, 0.7f));
    DrawRectangle((int)barX, (int)barY, (int)(barW * (pct / 100.0f)), (int)barH, PURPLE);
    DrawRectangleLines((int)barX, (int)barY, (int)barW, (int)barH, SKYBLUE);

    const char* pctStr = TextFormat("%d%%", pct);
    int txtW = (gameFont.texture.id != 0) ? (int)MeasureTextEx(gameFont, pctStr, 15.0f, 1.0f).x : MeasureText(pctStr, 15);
    DrawTextRu(pctStr, (int)(barX + (barW - txtW) * 0.5f), (int)barY + 3, 15, WHITE);
}

// Отрисовка 3D-меток в основном HUD игрока (если включено отслеживание вне карты)
void DrawHudMarkers(const gg& player)
{
    if (map_markers.empty()) return;

    int screenW = GetScreenWidth();
    int screenH = GetScreenHeight();
    Vector3 camPos = player.data.camera.position;
    Vector3 camDir = Vector3Normalize(Vector3Subtract(player.data.camera.target, camPos));

    for (size_t i = 0; i < map_markers.size(); i++)
    {
        const MapMarker& mk = map_markers[i];
        if (!mk.track_on_hud) continue;

        Vector3 toMk = Vector3Subtract(mk.pos, camPos);
        float dist = Vector3Length(toMk);
        if (dist < 1.0f) continue;

        float dot = Vector3DotProduct(camDir, Vector3Scale(toMk, 1.0f / dist));
        Vector2 sp = GetWorldToScreen(mk.pos, player.data.camera);

        if (dot <= 0.0f)
        {
            sp.x = (float)screenW - sp.x;
            sp.y = (float)screenH - 25.0f;
        }

        sp.x = Clamp(sp.x, 28.0f, (float)screenW - 28.0f);
        sp.y = Clamp(sp.y, 28.0f, (float)screenH - 28.0f);

        DrawPoly(sp, 4, 8.0f, 0.0f, mk.color);
        DrawPolyLines(sp, 4, 10.0f, 0.0f, WHITE);
        DrawTextRu(TextFormat("%s (%.0fm)", mk.text, dist), (int)sp.x + 12, (int)sp.y - 8, 14, mk.color);
    }
}

void ReloadAllModConfigs()
{
    UnloadCraftSoundsCache();
    UnloadInventorySoundsCache();
    LoadGameFont();
    see();
    LoadPowerData();
    LoadFoundationsData();
    LoadCraftFoldersData();
    LoadItemsData();
    if (gameplay_assets_loaded)
    {
        ReloadGameplayVisualAssets();
    }
    LoadConveyorsData();
    LoadInsertersData();
    LoadDrillsData();
    LoadBlocksData();
    LoadScienceData();
    LoadLabsData();
    LoadOresData();
    LoadBiomesData();
    LoadPlanetsData();
    LoadTechTreeData();

    mob_manager.Unload();
    mob_manager.Init();
    mob_manager.LoadConfig("mobs.txt");

    turret_manager.Unload();
    turret_manager.Init();
    turret_manager.LoadConfig("turrets.txt");
    ReloadEquipmentConfigs();
    ApplyGameRulesLocksToSettings();
    RegisterMiningPowerBlueprintHooks();


    meteorMaterials.resize(ore_types.size());
    farMeteorMaterials.resize(ore_types.size());
    for (size_t i = 0; i < ore_types.size(); i++)
    {
        meteorMaterials[i] = LoadMaterialDefault();
        meteorMaterials[i].shader = instancingShader;
        if (ore_types[i].tex3d.id != 0) meteorMaterials[i].maps[MATERIAL_MAP_DIFFUSE].texture = ore_types[i].tex3d;
        else meteorMaterials[i].maps[MATERIAL_MAP_DIFFUSE].color = GRAY;

        farMeteorMaterials[i] = LoadMaterialDefault();
        farMeteorMaterials[i].shader = farShader2D;
        if (ore_types[i].tex2d.id != 0) farMeteorMaterials[i].maps[MATERIAL_MAP_DIFFUSE].texture = ore_types[i].tex2d;
        else farMeteorMaterials[i].maps[MATERIAL_MAP_DIFFUSE].color = GRAY;
    }
}
// Полноэкранная 3D-карта разведки (открывается на KEY_M)
void DrawSpaceMap3D(const gg& player)
{
    int screenW = GetScreenWidth();
    int screenH = GetScreenHeight();

    static Camera3D mapCam = { { 0.0f, 300.0f, -300.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, 60.0f, CAMERA_PERSPECTIVE };
    static float mapYaw = 0.0f;
    static float mapPitch = 0.65f;
    static float mapZoomDist = 450.0f;
    static bool mapInit = false;

    static int editingMarkerIdx = -1;
    static Shader mapShader = { 0 };
    static int locMapRight = -1, locMapUp = -1;
    static Material mapMaterial = { 0 };

    if (!mapInit)
    {
        mapCam.target = player.data.xyz;
        mapInit = true;

        mapShader = LoadShaderFromMemory(vsMapInstancing, fsMapInstancing);
        mapShader.locs[SHADER_LOC_MATRIX_MVP] = GetShaderLocation(mapShader, "mvp");
        *(mapShader.locs + 10) = GetShaderLocationAttrib(mapShader, "instanceTransform");
        locMapRight = GetShaderLocation(mapShader, "camRight");
        locMapUp = GetShaderLocation(mapShader, "camUp");

        mapMaterial = LoadMaterialDefault();
        mapMaterial.shader = mapShader;
        mapMaterial.maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
        if (!ore_types.empty() && ore_types.front().tex2d.id != 0)
            mapMaterial.maps[MATERIAL_MAP_DIFFUSE].texture = ore_types.front().tex2d;
    }

    static size_t lastVisitedCount = 0;
    static size_t lastModifiedCount = 0;
    static int lastMapSeed = -1;

    bool needRebuildMapData = (lastVisitedCount != visited_chunks.size()) ||
                              (lastModifiedCount != modified_meteors.size()) ||
                              (lastMapSeed != world_seed);

    if (needRebuildMapData)
    {
        lastVisitedCount = visited_chunks.size();
        lastModifiedCount = modified_meteors.size();
        lastMapSeed = world_seed;
        mapCam.target = player.data.xyz;
        editingMarkerIdx = -1;
    }

    float dt = GetFrameTime();
    Vector2 mousePos = GetMousePosition();
    bool overEditor = false;
    Rectangle editorRect = { (float)(screenW / 2 - 180), (float)(screenH / 2 - 130), 360.0f, 260.0f };
    if (editingMarkerIdx >= 0 && editingMarkerIdx < (int)map_markers.size())
    {
        overEditor = CheckCollisionPointRec(mousePos, editorRect);
    }

    // 1. Управление камерой карты: единые бинды + вращение/сдвиг мышью + скролл
    Vector3 fwd = { std::sin(mapYaw), 0.0f, std::cos(mapYaw) };
    Vector3 right = { -std::cos(mapYaw), 0.0f, std::sin(mapYaw) };
    float moveSpd = (mapZoomDist * 0.9f) * dt;
    if (IsActionDown(ACT_SPRINT)) moveSpd *= 2.5f;

    if (editingMarkerIdx == -1)
    {
        if (IsActionDown(ACT_MOVE_FWD))   mapCam.target = Vector3Add(mapCam.target, Vector3Scale(fwd, moveSpd));
        if (IsActionDown(ACT_MOVE_BACK))  mapCam.target = Vector3Subtract(mapCam.target, Vector3Scale(fwd, moveSpd));
        if (IsActionDown(ACT_MOVE_LEFT))  mapCam.target = Vector3Subtract(mapCam.target, Vector3Scale(right, moveSpd));
        if (IsActionDown(ACT_MOVE_RIGHT)) mapCam.target = Vector3Add(mapCam.target, Vector3Scale(right, moveSpd));
        if (IsActionDown(ACT_MAP_UP))     mapCam.target.y += moveSpd;
        if (IsActionDown(ACT_MAP_DOWN))   mapCam.target.y -= moveSpd;
        if (IsKeyPressed(KEY_C))
        {
            mapCam.target = player.data.xyz;
            mapZoomDist = 450.0f;
            mapPitch = 0.65f;
        }
    }

    if (!overEditor)
    {
        if (IsMouseButtonDown(MOUSE_BUTTON_MIDDLE) || (IsMouseButtonDown(MOUSE_BUTTON_RIGHT) && IsKeyDown(KEY_LEFT_ALT)))
        {
            Vector2 delta = GetMouseDelta();
            float invX = game_settings.invert_x ? -1.0f : 1.0f;
            float invY = game_settings.invert_y ? -1.0f : 1.0f;
            mapYaw -= delta.x * 0.006f * invX;
            mapPitch += delta.y * 0.006f * invY;
            mapPitch = Clamp(mapPitch, -1.45f, 1.45f);
        }
        else if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT) && editingMarkerIdx == -1)
        {
            // Перетаскиваем карту только при реальном движении мыши (не мешаем клику ПКМ по метке)
            Vector2 delta = GetMouseDelta();
            if (std::fabs(delta.x) > 0.1f || std::fabs(delta.y) > 0.1f)
            {
                float panScale = mapZoomDist * 0.0015f;
                mapCam.target = Vector3Subtract(mapCam.target, Vector3Scale(right, delta.x * panScale));
                mapCam.target = Vector3Add(mapCam.target, Vector3Scale(fwd, delta.y * panScale));
            }
        }

        float wheel = GetMouseWheelMove();
        if (wheel != 0.0f)
        {
            mapZoomDist -= wheel * (mapZoomDist * 0.15f);
            mapZoomDist = Clamp(mapZoomDist, 60.0f, 35000.0f);
        }
    }

    mapCam.position = {
        mapCam.target.x - std::sin(mapYaw) * std::cos(mapPitch) * mapZoomDist,
        mapCam.target.y + std::sin(mapPitch) * mapZoomDist,
        mapCam.target.z - std::cos(mapYaw) * std::cos(mapPitch) * mapZoomDist
    };

        // 2. Вычисляем радиус прорисовки чанков вокруг камеры карты (1..25 из настроек + бонус от отдаления камеры)
    int baseMapRad = (int)Clamp((float)game_settings.map_render_radius, 1.0f, 25.0f);
    // Каждые 4000 м удаления камеры (1 чанк) добавляют +1 к радиусу видимости (позволяет выходить за 25-30 при отдалении)
    int zoomBonus = (int)(mapZoomDist / CHUNK_SIZE_METERS);
    int effectiveMapRad = baseMapRad + zoomBonus;
    int halfExtent = effectiveMapRad - 1; // 1 -> 0 (1x1x1), 2 -> 1 (3x3x3), 3 -> 2 (5x5x5)...

    GridPos mapCamChunk = WorldToChunkCoord(mapCam.target);

    // Порог фильтрации по ХП в зависимости от зума
    int zoomStep = (int)(mapZoomDist / 350.0f);
    unsigned minHpFilter = (unsigned)(zoomStep * 15);

    // 3. Собираем метеориты только из разведанных чанков внутри активного куба вокруг камеры карты
    static std::vector<KnownMeteor> allMapMeteors;
    static std::vector<KnownMeteor> flatKnown;
    static std::vector<Matrix> mapMatrices;
    static int cachedZoomStep = -1;
    static GridPos lastMapCamChunk = { 999999, 999999, 999999 };
    static int lastEffectiveMapRad = -1;

    bool chunkWindowChanged = !(mapCamChunk == lastMapCamChunk) || (effectiveMapRad != lastEffectiveMapRad);

    if (needRebuildMapData || chunkWindowChanged)
    {
        lastMapCamChunk = mapCamChunk;
        lastEffectiveMapRad = effectiveMapRad;
        allMapMeteors.clear();

        // Оптимальный проход: выбираем меньшее множество (объём куба или размер visited_chunks)
        long long side = (long long)halfExtent * 2 + 1;
        long long cubeVolume = side * side * side;

        auto appendChunkMeteorsToMap = [&](GridPos chCoord) {
            if (ore_types.empty()) return;

            const int sectorSize = 50;
            int startX = chCoord.x * CHUNK_SIZE_GRID;
            int startY = chCoord.y * CHUNK_SIZE_GRID;
            int startZ = chCoord.z * CHUNK_SIZE_GRID;
            int endX = startX + CHUNK_SIZE_GRID;
            int endY = startY + CHUNK_SIZE_GRID;
            int endZ = startZ + CHUNK_SIZE_GRID;

            for (int gx = startX; gx < endX; gx += sectorSize)
            {
                for (int gy = startY; gy < endY; gy += sectorSize)
                {
                    for (int gz = startZ; gz < endZ; gz += sectorSize)
                    {
                        int oreTypeIdx = -1;
                        Vector3 cellWorld = { gx * 10.0f, gy * 10.0f, gz * 10.0f };
                        int bIdx = GetBiomeAtWorldPos(cellWorld);

                        float noiseVal = Clamp(Perlin3D(gx * 0.03f, gy * 0.03f, gz * 0.03f, world_seed), -1.0f, 1.0f);
                        int hRoll = Hash3D(gx, gy, gz, world_seed + 555);

                        if (bIdx >= 0 && bIdx < (int)biome_types.size() && !biome_types[bIdx].meteors.empty())
                        {
                            int bioRoll = (int)std::round(((noiseVal + 1.0) * 0.5) * 700.0) + (std::abs(hRoll) % 301);
                            bioRoll = (int)Clamp((float)bioRoll, 0.0f, 1000.0f);

                            for (const auto& rule : biome_types[bIdx].meteors)
                            {
                                if (bioRoll >= rule.chance_min && bioRoll <= rule.chance_max && rule.ore_idx < ore_types.size())
                                {
                                    oreTypeIdx = (int)rule.ore_idx;
                                    break;
                                }
                            }
                        }

                        if (oreTypeIdx == -1)
                        {
                            int spawnRoll = 1 + (int)((((noiseVal + 1.0) * 0.5) * 70000.0 + (std::abs(hRoll) % 30000))) % 100000;
                            oreTypeIdx = FindOreTypeByRoll(spawnRoll);
                        }

                        if (oreTypeIdx != -1 && (std::abs(Hash3D(gx, gy, gz, world_seed + 777)) % 300 != 0))
                        {
                            oreTypeIdx = -1;
                        }

                        if (gx == 0 && gy == 0 && gz == 0 && !ore_types.empty())
                        {
                            oreTypeIdx = 0;
                        }

                        if (oreTypeIdx != -1)
                        {
                            GridPos candidate = {
                                gx + (Hash3D(gx, gy, gz, world_seed + 11) % 10),
                                gy + (Hash3D(gx, gy, gz, world_seed + 22) % 10),
                                gz + (Hash3D(gx, gy, gz, world_seed + 33) % 10)
                            };
                            if (gx == 0 && gy == 0 && gz == 0) candidate = { 0, 1, 20 };

                            unsigned baseDiam = 2 + (unsigned)(std::abs(Hash3D(gx, gy, gz, world_seed + 99)) % 9);
                            const OreType& info = ore_types[(size_t)oreTypeIdx];
                            uint32_t mHp = (uint32_t)(baseDiam * info.hp_mult);
                            uint16_t mRad = (uint16_t)(baseDiam * info.radius_mult);
                            bool mScanned = false;

                            Vector3 mWorldPos = candidate.toWorld();
                            float mWorldRad = (float)mRad * radius_m;
                            bool insidePlanet = false;
                            for (size_t p = 0; p < world_planets.size(); p++)
                            {
                                float limit = world_planets[p].gravity_radius + mWorldRad;
                                if (Vector3DistanceSqr(mWorldPos, world_planets[p].center) <= limit * limit)
                                {
                                    insidePlanet = true;
                                    break;
                                }
                            }
                            if (insidePlanet) continue;

                            auto modIt = modified_meteors.find(candidate);
                            if (modIt != modified_meteors.end())
                            {
                                if (modIt->second.hp == 0) continue;
                                mHp = modIt->second.hp;
                                mScanned = modIt->second.scanned;
                            }

                            if (mHp > 0)
                            {
                                allMapMeteors.push_back({ candidate, mHp, mRad, (uint16_t)oreTypeIdx, mScanned });
                            }
                        }
                    }
                }
            }
        };

        if (cubeVolume <= (long long)visited_chunks.size())
        {
            for (int dx = -halfExtent; dx <= halfExtent; dx++)
            {
                for (int dy = -halfExtent; dy <= halfExtent; dy++)
                {
                    for (int dz = -halfExtent; dz <= halfExtent; dz++)
                    {
                        GridPos chCoord = { mapCamChunk.x + dx, mapCamChunk.y + dy, mapCamChunk.z + dz };
                        if (visited_chunks.find(chCoord) == visited_chunks.end()) continue;
                        appendChunkMeteorsToMap(chCoord);
                    }
                }
            }
        }
        else
        {
            for (const GridPos& chCoord : visited_chunks)
            {
                if (std::abs(chCoord.x - mapCamChunk.x) > halfExtent ||
                    std::abs(chCoord.y - mapCamChunk.y) > halfExtent ||
                    std::abs(chCoord.z - mapCamChunk.z) > halfExtent)
                {
                    continue;
                }
                appendChunkMeteorsToMap(chCoord);
            }
        }
        cachedZoomStep = -1;
    }

    if (cachedZoomStep != zoomStep)
    {
        cachedZoomStep = zoomStep;
        flatKnown.clear();
        mapMatrices.clear();
        flatKnown.reserve(allMapMeteors.size());
        mapMatrices.reserve(allMapMeteors.size());

        float minMapDotRadius = Clamp(mapZoomDist * 0.006f, 2.0f, 35.0f);
        for (const auto& km : allMapMeteors)
        {
            if (km.hp == 0 || km.hp < minHpFilter) continue;

            flatKnown.push_back(km);
            Vector3 wp = km.pos.toWorld();
            float worldRadius = (float)km.radius * radius_m;
            float visScale = std::max(worldRadius, minMapDotRadius);
            float signedScaleX = km.scanned ? visScale : -visScale;

            Matrix m = {
                signedScaleX, 0.0f,     0.0f,     wp.x,
                0.0f,         visScale, 0.0f,     wp.y,
                0.0f,         0.0f,     visScale, wp.z,
                0.0f,         0.0f,     0.0f,     1.0f
            };
            mapMatrices.push_back(m);
        }
    }

    // 4. Отрисовка 3D-сцены карты В ОДИН ТАКТ (1 Draw Call!)
    ClearBackground(BLACK);
    BeginMode3D(mapCam);

        DrawGrid(20, 100.0f);

        if (!mapMatrices.empty())
        {
            Vector3 mCamDir = Vector3Normalize(Vector3Subtract(mapCam.target, mapCam.position));
            Vector3 mCamRight = Vector3Normalize(Vector3CrossProduct(mCamDir, mapCam.up));
            Vector3 mCamUp = Vector3CrossProduct(mCamRight, mCamDir);

            SetShaderValue(mapShader, locMapRight, &mCamRight, SHADER_UNIFORM_VEC3);
            SetShaderValue(mapShader, locMapUp, &mCamUp, SHADER_UNIFORM_VEC3);

            DrawMeshInstanced(farQuadMesh, mapMaterial, mapMatrices.data(), (int)mapMatrices.size());
        }

        // Зелёная 3D-стрелка игрока
        Vector3 pPos = player.data.xyz;
        Vector3 pDir = Vector3Normalize(player.data.view_dir);
        float arrowLen = Clamp(mapZoomDist * 0.045f, 8.0f, 60.0f);
        Vector3 pTip = Vector3Add(pPos, Vector3Scale(pDir, arrowLen));
        Vector3 pTail = Vector3Subtract(pPos, Vector3Scale(pDir, arrowLen * 0.5f));
        DrawCylinderEx(pTail, pTip, arrowLen * 0.25f, 0.0f, 8, LIME);
        DrawSphere(pPos, arrowLen * 0.18f, GREEN);

        DrawPlanetsOnSpaceMap();

        // Отрисовка 3D-меток
        for (size_t i = 0; i < map_markers.size(); i++)
        {
            float mkSize = Clamp(mapZoomDist * 0.025f, 5.0f, 35.0f);
            DrawSphere(map_markers[i].pos, mkSize, map_markers[i].color);
            DrawSphereWires(map_markers[i].pos, mkSize * 1.25f, 6, 6, WHITE);
        }

    EndMode3D();

    // 5. Raycast на метеориты и метки под курсором
    Ray pickRay = GetScreenToWorldRay(mousePos, mapCam);
    int hoveredMarker = -1;
    float bestMkDist = 1e9f;
    float mkPickRad = Clamp(mapZoomDist * 0.03f, 6.0f, 40.0f);

    for (int i = 0; i < (int)map_markers.size(); i++)
    {
        RayCollision hit = GetRayCollisionSphere(pickRay, map_markers[i].pos, mkPickRad);
        if (hit.hit && hit.distance < bestMkDist)
        {
            bestMkDist = hit.distance;
            hoveredMarker = i;
        }
    }

    int hoveredMeteor = -1;
    float bestMetDist = 1e9f;

    float minMapDotRadius = Clamp(mapZoomDist * 0.006f, 2.0f, 35.0f);
    for (int i = 0; i < (int)flatKnown.size(); i++)
    {
        float worldRadius = (float)flatKnown[i].radius * radius_m;
        float visScale = std::max(worldRadius, minMapDotRadius);
        RayCollision hit = GetRayCollisionSphere(pickRay, flatKnown[i].pos.toWorld(), visScale * 1.2f);
        if (hit.hit && hit.distance < bestMetDist)
        {
            bestMetDist = hit.distance;
            hoveredMeteor = i;
        }
    }
    // 6. ЛКМ — поставить/удалить метку ровно в точке курсора; ПКМ — открыть настройки метки (имя, цвет, HUD)
    if (!overEditor && mousePos.y > 40.0f)
    {
        // Вычисляем точную 3D-позицию под курсором мыши:
        // Если курсор на метеорите — берём его центр; иначе проецируем луч курсора на плоскость фокуса камеры (работает под любым углом!)
        Vector3 targetPt = mapCam.target;
        if (hoveredMeteor != -1)
        {
            targetPt = flatKnown[hoveredMeteor].pos.toWorld();
        }
        else
        {
            Vector3 viewAxis = Vector3Normalize(Vector3Subtract(mapCam.target, mapCam.position));
            float denom = Vector3DotProduct(pickRay.direction, viewAxis);
            if (std::fabs(denom) > 0.0001f)
            {
                float t = Vector3DotProduct(Vector3Subtract(mapCam.target, pickRay.position), viewAxis) / denom;
                if (t > 0.0f)
                {
                    targetPt = Vector3Add(pickRay.position, Vector3Scale(pickRay.direction, t));
                }
            }
        }

        // Проверяем наличие существующей метки под лучом или в радиусе самой точки (защита от стакинга)
        int markerUnderCursor = hoveredMarker;
        if (markerUnderCursor == -1)
        {
            float markerRadius = Clamp(mapZoomDist * 0.025f, 5.0f, 35.0f);
            float checkRadiusSq = (markerRadius * 1.35f) * (markerRadius * 1.35f);
            float bestDistSq = checkRadiusSq;

            for (int i = 0; i < (int)map_markers.size(); i++)
            {
                float dSq = Vector3DistanceSqr(map_markers[i].pos, targetPt);
                if (dSq <= bestDistSq)
                {
                    bestDistSq = dSq;
                    markerUnderCursor = i;
                }
            }
        }

        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        {
            if (markerUnderCursor != -1)
            {
                if (editingMarkerIdx == markerUnderCursor) editingMarkerIdx = -1;
                else if (editingMarkerIdx > markerUnderCursor) editingMarkerIdx--;
                map_markers.erase(map_markers.begin() + markerUnderCursor);
                hoveredMarker = -1;
            }
            else if (editingMarkerIdx == -1)
            {
                MapMarker nm;
                nm.pos = targetPt;
                nm.color = GOLD;
                nm.track_on_hud = true;
                TextCopy(nm.text, TextFormat("Point #%d", (int)map_markers.size() + 1));
                map_markers.push_back(nm);
            }
        }
        else if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) && markerUnderCursor != -1)
        {
            editingMarkerIdx = markerUnderCursor;
        }
    }
    // Подписи меток на экране карты
    for (size_t i = 0; i < map_markers.size(); i++)
    {
    Vector3 toMk = Vector3Subtract(map_markers[i].pos, mapCam.position);
    Vector3 cDir = Vector3Normalize(Vector3Subtract(mapCam.target, mapCam.position));
    if (Vector3DotProduct(cDir, toMk) > 0.0f)
    {
    Vector2 sp = GetWorldToScreen(map_markers[i].pos, mapCam);
    DrawTextRu(map_markers[i].text, (int)sp.x + 10, (int)sp.y - 8, 15, map_markers[i].color);
    }
    }
    // Подсказка при наведении на метеорит (ХП + вычисление руды через шум Перлина)
    if (hoveredMeteor != -1 && editingMarkerIdx == -1)
    {
    const KnownMeteor& km = flatKnown[hoveredMeteor];
    int tx = (int)mousePos.x + 16;
    int ty = (int)mousePos.y + 16;
    // Моментальный расчёт руды по шуму Перлина для сектора этого метеорита
    int secX = (int)std::round((float)km.pos.x / 25.0f) * 25;
    int secY = (int)std::round((float)km.pos.y / 25.0f) * 25;
    int secZ = (int)std::round((float)km.pos.z / 25.0f) * 25;
    float nVal = Perlin3D(secX * 0.03f, secY * 0.03f, secZ * 0.03f, world_seed);
    int hRoll = Hash3D(secX, secY, secZ, world_seed + 555);
    int calcRoll = 1 + (int)((((nVal + 1.0) * 0.5) * 70000.0 + (std::abs(hRoll) % 30000))) % 100000;
    int calcOre = (km.ore_idx < ore_types.size()) ? (int)km.ore_idx : FindOreTypeByRoll(calcRoll);
    DrawRectangle(tx - 6, ty - 6, 230, 62, Fade(DARKGRAY, 0.9f));
    DrawRectangleLines(tx - 6, ty - 6, 230, 62, km.scanned ? GREEN : SKYBLUE);
    DrawTextRu(TextFormat("HP: %u | %s", km.hp, km.scanned ? "SCANNED" : "UNSCANNED"), tx, ty, 15, WHITE);
    std::string oreTxt = "Ores:";
    if (calcOre >= 0 && calcOre < (int)ore_types.size())
    {
    for (size_t d = 0; d < ore_types[calcOre].drops.size(); d++)
    {
    oreTxt += TextFormat(" #%u", ore_types[calcOre].drops[d].item_id);
    }
    }
    DrawTextRu(oreTxt.c_str(), tx, ty + 24, 14, GOLD);
    }
    // 7. Окно настройки метки (ПКМ по метке)
    if (editingMarkerIdx >= 0 && editingMarkerIdx < (int)map_markers.size())
    {
    MapMarker& mk = map_markers[editingMarkerIdx];
    DrawRectangleRec(editorRect, Color{ 18, 22, 32, 245 });
    DrawRectangleLinesEx(editorRect, 2.0f, GOLD);
    DrawTextRu("MARKER SETTINGS", (int)editorRect.x + 14, (int)editorRect.y + 12, 16, GOLD);
    // Ввод названия (до 64 символов)
    DrawTextRu("Name (up to 64 chars):", (int)editorRect.x + 14, (int)editorRect.y + 42, 13, LIGHTGRAY);
    Rectangle txtBox = { editorRect.x + 14, editorRect.y + 62, editorRect.width - 28, 30 };
    DrawRectangleRec(txtBox, BLACK);
    DrawRectangleLinesEx(txtBox, 1.0f, SKYBLUE);
    DrawTextRu(TextFormat("%s_", mk.text), (int)txtBox.x + 8, (int)txtBox.y + 7, 15, WHITE);
    int key = GetCharPressed();
    while (key > 0)
    {
    int len = (int)TextLength(mk.text);
    if (key >= 32 && len < 64)
    {
    mk.text[len] = (char)key;
    mk.text[len + 1] = '\0';
    }
    key = GetCharPressed();
    }
    if (IsKeyPressed(KEY_BACKSPACE))
    {
    int len = (int)TextLength(mk.text);
    if (len > 0) mk.text[len - 1] = '\0';
    }
    // Выбор цвета
    DrawTextRu("Color:", (int)editorRect.x + 14, (int)editorRect.y + 104, 13, LIGHTGRAY);
    static const std::array<Color, 7> palette = { GOLD, RED, GREEN, SKYBLUE, PURPLE, ORANGE, WHITE };
    for (int c = 0; c < 7; c++)
    {
    Rectangle cRect = { editorRect.x + 14 + c * 46.0f, editorRect.y + 124, 36.0f, 26.0f };
    DrawRectangleRec(cRect, palette[c]);
    bool isSel = (mk.color.r == palette[c].r && mk.color.g == palette[c].g && mk.color.b == palette[c].b);
    DrawRectangleLinesEx(cRect, isSel ? 3.0f : 1.0f, isSel ? WHITE : DARKGRAY);
    if (CheckCollisionPointRec(mousePos, cRect) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
    {
    mk.color = palette[c];
    }
    }
    // Чекбокс отслеживания вне карты
    Rectangle hudBtn = { editorRect.x + 14, editorRect.y + 164, editorRect.width - 28, 32 };
    DrawRectangleRec(hudBtn, mk.track_on_hud ? Fade(GREEN, 0.35f) : Fade(DARKGRAY, 0.5f));
    DrawRectangleLinesEx(hudBtn, 1.0f, mk.track_on_hud ? GREEN : GRAY);
    DrawTextRu(mk.track_on_hud ? "[X] Track on HUD (outside map)" : "[ ] Track on HUD (outside map)", (int)hudBtn.x + 10, (int)hudBtn.y + 8, 14, WHITE);
    if (CheckCollisionPointRec(mousePos, hudBtn) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
    {
    mk.track_on_hud = !mk.track_on_hud;
    }
    // Кнопка закрытия редактора
    Rectangle closeBtn = { editorRect.x + editorRect.width - 104, editorRect.y + 212, 90, 32 };
    DrawRectangleRec(closeBtn, DARKBLUE);
    DrawRectangleLinesEx(closeBtn, 1.0f, WHITE);
    DrawTextRu("DONE", (int)closeBtn.x + 24, (int)closeBtn.y + 8, 14, WHITE);
    if ((CheckCollisionPointRec(mousePos, closeBtn) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) || IsKeyPressed(KEY_ENTER))
    {
    editingMarkerIdx = -1;
    }
    }
    // Верхняя панель управления картой
    DrawRectangle(0, 0, screenW, 38, Fade(DARKGRAY, 0.85f));
    DrawTextRu(TextFormat("3D КАРТА КОСМОСА | Чанков: %d | Метеоритов: %d | Мин. ХП: %u | [WASD] Полёт [ПКМ] Сдвиг [СКМ] Вращение [ЛКМ] Метка [C] Центр",
    (int)visited_chunks.size(), (int)allMapMeteors.size(), minHpFilter), 14, 11, 14, GOLD);
}

void UpdateWorld(gg& player)
{
    UpdateAutoSaveTimer(player);
    UpdateBiomeStreamingAndSkybox(player.data.xyz);
    UpdatePlanetsStreaming(player.data.xyz);
    SpawnMeteors(player.data.xyz);

    if (IsKeyPressed(KEY_ESCAPE))
    {
        if (player.data.open || has_opened_block || has_opened_inserter || has_opened_drill || has_opened_lab || has_opened_tech_tree || has_opened_map || turret_manager.IsTurretGUIOpen())
        {
            has_opened_block = false;
            has_opened_inserter = false;
            has_opened_drill = false;
            has_opened_lab = false;
            has_opened_tech_tree = false;
            has_opened_map = false;
            player.data.open = false;
            if (turret_manager.IsTurretGUIOpen()) turret_manager.CloseTurretGUI();
            DisableCursor();
            player.data.mouse_position = GetMousePosition();
            return;
        }
        else
        {
            ResetPauseOverlayState();
            is_game_paused = true;
            EnableCursor();
            return;
        }
    }

    if (IsActionPressed(ACT_TOGGLE_FULLSCREEN) && !IsSettingLockedByRules("fullscreen"))
    {
        game_settings.fullscreen = !game_settings.fullscreen;
        ApplyWindowModeSettings();
        SaveSettings();
    }

    if (!gamerules.allow_map && has_opened_map)
    {
        has_opened_map = false;
        DisableCursor();
        player.data.mouse_position = GetMousePosition();
    }
    if (!gamerules.allow_tech_tree && has_opened_tech_tree)
    {
        has_opened_tech_tree = false;
        DisableCursor();
        player.data.mouse_position = GetMousePosition();
    }
    if (!gamerules.allow_inventory && player.data.open)
    {
        player.data.open = false;
        DisableCursor();
        player.data.mouse_position = GetMousePosition();
    }

    if (gamerules.allow_map && IsActionPressed(ACT_SPACE_MAP))
    {
        if (has_opened_map)
        {
            has_opened_map = false;
            DisableCursor();
            player.data.mouse_position = GetMousePosition();
        }
        else
        {
            has_opened_block = false;
            has_opened_inserter = false;
            has_opened_drill = false;
            has_opened_lab = false;
            has_opened_tech_tree = false;
            player.data.open = false;
            has_opened_map = true;
            EnableCursor();
        }
    }

    if (IsActionPressed(ACT_INVENTORY))
    {
        if (has_opened_block || has_opened_inserter || has_opened_drill || has_opened_lab || has_opened_tech_tree || has_opened_map || turret_manager.IsTurretGUIOpen())
        {
            has_opened_block = false;
            has_opened_inserter = false;
            has_opened_drill = false;
            has_opened_lab = false;
            has_opened_tech_tree = false;
            has_opened_map = false;
            player.data.open = false;
            if (turret_manager.IsTurretGUIOpen()) turret_manager.CloseTurretGUI();
            DisableCursor();
            player.data.mouse_position = GetMousePosition();
        }
        else if (gamerules.allow_inventory)
        {
            player.data.open = !player.data.open;
            if (player.data.open) EnableCursor();
            else
            {
                DisableCursor();
                player.data.mouse_position = GetMousePosition();
            }
        }
    }

    if (gamerules.allow_tech_tree && IsActionPressed(ACT_TECH_TREE))
    {
        if (has_opened_tech_tree)
        {
            has_opened_tech_tree = false;
            DisableCursor();
            player.data.mouse_position = GetMousePosition();
        }
        else
        {
            has_opened_block = false;
            has_opened_inserter = false;
            has_opened_drill = false;
            has_opened_lab = false;
            player.data.open = false;
            has_opened_tech_tree = true;
            EnableCursor();
        }
    }

    // 1. ЗАКРЫТИЕ ОТКРЫТЫХ МЕНЮ СТАНКОВ И ТУРЕЛЕЙ ПО КЛАВИШЕ ВЗАИМОДЕЙСТВИЯ (E)
    if (IsActionPressed(ACT_INTERACT))
    {
        if (has_opened_block || has_opened_inserter || has_opened_drill || has_opened_lab || turret_manager.IsTurretGUIOpen())
        {
            has_opened_block = false;
            has_opened_inserter = false;
            has_opened_drill = false;
            has_opened_lab = false;
            if (turret_manager.IsTurretGUIOpen()) turret_manager.CloseTurretGUI();
            DisableCursor();
            player.data.mouse_position = GetMousePosition();
            return;
        }
    }

    bool anyMenuOpen = player.data.open || has_opened_block || has_opened_inserter || has_opened_drill || has_opened_lab || has_opened_tech_tree || has_opened_map || turret_manager.IsTurretGUIOpen();

    slot& activeHand = player.inv.get_active_slot();
    static const slot* lastActiveSlotPtr = nullptr;
    static uint32_t lastActiveItemId = 0;
    bool slotChanged = (&activeHand != lastActiveSlotPtr) || (activeHand.id != lastActiveItemId);
    lastActiveSlotPtr = &activeHand;
    lastActiveItemId = activeHand.id;

    bool holdingBuildable = (activeHand.predmet > 0 && activeHand.id != 0) &&
        (turret_manager.CanPlaceTurretItem((unsigned)activeHand.id) ||
         can_place_foundation((unsigned)activeHand.id) ||
         can_place_block((unsigned)activeHand.id) ||
         can_place_lab((unsigned)activeHand.id) ||
         can_place_conveyor((unsigned)activeHand.id) ||
         can_place_inserter((unsigned)activeHand.id) ||
         can_place_drill((unsigned)activeHand.id) ||
         can_place_power((unsigned)activeHand.id));

    if (!anyMenuOpen)
    {
        if (IsActionPressed(ACT_ROTATE_DIR))
        {
            if (holdingBuildable || IsBlueprintPasteActive() || !TryRotatePlacedLogisticsAtLook(player.data.camera, false))
                RotateBuildPlacementCW();
        }
        if (IsActionPressed(ACT_ROTATE_ROLL))
        {
            if (holdingBuildable || IsBlueprintPasteActive() || !TryRotatePlacedLogisticsAtLook(player.data.camera, true))
                RotateBuildPlacementCCW();
        }
    }
    UpdateBuildRotationHold(GetFrameTime());
    build_turret_rotation = build_block_rot & 3;

    // Система чертежей (Ctrl+C / Ctrl+V, колесо дистанции и вставка)
    UpdateBlueprintSystem(player.data.camera, player.data.xyz, player.GetCurrentRadius(), player.inv, anyMenuOpen);


    if (!anyMenuOpen && IsActionPressed(ACT_DISMANTLE))
    {
        Vector3 safeDropPos = GetPlayerSafeDropPos(player.data);
        GridTarget hitTarget;
        float hitDist = 0.0f;
        if (turret_manager.RaycastTurret(player.data.camera, 60.0f, hitTarget, hitDist)) turret_manager.DismantleTurret(hitTarget, player.inv, safeDropPos);
        else if (raycast_block(player.data.camera, 60.0f, hitTarget, hitDist)) dismantle_block(hitTarget, player.inv, safeDropPos);
        else if (raycast_conveyor(player.data.camera, 60.0f, hitTarget, hitDist)) dismantle_conveyor(hitTarget, player.inv, safeDropPos);
        else if (raycast_inserter(player.data.camera, 60.0f, hitTarget, hitDist)) dismantle_inserter(hitTarget, player.inv, safeDropPos);
        else if (raycast_drill(player.data.camera, 60.0f, hitTarget, hitDist)) dismantle_drill(hitTarget, player.inv, safeDropPos);
        else if (raycast_lab(player.data.camera, 60.0f, hitTarget, hitDist)) dismantle_lab(hitTarget, player.inv, safeDropPos);
        else if (raycast_power(player.data.camera, 60.0f, hitTarget, hitDist)) dismantle_power(hitTarget, player.inv, safeDropPos);
        else if (raycast_foundation(player.data.camera, 60.0f, hitTarget, hitDist)) dismantle_foundation(hitTarget, player.inv, safeDropPos);
    }

    if (!anyMenuOpen)
    {
        if (IsActionPressed(ACT_CYCLE_VIEW_MODE))
        {
            player.CycleViewMode();
        }

        if (IsActionPressed(ACT_ALIGN_HORIZON) || IsActionDown(ACT_ALIGN_HORIZON))
        {
            AlignPlayerToPlanetHorizon(player.data);
            player.data.psi = 0.0f;
            player.data.roll_velocity = 0.0f;

            Vector3 fwd = Vector3Normalize(player.data.view_dir);
            Vector3 up = Vector3Normalize(player.data.camera.up);
            if (std::fabs(Vector3DotProduct(fwd, up)) > 0.999f)
            {
                up = (std::fabs(fwd.y) < 0.9f) ? Vector3{ 0.0f, 1.0f, 0.0f } : Vector3{ 1.0f, 0.0f, 0.0f };
            }
            Vector3 right = Vector3Normalize(Vector3CrossProduct(fwd, up));
            player.data.camera.up = Vector3Normalize(Vector3CrossProduct(right, fwd));
        }

        if (skip_first_physics_tick)

        {
            player.reset_physics();
            skip_first_physics_tick = false;
        }
        else
        {
            player.move();
        }
        player.mine();
        player.shoot();
        player.scan();

        Vector3 safeDropPos = Vector3Add(player.data.xyz, Vector3Scale(player.data.view_dir, 4.0f));
        safeDropPos.y -= 0.5f;

        // =========================================================================
        // 2. ВЗАИМОДЕЙСТВИЕ НА [E] И МАССОВЫЙ СБОР НА [SHIFT + E]
        // =========================================================================
        // Сначала проверяем подбор лута (высший приоритет над постройками на фоне!)
        bool pickedLoot = player.up_lut();

        if (!pickedLoot && IsActionPressed(ACT_INTERACT))
        {
            bool isShift = IsActionDown(ACT_SPRINT);
            GridTarget hitTarget;
            float hitDist = 0.0f;

            // --- РЕЖИМ [SHIFT + E]: ЗАБРАТЬ ВСЁ ИЗ ОБЪЕКТА ПОД ПРИЦЕЛОМ ---
            if (isShift)
            {
                if (raycast_block(player.data.camera, 60.0f, hitTarget, hitDist))
                {
                    auto gIt = world_grids.find(hitTarget.grid_id);
                    if (gIt != world_grids.end())
                    {
                        auto it = gIt->second.blocks.find(hitTarget.pos);
                        if (it != gIt->second.blocks.end())
                        {
                            bloks& b = it->second;
                            const crawt* rec = b.get_recipe();
                            if (b.out1_slot.id != 0 && b.out1_slot.predmet > 0) b.out1_slot = player.inv.add(b.out1_slot);
                            if (b.out2_slot.id != 0 && b.out2_slot.predmet > 0) b.out2_slot = player.inv.add(b.out2_slot);
                            if (rec)
                            {
                                auto takeAllFactoryInput = [&](uint16_t itemId, uint16_t& bufCount) {
                                    if (itemId == 0) return;
                                    while (bufCount > 0)
                                    {
                                        uint8_t chunk = (bufCount > 100) ? 100 : (uint8_t)bufCount;
                                        slot rem = player.inv.add(slot((uint32_t)itemId, chunk));
                                        uint8_t taken = chunk - (uint8_t)rem.predmet;
                                        if (taken == 0) break;
                                        bufCount = (uint16_t)(bufCount - taken);
                                    }
                                };
                                takeAllFactoryInput(rec->in1.id, b.in1);
                                takeAllFactoryInput(rec->in2.id, b.in2);
                                takeAllFactoryInput(rec->in3.id, b.in3);
                            }
                        }
                    }
                }
                else if (raycast_drill(player.data.camera, 60.0f, hitTarget, hitDist))
                {
                    auto gIt = world_grids.find(hitTarget.grid_id);
                    if (gIt != world_grids.end())
                    {
                        auto it = gIt->second.drills.find(hitTarget.pos);
                        if (it != gIt->second.drills.end() && it->second.type_id < drill_types.size())
                        {
                            drill_node& d = it->second;
                            int slotsCnt = drill_types[d.type_id].slot_count;
                            for (int s = 0; s < slotsCnt; s++)
                            {
                                while (d.storage[s].id != 0 && d.storage[s].count > 0)
                                {
                                    uint8_t chunk = (d.storage[s].count > 100) ? 100 : (uint8_t)d.storage[s].count;
                                    slot rem = player.inv.add(slot(d.storage[s].id, chunk));
                                    uint8_t taken = chunk - (uint8_t)rem.predmet;
                                    if (taken == 0) break;
                                    d.storage[s].count -= taken;
                                    if (d.storage[s].count == 0) d.storage[s].id = 0;
                                }
                            }
                        }
                    }
                }
                else if (raycast_lab(player.data.camera, 60.0f, hitTarget, hitDist))
                {
                    auto gIt = world_grids.find(hitTarget.grid_id);
                    if (gIt != world_grids.end())
                    {
                        auto it = gIt->second.science_labs.find(hitTarget.pos);
                        if (it != gIt->second.science_labs.end() && it->second.in_slot.id != 0 && it->second.in_slot.predmet > 0)
                        {
                            it->second.in_slot = player.inv.add(it->second.in_slot);
                            if (it->second.in_slot.predmet == 0) it->second.in_slot.id = 0;
                        }
                    }
                }
                else if (raycast_conveyor(player.data.camera, 60.0f, hitTarget, hitDist))
                {
                    auto gIt = world_grids.find(hitTarget.grid_id);
                    if (gIt != world_grids.end())
                    {
                        BuildGrid& g = gIt->second;
                        auto it = g.conveyors.find(hitTarget.pos);
                        if (it != g.conveyors.end() && it->second.type_id < conv_types.size() && it->second.pool_idx < g.conv_pool.size())
                        {
                            const conv_const_data& cInfo = conv_types[it->second.type_id];
                            conv_payload& p = g.conv_pool[it->second.pool_idx];

                            auto takeAllConv = [&](uint32_t& sItem, uint32_t* sCnt) {
                                if (sItem == 0) return;
                                if (sCnt != nullptr)
                                {
                                    while (*sCnt > 0)
                                    {
                                        uint8_t chunk = (*sCnt > 100) ? 100 : (uint8_t)*sCnt;
                                        slot rem = player.inv.add(slot(sItem, chunk));
                                        uint8_t taken = chunk - (uint8_t)rem.predmet;
                                        if (taken == 0) break;
                                        *sCnt -= taken;
                                        if (*sCnt == 0) { sItem = 0; break; }
                                    }
                                }
                                else
                                {
                                    slot rem = player.inv.add(slot(sItem, 1));
                                    if (rem.predmet == 0) sItem = 0;
                                }
                            };

                            if (cInfo.use_stack_counts) { takeAllConv(p.s1, &p.s3); takeAllConv(p.s2, &p.s4); }
                            else { takeAllConv(p.s1, nullptr); takeAllConv(p.s3, nullptr); takeAllConv(p.s2, nullptr); takeAllConv(p.s4, nullptr); }
                        }
                    }
                }
                else if (raycast_inserter(player.data.camera, 60.0f, hitTarget, hitDist))
                {
                    auto gIt = world_grids.find(hitTarget.grid_id);
                    if (gIt != world_grids.end())
                    {
                        auto it = gIt->second.inserters.find(hitTarget.pos);
                        if (it != gIt->second.inserters.end() && it->second.count > 0 && it->second.item_id != 0)
                        {
                            slot rem = player.inv.add(slot((uint32_t)it->second.item_id, (uint8_t)it->second.count));
                            uint8_t taken = (uint8_t)it->second.count - (uint8_t)rem.predmet;
                            it->second.count -= (int8_t)taken;
                            if (it->second.count <= 0)
                            {
                                it->second.count = 0;
                                it->second.moving = 0;
                                if (it->second.filter_on == 0) it->second.item_id = 0;
                            }
                        }
                    }
                }
            }
            // --- РЕЖИМ ОБЫЧНОГО НАЖАТИЯ [E]: ОТКРЫТИЕ МЕНЮ, ПОКАЗ РАДИУСА ЛЭП, ВЗЯТИЕ С КОНВЕЙЕРА ---
            else
            {
                if (turret_manager.TryOpenTurretGUI(player.data.camera, 60.0f))
                {
                    EnableCursor();
                }
                else if (raycast_block(player.data.camera, 60.0f, hitTarget, hitDist))
                {
                    opened_block_target = hitTarget;
                    has_opened_block = true;
                    EnableCursor();
                }
                else if (raycast_drill(player.data.camera, 60.0f, hitTarget, hitDist))
                {
                    opened_drill_target = hitTarget;
                    has_opened_drill = true;
                    EnableCursor();
                }
                else if (raycast_lab(player.data.camera, 60.0f, hitTarget, hitDist))
                {
                    opened_lab_target = hitTarget;
                    has_opened_lab = true;
                    EnableCursor();
                }
                else if (raycast_inserter(player.data.camera, 60.0f, hitTarget, hitDist))
                {
                    opened_inserter_target = hitTarget;
                    has_opened_inserter = true;
                    EnableCursor();
                }
                else if (raycast_power(player.data.camera, 60.0f, hitTarget, hitDist))
                {
                    if (has_inspected_power && inspected_power_target == hitTarget) has_inspected_power = false;
                    else { inspected_power_target = hitTarget; has_inspected_power = true; }
                }
                else if (raycast_conveyor(player.data.camera, 60.0f, hitTarget, hitDist))
                {
                    auto gIt = world_grids.find(hitTarget.grid_id);
                    if (gIt != world_grids.end())
                    {
                        BuildGrid& g = gIt->second;
                        auto it = g.conveyors.find(hitTarget.pos);
                        if (it != g.conveyors.end() && it->second.type_id < conv_types.size() && it->second.pool_idx < g.conv_pool.size())
                        {
                            const conv_const_data& cInfo = conv_types[it->second.type_id];
                            conv_payload& p = g.conv_pool[it->second.pool_idx];
                            auto takeOne = [&](uint32_t& sItem, uint32_t* sCnt) -> bool {
                                if (sItem == 0) return false;
                                slot rem = player.inv.add(slot(sItem, 1));
                                if (rem.predmet == 0)
                                {
                                    if (sCnt) { *sCnt -= 1; if (*sCnt == 0) sItem = 0; }
                                    else sItem = 0;
                                    return true;
                                }
                                return false;
                            };
                            if (cInfo.use_stack_counts) { if (!takeOne(p.s1, &p.s3)) takeOne(p.s2, &p.s4); }
                            else { if (!takeOne(p.s1, nullptr) && !takeOne(p.s3, nullptr) && !takeOne(p.s2, nullptr)) takeOne(p.s4, nullptr); }
}
}
}
}
}
// =========================================================================
// 3. СТРОИТЕЛЬСТВО НА [F] (протяжка конвейеров + обычная постройка)
// =========================================================================
{
    slot& hand = player.inv.get_active_slot();
    Vector3 buildPos = Vector3Add(player.data.camera.position, Vector3Scale(player.data.view_dir, 20.0f));
    bool holdingConveyor = !IsBlueprintPasteActive() && (hand.predmet > 0 && can_place_conveyor((unsigned)hand.id));

    bool buildDown = holdingConveyor && IsActionDown(ACT_BUILD);
    bool buildReleased = holdingConveyor && (!IsActionDown(ACT_BUILD) && IsConveyorLineBuilding());
    bool cancelLine = anyMenuOpen || slotChanged || !holdingConveyor;

    UpdateConveyorLineBuild(buildDown, buildReleased, cancelLine, player.inv, buildPos, build_conv_dir, build_conv_roll);

    if (!IsBlueprintPasteActive() && !holdingConveyor)
    {
        bool triggerBuild = IsActionPressed(ACT_BUILD) ||
                            (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && hand.predmet > 0 && turret_manager.CanPlaceTurretItem((unsigned)hand.id));

        if (triggerBuild)
        {
            if (hand.predmet > 0 && turret_manager.CanPlaceTurretItem((unsigned)hand.id))
                turret_manager.PlaceTurret(hand, buildPos, build_turret_rotation);
            else if (hand.predmet > 0 && can_place_foundation((unsigned)hand.id))
                summon_foundation(hand, buildPos);
            else if (hand.predmet > 0 && can_place_block((unsigned)hand.id))
                summon_block(hand, buildPos);
            else if (hand.predmet > 0 && can_place_lab((unsigned)hand.id))
                summon_lab(hand, buildPos);
            else if (hand.predmet > 0 && can_place_inserter((unsigned)hand.id))
                summon_inserter(hand, buildPos, build_conv_dir, build_conv_roll);
            else if (hand.predmet > 0 && can_place_drill((unsigned)hand.id))
                summon_drill(hand, buildPos, build_conv_dir);
            else if (hand.predmet > 0 && can_place_power((unsigned)hand.id))
                summon_power(hand, buildPos);
        }
    }
}

// =========================================================================
// 4. КЛАВИША [Q]: ПОЛОЖИТЬ ПРЕДМЕТ В ОБЪЕКТ / ВЫБРОСИТЬ В КОСМОС
// =========================================================================
static float qHoldTimer = 0.0f;
static bool qDroppedFullStack = false;
static float qFeedTickTimer = 0.0f;
if (IsActionDown(ACT_DROP_TRANSFER))
{
slot& hand = player.inv.get_active_slot();
if (hand.id != 0 && hand.predmet > 0)
{
GridTarget hitTarget;
float hitDist = 0.0f;
// Проверяем, наведён ли прицел на объект взаимодействия
bool hitConv = raycast_conveyor(player.data.camera, 60.0f, hitTarget, hitDist);
bool hitIns  = !hitConv && raycast_inserter(player.data.camera, 60.0f, hitTarget, hitDist);
bool hitBlk  = !hitConv && !hitIns && raycast_block(player.data.camera, 60.0f, hitTarget, hitDist);
bool hitLab  = !hitConv && !hitIns && !hitBlk && raycast_lab(player.data.camera, 60.0f, hitTarget, hitDist);
if (hitConv || hitIns || hitBlk || hitLab)
{
// Сбрасываем таймер выброса в космос, так как мы наведены на объект
qHoldTimer = 0.0f;
qDroppedFullStack = false;
// При первом нажатии Q или каждый тик (0.1 сек) при зажатии передаём по 1 шт. без перерыва
bool shouldTransfer = IsActionPressed(ACT_DROP_TRANSFER);
if (!shouldTransfer)
{
qFeedTickTimer += GetFrameTime();
if (qFeedTickTimer >= 0.1f)
{
qFeedTickTimer -= 0.1f;
shouldTransfer = true;
}
}
else
{
qFeedTickTimer = 0.0f;
}
if (shouldTransfer)
{
    auto gIt = world_grids.find(hitTarget.grid_id);
if (gIt != world_grids.end())
{
BuildGrid& g = gIt->second;
if (hitConv)
{
if (insert_item_to_conveyor(g, hitTarget.pos, (unsigned)hand.id, 1, false))
{
hand.predmet -= 1;
if (hand.predmet == 0) hand.id = 0;
}
}
else if (hitIns)
{
// Устанавливаем предмет из рук как фильтр манипулятора (сам предмет не тратится!)
auto it = g.inserters.find(hitTarget.pos);
if (it != g.inserters.end())
{
inserter_node& ins = it->second;
if (ins.count > 0 && ins.item_id != 0 && ins.item_id != hand.id)
{
slot rem = player.inv.add(slot((uint32_t)ins.item_id, (uint8_t)ins.count));
if (rem.id != 0 && rem.predmet > 0) droped.push_back(drop(safeDropPos, rem));
ins.count = 0;
ins.moving = 0;
ins.timer = 0.0f;
}
ins.item_id = hand.id;
ins.filter_on = 1;
}
}
else if (hitBlk)
{
auto it = g.blocks.find(hitTarget.pos);
if (it != g.blocks.end())
{
slot one(hand.id, 1);
if (it->second.in(one))
{
hand.predmet -= 1;
if (hand.predmet == 0) hand.id = 0;
}
}
}
else if (hitLab)
{
if (insert_item_to_lab(g, hitTarget.pos, (unsigned)hand.id, 1))
{
hand.predmet -= 1;
if (hand.predmet == 0) hand.id = 0;
}
}
}

}
}
else
{
// Ни на что не наведены: при первом нажатии кидаем 1 шт., при удержании 3 сек — весь стак
if (IsActionPressed(ACT_DROP_TRANSFER))
{
qHoldTimer = 0.0f;
qDroppedFullStack = false;
droped.push_back(drop(safeDropPos, slot(hand.id, 1)));
PlayDropThrowSound();
hand.predmet -= 1;
if (hand.predmet == 0) hand.id = 0;
}
else if (!qDroppedFullStack)
{
qHoldTimer += GetFrameTime();
if (qHoldTimer >= 3.0f)
{
qDroppedFullStack = true;
droped.push_back(drop(safeDropPos, hand));
PlayDropThrowSound();
hand = { 0, 0 };
}
}
}
}
}
else
{
qHoldTimer = 0.0f;
qDroppedFullStack = false;
qFeedTickTimer = 0.0f;
}
}

float frameDt = GetFrameTime();
const float blockViewDistSq = game_settings.max_render_dist * game_settings.max_render_dist;

static std::vector<BuildGrid*> activeGrids;
activeGrids.clear();
activeGrids.reserve(world_grids.size());
for (auto& gPair : world_grids)
{
    BuildGrid& g = gPair.second;
    if (g.is_empty()) continue;

    for (auto& pair : g.blocks)
    {
        Vector3 bPos = g.gridToWorld(pair.first);
        float dx = bPos.x - player.data.xyz.x;
        float dy = bPos.y - player.data.xyz.y;
        float dz = bPos.z - player.data.xyz.z;
        bool outOfRange = (dx * dx + dy * dy + dz * dz) > blockViewDistSq;
        pair.second.set_sleep(outOfRange);
    }
    activeGrids.push_back(&g);
}

if (activeGrids.size() == 1)
{
    BuildGrid& g = *activeGrids[0];
    SimulateSingleGridTick(g, frameDt, SIZE_MAX);
    SimulateGridMiningPowerLab(g, frameDt, SIZE_MAX);

    FlushGridSimulationEvents();
    FlushMiningPowerLabEvents();
}
else if (activeGrids.size() >= 2)
{
    g_jobSystem.ParallelFor(activeGrids.size(), [&](size_t i, size_t workerId) {
        BuildGrid& g = *activeGrids[i];
        SimulateSingleGridTick(g, frameDt, workerId);
        SimulateGridMiningPowerLab(g, frameDt, workerId);
    }, 1);

    FlushGridSimulationEvents();
    FlushMiningPowerLabEvents();
}

UpdateBuildingLoopSounds(player.data.xyz, frameDt);
UpdateMeteorSparks(frameDt);

MobUpdateContext mobCtx;
mobCtx.dt = frameDt;
mobCtx.player_pos = player.data.xyz;
mobCtx.player_radius = player.GetCurrentRadius();
mobCtx.player_hp = player.data.hp;
mobCtx.player_max_hp = std::max(1, player.max_hp);
mobCtx.current_biome_id = (current_biome_idx >= 0 && current_biome_idx < (int)biome_types.size())
    ? (int)biome_types[current_biome_idx].id
    : -1;
mobCtx.enable_auto_spawn = false;
mobCtx.max_active_mobs = 10000;
mobCtx.mob_simulation_dist = game_settings.mob_simulation_dist;
mobCtx.enemy_render_dist = game_settings.enemy_render_dist;
mobCtx.max_render_dist = game_settings.max_render_dist;
mobCtx.use_chunk_streaming = true;

MobUpdateResult mobRes = mob_manager.Update(mobCtx);
turret_manager.Update(frameDt, mobRes);
player.apply_mob_events(mobRes);
}


// 6. ОТРИСОВКА 2D-ИНТЕРФЕЙСА (HUD, ХОТБАР, ЗАВОД И ИНВЕНТАРЬ)
void DrawUI(gg& player)
{
int screenW = GetScreenWidth();
int screenH = GetScreenHeight();
hovered_tooltip_item_id = 0;

player.draw_damage_hud();

static std::string cachedStatsHudLine;
static float statsHudTimer = 0.5f;
statsHudTimer += GetFrameTime();
if (statsHudTimer >= 0.5f || cachedStatsHudLine.empty())
{
    statsHudTimer = 0.0f;
    int loadedItemsCount = 0;
    for (size_t i = 1; i < item_names.size(); i++)
    {
        if (!item_names[i].empty()) loadedItemsCount++;
    }

    cachedStatsHudLine = TextFormat("Ores: %d | Biomes: %d | Planets: %d | Mobs: %d | MobTypes: %d | Turrets: %d | Items: %d | Blocks: %d | Found: %d | Conv: %d | Drills: %d | Labs: %d | Power: %d | Tech: %d",
        (int)ore_types.size(),
        (int)biome_types.size(),
        (int)world_planets.size(),
        (int)mob_manager.GetActiveMobs().size(),
        (int)mob_manager.GetLoadedMobTypesCount(),
        (int)turret_manager.GetLoadedTurretTypesCount(),
        loadedItemsCount,
        (int)blocks_id.size(),
        (int)foundation_types.size(),
        (int)conv_types.size(),
        (int)drill_types.size(),
        (int)lab_types.size(),
        (int)power_types.size(),
        (int)tech_tree.size());
}

DrawTextRu(cachedStatsHudLine.c_str(), 14, 56, 14, WHITE);

DrawTextRu(TextFormat("XYZ: %.0f / %.0f / %.0f", player.data.xyz.x, player.data.xyz.y, player.data.xyz.z), 14, 12, 16, Fade(LIGHTGRAY, 0.85f));
int fps = GetFPS();
Color fpsColor = (fps >= 55) ? GREEN : ((fps >= 30) ? ORANGE : RED);
DrawTextRu(TextFormat("FPS: %d", fps), screenW - 95, 12, 18, fpsColor);
bool anyMenuOpen = player.data.open || has_opened_block || has_opened_inserter || has_opened_drill || has_opened_lab || has_opened_tech_tree || turret_manager.IsTurretGUIOpen();
if (!anyMenuOpen)
{
    int key_open_tech_tree = KEY_K;
    for (int b = 0; b < 2; b++)
    {
        if (game_settings.binds[ACT_TECH_TREE][b].code > 0)
        {
            key_open_tech_tree = game_settings.binds[ACT_TECH_TREE][b].code;
            break;
        }
    }
    draw_tech_hud_widget(key_open_tech_tree);
    DrawHudMarkers(player);
    player.draw_scanner_hud();
    DrawPlanetMiningHud(player.data.camera, player.data);
    draw_block_hud_tooltip(player.data.camera);
    draw_conveyor_hud_tooltip(player.data.camera);
    draw_inserter_hud_tooltip(player.data.camera);
    draw_drill_hud_tooltip(player.data.camera);
    draw_lab_hud_tooltip(player.data.camera);
    draw_power_hud_tooltip(player.data.camera);
    turret_manager.DrawHUDTooltip(player.data.camera);
    DrawBlueprintHUD();
    mob_manager.DrawHUD(player.data.camera, std::min(250.0f, game_settings.enemy_render_dist));
    if (!IsBlueprintPasteActive())
    {
        player.inv.update_hot_bar();
    }


    const slot& hand = player.inv.get_active_slot();
    if (hand.predmet > 0 && turret_manager.CanPlaceTurretItem((unsigned)hand.id))
    {
        DrawTextRu(TextFormat("Turret Rot: %d° [R]", (int)build_turret_rotation * 90), 14, 34, 16, GOLD);
    }
    else if (hand.predmet > 0 && (can_place_conveyor((unsigned)hand.id) || can_place_inserter((unsigned)hand.id) || can_place_drill((unsigned)hand.id)))
    {
        static const std::array<const char*, 6> dirNames = { "+X", "-X", "+Y", "-Y", "+Z", "-Z" };
        const char* dirStr = (build_conv_dir < 6) ? dirNames[build_conv_dir] : "?";
        if (can_place_drill((unsigned)hand.id))
        DrawTextRu(TextFormat("Drill Dir: %s [R]", dirStr), 14, 34, 16, GOLD);
        else
        DrawTextRu(TextFormat("Dir: %s [R] | Roll: %d° [T]", dirStr, (int)build_conv_roll * 90), 14, 34, 16, GOLD);
    }
    int cx = screenW / 2;
    int cy = screenH / 2;
    float aimRadius = 15.0f;
    DrawCircleLines(cx, cy, aimRadius, Fade(WHITE, 0.85f));
    DrawLine(cx - 8, cy, cx + 8, cy, Fade(WHITE, 0.85f));
    DrawLine(cx, cy - 8, cx, cy + 8, Fade(WHITE, 0.85f));
    float heatInnerR = aimRadius + 15.0f;
    float heatOuterR = heatInnerR + 5.0f;
    float heatRatio = (float)player.data.weapon_heat / 15.0f;
    if (heatRatio < 0.0f) heatRatio = 0.0f;
    if (heatRatio > 1.0f) heatRatio = 1.0f;
    DrawRing({ (float)cx, (float)cy }, heatInnerR, heatOuterR, 0.0f, 360.0f, 48, Fade(DARKGRAY, 0.35f));
    if (player.data.weapon_heat > 0)
    {
        Color heatCol = YELLOW;
        if (player.data.weapon_heat >= 12) heatCol = RED;
        else if (player.data.weapon_heat >= 6) heatCol = ORANGE;

        float startAng = -90.0f;
        float endAng = startAng + (360.0f * heatRatio);
        DrawRing({ (float)cx, (float)cy }, heatInnerR, heatOuterR, startAng, endAng, 48, Fade(heatCol, 0.9f));
    }
    if (player.data.is_scanning && player.data.scan_target_grid.x != 999999)
    {
        float scanInnerR = heatOuterR + 4.0f;
        float scanOuterR = scanInnerR + 5.0f;
        float endScanAng = -90.0f + (360.0f * player.data.scan_timer);
        DrawRing({ (float)cx, (float)cy }, scanInnerR, scanOuterR, -90.0f, endScanAng, 48, LIME);
        int pct = (int)(player.data.scan_timer * 100.0f);
        DrawTextRu(pct >= 100 ? "SCANNED (100%)" : TextFormat("SCANNING: %d%%", pct), cx - 55, cy + (int)scanOuterR + 10, 15, LIME);
    }
}

Vector2 hudCenter = { 82.0f, (float)screenH - 82.0f };
float arcStart = 135.0f;
float arcTotal = 270.0f;
float hpRatio = (float)player.data.hp / (float)std::max(1, player.max_hp);
if (hpRatio < 0.0f) hpRatio = 0.0f;
if (hpRatio > 1.0f) hpRatio = 1.0f;
Color hpCol = (hpRatio > 0.30f) ? Color{ 235, 75, 75, 235 } : RED;
DrawRing(hudCenter, 54.0f, 66.0f, arcStart, arcStart + arcTotal, 48, Fade(BLACK, 0.55f));
DrawRingLines(hudCenter, 54.0f, 66.0f, arcStart, arcStart + arcTotal, 48, Fade(WHITE, 0.25f));
if (hpRatio > 0.0f)
{
DrawRing(hudCenter, 55.0f, 65.0f, arcStart, arcStart + arcTotal * hpRatio, 48, hpCol);
}
float enRatio = (float)player.data.energy / (float)player.data.max_energy;
if (enRatio < 0.0f) enRatio = 0.0f;
if (enRatio > 1.0f) enRatio = 1.0f;
Color enCol = Color{ 60, 190, 255, 235 };
if (player.data.low_speed_mode) enCol = RED;
else if (player.data.energy_locked) enCol = ORANGE;
DrawRing(hudCenter, 38.0f, 49.0f, arcStart, arcStart + arcTotal, 48, Fade(BLACK, 0.55f));
DrawRingLines(hudCenter, 38.0f, 49.0f, arcStart, arcStart + arcTotal, 48, Fade(WHITE, 0.25f));
if (enRatio > 0.0f)
{
DrawRing(hudCenter, 39.0f, 48.0f, arcStart, arcStart + arcTotal * enRatio, 48, enCol);
}
DrawTextRu(TextFormat("%d", (int)player.data.hp), (int)hudCenter.x - 14, (int)hudCenter.y - 16, 16, hpCol);
DrawTextRu(TextFormat("%d", (int)player.data.energy), (int)hudCenter.x - 14, (int)hudCenter.y + 3, 15, enCol);
if (player.data.energy_locked)
{
DrawTextRu("LOW POWER", (int)hudCenter.x - 36, (int)hudCenter.y + 72, 13, ORANGE);
}
player.inv.draw_hot_bar();
player.open_bacpac();
// В начале DrawUI(gg& player):
Vector3 safeDropPos = Vector3Add(player.data.xyz, Vector3Scale(player.data.view_dir, 4.0f));
safeDropPos.y -= 0.5f;

// Далее в каждом блоке открытия меню заменяем player.data.camera.target на safeDropPos:
if (has_opened_block)
{
    draw_block_gui(player.inv, safeDropPos);
    int dropAction = player.inv.update_drag_and_drop(safeDropPos);
    player.inv.draw(safeDropPos);
    if (dropAction == 1)
    {
        drop new_drop(safeDropPos, player.inv.dragged_item);
        droped.push_back(new_drop);
        PlayDropThrowSound();
        player.inv.dragged_item = { 0, 0 };
    }
}
else if (has_opened_inserter)
{
    draw_inserter_filter_gui(player.inv, safeDropPos);
    int dropAction = player.inv.update_drag_and_drop(safeDropPos);
    player.inv.draw(safeDropPos);
    if (dropAction == 1)
    {
        drop new_drop(safeDropPos, player.inv.dragged_item);
        droped.push_back(new_drop);
        PlayDropThrowSound();
        player.inv.dragged_item = { 0, 0 };
    }
}
else if (has_opened_drill)
{
    draw_drill_gui(player.inv);
    int dropAction = player.inv.update_drag_and_drop(safeDropPos);
    player.inv.draw(safeDropPos);
    if (dropAction == 1)
    {
        drop new_drop(safeDropPos, player.inv.dragged_item);
        droped.push_back(new_drop);
        PlayDropThrowSound();
        player.inv.dragged_item = { 0, 0 };
    }
}
else if (has_opened_lab)
{
    draw_lab_gui(player.inv, safeDropPos);
    int dropAction = player.inv.update_drag_and_drop(safeDropPos);
    player.inv.draw(safeDropPos);
    if (dropAction == 1)
    {
        drop new_drop(safeDropPos, player.inv.dragged_item);
        droped.push_back(new_drop);
        PlayDropThrowSound();
        player.inv.dragged_item = { 0, 0 };
    }
}

else if (has_opened_tech_tree)
{
draw_tech_tree_gui(player.inv);
}
else if (turret_manager.IsTurretGUIOpen())
{
    turret_manager.DrawTurretGUI(player.inv, safeDropPos);
}

if (hovered_tooltip_item_id != 0)
{
    DrawItemHoverTooltip(hovered_tooltip_item_id);
}
}

// 1. НАСТРОЙКА ОКНА И ЗАГРУЗКА РЕСУРСОВ
void InitGame()
{
    SetConfigFlags(FLAG_WINDOW_RESIZABLE);
    InitWindow(1280, 720, "TEST SPACE");
    InitAudioDevice();
    LoadSettings();
    SetExitKey(KEY_NULL);
    DisableCursor();
    LoadGameFont();
    rlSetClipPlanes(1.0, 150000000.0);
    world_seed = GetRandomValue(1, 99999999);
    g_jobSystem.Init();
    InitModsSystem();
    mob_manager.Init();
    mob_manager.LoadConfig("mobs.txt");
    turret_manager.Init();
    turret_manager.LoadConfig("turrets.txt");
    RegisterMiningPowerBlueprintHooks();
}


// 3. ПАРАЛЛЕЛЬНАЯ СБОРКА МАТРИЦ И ОТРИСОВКА 3D/2D ИНСТАНСОВ
void DrawMeteorsInstanced(const Camera3D& camera)
{
    if (ore_types.empty()) return;

    Vector3 camDir = Vector3Normalize(Vector3Subtract(camera.target, camera.position));
    Vector3 camRight = Vector3Normalize(Vector3CrossProduct(camDir, camera.up));
    Vector3 camUp = Vector3CrossProduct(camRight, camDir);

    const float lodSwitchDistSq = game_settings.lod_3d_dist * game_settings.lod_3d_dist;
    const float maxRenderDistSq = game_settings.max_render_dist * game_settings.max_render_dist;

    static float last3d = -1.0f, last2d = -1.0f;
    static Vector3 lastLodCamPos = { 999999.0f, 999999.0f, 999999.0f };
    if (last3d != game_settings.lod_3d_dist || last2d != game_settings.lod_2d_dist ||
        Vector3DistanceSqr(camera.position, lastLodCamPos) > 800.0f * 800.0f)
    {
        last3d = game_settings.lod_3d_dist;
        last2d = game_settings.lod_2d_dist;
        lastLodCamPos = camera.position;
        for (int s = 0; s < NUM_SHARDS; s++) shards[s].dirty = true;
    }


    g_jobSystem.ParallelFor(NUM_SHARDS, [&](size_t sIdx, size_t /*workerId*/) {
        int s = (int)sIdx;
        if (!shards[s].dirty) return;

        shards[s].transforms3D.assign(ore_types.size(), {});
        shards[s].transforms2D.assign(ore_types.size(), {});

        for (const auto& cPair : shards[s].chunks)
        {
            // Логические чанки вокруг дальних баз не отправляются на отрисовку
            if (!cPair.second.render_visible) continue;

            for (const auto& m : cPair.second.meteors)
            {
                if (m.radius == 0 || m.ore_idx >= ore_types.size()) continue;

                Vector3 worldPos = m.spawn_grid.toWorld();
                float dx = worldPos.x - camera.position.x;
                float dy = worldPos.y - camera.position.y;
                float dz = worldPos.z - camera.position.z;
                float distSq = dx * dx + dy * dy + dz * dz;

                if (distSq > maxRenderDistSq) continue;

                float visualRadius = (float)m.radius * (float)radius_m;

                Matrix matScale = MatrixScale(visualRadius, visualRadius, visualRadius);
                Matrix matTrans = MatrixTranslate(worldPos.x, worldPos.y, worldPos.z);
                Matrix fullMat = MatrixMultiply(matScale, matTrans);

                if (distSq <= lodSwitchDistSq)
                    shards[s].transforms3D[m.ore_idx].push_back(fullMat);
                else
                    shards[s].transforms2D[m.ore_idx].push_back(fullMat);
            }
        }
        shards[s].dirty = false;
    }, 1);

    // 1. Сначала рисуем ближний 3D-слой (заполняет буфер глубины Early-Z для перекрытия фона)
    if (meteor3d.meshCount > 0)
    {
        rlEnableBackfaceCulling();
        SetShaderValue(instancingShader, locCamPos3D, &camera.position, SHADER_UNIFORM_VEC3);
        SetShaderValue(instancingShader, locCamDir3D, &camDir, SHADER_UNIFORM_VEC3);

        for (int s = 0; s < NUM_SHARDS; s++)
        {
            for (size_t ore = 0; ore < ore_types.size(); ore++)
            {
                if (ore < shards[s].transforms3D.size() && !shards[s].transforms3D[ore].empty())
                {
                    DrawMeshInstanced(*meteor3d.meshes, meteorMaterials[ore], shards[s].transforms3D[ore].data(), (int)shards[s].transforms3D[ore].size());
                }
            }
        }
    }

    // 2. Затем рисуем дальний 2D-слой
    SetShaderValue(farShader2D, locCamPos2D, &camera.position, SHADER_UNIFORM_VEC3);
    SetShaderValue(farShader2D, locCamDir2D, &camDir, SHADER_UNIFORM_VEC3);
    SetShaderValue(farShader2D, locCamRight2D, &camRight, SHADER_UNIFORM_VEC3);
    SetShaderValue(farShader2D, locCamUp2D, &camUp, SHADER_UNIFORM_VEC3);

    for (int s = 0; s < NUM_SHARDS; s++)
    {
        for (size_t ore = 0; ore < ore_types.size(); ore++)
        {
            if (ore < shards[s].transforms2D.size() && !shards[s].transforms2D[ore].empty())
            {
                DrawMeshInstanced(farQuadMesh, farMeteorMaterials[ore], shards[s].transforms2D[ore].data(), (int)shards[s].transforms2D[ore].size());
            }
        }
    }
}

// 5. ОТРИСОВКА 3D-МИРА
void DrawWorld3D(const gg& player)
{
    g_instancedBatcher.BeginFrame();

    BeginMode3D(player.data.camera);

        DrawBiomeSkybox(player.data.camera);
        DrawPlanetsFarAndMid(player.data.camera);
        player.draw(laserModel, laserBoomModel);
        DrawMeteorsInstanced(player.data.camera);

        draw_all_foundations(player.data.camera);

        for (const auto& gPair : world_grids)
        {
            const BuildGrid& g = gPair.second;
            for (const auto& pair : g.blocks)
            {
                if (!pair.second.sleeping())
                {
                    pair.second.draw(g, pair.first, player.data.camera);
                }
            }
        }

        draw_all_conveyors(player.data.camera);
        draw_conveyor_line_preview();
        draw_all_inserters(player.data.camera);
        draw_all_drills();
        draw_all_labs();
        draw_all_power_poles();
        turret_manager.Draw3D(player.data.camera, game_settings.enemy_render_dist);
        DrawBlueprint3D(player.data.camera);

        if (!player.data.open && !has_opened_block && !has_opened_inserter && !has_opened_drill && !has_opened_lab && !has_opened_tech_tree && !turret_manager.IsTurretGUIOpen() && !IsBlueprintPasteActive())
        {
            const slot& hand = player.inv.get_active_slot();
            if (hand.predmet > 0 && hand.id != 0)
            {
                Vector3 buildPos = Vector3Add(player.data.camera.position, Vector3Scale(player.data.view_dir, 20.0f));

                if (turret_manager.CanPlaceTurretItem((unsigned)hand.id))
                {
                    turret_manager.DrawTurretPreview((unsigned)hand.id, buildPos, build_turret_rotation);
                }
                else if (can_place_foundation((unsigned)hand.id))
                {
                    for (size_t i = 0; i < foundation_types.size(); i++)
                    {
                        if (foundation_types[i].target_id == (unsigned)hand.id)
                        {
                            draw_foundation_preview(foundation_types[i], buildPos);
                            break;
                        }
                    }
                }
                else if (can_place_conveyor((unsigned)hand.id))
                {
                    draw_conveyor_preview(buildPos, build_conv_dir, build_conv_roll);
                }
                else if (can_place_inserter((unsigned)hand.id))
                {
                    draw_inserter_preview(buildPos, build_conv_dir, build_conv_roll);
                }
                else if (can_place_drill((unsigned)hand.id))
                {
                    for (size_t i = 0; i < drill_types.size(); i++)
                    {
                        if (drill_types[i].target_id == (unsigned)hand.id)
                        {
                            draw_drill_preview(drill_types[i], buildPos, build_conv_dir);
                            break;
                        }
                    }
                }
                else if (can_place_lab((unsigned)hand.id))
                {
                    for (size_t i = 0; i < lab_types.size(); i++)
                    {
                        if (lab_types[i].id_predmet == (unsigned)hand.id)
                        {
                            draw_lab_preview(lab_types[i], buildPos);
                            break;
                        }
                    }
                }
                else if (can_place_power((unsigned)hand.id))
                {
                    for (size_t i = 0; i < power_types.size(); i++)
                    {
                        if (power_types[i].target_id == (unsigned)hand.id)
                        {
                            draw_power_preview(power_types[i], buildPos);
                            break;
                        }
                    }
                }
                else
                {
                    for (size_t i = 0; i < blocks_id.size(); i++)
                    {
                        if (hand.id == blocks_id[i].id_predmet)
                        {
                            draw_block_preview(blocks_id[i], buildPos);
                            break;
                        }
                    }
                }
            }
        }

        for (size_t i = 0; i < droped.size(); i++)
        {
            droped[i].draw(player.data.camera);
        }

        DrawMeteorSparks();
        mob_manager.Draw3D(player.data.camera, game_settings.enemy_render_dist);
        g_instancedBatcher.Flush(player.data.camera);

    EndMode3D();
}

std::vector<meteor> GenerateChunkMeteors(GridPos chunkCoord)
{
    std::vector<meteor> result;
    if (ore_types.empty()) return result;

    const int sectorSize = 50;
    int startX = chunkCoord.x * CHUNK_SIZE_GRID;
    int startY = chunkCoord.y * CHUNK_SIZE_GRID;
    int startZ = chunkCoord.z * CHUNK_SIZE_GRID;
    int endX = startX + CHUNK_SIZE_GRID;
    int endY = startY + CHUNK_SIZE_GRID;
    int endZ = startZ + CHUNK_SIZE_GRID;

    for (int gx = startX; gx < endX; gx += sectorSize)
    {
        for (int gy = startY; gy < endY; gy += sectorSize)
        {
            for (int gz = startZ; gz < endZ; gz += sectorSize)
            {
                                int oreTypeIdx = -1;
                Vector3 cellWorld = { gx * 10.0f, gy * 10.0f, gz * 10.0f };
                int bIdx = GetBiomeAtWorldPos(cellWorld);

                float noiseVal = Clamp(Perlin3D(gx * 0.03f, gy * 0.03f, gz * 0.03f, world_seed), -1.0f, 1.0f);
                int hRoll = Hash3D(gx, gy, gz, world_seed + 555);

                // 1. Сначала пробуем сгенерировать по правилам биома
                if (bIdx >= 0 && bIdx < (int)biome_types.size() && !biome_types[bIdx].meteors.empty())
                {
                    int bioRoll = (int)std::round(((noiseVal + 1.0) * 0.5) * 700.0) + (std::abs(hRoll) % 301);
                    bioRoll = (int)Clamp((float)bioRoll, 0.0f, 1000.0f);

                    for (const auto& rule : biome_types[bIdx].meteors)
                    {
                        if (bioRoll >= rule.chance_min && bioRoll <= rule.chance_max && rule.ore_idx < ore_types.size())
                        {
                            oreTypeIdx = (int)rule.ore_idx;
                            break;
                        }
                    }
                }

                // 2. Fallback: если биом не задан или не выдал руду (например, из-за сбитых индексов в biomes.txt), берём из общего ores.txt
                if (oreTypeIdx == -1)
                {
                    int spawnRoll = 1 + (int)((((noiseVal + 1.0) * 0.5) * 70000.0 + (std::abs(hRoll) % 30000))) % 100000;
                    oreTypeIdx = FindOreTypeByRoll(spawnRoll);
                }

                // 3. Гарантированный метеорит прямо перед игроком при старте (gx=0, gy=0, gz=0 — первый шаг цикла!)
                // Снижаем плотность спавна в 300 раз (проходит 1 из 300 секторов)
                if (oreTypeIdx != -1 && (std::abs(Hash3D(gx, gy, gz, world_seed + 777)) % 300 != 0))
                {
                    oreTypeIdx = -1;
                }

                if (gx == 0 && gy == 0 && gz == 0 && !ore_types.empty())
                {
                    oreTypeIdx = 0;
                }

                if (oreTypeIdx != -1)
                {
                    GridPos candidate = {
                        gx + (Hash3D(gx, gy, gz, world_seed + 11) % 10),
                        gy + (Hash3D(gx, gy, gz, world_seed + 22) % 10),
                        gz + (Hash3D(gx, gy, gz, world_seed + 33) % 10)
                    };
                    if (gx == 0 && gy == 0 && gz == 0) candidate = { 0, 1, 20 };


                    unsigned baseDiam = 2 + (unsigned)(std::abs(Hash3D(gx, gy, gz, world_seed + 99)) % 9);
                    meteor m(candidate.x, candidate.y, candidate.z, baseDiam, (uint16_t)oreTypeIdx);

                    // Запрещаем спавн метеоритов внутри зоны влияния любой планеты
                    Vector3 mWorldPos = candidate.toWorld();
                    float mWorldRad = (float)m.radius * radius_m;
                    bool insidePlanet = false;
                    for (size_t p = 0; p < world_planets.size(); p++)
                    {
                        float limit = world_planets[p].gravity_radius + mWorldRad;
                        if (Vector3DistanceSqr(mWorldPos, world_planets[p].center) <= limit * limit)
                        {
                            insidePlanet = true;
                            break;
                        }
                    }
                    if (insidePlanet) continue;

                    auto modIt = modified_meteors.find(candidate);
                    if (modIt != modified_meteors.end())
                    {
                        if (modIt->second.hp == 0) continue;
                        m.hp = modIt->second.hp;
                        m.scanned = modIt->second.scanned;
                    }

                    result.push_back(m);
                }
            }
        }
    }
    return result;
}

static void RebuildShardFlatMeteors(int shardIdx)
{
    SyncShardMeteors(shardIdx);
}

static size_t ComputeWorldBasesHash()
{
    size_t h = world_grids.size() * 1315423911ULL;
    for (const auto& gPair : world_grids)
    {
        if (gPair.second.is_empty()) continue;
        GridPos bc = WorldToChunkCoord(gPair.second.origin);
        h ^= GridPosHash{}(bc) + 0x9e3779b9ULL + (h << 6) + (h >> 2);
    }
    return h;
}

static std::future<std::vector<MeteorChunk>> sectorGenFuture;
static bool isGeneratingSector = false;

static void SpawnInitialMobsForChunk(GridPos chunkCoord)
{
    size_t totalTypes = mob_manager.GetLoadedMobTypesCount();
    if (totalTypes == 0) return;

    Vector3 chunkCenter = ChunkCoordToCenterWorld(chunkCoord);
    int bIdx = GetBiomeAtWorldPos(chunkCenter);
    int biomeId = (bIdx >= 0 && bIdx < (int)biome_types.size()) ? (int)biome_types[bIdx].id : -1;

    std::vector<const MobType*> candidates;
    float totalWeight = 0.0f;
    size_t found = 0;

    for (int id = 1; id <= 256 && found < totalTypes; id++)
    {
        const MobType* mt = mob_manager.GetMobType(id);
        if (!mt) continue;
        found++;

        if (mt->env != MobEnvironment::SPACE) continue;
        if (mt->spawn_config.spawn_frequency <= 0.0f) continue;

        if (!mt->spawn_config.biome_ids.empty())
        {
            bool biomeMatch = std::find(mt->spawn_config.biome_ids.begin(),
                                        mt->spawn_config.biome_ids.end(),
                                        biomeId) != mt->spawn_config.biome_ids.end();
            if (!biomeMatch) continue;
        }

        candidates.push_back(mt);
        totalWeight += mt->spawn_config.spawn_frequency;
    }

    if (candidates.empty() || totalWeight <= 0.0f) return;

    // Генерируем от 4 до 6 групп мобов в каждом чанке 4x4x4 км
    int baseHash = std::abs(Hash3D(chunkCoord.x, chunkCoord.y, chunkCoord.z, world_seed + 4242));
    int groupCount = 4 + (baseHash % 3);
    float halfSpan = CHUNK_SIZE_METERS * 0.38f;
    bool isStartChunk = (chunkCoord.x == 0 && chunkCoord.y == 0 && chunkCoord.z == 0);

    for (int g = 0; g < groupCount; g++)
    {
        int gHash = std::abs(Hash3D(chunkCoord.x + g * 17, chunkCoord.y - g * 31, chunkCoord.z + g * 43, world_seed + 5151));
        float pick = ((float)(gHash % 10000) / 10000.0f) * totalWeight;

        const MobType* chosen = candidates.back();
        float accum = 0.0f;
        for (const MobType* mt : candidates)
        {
            accum += mt->spawn_config.spawn_frequency;
            if (pick <= accum)
            {
                chosen = mt;
                break;
            }
        }

        Vector3 groupAnchor = { 0.0f, 0.0f, 0.0f };
        if (isStartChunk && g == 0)
        {
            // Гарантированная первая группа на дистанции 100..220 м от точки старта игрока (0, 2, 0)
            Vector3 dir = {
                (float)GetRandomValue(-1000, 1000) * 0.001f,
                (float)GetRandomValue(-450, 450) * 0.001f,
                (float)GetRandomValue(-1000, 1000) * 0.001f
            };
            if (Vector3LengthSqr(dir) < 1e-4f) dir = { 0.0f, 0.15f, 1.0f };
            dir = Vector3Normalize(dir);

            float spawnDist = (float)GetRandomValue(100, 220);
            groupAnchor = Vector3Add({ 0.0f, 2.0f, 0.0f }, Vector3Scale(dir, spawnDist));
        }
        else
        {
            int hx = Hash3D(chunkCoord.x, chunkCoord.y, chunkCoord.z, world_seed + 101 + g * 13);
            int hy = Hash3D(chunkCoord.x, chunkCoord.y, chunkCoord.z, world_seed + 202 + g * 29);
            int hz = Hash3D(chunkCoord.x, chunkCoord.y, chunkCoord.z, world_seed + 303 + g * 47);

            groupAnchor = {
                chunkCenter.x + (float)((hx % 1000) - 500) * 0.002f * halfSpan,
                chunkCenter.y + (float)((hy % 1000) - 500) * 0.002f * halfSpan,
                chunkCenter.z + (float)((hz % 1000) - 500) * 0.002f * halfSpan
            };
        }

        int groupSize = std::clamp(chosen->spawn_config.spawn_group_size.Roll(), 1, 5);
        for (int i = 0; i < groupSize; i++)
        {
            Vector3 offset = {
                (float)GetRandomValue(-25, 25),
                (float)GetRandomValue(-25, 25),
                (float)GetRandomValue(-25, 25)
            };
            mob_manager.SpawnMob(chosen->id, Vector3Add(groupAnchor, offset), 0);
        }
    }
}

void SpawnMeteors(const Vector3& playerPos, bool forceUpdate)
{
    if (ore_types.empty()) return;

    GridPos curChunk = WorldToChunkCoord(playerPos);

    float maxMobChunkDist = game_settings.mob_simulation_dist + CHUNK_SIZE_METERS;
    float maxMobChunkDistSq = maxMobChunkDist * maxMobChunkDist;

    auto isChunkInMobSimRange = [&](GridPos c) -> bool {
        Vector3 chCenter = ChunkCoordToCenterWorld(c);
        return Vector3DistanceSqr(chCenter, playerPos) <= maxMobChunkDistSq;
    };

    // Стриминг мобов по таймеру раз в 0.35 сек или при смене текущего чанка (один линейный проход вместо O(Chunks * Mobs))
    static float mobStreamTimer = 0.35f;
    static GridPos lastMobStreamChunk = { 999999, 999999, 999999 };
    mobStreamTimer += GetFrameTime();

    if (forceUpdate || !(curChunk == lastMobStreamChunk) || mobStreamTimer >= 0.35f)
    {
        mobStreamTimer = 0.0f;
        lastMobStreamChunk = curChunk;

        // 1. Один проход по активным мобам: выгружаем тех, чей чанк вышел за пределы mob_simulation_dist + CHUNK_SIZE_METERS
        auto& activeMobs = mob_manager.GetActiveMobsMutable();
        bool unloadedAnyMobs = false;
        for (size_t i = 0; i < activeMobs.size(); )
        {
            GridPos mobChunk = WorldToChunkCoord(activeMobs[i].pos);
            if (!isChunkInMobSimRange(mobChunk))
            {
                saved_chunk_mobs[mobChunk].push_back(std::move(activeMobs[i]));
                activeMobs[i] = std::move(activeMobs.back());
                activeMobs.pop_back();
                unloadedAnyMobs = true;
            }
            else
            {
                ++i;
            }
        }
        if (unloadedAnyMobs)
        {
            mob_manager.RebuildUidIndex();
        }

        // 2. Восстанавливаем мобов для близких чанков и чистим из saved_chunk_mobs слишком далёкие записи без баз
        float pruneDist = game_settings.max_render_dist + CHUNK_SIZE_METERS * 2.0f;
        float pruneDistSq = pruneDist * pruneDist;

        for (auto it = saved_chunk_mobs.begin(); it != saved_chunk_mobs.end(); )
        {
            GridPos coord = it->first;
            if (isChunkInMobSimRange(coord))
            {
                mob_manager.RestoreMobs(it->second);
                it = saved_chunk_mobs.erase(it);
            }
            else
            {
                Vector3 chCenter = ChunkCoordToCenterWorld(coord);
                if (Vector3DistanceSqr(chCenter, playerPos) > pruneDistSq)
                {
                    bool hasBaseNearby = false;
                    for (const auto& gPair : world_grids)
                    {
                        if (gPair.second.is_empty()) continue;
                        GridPos bc = WorldToChunkCoord(gPair.second.origin);
                        if (std::abs(bc.x - coord.x) <= 1 && std::abs(bc.y - coord.y) <= 1 && std::abs(bc.z - coord.z) <= 1)
                        {
                            hasBaseNearby = true;
                            break;
                        }
                    }
                    if (!hasBaseNearby)
                    {
                        it = saved_chunk_mobs.erase(it);
                        continue;
                    }
                }
                ++it;
            }
        }

        // 3. Первично заселяем загруженные чанки в радиусе симуляции, если они ещё не заселялись
        for (int s = 0; s < NUM_SHARDS; s++)
        {
            for (const auto& cPair : shards[s].chunks)
            {
                GridPos coord = cPair.first;
                if (isChunkInMobSimRange(coord) && mob_populated_chunks.insert(coord).second)
                {
                    SpawnInitialMobsForChunk(coord);
                }
            }
        }
    }

    int settingRad = (int)Clamp((float)game_settings.chunk_render_radius, 1.0f, 15.0f);
    int minDx = -(settingRad - 1), maxDx = (settingRad - 1);
    int minDy = -(settingRad - 1), maxDy = (settingRad - 1);
    int minDz = -(settingRad - 1), maxDz = (settingRad - 1);

    // Если радиус = 1 (только текущий чанк), при приближении к границе (< 1200 м) подгружаем соседний чанк
    if (settingRad == 1)
    {
        const float borderMargin = 1200.0f;
        float localX = playerPos.x - (float)curChunk.x * CHUNK_SIZE_METERS;
        float localY = playerPos.y - (float)curChunk.y * CHUNK_SIZE_METERS;
        float localZ = playerPos.z - (float)curChunk.z * CHUNK_SIZE_METERS;

        if (localX < borderMargin) minDx = -1;
        else if (localX > CHUNK_SIZE_METERS - borderMargin) maxDx = 1;

        if (localY < borderMargin) minDy = -1;
        else if (localY > CHUNK_SIZE_METERS - borderMargin) maxDy = 1;

        if (localZ < borderMargin) minDz = -1;
        else if (localZ > CHUNK_SIZE_METERS - borderMargin) maxDz = 1;
    }

    auto isChunkVisibleForPlayer = [&](GridPos c) -> bool {
        int relX = c.x - curChunk.x;
        int relY = c.y - curChunk.y;
        int relZ = c.z - curChunk.z;
        if (relX < minDx || relX > maxDx || relY < minDy || relY > maxDy || relZ < minDz || relZ > maxDz)
            return false;

        // Проверяем пересечение границ чанка с максимальной дистанцией отрисовки игрока
        float minX = (float)c.x * CHUNK_SIZE_METERS;
        float maxX = minX + CHUNK_SIZE_METERS;
        float minY = (float)c.y * CHUNK_SIZE_METERS;
        float maxY = minY + CHUNK_SIZE_METERS;
        float minZ = (float)c.z * CHUNK_SIZE_METERS;
        float maxZ = minZ + CHUNK_SIZE_METERS;

        float cx = Clamp(playerPos.x, minX, maxX);
        float cy = Clamp(playerPos.y, minY, maxY);
        float cz = Clamp(playerPos.z, minZ, maxZ);

        float dx = playerPos.x - cx;
        float dy = playerPos.y - cy;
        float dz = playerPos.z - cz;
        return (dx * dx + dy * dy + dz * dz) <= (game_settings.max_render_dist * game_settings.max_render_dist);
    };

    // 1. Забираем готовые чанки из фонового потока и раскладываем по шардам целиком
    if (isGeneratingSector && sectorGenFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        std::vector<MeteorChunk> readyChunks = sectorGenFuture.get();
        isGeneratingSector = false;

        std::array<bool, NUM_SHARDS> shardTouched = { false, false, false, false };
        for (auto& ch : readyChunks)
        {
            ch.render_visible = isChunkVisibleForPlayer(ch.coord);
            int sIdx = GetShardIndexForChunk(ch.coord);
            shards[sIdx].chunks[ch.coord] = std::move(ch);
            shardTouched[sIdx] = true;
        }
        for (int s = 0; s < NUM_SHARDS; s++)
        {
            if (shardTouched[s]) RebuildShardFlatMeteors(s);
        }
    }

    if (isGeneratingSector) return;

    size_t basesHash = ComputeWorldBasesHash();

    static GridPos lastChunk = { 999999, 999999, 999999 };
    static int lastBounds[6] = { 99, 99, 99, 99, 99, 99 };
    static size_t lastBasesHash = 0;
    if (forceUpdate)
    {
        lastChunk = { 999999, 999999, 999999 };
    }
    bool boundsChanged = (minDx != lastBounds[0] || maxDx != lastBounds[1] ||
                          minDy != lastBounds[2] || maxDy != lastBounds[3] ||
                          minDz != lastBounds[4] || maxDz != lastBounds[5]);

    if (!forceUpdate && curChunk == lastChunk && !boundsChanged && basesHash == lastBasesHash) return;
    lastChunk = curChunk;
    lastBounds[0] = minDx; lastBounds[1] = maxDx;
    lastBounds[2] = minDy; lastBounds[3] = maxDy;
    lastBounds[4] = minDz; lastBounds[5] = maxDz;
    lastBasesHash = basesHash;

    // 2. Собираем полный набор необходимых чанков: сфера вокруг игрока в пределах max_render_dist + 27 чанков (3x3x3) вокруг каждой активной базы
    std::unordered_set<GridPos, GridPosHash> requiredChunks;
    for (int dx = minDx; dx <= maxDx; dx++)
    {
        for (int dy = minDy; dy <= maxDy; dy++)
        {
            for (int dz = minDz; dz <= maxDz; dz++)
            {
                GridPos cand = { curChunk.x + dx, curChunk.y + dy, curChunk.z + dz };
                if (isChunkVisibleForPlayer(cand))
                {
                    requiredChunks.insert(cand);
                }
            }
        }
    }

    std::unordered_set<GridPos, GridPosHash> baseCenters;
    for (const auto& gPair : world_grids)
    {
        if (gPair.second.is_empty()) continue;
        GridPos baseChunk = WorldToChunkCoord(gPair.second.origin);
        if (!baseCenters.insert(baseChunk).second) continue;

        for (int dx = -1; dx <= 1; dx++)
        {
            for (int dy = -1; dy <= 1; dy++)
            {
                for (int dz = -1; dz <= 1; dz++)
                {
                    requiredChunks.insert({ baseChunk.x + dx, baseChunk.y + dy, baseChunk.z + dz });
                }
            }
        }
    }

    // 3. Обновляем флаг видимости для уже загруженных чанков и выгружаем только те, что не нужны ни игроку, ни базам
    for (int s = 0; s < NUM_SHARDS; s++)
    {
        bool removed = false;
        bool visibilityChanged = false;
        for (auto it = shards[s].chunks.begin(); it != shards[s].chunks.end(); )
        {
            if (requiredChunks.find(it->first) == requiredChunks.end())
            {
                GridPos unloadedCoord = it->first;
                std::vector<MobInstance> unloaded = mob_manager.ExtractMobsInChunk(unloadedCoord);
                if (!unloaded.empty())
                {
                    saved_chunk_mobs[unloadedCoord] = std::move(unloaded);
                }

                it = shards[s].chunks.erase(it);
                removed = true;
            }
            else
            {
                bool vis = isChunkVisibleForPlayer(it->first);
                if (it->second.render_visible != vis)
                {
                    it->second.render_visible = vis;
                    visibilityChanged = true;
                }
                ++it;
            }
        }
        if (removed) RebuildShardFlatMeteors(s);
        else if (visibilityChanged) shards[s].dirty = true;
    }

    // 4. Собираем список недостающих чанков (игрока и баз) для фоновой генерации
    std::vector<GridPos> chunksToGen;
    for (const GridPos& target : requiredChunks)
    {
        int sIdx = GetShardIndexForChunk(target);
        if (shards[sIdx].chunks.find(target) == shards[sIdx].chunks.end())
        {
            chunksToGen.push_back(target);
        }
    }

    if (chunksToGen.empty()) return;

    // Ограничиваем размер пачки до 64 ближайших чанков за один батч, чтобы избежать фризов
    constexpr size_t MAX_CHUNKS_PER_BATCH = 64;
    if (chunksToGen.size() > MAX_CHUNKS_PER_BATCH)
    {
        std::nth_element(chunksToGen.begin(), chunksToGen.begin() + MAX_CHUNKS_PER_BATCH, chunksToGen.end(),
            [&](const GridPos& a, const GridPos& b) {
                long long dax = (long long)a.x - curChunk.x;
                long long day = (long long)a.y - curChunk.y;
                long long daz = (long long)a.z - curChunk.z;
                long long dbx = (long long)b.x - curChunk.x;
                long long dby = (long long)b.y - curChunk.y;
                long long dbz = (long long)b.z - curChunk.z;
                return (dax * dax + day * day + daz * daz) < (dbx * dbx + dby * dby + dbz * dbz);
            });
        chunksToGen.resize(MAX_CHUNKS_PER_BATCH);

        // Сбрасываем кэш позиции, чтобы следующий батч из оставшихся чанков подхватился сразу после завершения текущего
        lastChunk = { 999999, 999999, 999999 };
    }

    // Регистрируем посещение и спавним/восстанавливаем мобов для всех новых чанков в пределах mob_simulation_dist + CHUNK_SIZE_METERS
    for (const GridPos& target : chunksToGen)
    {
        if (isChunkVisibleForPlayer(target))
        {
            visited_chunks.insert(target);
        }

        if (isChunkInMobSimRange(target))
        {
            auto savedIt = saved_chunk_mobs.find(target);
            if (savedIt != saved_chunk_mobs.end())
            {
                mob_manager.RestoreMobs(savedIt->second);
                saved_chunk_mobs.erase(savedIt);
            }
            else if (mob_populated_chunks.insert(target).second)
            {
                SpawnInitialMobsForChunk(target);
            }
        }
    }

    isGeneratingSector = true;
    sectorGenFuture = std::async(std::launch::async, [chunksToGen = std::move(chunksToGen)]() {
        std::vector<MeteorChunk> batch;
        batch.reserve(chunksToGen.size());
        for (const GridPos& c : chunksToGen)
        {
            MeteorChunk mc;
            mc.coord = c;
            mc.meteors = GenerateChunkMeteors(c);
            batch.push_back(std::move(mc));
        }
        return batch;
    });
}



// ГЛАВНАЯ ТОЧКА ВХОДА
int main()
{
    InitGame();
    
    gg player(0.0f, 2.0f, 0.0f);
    bool hasActiveSession = false;
    bool exitApp = false;

    // Абсолютный внешний цикл, переключающий 1-й цикл (Меню) и 2-й цикл (Игра)
    while (!WindowShouldClose() && !exitApp)
    {
        // --- 1-Й ЦИКЛ: ГЛАВНОЕ МЕНЮ ---
        UpdateBiomeMusic(0.0f, false);
        int menuChoice = RunMainMenuLoop(hasActiveSession);

        if (menuChoice == 1)
        {
            EnsureGameplayAssetsLoaded();
            ResetWorldForNewGame(player);
            skip_first_physics_tick = true;
            hasActiveSession = true;
        }
        else if (menuChoice == 2)
        {
            std::filesystem::path savePath = GetSelectedSaveToLoad();
            if (!savePath.empty())
            {
                EnsureGameplayAssetsLoaded();
                LoadGameFromFile(savePath, player);
                player.reset_physics();
                SpawnMeteors(player.data.xyz, true);
                skip_first_physics_tick = true;
                hasActiveSession = true;
            }
        }
        if (menuChoice == 3 || WindowShouldClose())
        {
            exitApp = true;
            break;
        }

        // Возвращаем управление в 3D-мир
        is_game_paused = false;
        DisableCursor();
        player.data.mouse_position = GetMousePosition();

        // --- 2-Й ЦИКЛ: ИГРОВОЙ ПРОЦЕСС ---
        bool returnToMainMenu = false;
        while (!WindowShouldClose() && !returnToMainMenu && !exitApp)
        {
            UpdateBiomeMusic(GetFrameTime(), true);

            if (!is_game_paused)
            {
                UpdateWorld(player);
            }
            else if (IsKeyPressed(KEY_ESCAPE))
            {
                // Повторный ESC на паузе возвращает обратно в игру
                is_game_paused = false;
                DisableCursor();
                player.data.mouse_position = GetMousePosition();
            }

            BeginDrawing();
            ClearBackground(BLACK);

            if (has_opened_map && !is_game_paused)
            {
                DrawSpaceMap3D(player);
            }
            else
            {
                DrawWorld3D(player);
                DrawUI(player);

                if (is_game_paused)
                {
                    int pauseAction = DrawPauseMenuOverlay();
                    if (pauseAction == 1)
                    {
                        is_game_paused = false;
                        DisableCursor();
                        player.data.mouse_position = GetMousePosition();
                    }
                    else if (pauseAction == 2)
                    {
                        is_game_paused = false;
                        returnToMainMenu = true;
                    }
                    else if (pauseAction == 3)
                    {
                        exitApp = true;
                    }
                    else if (pauseAction == 4)
                    {
                        SaveGameToFile(player);
                        is_game_paused = false;
                        DisableCursor();
                        player.data.mouse_position = GetMousePosition();
                    }
                }
            }

            EndDrawing();
        }
    }

    // Очистка ресурсов перед выходом
    if (isGeneratingSector && sectorGenFuture.valid()) sectorGenFuture.wait();
    g_jobSystem.Shutdown();
    g_instancedBatcher.Shutdown();
    UnloadFoundationsModels();
    UnloadLabsModels();
    UnloadDrillsModels();
    UnloadInsertersModels();
    UnloadConveyorsModels();
    UnloadBlocksModels();
    UnloadAllPlanets();
    UnloadAllBiomesAndOres();
    UnloadTechSounds();
    UnloadUiTextures();
    if (gameFont.texture.id != 0)
    {
        UnloadFont(gameFont);
        gameFont = { 0 };
    }
    UnloadMesh(farQuadMesh);
    UnloadShader(farShader2D);
    UnloadShader(instancingShader);
    UnloadModel(laserModel);
    UnloadModel(laserBoomModel);
    UnloadModel(dropModel);
    UnloadModel(meteor3d);
    UnloadTexture(inventori_texture);
    UnloadTexture(inventori_crawt);
    UnloadTexture(inventori_crawt_slot);
    if (hot.id != 0) UnloadTexture(hot);
    if (laser_texture.id != 0) UnloadTexture(laser_texture);
    for (size_t i = 1; i < item_textures.size(); i++)
    {
        if (item_textures[i].id != 0) UnloadTexture(item_textures[i]);
    }
    for (size_t i = 1; i < drop_textures.size(); i++)
    {
        if (drop_textures[i].id != 0) UnloadTexture(drop_textures[i]);
    }
    for (size_t i = 1; i < meteor_textures.size(); i++)
    {
        if (meteor_textures[i].id != 0) UnloadTexture(meteor_textures[i]);
    }
    turret_manager.Unload();
    mob_manager.Unload();
    UnloadEquipmentResources();
    UnloadCraftSoundsCache();
    UnloadInventorySoundsCache();
    UnloadPlayerVisuals();
    if (IsAudioDeviceReady()) CloseAudioDevice();
    CloseWindow();
    return 0;
}