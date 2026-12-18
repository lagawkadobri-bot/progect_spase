#pragma once
#include "core_types.hpp"
#include "crawt.hpp"
#include "mobs.hpp"
#include "equipment.hpp"

struct laser_shot
{
    Vector3 pos;
    Vector3 dir;
    float dist_traveled = 0.0f;
    float speed = 180.0f;
};

extern std::vector<laser_shot> shots;

class inventori
{
private:
    int craft_scroll_row = 0;
    float drag_angle = 0.0f;
    float drag_angular_vel = 0.0f;
    unsigned hotbar_banner_item_id = 0;
    float hotbar_banner_timer = 0.0f;

public:
    uint8_t hot_id = 1;
    std::array<slot, 40> bacpac;
    slot dragged_item = { 0, 0 };
    bool is_dragging = false;
    int drag_source_index = -1;
    uint8_t current_craft_folder = 0;

    inventori();

    slot add(slot item);
    slot add_prefer_hotbar(slot item);
    int update_drag_and_drop(Vector3 dropPos);
    bool can_min_amount(unsigned item_id, unsigned amount);
    void do_min_amount(unsigned item_id, unsigned amount);
    bool can_min(slot m);
    void do_min(slot m);

    void draw(Vector3 dropPos = { 0.0f, 0.0f, 0.0f });
    int draw_craft_list(const std::vector<crawt>& cr);
    int draw_craft_queue(const std::vector<potok_crawt>& potok_cr, const std::vector<crawt>& cr);

    slot& get_active_slot();
    const slot& get_active_slot() const;
    void update_hot_bar();
    void draw_hot_bar();

    uint8_t get_hot_id() const { return hot_id; }
    void set_hot_id(uint8_t id) { if (id >= 1 && id <= 8) hot_id = id; }
};

struct VisorCrack
{
    int threshold_hp = 85;
    int variant = 0;       // 0..2
    float norm_x = 0.2f;   // 0.0..1.0
    float norm_y = 0.2f;   // 0.0..1.0
    float rotation = 0.0f;
    float scale = 1.0f;
};

class gg
{
private:
    float damage_vignette_alpha = 0.0f;
    int last_tracked_hp = 200;
    std::vector<VisorCrack> visor_cracks;
    bool is_mining_sound_active = false;
    bool overheat_damage_triggered = false;
    float soft_hit_sound_cooldown = 0.0f;
    mutable float mine_debris_cooldown = 0.0f;

    // Режимы камеры и свободный обзор
    CameraViewMode view_mode = CameraViewMode::FIRST_PERSON;
    float orbit_yaw = 0.0f;
    float orbit_pitch = 0.25f;
    float orbit_distance = 6.0f;

    // Таймеры анимации персонажа и проверки ближайших врагов
    mutable float player_model_anim_time = 0.0f;
    float hurt_anim_timer = 0.0f;
    float enemy_check_timer = 0.0f;

    void UpdateDamageAndCracks(int prevHp);
    void UpdateCameraViewTransform();
    bool IsEquippedMiningToolActive() const;

public:
    int max_hp = 200;
    int cannon_damage = 7;
    data_gg data;
    inventori inv;

    gg(float x = 0, float y = 2, float z = 0);

    void ApplyRulesDefaults();
    void CycleViewMode();
    CameraViewMode GetViewMode() const { return view_mode; }
    float GetPlayerScaleMult() const { return std::max(0.25f, 1.0f + player_equipment.bonus_player_scale_mult); }
    float GetCurrentRadius() const { return 1.5f * GetPlayerScaleMult(); }

    void reset_physics();
    void move();
    void mine();
    void shoot();
    void apply_mob_events(const MobUpdateResult& mobRes);
    void scan();
    void draw_scanner_hud() const;
    void draw_damage_hud() const;
    void DrawSpaceDust() const;
    bool up_lut();
    void open_bacpac();
    bool crawter(unsigned id, unsigned count = 1);
    void interact_conveyor();
    void draw(const Model& laser_m, const Model& boom_m) const;
};

struct ImpactDebrisParticle
{
    Vector3 pos = { 0.0f, 0.0f, 0.0f };
    Vector3 vel = { 0.0f, 0.0f, 0.0f };
    float rot = 0.0f;
    float rot_speed = 0.0f;
    float size = 0.12f;
    Rectangle uv_rect = { 0.0f, 0.0f, 1.0f, 1.0f }; // Нормализованный вырез 4x4 или 8x8 px из текстуры
    Texture2D texture = { 0 };
    Color tint = WHITE;
    float life = 0.0f;
    float max_life = 0.8f;
};

void PlayDropPickupSound();
void PlayDropThrowSound();
void SpawnCraftSparks(Vector2 center, int totalIngredientsCount);
void UpdateAndDrawCraftSparks();
void SpawnImpactDebris(Vector3 hitPoint, Vector3 hitNormal, Texture2D tex, Color tint, float impactSpeed);
void UpdateAndDrawImpactDebris(const Camera3D& camera);
bool AddItemPreferHotbar(unsigned itemId, unsigned count);
void UnloadPlayerVisuals();
void UnloadInventorySoundsCache();
