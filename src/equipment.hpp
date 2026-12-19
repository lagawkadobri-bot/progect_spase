#pragma once
#include "core_types.hpp"
#include "settings.hpp"
#include "mobs.hpp"

enum class CameraViewMode : int
{
    FIRST_PERSON = 0,
    THIRD_PERSON_BACK = 1,
    TOP_DOWN = 2,
    FREE_ORBIT_3RD = 3
};

struct AnimatedGlbModel
{
    Model model = { 0 };
    ModelAnimation* anims = nullptr;
    int anim_count = 0;
    float anim_frame = 0.0f;
    bool loaded = false;
};

struct GameRulesConfig
{
    // Стартовые параметры игрока
    int start_hp = 200;
    int start_energy = 100;
    int max_energy = 100;
    int max_heat = 15;
    float heat_cool_interval = 1.0f;
    float damage_mult = 1.0f;
    float craft_speed_mult = 1.0f;
    float base_speed = 7.0f;
    float sprint_speed = 14.0f;
    int energy_regen_tick = 2;
    int energy_cost_move = 1;
    int energy_cost_sprint = 3;
    int energy_cost_scan = 3;
    int start_core_slots = 1;
    int start_hand_slots = 2;

    // Разрешения интерфейсов (1 = разрешено, 0 = запрещено)
    bool allow_map = true;
    bool allow_tech_tree = true;
    bool allow_inventory = true;
    bool allow_modules_ui = true;

    // Режимы камеры
    CameraViewMode default_view_mode = CameraViewMode::FIRST_PERSON;
    bool allowed_view_modes[4] = { true, true, true, true };

    // Константы настроек (-1 = не залочено, >= 0 = принудительное значение)
    int lock_chunk_render_radius = -1;
    int lock_map_render_radius = -1;
    float lock_lod_3d_dist = -1.0f;
    float lock_lod_2d_dist = -1.0f;
    float lock_mob_sim_dist = -1.0f;
    float lock_enemy_render_dist = -1.0f;
    float lock_logistics_dist = -1.0f;
    int lock_target_fps = -1;
    int lock_fullscreen = -1;
    float lock_master_volume = -1.0f;
    float lock_music_volume = -1.0f;

    // Пути к 3D-моделям персонажа (.glb)
    std::string model_idle = "none";
    std::string model_hurt = "none";
    std::string model_move_fwd = "none";
    std::string model_move_back = "none";
    std::string model_move_left = "none";
    std::string model_move_right = "none";
    std::string model_move_fl = "none";
    std::string model_move_fr = "none";
    std::string model_move_bl = "none";
    std::string model_move_br = "none";
    std::string model_move_sprint = "none";

    // Звуки персонажа (до 3 на категорию)
    std::vector<std::string> hurt_sounds;
    std::vector<std::string> hit_soft_sounds;
    std::vector<std::string> hit_hard_sounds;
};

struct HandOverheatEffect
{
    int delta_hp = 0;
    int delta_energy = 0;
    int delta_heat = 0;
};

struct HandAbilityDef
{
    unsigned item_id = 0;
    int mob_id = -1;
    int mob_attack_slot = 1; // 1..3
    bool is_mining_tool = false;
    int cooldown_ticks = 5;
    int heat_gain = 1;
    int heat_interval_ticks = 1;
    int heat_penalty_ticks = 0;
    int energy_cost = 2;
    int energy_interval_ticks = 1;
    HandOverheatEffect overheat_effect;
    unsigned ammo_item_id = 0;
    float ammo_consume_sec = 0.0f; // 0 = 1 за выстрел, >0 = 1 каждые N сек
    int durability_shots = 0;      // 0 = вечная
    int durability_loss = 1;
    std::string model_idle = "none";
    std::string model_fire = "none";
    std::string model_face_fx = "none";
    std::vector<std::string> sounds;
};

struct ModuleTriggerDef
{
    int case_id = 0;   // 0..7
    char op = '>';     // '<' или '>'
    float val1 = 0.0f;
    float val2 = 0.0f;
};

