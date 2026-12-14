#pragma once

#include "buildings.hpp"
#include "mobs.hpp"
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

extern void DrawTextRu(const char* text, int posX, int posY, int fontSize, Color color);

enum class TurretTargetMode : uint8_t
{
    HOSTILE_ONLY = 0,     // Только враждебные к игроку (aggressive_ids содержит 0 и max_hp > 0)
    ALL_EXCEPT_PLAYER = 1 // Все живые мобы (max_hp > 0), кроме самого игрока
};

struct TurretIntRange
{
    int min_val = 0;
    int max_val = 0;
    int Roll() const;
};

struct TurretFloatRange
{
    float min_val = 0.0f;
    float max_val = 0.0f;
    float Roll() const;
};

struct TurretSpreadRange
{
    float neg_deg = 0.0f; // A -> [-A, +B]
    float pos_deg = 0.0f; // B -> [-A, +B]
    float RollDeg() const;
};

struct TurretAttackConfig
{
    TurretIntRange projectile_count = { 1, 1 };
    float projectile_radius = 0.3f;
    TurretFloatRange projectile_speed = { 80.0f, 80.0f };
    TurretIntRange damage = { 15, 15 };
    TurretSpreadRange spread_x = { 0.0f, 0.0f };
    TurretSpreadRange spread_y = { 0.0f, 0.0f };
    TurretFloatRange max_range = { 120.0f, 120.0f };
    int cooldown_ticks = 10; // 1 = 0.1 сек
    std::string shoot_sound_path = "none";

    float GetCooldownSeconds() const { return cooldown_ticks * 0.1f; }
};

struct TurretType
{
    int type_id = 0;      // Внутренний ID типа турели (> 0)
    int item_id = 0;      // ID предмета в инвентаре для постройки
    std::string name = "Турель";

    int max_hp = 200;
    int defense = 5;

    int size_x = 1;
    int size_y = 1;
    int size_z = 1;

    std::string base_model_path = "none";
    std::string head_model_path = "none";

    bool uses_power = true;
    int power_consumption = 10; // Потребление в PowerGrid (если uses_power == true)
    bool requires_foundation = true; // true = требуется фундамент под турелью; false = можно ставить в пределах сетки BuildGrid

    int ammo_item_id = 0;       // 0 или none = без патронов (только энергия)
    int max_ammo_buffer = 0;

    TurretAttackConfig attack;

    BlockSize get_rotated_size(uint8_t rotation) const
    {
        if ((rotation & 1) != 0)
            return { size_z, size_y, size_x };
        return { size_x, size_y, size_z };
    }
};
struct TurretInstance
{
    uint64_t uid = 0;
    int type_id = 0;

    uint32_t grid_id = 0;
    GridPos anchor = { 0, 0, 0 };
    uint8_t rotation = 0; // 0..3

    int hp = 200;
    float hit_flash_timer = 0.0f;

    // Питание (актуально только если TurretType::uses_power == true)
    uint32_t net_id = 0;
    bool has_power = false;

    // Внутренний буфер патронов
    int ammo_count = 0;

    // Режим стрельбы (переключается через GUI по [E])
    TurretTargetMode target_mode = TurretTargetMode::HOSTILE_ONLY;

    // Текущие углы поворота башни/ствола в локальной системе основания (радианы)
    float yaw_rad = 0.0f;
    float pitch_rad = 0.0f;
    float cooldown_timer = 0.0f;

    // Трехуровневый радар: активная цель
    bool has_active_target = false;
    uint64_t target_mob_uid = 0;
};

struct TurretProjectile
{
    uint64_t id = 0;
    uint64_t owner_turret_uid = 0;
    Vector3 pos = { 0.0f, 0.0f, 0.0f };
    Vector3 dir = { 1.0f, 0.0f, 0.0f };
    float speed = 80.0f;
    float radius = 0.3f;
    int damage = 15;
    float max_distance = 120.0f;
    float traveled_distance = 0.0f;
};

// Элемент чертежа турели для Ctrl+C / Ctrl+V
struct TurretBlueprintItem
{
    GridPos rel_pos = { 0, 0, 0 }; // Координата в сетке (после нормализации в bloks.cpp — смещение от minCell)
    BlockSize bounds_size = { 1, 1, 1 }; // Габарит всего выделения чертежа для точного поворота around +Y
    int type_id = 0;
    uint8_t rotation = 0;
    TurretTargetMode target_mode = TurretTargetMode::HOSTILE_ONLY;
    int ammo_item_id = 0;
};

// Кэшированный охранный шар платформы BuildGrid
struct GridUmbrellaCache
{
    Vector3 grid_center = { 0.0f, 0.0f, 0.0f };
    float r_umbrella = 0.0f;
    bool dirty = true;
    int scan_tick_counter = 0;
};

class TurretManager
{
private:
    std::unordered_map<int, TurretType> turret_types;
    std::unordered_map<int, int> item_to_type_id;

    std::vector<TurretInstance> turrets;
    std::vector<TurretProjectile> projectiles;
    std::unordered_map<uint32_t, GridUmbrellaCache> grid_umbrellas;

