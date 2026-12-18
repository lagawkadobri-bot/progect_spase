#pragma once
#include "core_types.hpp"

enum GameAction
{
    ACT_MOVE_FWD = 0,
    ACT_MOVE_BACK,
    ACT_MOVE_LEFT,
    ACT_MOVE_RIGHT,
    ACT_SPRINT,
    ACT_MINE,
    ACT_SHOOT,
    ACT_SCAN,
    ACT_BUILD,
    ACT_INTERACT,
    ACT_DROP_TRANSFER,
    ACT_DISMANTLE,
    ACT_ROTATE_DIR,
    ACT_ROTATE_ROLL,
    ACT_INVENTORY,
    ACT_TECH_TREE,
    ACT_SPACE_MAP,
    ACT_HOTBAR_PREV,
    ACT_HOTBAR_NEXT,
    ACT_ALIGN_HORIZON,
    ACT_MAP_UP,
    ACT_MAP_DOWN,
    ACT_TOGGLE_FULLSCREEN,
    ACT_CYCLE_VIEW_MODE,
    ACT_CAMERA_ORBIT,
    ACT_COUNT
};


struct KeyBindSlot
{
    int code = 0;
    bool is_mouse = false;
};

constexpr int MOUSE_WHEEL_UP_CODE = 1001;
constexpr int MOUSE_WHEEL_DOWN_CODE = 1002;

struct GameSettings
{
    float lod_3d_dist = 2500.0f;
    float lod_2d_dist = 5000.0f;
    float max_render_dist = 5000.0f;
    int chunk_render_radius = 2;
    int map_render_radius = 3;
    int target_fps = 240;                // Лимит FPS (0 = без ограничения)
    float mob_simulation_dist = 1200.0f; // Дистанция симуляции мобов (200.0f - 4000.0f м)
    float enemy_render_dist = 800.0f;    // Дистанция отображения врагов (150.0f - 4000.0f м)
    float logistics_detail_dist = 45.0f; // Дальность отрисовки предметов на конвейерах и движений манипуляторов (10..200 м)
    float master_volume = 1.0f;          // Общая громкость (0.0 .. 1.0)
    float music_volume = 0.7f;           // Громкость фоновой музыки (0.0 .. 1.0)
    float music_delay_min = 10.0f;       // Мин. пауза между треками (сек)
    float music_delay_max = 45.0f;       // Макс. пауза между треками (сек)

    bool invert_x = false;
    bool invert_y = false;
    bool fullscreen = true;


    KeyBindSlot binds[ACT_COUNT][2];
};

extern GameSettings game_settings;
extern std::filesystem::path active_mod_dir;
extern std::string active_mod_name;

void ApplyWindowModeSettings();
void ResetDefaultSettings();
void LoadSettings();
void SaveSettings();

bool IsActionDown(GameAction act);
bool IsActionPressed(GameAction act);
void DrawSettingsOverlay(bool& isOpen);
void ResetPauseOverlayState();

std::vector<std::string> GetAvailableMods();
void SelectMod(const std::string& modName);
void InitModsSystem();
std::ifstream OpenModConfig(const std::string& filename);
std::string ResolveModAssetPath(const std::string& relPath);
void ReloadAllModConfigs();
