#pragma once
#include "core_types.hpp"
#include "settings.hpp"
#include "equipment.hpp"

enum class EditorCategory : int
{
    GAMERULES = 0,
    UI_THEME,
    ITEMS,
    CRAFTS,
    CRAFT_FOLDERS,
    MOBS,
    BLD_FOUNDATIONS,
    BLD_FACTORIES,
    BLD_CONVEYORS,
    BLD_INSERTERS,
    BLD_DRILLS,
    BLD_POWER_POLES,
    BLD_LABS,
    TURRETS,
    SPACE_ORES,
    SPACE_BIOMES,
    SPACE_PLANETS,
    HANDS,
    MODULES,
    SCIENCE,
    TECH_TREE,
    COUNT
};

struct EdItemEntry
{
    unsigned id = 1;
    std::string name = "Новый предмет";
    std::string tex_path = "none";
    std::string drop_tex_path = "none";
    std::string pickup_snd = "none";
    std::string place_snd = "none";
    int is_fluid = 0;
    int max_stack = 100;
};

struct EdCraftEntry
{
    unsigned in1_id = 0, in1_cnt = 0;
    unsigned in2_id = 0, in2_cnt = 0;
    unsigned in3_id = 0, in3_cnt = 0;
    unsigned out1_id = 1, out1_cnt = 1;
    unsigned out2_id = 0, out2_cnt = 0;
    int time_ticks = 10;
    int folder_id = 0;
    int factory_only = 0;
    std::string sound_path = "none";
};

struct EdCraftFolderEntry
{
    int open_id = 1;
    int parent_id = 0;
    unsigned icon_id = 1;
    std::string line1 = "Новая";
    std::string line2 = "папка";
};

struct EdMobAttackSlot
{
    int mode = 0; // 0 = нет, 1 = снаряд, 2 = ближний бой, 3 = луч, 4 = призыв
    float damage = 10.0f;
    float cooldown = 2.0f;
    float range = 40.0f;
    float speed = 60.0f;
    float radius = 0.8f;
    int summon_mob_id = 0;
    int summon_count = 1;
    std::string model_path = "none";
    std::string sound_path = "none";
};

struct EdMobEntry
{
    int id = 1;
    std::string name = "Новый моб";
    int ai_type = 1; // 0 = мирный, 1 = агрессивный
    int max_hp = 100;
    float move_speed = 8.0f;
    float aggro_range = 120.0f;
    float hitbox_radius = 1.5f;
    int scan_points = 5;
    unsigned drop_item_id = 0;
    int drop_count = 0;
    std::string model_idle = "none";
    std::string model_move = "none";
    std::string sound_aggro = "none";
    std::string sound_death = "none";
    EdMobAttackSlot attacks[3];
};

struct EdBuildingEntry
{
    int type_id = 1;
    unsigned item_id = 1;
    std::string name = "Новая постройка";
    int size_x = 1, size_y = 1, size_z = 1;
    int max_hp = 200;
    float speed = 1.0f;
    float power_kw = 50.0f;
    float range = 10.0f;
    int storage_slots = 4;
    std::string model_path = "none";
    std::string model_active_path = "none";
    std::string sound_work = "none";
};

struct EdTurretEntry
{
    int type_id = 1;
    unsigned item_id = 1;
    std::string name = "Новая турель";
    int max_hp = 300;
    float range = 150.0f;
    float fire_rate = 2.0f;
    float damage = 15.0f;
    float power_kw = 60.0f;
    unsigned ammo_item_id = 0;
    std::string model_base = "none";
    std::string model_head = "none";
    std::string sound_fire = "none";
};

struct EdOreEntry
{
    int ore_id = 1;
    std::string name = "Новая руда";
    unsigned drop_item_id = 1;
    int min_drop = 1, max_drop = 3;
    int base_hp = 100;
    float scan_time = 2.0f;
    int scan_points = 1;
    std::string tex_3d = "none";
    std::string tex_2d = "none";
};

struct EdBiomeEntry
{
    int biome_id = 1;
    std::string name = "Новый биом";
    float noise_min = -1.0f;
    float noise_max = 1.0f;
    std::string skybox_path = "none";
    std::string meteors_list = "1:100";
    std::string music_1 = "none";
    std::string music_2 = "none";
    std::string music_3 = "none";
};

struct EdPlanetEntry
{
    int planet_id = 1;
    std::string name = "Новая планета";
    float radius = 350.0f;
    float gravity = 1.0f;
    int primary_ore_id = 1;
    int tint_r = 100, tint_g = 160, tint_b = 220;
    std::string tex_surface = "none";
};

struct EdScienceEntry
{
    unsigned in_item_id = 1;
    int in_count = 1;
    unsigned out_sci_id = 1;
    int out_sci_count = 1;
    float time_sec = 5.0f;
};

struct EdTechReqLine
{
    int type = 0; // 0 = предмет, 1 = очки сканирования
    unsigned id = 1;
    int count = 10;
};

struct EdTechNodeEntry
{
    unsigned id = 1;
    std::string name = "Новая технология";
    float pos_x = 120.0f;
    float pos_y = 120.0f;
    float card_scale = 1.0f;
    unsigned icon_item_id = 1;
    unsigned parent_tech_id = 0;
    unsigned unlock_recipe_id = 0;
    std::vector<EdTechReqLine> reqs;
};

