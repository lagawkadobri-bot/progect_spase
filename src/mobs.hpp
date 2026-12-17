#pragma once

#include "core_types.hpp"
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

// Forward declaration из player.hpp для работы со снарядами игрока без циклических include
struct laser_shot;

// Внешняя функция отрисовки кириллицы (определена в ядре/UI проекта)
extern void DrawTextRu(const char* text, int posX, int posY, int fontSize, Color color);

enum class MobEnvironment : uint8_t
{
    SPACE = 0,
    PLANET = 1
};

enum class MobHitboxType : uint8_t
{
    SPHERE = 0,
    BOX = 1
};

enum class MobAIState : uint8_t
{
    IDLE = 0,
    PATROL = 1,
    CHASE = 2,
    ATTACK = 3,
    FLEE = 4,
    RETREAT_HIT_AND_RUN = 5,
    RETURN_TO_SPAWN = 6,
    RAID_GATHERING = 7, // Сбор стаи перед атакой на укреплённую базу/турель
    RAID_ADVANCE = 8,   // Тактическое сближение строем (танки впереди, скорость по самому медленному)
    RAID_ASSAULT = 9    // Общий штурм по сигналу танка
};

enum class MobTargetKind : uint8_t
{
    NONE = 0,
    PLAYER = 1,
    MOB = 2,
    TURRET = 3,
    WALL_OR_BLOCK = 4
};

struct MobIntRange
{
    int min_val = 0;
    int max_val = 0;

    int Roll() const;
};

struct MobFloatRange
{
    float min_val = 0.0f;
    float max_val = 0.0f;

    float Roll() const;
};

struct MobSpreadRange
{
    float neg_deg = 0.0f; // A -> [-A, +B]
    float pos_deg = 0.0f; // B -> [-A, +B]

    float RollDeg() const;
};

// Настройки естественного спавна моба по биомам и группам
struct MobSpawnConfig
{
    std::vector<int> biome_ids;              // До 5 ID биомов; если пусто (none) — спавнится везде
    float spawn_frequency = 1.0f;            // Вес/шанс спавна (0 = только призыв или ручной спавн)
    MobIntRange spawn_group_size = { 1, 1 }; // Размер группы от 1 до 5
};

// Конфигурация слота атаки (включая механику призыва мобов)
struct MobAttackConfig
{
    bool enabled = false;
    MobIntRange projectile_count = { 1, 1 };
    float projectile_radius = 0.3f;
    MobFloatRange projectile_speed = { 50.0f, 50.0f };
    MobIntRange damage = { 10, 10 }; // < 0 означает лечение цели
    MobSpreadRange spread_x = { 0.0f, 0.0f }; // Локальный разброс по рысканью (deg)
    MobSpreadRange spread_y = { 0.0f, 0.0f }; // Локальный разброс по тангажу (deg)
    MobFloatRange max_range = { 30.0f, 30.0f };
    std::string shoot_sound_path = "none";

    float trigger_min_dist = 0.0f;
    float trigger_max_dist = 30.0f;
    int cooldown_ticks = 10; // В десятых долях секунды (1 = 0.1 сек)

    // Параметры призыва мобов внутри атаки
    int summon_mob_id = 0;  // 0 или none = не призывает; > 0 = ID моба из mobs.txt
    int summon_trigger = 0; // 0 = откл, 1 = при выстреле, 2 = при исчезновении/попадании снаряда

    float GetCooldownSeconds() const { return cooldown_ticks * 0.1f; }
};

using MobAttackSlot = MobAttackConfig;

struct MobOnHitAction
{
    int action_id = 0; // 0 = ничего, 1..3 = комбо-атака, 4 = отступить на дистанцию
    MobFloatRange retreat_dist = { 20.0f, 30.0f };
};

struct MobType
{
    int id = 0; // Строго > 0 (0 зарезервирован за Игроком)
    std::string name = "Unknown Mob";
    MobEnvironment env = MobEnvironment::SPACE;

    std::string model_path = "none";
    std::string hurt_sound_path = "none";

    MobSpawnConfig spawn_config;

    std::vector<int> friendly_ids;   // До 10 ID (0 = игрок)
    std::vector<int> aggressive_ids; // До 10 ID (0 = игрок)
    std::vector<int> fear_ids;       // До 10 ID (0 = игрок)

    MobHitboxType hitbox_type = MobHitboxType::SPHERE;
    float hitbox_radius = 1.5f;
    Vector3 hitbox_size = { 2.0f, 2.0f, 2.0f }; // Локальный +X всегда вперёд по взгляду

    int max_hp = 100; // 0 = бессмертный
    int defense = 0;