struct ModuleActionDef
{
    int action_id = 1; // 1..9
    float param1 = 0.0f;
    float param2 = 0.0f;
    float duration_sec = 0.0f; // 0 = мгновенно / постоянно
};

struct PassiveModuleDef
{
    unsigned item_id = 0;
    float cooldown_sec = 0.0f;
    unsigned ammo_item_id = 0;
    float ammo_consume_sec = 0.0f;
    int durability_uses = 0;
    int durability_loss = 1;
    int bonus_core_slots = 0;
    int bonus_hand_slots = 0;
    float player_scale_mult = 0.0f;
    int max_equipped = 0; // 0 = без ограничения
    ModuleTriggerDef trigger;
    ModuleActionDef action;
};

struct UiThemeConfig
{
    std::string menu_title_text = "TEST SPACE";
    std::string menu_title_image = "none";
    std::string menu_bg_image = "none";
    std::string button_tex_normal = "none";
    std::string button_tex_hover = "none";
    std::string button_tex_disabled = "none";

    Color btn_text_normal = WHITE;
    Color btn_text_hover = GOLD;
    Color btn_text_disabled = GRAY;

    std::string inv_bg_tex = "none";
    std::string hotbar_bg_tex = "none";
    std::string equip_panel_bg = "none";
    std::string equip_tab_btn_tex = "none";
    std::string equip_core_ring_tex = "none";
    std::string equip_module_slot_tex = "none";
    std::string equip_hand_slot_tex = "none";
    std::string equip_bind_slot_tex = "none";
    std::string equip_ammo_panel_bg = "none";
    std::string equip_ammo_slot_tex = "none";

    Texture2D tex_menu_title = { 0 };
    Texture2D tex_menu_bg = { 0 };
    Texture2D tex_btn_normal = { 0 };
    Texture2D tex_btn_hover = { 0 };
    Texture2D tex_btn_disabled = { 0 };

    Texture2D tex_inv_bg = { 0 };
    Texture2D tex_hotbar_bg = { 0 };
    Texture2D tex_equip_panel_bg = { 0 };
    Texture2D tex_equip_tab_btn = { 0 };
    Texture2D tex_equip_core_ring = { 0 };
    Texture2D tex_equip_module_slot = { 0 };
    Texture2D tex_equip_hand_slot = { 0 };
    Texture2D tex_equip_bind_slot = { 0 };
    Texture2D tex_equip_ammo_panel_bg = { 0 };
    Texture2D tex_equip_ammo_slot = { 0 };
};

struct EquippedHandSlot
{
    slot item = { 0, 0 };
    KeyBindSlot bind = { -1, false };
    int cooldown_timer = 0;
    int heat_tick_accum = 0;
    int energy_tick_accum = 0;
    float ammo_sec_accum = 0.0f;
    int shots_accum = 0;
    float fire_anim_timer = 0.0f;
    float face_fx_timer = 0.0f;
    float model_anim_time = 0.0f;
};

struct EquippedCoreSlot
{
    slot item = { 0, 0 };
    float cooldown_timer = 0.0f;
    float ammo_sec_accum = 0.0f;
    int uses_accum = 0;
    bool constant_applied = false;
};

struct ActiveTimedBuff
{
    int action_id = 0;
    float value = 0.0f;
    float remaining_sec = 0.0f;
};

struct AmmoReserveSlot
{
    unsigned required_item_id = 0;
    slot stored = { 0, 0 };
};

enum class EquipTriggerEvent : int
{
    ON_CORE_CHANGED = 0,
    ON_HP_CHANGED = 1,
    ON_ENERGY_CHANGED = 2,
    ON_HEAT_CHANGED = 3,
    ON_DAMAGE_TAKEN = 4,
    ON_ENEMY_NEARBY_TICK = 5,
    ON_KILL_MOB = 6,
    ON_DESTROY_OBJECT = 7,
    ON_CRAFT_QUEUE_TICK = 8
};

struct EquipmentActionOutput
{
    bool fired_mob_attack = false;
    int mob_id = -1;
    int attack_slot = 1;
    Vector3 origin = { 0.0f, 0.0f, 0.0f };
    Vector3 direction = { 0.0f, 0.0f, 1.0f };
};