struct EditorValidationError
{
    EditorCategory category = EditorCategory::ITEMS;
    int entry_index = 0;
    std::string field_key;
    std::string message;
};

struct EditorTestProjectile
{
    Vector3 pos = { 0.0f, 0.0f, 0.0f };
    Vector3 vel = { 0.0f, 0.0f, 0.0f };
    float life = 0.0f;
    float radius = 0.35f;
    Color color = GOLD;
};

struct EditorDeletedSnapshot
{
    EditorCategory category = EditorCategory::ITEMS;
    int insert_index = 0;
    EdItemEntry item;
    EdCraftEntry craft;
    EdCraftFolderEntry craft_folder;
    EdMobEntry mob;
    EdBuildingEntry building;
    EdTurretEntry turret;
    EdOreEntry ore;
    EdBiomeEntry biome;
    EdPlanetEntry planet;
    HandAbilityDef hand;
    PassiveModuleDef module;
    EdScienceEntry science;
    EdTechNodeEntry tech;
};

struct ModEditorWorkspace
{
    // Данные всех категорий в ОЗУ
    GameRulesConfig rules;
    UiThemeConfig theme;
    std::vector<EdItemEntry> items;
    std::vector<EdCraftEntry> crafts;
    std::vector<EdCraftFolderEntry> craft_folders;
    std::vector<EdMobEntry> mobs;
    std::vector<EdBuildingEntry> foundations;
    std::vector<EdBuildingEntry> factories;
    std::vector<EdBuildingEntry> conveyors;
    std::vector<EdBuildingEntry> inserters;
    std::vector<EdBuildingEntry> drills;
    std::vector<EdBuildingEntry> power_poles;
    std::vector<EdBuildingEntry> labs;
    std::vector<EdTurretEntry> turrets;
    std::vector<EdOreEntry> ores;
    std::vector<EdBiomeEntry> biomes;
    std::vector<EdPlanetEntry> planets;
    std::vector<HandAbilityDef> hands;
    std::vector<PassiveModuleDef> modules;
    std::vector<EdScienceEntry> sciences;
    std::vector<EdTechNodeEntry> techs;

    // Навигация и сплиттеры 3-оконного интерфейса
    EditorCategory active_category = EditorCategory::ITEMS;
    int selected_index = 0;
    bool folder_expanded[(int)EditorCategory::COUNT];
    bool group_buildings_open = true;
    bool group_space_open = true;

    float left_pane_ratio = 0.34f;   // Граница по X между левой частью и правым превью
    float top_left_ratio = 0.44f;    // Граница по Y между деревом категорий и инспектором
    int dragging_splitter = 0;       // 0 = нет, 1 = вертикальный, 2 = горизонтальный

    int tree_scroll = 0;
    int inspector_scroll = 0;
    bool sec_base_open = true;
    bool sec_atk_open[3] = { true, false, false };
    bool sec_extra_open = true;

    // 3D-превью и тестирование
    Camera3D preview_cam = { 0 };
    float cam_yaw = 0.65f;
    float cam_pitch = 0.42f;
    float cam_dist = 8.0f;
    Vector3 cam_target = { 0.0f, 0.0f, 0.0f };
    bool show_hitbox = true;
    float preview_anim_time = 0.0f;
    std::vector<EditorTestProjectile> test_projectiles;

    // 2D / GIF и TechTree холст
    std::string loaded_gif_path;
    Image gif_image = { 0 };
    Texture2D gif_tex = { 0 };
    int gif_frames = 0;
    int gif_cur_frame = 0;
    float gif_timer = 0.0f;

    Vector2 tech_pan = { 0.0f, 0.0f };
    int dragging_tech_idx = -1;
    Vector2 dragging_tech_offset = { 0.0f, 0.0f };

    // Ошибки, Drag-and-Drop из Windows, отмена удаления и автосохранение
    std::vector<EditorValidationError> errors;
    std::vector<EditorDeletedSnapshot> undo_stack;
    std::string highlight_field_key;
    bool invalid_format_popup = false;
    std::string invalid_format_ext;
    float autosave_timer = 0.0f;
    float cache_prune_timer = 0.0f;
    float save_banner_timer = 0.0f;
    std::string save_banner_text;
};

bool CreateNewModTemplate(const std::string& modName);
void LoadWorkspaceFromActiveMod(ModEditorWorkspace& ws);
void SaveWorkspaceToActiveMod(const ModEditorWorkspace& ws);
void CollectUsedModAssets(const ModEditorWorkspace& ws, std::unordered_set<std::string>& outUsed);
void CleanupBrokenReferences(ModEditorWorkspace& ws);
void ValidateModWorkspace(ModEditorWorkspace& ws);
bool HandleExplorerFileDrop(ModEditorWorkspace& ws, const std::string& droppedFilePath,
                            const std::string& targetSlotKey, int expectedAssetKind);

void UpdateAndDrawEditorPreview(ModEditorWorkspace& ws, Rectangle previewRect, bool hasPendingDrop);
void InvalidateEditor2DCacheEntry(const std::string& relPath);
void PruneUnusedPreviewAssets(ModEditorWorkspace& ws);
void UnloadEditorPreviewCache(ModEditorWorkspace& ws);

int RunModEditorLoop();