    float max_wander_radius = 0.0f; // 0 = без привязки к точке спавна
    float base_speed = 5.0f;
    float run_speed = 10.0f;

    float sense_friendly = 20.0f;
    float sense_aggro = 30.0f;
    float sense_fear = 0.0f;
    float chase_memory_time = 5.0f;

    std::array<MobAttackConfig, 3> attacks;
    MobOnHitAction on_hit_action;
};

struct PendingMobSummon
{
    int summon_mob_id = 0;
    Vector3 spawn_pos = { 0.0f, 0.0f, 0.0f };
    uint64_t summoner_uid = 0;
};

struct PendingRaidRequest
{
    size_t mob_index = 0;
    float required_power = 0.0f;
};

struct MobAIScratch
{
    std::vector<std::string> sounds_to_play;
    std::vector<struct MobProjectile> spawned_projectiles;
    std::vector<PendingMobSummon> pending_summons;
    std::vector<PendingRaidRequest> raid_requests;

    void Clear()
    {
        sounds_to_play.clear();
        spawned_projectiles.clear();
        pending_summons.clear();
        raid_requests.clear();
    }
};

struct MobProjectile
{
    uint64_t id = 0;
    uint64_t owner_mob_uid = 0;
    int owner_type_id = 0;
    int attack_slot = 0;

    Vector3 pos = { 0.0f, 0.0f, 0.0f };
    Vector3 dir = { 1.0f, 0.0f, 0.0f }; // Нормализованный вектор полёта
    float speed = 50.0f;
    float radius = 0.3f;
    int damage = 10; // < 0 = лечение
    float max_distance = 50.0f;
    float traveled_distance = 0.0f;

    int summon_mob_id = 0;
    int summon_trigger = 0;
};

struct MobFloatingText
{
    Vector3 pos = { 0.0f, 0.0f, 0.0f };
    std::string text;
    Color color = WHITE;
    float timer = 0.0f;
    float max_time = 0.9f;
};

struct MobInstance
{
    uint64_t uid = 0;
    int type_id = 0;
    uint64_t summoner_uid = 0; // UID моба-призывателя (0, если заспавнен миром)

    GridPos home_chunk = { 0, 0, 0 }; // Чанк 4x4x4 км, к которому привязан моб

    Vector3 pos = { 0.0f, 0.0f, 0.0f };
    Vector3 vel = { 0.0f, 0.0f, 0.0f };
    Vector3 forward = { 1.0f, 0.0f, 0.0f }; // Локальная ось +X (взгляд моба)
    Vector3 up = { 0.0f, 1.0f, 0.0f };      // Локальная ось +Y (нормаль планеты или верх в космосе)
    Quaternion orientation = { 0.0f, 0.0f, 0.0f, 1.0f };

    int hp = 100;
    float hit_flash_timer = 0.0f;

    MobAIState state = MobAIState::IDLE;

    // Привязка к зоне спавна и лёгкое патрулирование на лету
    Vector3 spawn_pos = { 0.0f, 0.0f, 0.0f };
    int planet_id = -1;
    Vector3 current_patrol_target = { 0.0f, 0.0f, 0.0f };
    bool has_patrol_target = false;
    float dwell_timer = 0.0f;
    float sector_travel_timer = 0.0f;
    float sector_max_travel_time = 2.0f;

    // Память и цели ИИ
    bool has_target = false;
    bool target_is_player = false;
    MobTargetKind target_kind = MobTargetKind::NONE;
    uint64_t target_mob_uid = 0;
    uint64_t target_turret_uid = 0;
    uint32_t target_grid_id = 0;
    GridPos target_grid_pos = { 0, 0, 0 };
    bool bypass_walls = false; // true = моб решил оббежать стены, false = проламывает стены напрямую
    Vector3 last_known_target_pos = { 0.0f, 0.0f, 0.0f };
    float memory_timer = 0.0f;
    float sense_timer = 0.0f;

    // Параметры группового рейда (стаи)
    uint64_t raid_id = 0;        // 0 = не в рейде, > 0 = UID лидера/группы рейда
    bool is_raid_leader = false;
    bool is_raid_tank = false;   // Самый медленный моб в группе (идёт в авангарде)
    Vector3 raid_rally_pos = { 0.0f, 0.0f, 0.0f };
    float raid_gather_timer = 0.0f;

    // Отступление после попадания (on_hit_action == 4)
    float hit_and_run_target_dist = 0.0f;

    // Индивидуальный случайный угол захода на цель (в пределах +-45 градусов)
    float flank_yaw_deg = 0.0f;
    float flank_pitch_deg = 0.0f;
    float flank_recalc_timer = 0.0f;

    // Кулдауны 3-х слотов атак
    std::array<float, 3> attack_cooldowns = { 0.0f, 0.0f, 0.0f };
};

