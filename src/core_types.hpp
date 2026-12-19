#pragma once
#include <raylib.h>
#include <raymath.h>
#include <rlgl.h>
#include <array>
#include <vector>
#include <string>
#include <fstream>
#include <cmath>
#include <cstdint>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <filesystem>
#include <thread>
#include <future>
#include <chrono>

extern float radius_m;
extern int world_seed;
extern Font gameFont;
extern Model dropModel;
extern Model meteor3d;
extern Texture2D hot;
extern Texture2D inventori_texture;
extern Texture2D inventori_crawt;
extern Texture2D inventori_crawt_slot;

struct UiTextures
{
    Texture2D panel_factory = { 0 };
    Texture2D panel_lab = { 0 };
    Texture2D panel_drill = { 0 };
    Texture2D panel_inserter = { 0 };
    Texture2D slot_machine = { 0 };
    Texture2D tech_bg = { 0 };
    Texture2D tech_card = { 0 };
    Texture2D tech_queue = { 0 };
    Texture2D hud_research = { 0 };
};
extern UiTextures ui_textures;

void LoadUiTextures();
void UnloadUiTextures();
void DrawUiPanelBg(Texture2D tex, Rectangle rect, Color tint, Color fallbackFill, Color fallbackBorder);

inline void DrawTextRu(const char* text, int posX, int posY, int fontSize, Color color)
{
    if (text == nullptr) return;
    Color outlineColor = (color.r == 0 && color.g == 0 && color.b == 0) ? WHITE : BLACK;
    if (gameFont.texture.id != 0)
    {
        float fSize = (float)fontSize;
        DrawTextEx(gameFont, text, { (float)posX - 1.0f, (float)posY }, fSize, 1.0f, outlineColor);
        DrawTextEx(gameFont, text, { (float)posX + 1.0f, (float)posY }, fSize, 1.0f, outlineColor);
        DrawTextEx(gameFont, text, { (float)posX, (float)posY - 1.0f }, fSize, 1.0f, outlineColor);
        DrawTextEx(gameFont, text, { (float)posX, (float)posY + 1.0f }, fSize, 1.0f, outlineColor);
        DrawTextEx(gameFont, text, { (float)posX, (float)posY }, fSize, 1.0f, color);
    }
    else
    {
        DrawText(text, posX - 1, posY, fontSize, outlineColor);
        DrawText(text, posX + 1, posY, fontSize, outlineColor);
        DrawText(text, posX, posY - 1, fontSize, outlineColor);
        DrawText(text, posX, posY + 1, fontSize, outlineColor);
        DrawText(text, posX, posY, fontSize, color);
    }
}

struct slot
{
    uint32_t id : 16;
    uint32_t predmet : 16;
    slot(unsigned a = 0, unsigned b = 0) : id(a), predmet(b) {}
};
struct out_2slot
{
    slot i1;
    slot i2;
};

struct out_3slot
{
    slot i1;
    slot i2;
    slot i3;
};

struct BlockSize
{
    int x = 1;
    int y = 1;
    int z = 1;
};

struct GridPos
{
    int x = 0;
    int y = 0;
    int z = 0;

    bool operator==(const GridPos& other) const
    {
        return x == other.x && y == other.y && z == other.z;
    }

    Vector3 toWorld() const
    {
        return { x * 10.0f, y * 10.0f, z * 10.0f };
    }
};

struct GridPosHash
{
    size_t operator()(const GridPos& p) const
    {
        return ((size_t)p.x * 73856093) ^ ((size_t)p.y * 19349663) ^ ((size_t)p.z * 83492791);
    }
};

struct GridTarget
{
    uint32_t grid_id = 0;
    GridPos pos = { 0, 0, 0 };

    bool operator==(const GridTarget& other) const
    {
        return grid_id == other.grid_id && pos == other.pos;
    }
};

struct drop
{
    Vector3 xyz;
    slot slote;
    Model* model = nullptr;

    drop(Vector3 xyz_import = { 0, 0, 0 }, slot slot_import = { 0, 0 });
    void draw(const Camera3D& camera);
    slot up();
};

struct data_gg
{
    Vector3 xyz;
    Vector3 view_dir;
    Vector3 speed_enertion;
    float psi = 0.0f;
    float roll_velocity = 0.0f;
    float mouse_sen = 0.0022f;
    Vector2 mouse_position = { 0.0f, 0.0f };

    int hp = 100;
    int energy = 100;
    int max_energy = 100;
    unsigned dmg = 1;
    unsigned distans = 100;
    float sped_crawt = 1.0f;

    float mine_wait_ticks = 0.0f;
    float shoot_wait_ticks = 0.0f;
    float energy_timer = 0.0f;
    int weapon_heat = 0;
    int mining_heat_ticks = 0;
    float heat_idle_timer = 0.0f;

    bool open = false;
    bool move_mod = false;
    bool low_speed_mode = false;
    bool energy_locked = false;
    Camera3D camera = { 0 };

    bool is_scanning = false;
    float scan_timer = 0.0f;
    GridPos scan_target_grid = { 999999, 999999, 999999 };
    uint32_t scan_ore_id = 0;
    uint32_t scan_hp = 0;

    uint8_t dig_progress = 0;
    float dig_tick_timer = 0.0f;
};

extern std::vector<drop> droped;
extern std::vector<Texture2D> item_textures;
extern std::vector<Texture2D> drop_textures;
extern std::vector<Texture2D> meteor_textures;
extern std::vector<std::string> item_names;
extern unsigned hovered_tooltip_item_id;
extern bool is_game_paused;

const std::string& GetItemDisplayName(unsigned itemId);
unsigned GetItemMaxStack(unsigned itemId);
void DrawItemHoverTooltip(unsigned itemId);
bool FileExistsUtf8(const std::string& utf8Path);
Texture2D LoadTextureUtf8Safe(const std::string& path, bool genMipmaps = false, int filter = TEXTURE_FILTER_BILINEAR);

inline Vector3 GetPlayerSafeDropPos(const data_gg& pData)
{
    Vector3 pos = Vector3Add(pData.xyz, Vector3Scale(pData.view_dir, 4.0f));
    pos.y -= 0.5f;
    return pos;
}

inline void SpawnItemDrop(Vector3 pos, slot item)
{
    if (item.id != 0 && item.predmet > 0)
    {
        droped.push_back(drop(pos, item));
    }
}