    std::unordered_map<std::string, Model> model_cache;
    std::unordered_map<std::string, Sound> sound_cache;

    uint64_t next_turret_uid = 1;
    uint64_t next_proj_uid = 1;
    float scan_tick_accum = 0.0f; // Шаг тика радара (0.1 сек)

    GridTarget opened_turret_target = { 0, { 0, 0, 0 } };
    bool has_opened_turret = false;

    Model* GetOrLoadModel(const std::string& path);
    void PlayCachedSound(const std::string& path);

    void MarkGridUmbrellaDirty(uint32_t gridId);
    void RebuildGridUmbrella(uint32_t gridId, GridUmbrellaCache& cache);

    Vector3 GetTurretWorldCenter(const BuildGrid& g, const TurretInstance& t, const TurretType& type) const;
    Vector3 GetTurretPivotWorld(const BuildGrid& g, const TurretInstance& t, const TurretType& type) const;
    Quaternion GetTurretBaseRotation(const BuildGrid& g, uint8_t rotation) const;
    Vector3 GetTurretBarrelForward(const BuildGrid& g, const TurretInstance& t) const;

    bool IsMobValidTarget(const MobInstance& mob, const MobType& mType, TurretTargetMode mode) const;
    uint64_t FindBestMobForTurret(const TurretInstance& t, const TurretType& type, Vector3 pivotWorld, float maxRange) const;

    void FireTurret(TurretInstance& t, const TurretType& type, const BuildGrid& g, Vector3 pivotWorld, Vector3 aimPos);
    void UpdateProjectiles(float dt, MobUpdateResult& outMobResult);

public:
    TurretManager() = default;
    ~TurretManager();

    void Init();
    void Unload();
    bool LoadConfig(const std::string& filepath = "turrets.txt");

    size_t GetLoadedTurretTypesCount() const { return turret_types.size(); }
    const TurretType* GetTurretType(int typeId) const;
    const TurretType* GetTurretTypeByItem(int itemId) const;
    unsigned GetItemIdForTurretType(int typeId) const;
    bool CanPlaceTurretItem(unsigned itemId) const;

    // Строительство, демонтаж и проверка занятости ячеек BuildGrid
    bool IsCellOccupiedByTurret(uint32_t gridId, GridPos cell) const;
    bool IsBoxFreeOfTurrets(uint32_t gridId, GridPos anchor, BlockSize sz) const;
    bool PlaceTurret(slot& hand, Vector3 aimWorldPos, uint8_t rotation);
    bool RaycastTurret(const Camera3D& cam, float maxDist, GridTarget& outTarget, float& outDist) const;
    void DismantleTurret(GridTarget target, class inventori& inv, Vector3 dropPos);
    void RemoveTurretsOnGrid(uint32_t gridId);

    // Интеграция с энергосетью ЛЭП (PowerGrid)
    void SyncPowerWithGrid(uint32_t gridId);

    // Интеграция с манипуляторами и конвейерами (приём патронов)
    bool CanInsertAmmoAt(uint32_t gridId, GridPos cell, unsigned itemId) const;
    bool InsertAmmoAt(uint32_t gridId, GridPos cell, unsigned itemId, unsigned count);

    // Получение урона турелью от снарядов мобов
    bool DamageTurretAtWorldPos(Vector3 hitPos, float hitRadius, int incomingDamage);
    bool DamageTurretByUid(uint64_t uid, int incomingDamage);

    // Основной шаг симуляции, 3D-рендер и интерфейс настройки
    void Update(float dt, MobUpdateResult& outMobResult);
    void Draw3D(const Camera3D& cam, float maxRenderDist = 1200.0f) const;
    void DrawTurretPreview(unsigned itemId, Vector3 aimWorldPos, uint8_t rotation) const;
    void DrawHUDTooltip(const Camera3D& cam) const;

    bool TryOpenTurretGUI(const Camera3D& cam, float maxDist = 15.0f);
    void CloseTurretGUI() { has_opened_turret = false; }
    bool IsTurretGUIOpen() const { return has_opened_turret; }
    void DrawTurretGUI(class inventori& inv, Vector3 dropPos);

    // Копирование и вставка турелей по чертежу (Ctrl+C / Ctrl+V)
    void CopyTurretsInAABB(uint32_t gridId, GridPos minCell, GridPos maxCell, std::vector<TurretBlueprintItem>& outItems) const;
    bool CanPasteTurretBlueprint(uint32_t gridId, GridPos baseAnchor, uint8_t rotation, const std::vector<TurretBlueprintItem>& items) const;
    void PasteTurretBlueprint(uint32_t gridId, GridPos baseAnchor, uint8_t rotation, const std::vector<TurretBlueprintItem>& items, inventori& inv);

    // Сериализация для saves.cpp
    const std::vector<TurretInstance>& GetAllTurrets() const { return turrets; }
    void ClearAllTurrets();
    void RestoreTurret(const TurretInstance& saved);
};

extern TurretManager turret_manager;