// События взаимодействия с внешним миром (без циклических зависимостей)
struct MobDamagePlayerEvent
{
    uint64_t attacker_uid = 0;
    int attacker_type_id = 0;
    int damage = 0; // Положительный = урон, отрицательный = лечение
    Vector3 hit_pos = { 0.0f, 0.0f, 0.0f };
};

struct MobDamageBuildingEvent
{
    uint64_t attacker_uid = 0;
    uint32_t grid_id = 0;
    GridPos grid_pos = { 0, 0, 0 };
    int damage = 0;
    Vector3 hit_pos = { 0.0f, 0.0f, 0.0f };
};

struct MobDeathEvent
{
    uint64_t mob_uid = 0;
    int type_id = 0;
    Vector3 pos = { 0.0f, 0.0f, 0.0f };
    GridPos chunk = { 0, 0, 0 };
};

struct MobUpdateResult
{
    std::vector<MobDamagePlayerEvent> player_damage_events;
    std::vector<MobDamageBuildingEvent> building_damage_events;
    std::vector<MobDeathEvent> death_events;
    bool any_mob_killed_by_player = false;
};

struct MobUpdateContext
{
    float dt = 0.016f;
    Vector3 player_pos = { 0.0f, 0.0f, 0.0f };
    float player_radius = 1.0f;
    int player_hp = 100;
    int player_max_hp = 100;
    int current_biome_id = -1;          // ID текущего биома игрока для фильтрации спавна
    float mob_simulation_dist = 1200.0f; // Дистанция просчёта ИИ и физики мобов
    float enemy_render_dist = 800.0f;    // Дистанция отображения врагов/мобов в 3D
    float max_render_dist = 4000.0f;     // Общая дальность рендера мира (резерв)
    float despawn_radius = 4000.0f;      // Дистанция деспавна (если use_chunk_streaming == false)
    float auto_spawn_min_dist = 90.0f;
    float auto_spawn_max_dist = 450.0f;
    int max_active_mobs = 48;
    int max_summoned_per_mob = 6; // Лимит активных миньонов на одного призывателя
    bool enable_auto_spawn = true;
    bool use_chunk_streaming = false; // true = спавном и выгрузкой управляет менеджер чанков
};

class MobManager
{
private:
    std::unordered_map<int, MobType> mob_types;
    std::vector<int> type_id_list;

    std::vector<MobInstance> active_mobs;
    std::vector<MobProjectile> projectiles;
    std::vector<MobFloatingText> floating_texts;

    // Кэш ассетов (модели и звуки загружаются один раз по пути)
    std::unordered_map<std::string, Model> model_cache;
    std::unordered_map<std::string, Sound> sound_cache;

    // Статические модели примитивов с цветами материалов для пакетного GPU-инстансинга снарядов и заглушек
    mutable Model fallback_sphere_red_model = { 0 };    // Вражеские снаряды и обычные сферические мобы (RED)
    mutable Model fallback_sphere_lime_model = { 0 };   // Лечащие снаряды (LIME)
    mutable Model fallback_sphere_purple_model = { 0 }; // Бессмертные сферические заглушки (PURPLE)
    mutable Model fallback_cube_orange_model = { 0 };   // Планетные кубические заглушки (ORANGE)
    mutable Model fallback_cube_maroon_model = { 0 };   // Космические кубические заглушки (MAROON)

    // Пространственная хеш-сетка (ячейка 40м) и индекс поиска мобов по UID за O(1)
    std::unordered_map<GridPos, std::vector<size_t>, GridPosHash> spatial_grid;
    std::unordered_map<uint64_t, size_t> uid_to_index;
    std::vector<size_t> sim_mob_indices;
    std::vector<MobAIScratch> ai_scratch_pool;

    uint64_t next_mob_uid = 1;
    uint64_t next_proj_uid = 1;
    float auto_spawn_timer = 0.0f;

    // Внутренние методы загрузки ресурсов
    Model* GetOrLoadModel(const std::string& path);
    void PlayCachedSound(const std::string& path);

    // Генерация случайной точки патрулирования на лету в радиусе max_wander_radius
    Vector3 GenerateRandomPatrolPoint(const MobInstance& mob, const MobType& type) const;

    // Проверка попадания в хитбокс моба (SPHERE / OBB с +X вперёд)
    bool CheckSphereHitbox(const MobInstance& mob, const MobType& type, Vector3 point, float sphereRadius) const;
    bool CheckSegmentHitbox(const MobInstance& mob, const MobType& type, Vector3 segStart, Vector3 segEnd, float segRadius) const;