class PlayerEquipmentSystem
{
public:
    int base_core_slot_count = 1;
    int base_hand_slot_count = 2;
    int core_slot_count = 1;
    int hand_slot_count = 2;

    std::vector<EquippedCoreSlot> core_slots;
    std::vector<EquippedHandSlot> hand_slots;
    std::vector<AmmoReserveSlot> ammo_slots;
    std::vector<ActiveTimedBuff> active_buffs;

    // Временные/постоянные модификаторы от пассивных модулей
    int bonus_max_hp = 0;
    int bonus_max_energy = 0;
    float bonus_speed_mult = 0.0f;
    float bonus_damage_mult = 0.0f;
    float bonus_craft_speed_mult = 0.0f;
    float bonus_player_scale_mult = 0.0f;

    // Состояние выдвижной UI-панели «Руки и Модули»
    bool panel_open = false;
    float panel_anim_t = 0.0f; // 0.0 = закрыто, 1.0 = открыто (длительность 0.25 сек)
    int rebinding_hand_idx = -1;
    bool rebind_just_started = false;

    void InitFromGameRules();
    void ResizeSlots(int newCoreCount, int newHandCount, std::vector<slot>* outOverflow = nullptr);
    void SyncAmmoSlotsWithEquipment(std::vector<slot>& overflowDrops);

    bool IsCoreItemValid(unsigned itemId) const;
    bool IsHandItemValid(unsigned itemId) const;
    int CountEquippedModuleId(unsigned itemId) const;
    bool CanEquipModuleItem(unsigned itemId, unsigned replacingItemId = 0) const;
    int FindHandDefIndices(unsigned itemId, std::vector<size_t>& outIndices) const;
    int FindModuleDefIndices(unsigned itemId, std::vector<size_t>& outIndices) const;

    bool ConsumeAmmo(unsigned ammoItemId, unsigned count);
    void RecalculateConstantModules(std::vector<slot>* outOverflow = nullptr);
    void UpdateTimedBuffs(float dt);

    // Event-driven запуск триггеров пассивных модулей
    void NotifyEvent(EquipTriggerEvent ev,
                     int& hp, int maxHp,
                     int& energy, int maxEnergy,
                     int& heat, int maxHeat,
                     int damageTaken,
                     const Vector3& playerPos,
                     const Vector3& lookDir,
                     const std::vector<MobInstance>& activeMobs,
                     bool hasCraftQueue,
                     unsigned activeCraftItemId,
                     std::vector<EquipmentActionOutput>& outActions);

    // Тик и отрисовка UI панели экипировки (внутри открытого инвентаря)
    void UpdatePanelAnimation(float dt);
    void DrawEquipmentPanel(float tabTopY, slot& draggedItem, bool& isDragging, int& dragSourceIdx, std::array<slot, 40>& backpack, Vector3 dropPos);
};

extern GameRulesConfig gamerules;
extern UiThemeConfig ui_theme;
extern std::vector<HandAbilityDef> hand_defs;
extern std::vector<PassiveModuleDef> module_defs;
extern PlayerEquipmentSystem player_equipment;

void LoadGameRulesConfig();
void LoadHandsConfig();
void LoadModulesConfig();
void LoadUiThemeConfig();
void ReloadEquipmentConfigs();
void UnloadEquipmentResources();

void ApplyGameRulesLocksToSettings();
bool IsSettingLockedByRules(const char* settingKey);

AnimatedGlbModel* GetOrLoadAnimatedGlb(const std::string& rawPath);
void UpdateAndDrawAnimatedGlb(AnimatedGlbModel* mdl, float& animTimeAccum, float animSpeed, Matrix transform, Color tint);
void PlayEquipmentConfigSound(const std::string& rawPath);
void DrawPlayerEquipment3D(Vector3 playerPos, Vector3 viewDir, Vector3 camUp, Vector3 velocity, Vector3 camPos,
                           CameraViewMode viewMode, bool isHurt, float scaleMult, float& playerAnimTimeAccum);