    // Ориентация, умное руление (облёт мобов, метеоритов и базы) и коллизии
    void UpdateOrientation(MobInstance& mob, Vector3 desiredForward, Vector3 desiredUp, float dt);
    void SnapMobToSurfaceOrSpace(MobInstance& mob, const MobType& type);
    float GetMobBoundingRadius(const MobType& type) const;
    Vector3 ComputeSmartSteering(MobInstance& mob, const MobType& type, Vector3 desiredDir, float distToGoal, bool applyFlankJitter, float dt);
    void ResolveWorldObstaclesCollision(MobInstance& mob, const MobType& type);

    // Вспомогательный спавн призванного миньона с проверкой лимитов
    int CountActiveMinionsOf(uint64_t summonerUid) const;
    void TrySummonFromAttack(int summonMobId, Vector3 spawnPos, uint64_t summonerUid, int maxActiveMobs, int maxPerSummoner);

    // Оценка боевой мощи, выбор целей базы (турели/стены) и управление стайными рейдами
    float EstimateMobDPS(const MobType& type) const;
    bool EvaluateBestBaseTarget(MobInstance& mob, const MobType& type, float& outRequiredPower);
    void FormOrJoinRaid(MobInstance& leader, const MobType& leaderType, float requiredPower);
    void TriggerRaidAssault(uint64_t raidId, Vector3 alertPos);
    void UpdateRaidsCoordination(float dt);

    // ИИ, сенсоры и стрельба
    void UpdateMobAI(size_t mobIndex, MobInstance& mob, const MobType& type, const MobUpdateContext& ctx, MobUpdateResult& outResult, MobAIScratch* scratch = nullptr);
    void ExecuteAttack(MobInstance& mob, const MobType& type, int slotIdx, Vector3 aimTargetPos, const MobUpdateContext& ctx, MobAIScratch* scratch = nullptr);
    void UpdateProjectiles(const MobUpdateContext& ctx, MobUpdateResult& outResult);
    void UpdateAutoSpawn(const MobUpdateContext& ctx);

public:
    MobManager() = default;
    ~MobManager();

    void Init();
    void Unload();
    bool LoadConfig(const std::string& filepath = "mobs.txt");

    size_t GetLoadedMobTypesCount() const { return mob_types.size(); }
    const MobType* GetMobType(int typeId) const;
    const std::vector<MobInstance>& GetActiveMobs() const { return active_mobs; }
    std::vector<MobInstance>& GetActiveMobsMutable() { return active_mobs; }

    // Ручной и системный спавн моба (summonerUid = 0 для обычного спавна, forceUid > 0 при загрузке из сохранения)
    uint64_t SpawnMob(int typeId, Vector3 worldPos, uint64_t summonerUid = 0, uint64_t forceUid = 0);
    void ClearAllMobs();
    void RebuildUidIndex();

    // API синхронизации с чанками (4x4x4 км)
    std::vector<MobInstance> ExtractMobsInChunk(GridPos chunkCoord);
    void RestoreMobs(const std::vector<MobInstance>& savedMobs);
    size_t CountMobsInChunk(GridPos chunkCoord) const;
// Нанесение урона мобу (учитывает бессмертие max_hp == 0, броню defense и лечение < 0)
bool DamageMob(uint64_t mobUid, int incomingDamage, Vector3 hitPos, MobUpdateResult* outResult = nullptr, bool isPlayerAttack = false);
// Проверка попадания лучей/снарядов игрока (vector<laser_shot> из player.hpp) по мобам
void ProcessPlayerLaserShots(std::vector<laser_shot>& playerShots, int shotDamage, MobUpdateResult& outResult);

// Выпуск снарядов по шаблону атаки моба из mobs.txt для системы Рук/Модулей игрока (owner_type_id = 0, owner_mob_uid = 0)
void SpawnPlayerConfiguredAttack(int mobTypeId, int attackSlot, Vector3 origin, Vector3 direction, float damageMult);
void FireExternalMobAttack(int mobTypeId, int attackSlot1to3, Vector3 originPos, Vector3 aimDir, Vector3 upVec, float damageMult, uint64_t ownerUid = 0);

// Быстрая проверка наличия живого моба заданного типа (или агрессивного к игроку при targetMobTypeId == 0) в радиусе через spatial_grid
bool HasMobInRadius(Vector3 center, float radius, int targetMobTypeId) const;

// Основной шаг симуляции
MobUpdateResult Update(const MobUpdateContext& ctx);

    // 3D отрисовка моделей/хитбоксов/снарядов с учётом настройки дистанции отображения врагов
    void Draw3D(const Camera3D& cam, float enemyRenderDist = 800.0f) const;
    void DrawHUD(const Camera3D& cam, float maxHudDist = 250.0f) const;

};
extern MobManager mob_manager;