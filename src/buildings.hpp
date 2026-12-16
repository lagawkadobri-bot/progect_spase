#pragma once
#include "core_types.hpp"

struct bloks_const_data
{
    uint32_t id_predmet = 0;
    uint8_t speed = 4;
    uint16_t big = 0;
    bool auto_output = false;
    int power_usage = 0;

    int max_hp = 100;
    int armor = 0;
    bool requires_foundation = true;

    std::vector<unsigned> allowed_recipes;
    Model* model = nullptr;
    std::string work_sound_path = "none";

    static uint16_t pack_size(int sx, int sy, int sz)
    {
        return (uint16_t)(((sx & 0x1F) << 10) | ((sy & 0x1F) << 5) | (sz & 0x1F));
    }

    static BlockSize unpack_size(uint16_t packed)
    {
        if (packed == 0) return { 1, 1, 1 };
        int sx = (packed >> 10) & 0x1F;
        int sy = (packed >> 5) & 0x1F;
        int sz = packed & 0x1F;
        return { sx > 0 ? sx : 1, sy > 0 ? sy : 1, sz > 0 ? sz : 1 };
    }

    BlockSize get_size() const { return unpack_size(big); }

    BlockSize get_rotated_size(uint8_t rotation) const
    {
        BlockSize sz = get_size();
        return ((rotation & 0x03) % 2 == 1) ? BlockSize{ sz.z, sz.y, sz.x } : sz;
    }

    BlockSize get_oriented_size(uint8_t dirRot, uint8_t tiltRoll) const
    {
        BlockSize sz = get_size();
        int r = dirRot & 0x03;
        int t = tiltRoll & 0x03;
        if (t % 2 == 1)
        {
            std::swap(sz.y, sz.z);
        }
        if (r % 2 == 1)
        {
            std::swap(sz.x, sz.z);
        }
        return sz;
    }
};

struct foundation_const_data
{
    uint32_t target_id = 0;
    uint16_t big = 0;
    int max_hp = 150;
    int armor = 0;
    Model* model = nullptr;

    BlockSize get_size() const { return bloks_const_data::unpack_size(big); }
};

struct foundation_node
{
    uint32_t type_id = 0;
    float pillar_height = 0.0f;
    int hp = 150;
    const foundation_const_data* get_info() const;
};

struct power_const_data
{
    uint32_t target_id = 0;
    int radius = 0;
    int supply_radius = 5;
    int link_radius = 10;
    int power_usage = 0;
    bool requires_foundation = false;
    Model* model = nullptr;
};

struct power_node
{
    uint32_t type_id = 0;
    uint32_t net_id = 0;
    bool has_power = false;
    const power_const_data* get_info() const;
};

struct PowerGrid
{
    int net_power = 0;
    float reserve = 0.0f;
    bool powered = false;
};

enum ConvFluidMode : uint8_t
{
    FLUID_ALL = 0,
    FLUID_EXCLUDE = 1,
    FLUID_ONLY = 2
};

enum ConvShapeModel : int
{
    CONV_MODEL_STRAIGHT = 0,
    CONV_MODEL_TURN_R = 1,
    CONV_MODEL_TURN_L = 2,
    CONV_MODEL_T_RIGHT = 3,
    CONV_MODEL_T_LEFT = 4,
    CONV_MODEL_T_SIDES = 5,
    CONV_MODEL_CROSS = 6,
    CONV_MODEL_VERTICAL = 7,
    CONV_MODEL_COUNT = 8
};

struct conv_const_data
{
    uint32_t target_id = 0;
    float speed_sec = 1.0f;
    uint8_t lanes = 1;
    uint8_t fluid_mode = FLUID_ALL;
    bool use_stack_counts = false;
    unsigned max_stack = 1;
    bool allow_inserter = true;
    bool direct_factory = false;
    float item_y_offset = 1.5f;
    int power_usage = 0;
    int max_hp = 60;
    int armor = 0;
    std::array<Model*, CONV_MODEL_COUNT> models = { nullptr };
};

struct conv_handle
{
    uint32_t pool_idx = 0;
    uint32_t type_id : 16;
    uint32_t dir : 4;
    uint32_t roll : 4;
    uint32_t connected : 1;
    uint32_t cached_shape : 4;
    uint32_t reserved : 3;

    conv_handle() : pool_idx(0), type_id(0), dir(0), roll(0), connected(0), cached_shape(0), reserved(0) {}

    GridPos get_next_offset() const
    {
        switch (dir & 0x07)
        {
            case 0: return {  1,  0,  0 };
            case 1: return { -1,  0,  0 };
            case 2: return {  0,  1,  0 };
            case 3: return {  0, -1,  0 };
            case 4: return {  0,  0,  1 };
            case 5: return {  0,  0, -1 };
            default: return { 1,  0,  0 };
        }
    }

    void get_basis(Vector3& outDir, Vector3& outRight, Vector3& outUp) const
    {
        GridPos off = get_next_offset();
        outDir = { (float)off.x, (float)off.y, (float)off.z };
        Vector3 refUp = (std::fabs(outDir.y) > 0.9f) ? Vector3{ 0.0f, 0.0f, 1.0f } : Vector3{ 0.0f, 1.0f, 0.0f };
        outRight = Vector3Normalize(Vector3CrossProduct(outDir, refUp));
        outUp = Vector3CrossProduct(outRight, outDir);

        int r = roll & 0x03;
        for (int i = 0; i < r; i++)
        {
            Vector3 oldRight = outRight;
            outRight = outUp;
            outUp = Vector3Scale(oldRight, -1.0f);
        }
    }
};

struct conv_payload
{
    uint32_t s1 = 0, s2 = 0, s3 = 0, s4 = 0;
    float timer_lane1 = 0.0f;
    float timer_lane2 = 0.0f;
    uint32_t net_id = 0;
    GridPos owner_pos = { 0, 0, 0 };
    uint16_t hp = 60;
    bool has_power = false;
};

struct inserter_const_data
{
    uint32_t target_id = 0;
    float speed_sec = 0.6f;
    int8_t max_hand_stack = 1;
    float arc_height = 3.5f;
    int power_usage = 0;
    int max_hp = 60;
    int armor = 0;
    Model model = { 0 };
    ModelAnimation* anims = nullptr;
    int anim_count = 0;
};

struct inserter_node
{
    uint32_t type_id : 16;
    uint32_t dir : 4;
    uint32_t roll : 4;
    uint32_t filter_on : 1;
    uint32_t moving : 1;
    uint32_t reserved : 6;

    uint32_t item_id = 0;
    int8_t count = 0;
    float timer = 0.0f;
    uint32_t net_id = 0;
    bool has_power = false;
    int hp = 60;

    GridPos get_forward_offset() const
    {
        switch (dir & 0x07)
        {
            case 0: return {  1,  0,  0 };
            case 1: return { -1,  0,  0 };
            case 2: return {  0,  1,  0 };
            case 3: return {  0, -1,  0 };
            case 4: return {  0,  0,  1 };
            case 5: return {  0,  0, -1 };
            default: return { 1,  0,  0 };
        }
    }

    void get_basis(Vector3& outFwd, Vector3& outRight, Vector3& outUp) const
    {
        GridPos off = get_forward_offset();
        outFwd = { (float)off.x, (float)off.y, (float)off.z };
        Vector3 refUp = (std::fabs(outFwd.y) > 0.9f) ? Vector3{ 0.0f, 0.0f, 1.0f } : Vector3{ 0.0f, 1.0f, 0.0f };
        outRight = Vector3Normalize(Vector3CrossProduct(outFwd, refUp));
        outUp = Vector3CrossProduct(outRight, outFwd);

        int r = roll & 0x03;
        for (int i = 0; i < r; i++)
        {
            Vector3 oldRight = outRight;
            outRight = outUp;
            outUp = Vector3Scale(oldRight, -1.0f);
        }
    }
};

struct drill_const_data
{
    uint32_t target_id = 0;
    uint16_t big = 0;
    int reach_blocks = 5;
    bool beam_full_size = false;
    bool pierce_all = false;
    unsigned dmg = 1;
    float tick_interval = 0.5f;
    bool auto_output = true;
    bool allow_inserter = true;
    uint8_t slot_count = 3;
    uint16_t max_stack = 100;
    int power_usage = 0;

    Model* body_model = nullptr;
    Model* head_model = nullptr;
    std::string work_sound_path = "none";

    BlockSize get_size() const { return bloks_const_data::unpack_size(big); }
};

struct drill_storage_slot
{
    uint32_t id = 0;
    uint32_t count = 0;
};

struct drill_node
{
    uint32_t type_id = 0;
    uint8_t dir = 0;
    float timer = 0.0f;
    float current_reach = 0.0f;
    bool is_mining = false;
    uint32_t net_id = 0;
    bool has_power = false;
    std::array<drill_storage_slot, 5> storage;

    GridPos get_dir_offset() const
    {
        switch (dir % 6)
        {
            case 0: return {  1,  0,  0 };
            case 1: return { -1,  0,  0 };
            case 2: return {  0,  1,  0 };
            case 3: return {  0, -1,  0 };
            case 4: return {  0,  0,  1 };
            case 5: return {  0,  0, -1 };
            default: return { 1,  0,  0 };
        }
    }
};

struct lab_const_data
{
    uint32_t id_predmet = 0;
    uint8_t speed = 4;
    uint16_t big = 0;
    bool auto_output = false;
    bool allow_inserter = true;
    int power_usage = 0;
    Model* model = nullptr;

    BlockSize get_size() const { return bloks_const_data::unpack_size(big); }
};

struct lab_node
{
    uint32_t type_id = 0;
    uint8_t rotation = 0;
    slot in_slot = { 0, 0 };
    float timer = 0.0f;
    bool is_researching = false;
    uint32_t net_id = 0;
    bool has_power = false;

    const lab_const_data* get_info() const;
};

struct BuildGrid;

class bloks
{
private:
    double sleep_timestamp = 0.0;
    unsigned type_id = 0;
    unsigned active_recipe_idx = 0;
    uint32_t grid_id = 0;
    float time = 0.0f;
    bool flag_aktiw = false;
    bool is_sleeping = false;

public:
    uint32_t net_id = 0;
    int hp = 100;
    slot out1_slot = { 0, 0 };
    slot out2_slot = { 0, 0 };
    uint16_t in1 = 0;
    uint16_t in2 = 0;
    uint16_t in3 = 0;
    uint8_t dir = 0;
    uint8_t roll = 0;
    bool recipe_menu_open = false;
    bool has_power = false;
    bool power_applied = false;

    bloks(unsigned block_type_id = 0);

    void set_grid_id(uint32_t gid) { grid_id = gid; }
    unsigned get_type() const { return type_id; }
    void set_type(unsigned new_type_id);
    unsigned get_recipe_idx() const { return active_recipe_idx; }
    void set_recipe(unsigned list_idx);

    bool is_active() const { return flag_aktiw; }
    bool sleeping() const { return is_sleeping; }
    void set_sleep(bool state);
    float get_time_left() const { return time; }
    void restore_craft_state(float tLeft, bool act) { time = tLeft; flag_aktiw = act; }

    void set_power_state(uint32_t nId, bool pwr);

    const bloks_const_data* get_info() const;
    const struct crawt* get_recipe() const;

    bool in(slot& why);
    void krawting(float dt = -1.0f, size_t workerId = SIZE_MAX, GridPos anchor = { 0, 0, 0 });
    void catch_up_crafting(double elapsed_sec);
    void push_outputs_to_neighbors(BuildGrid& g, GridPos anchor);
    void draw(const BuildGrid& g, GridPos anchor) const;
    void draw(const BuildGrid& g, GridPos anchor, const Camera3D& cam) const;
};

struct BuildGrid
{
    uint32_t id = 0;
    Vector3 origin = { 0.0f, 0.0f, 0.0f };
    Quaternion rotation = { 0.0f, 0.0f, 0.0f, 1.0f };

    bool on_planet = false;
    int planet_id = -1;

    std::unordered_map<GridPos, bloks, GridPosHash> blocks;
    std::unordered_map<GridPos, foundation_node, GridPosHash> foundations;
    std::unordered_map<GridPos, conv_handle, GridPosHash> conveyors;
    std::vector<conv_payload> conv_pool;
    std::unordered_map<GridPos, inserter_node, GridPosHash> inserters;
    std::unordered_map<GridPos, drill_node, GridPosHash> drills;
    std::unordered_map<GridPos, lab_node, GridPosHash> science_labs;
    std::unordered_map<GridPos, power_node, GridPosHash> power_poles;
    std::vector<PowerGrid> power_grids;

    mutable std::unordered_set<GridPos, GridPosHash> solid_cells;
    mutable bool solid_cells_dirty = true;
    mutable GridPos bounds_min = { 0, 0, 0 };
    mutable GridPos bounds_max = { 0, 0, 0 };
    mutable bool bounds_dirty = true;

    void mark_solid_box(GridPos anchor, BlockSize sz)
    {
        bounds_dirty = true;
        if (solid_cells_dirty) return;
        for (int x = anchor.x; x < anchor.x + sz.x; x++)
            for (int y = anchor.y; y < anchor.y + sz.y; y++)
                for (int z = anchor.z; z < anchor.z + sz.z; z++)
                    solid_cells.insert({ x, y, z });
    }

    void unmark_solid_box(GridPos anchor, BlockSize sz)
    {
        bounds_dirty = true;
        if (solid_cells_dirty) return;
        for (int x = anchor.x; x < anchor.x + sz.x; x++)
            for (int y = anchor.y; y < anchor.y + sz.y; y++)
                for (int z = anchor.z; z < anchor.z + sz.z; z++)
                    solid_cells.erase({ x, y, z });
    }

    void invalidate_solid_cache()
    {
        solid_cells_dirty = true;
        bounds_dirty = true;
    }

    void rebuild_solid_cells_cache() const;
    bool is_cell_solid_cached(GridPos cell) const;
    void get_local_bounds(GridPos& outMin, GridPos& outMax) const;

    Vector3 gridToWorld(GridPos gp) const
    {
        Vector3 local = { gp.x * 10.0f, gp.y * 10.0f, gp.z * 10.0f };
        return Vector3Add(origin, Vector3RotateByQuaternion(local, rotation));
    }

    GridPos worldToGrid(Vector3 wp) const
    {
        Quaternion invRot = QuaternionInvert(rotation);
        Vector3 local = Vector3RotateByQuaternion(Vector3Subtract(wp, origin), invRot);
        return {
(int)std::round(local.x / 10.0f),
(int)std::round(local.y / 10.0f),
(int)std::round(local.z / 10.0f)
};
}
bool is_empty() const;
bool is_box_free(GridPos anchor, BlockSize sz) const;
bool has_neighbor_support(GridPos cell) const;
bool has_box_support(GridPos anchor, BlockSize sz) const;
};
inline Ray MakeLocalRay(const Camera3D& cam, const BuildGrid& g)
{
Quaternion invRot = QuaternionInvert(g.rotation);
Ray r;
r.position = Vector3RotateByQuaternion(Vector3Subtract(cam.position, g.origin), invRot);
r.direction = Vector3Normalize(Vector3RotateByQuaternion(Vector3Subtract(cam.target, cam.position), invRot));
return r;
}
extern std::unordered_map<uint32_t, BuildGrid> world_grids;
extern uint32_t next_build_grid_id;
extern float new_platform_yaw;
extern float new_platform_pitch;
extern uint8_t build_block_rot;
extern uint8_t build_block_tilt;

enum class BlueprintEntityKind : uint8_t
{
    FOUNDATION = 0,
    BLOCK = 1,
    CONVEYOR = 2,
    INSERTER = 3,
    DRILL = 4,
    LAB = 5,
    POWER_POLE = 6,
    TURRET = 7
};

struct BlueprintItemEntry
{
    BlueprintEntityKind kind = BlueprintEntityKind::BLOCK;
    GridPos rel_pos = { 0, 0, 0 };
    BlockSize size = { 1, 1, 1 };
    uint32_t type_id = 0;
    unsigned item_id = 0;
    uint8_t dir = 0;
    uint8_t roll = 0;
    bool requires_foundation = true;

    // Настройки сущностей
    unsigned recipe_cr_id = 0;
    bool has_recipe = false;
    uint8_t filter_on = 0;
    uint32_t filter_item_id = 0;
    uint32_t extra_param1 = 0;
    uint32_t extra_param2 = 0;
};

inline BlockSize RotateBlueprintSize(BlockSize sz, uint8_t rot)
{
    return ((rot & 0x03) % 2 == 1) ? BlockSize{ sz.z, sz.y, sz.x } : sz;
}

inline GridPos RotateBlueprintRelPos(GridPos relPos, BlockSize objSize, BlockSize boundsSize, uint8_t rot)
{
    switch (rot & 0x03)
    {
        case 1: // 90 deg CW around +Y: (x, z) -> (bounds.z - z - obj.z, x)
            return { boundsSize.z - relPos.z - objSize.z, relPos.y, relPos.x };
        case 2: // 180 deg around +Y: (x, z) -> (bounds.x - x - obj.x, bounds.z - z - obj.z)
            return { boundsSize.x - relPos.x - objSize.x, relPos.y, boundsSize.z - relPos.z - objSize.z };
        case 3: // 270 deg CW around +Y: (x, z) -> (z, bounds.x - x - obj.x)
            return { relPos.z, relPos.y, boundsSize.x - relPos.x - objSize.x };
        default:
            return relPos;
    }
}

struct BlueprintExternalHooks
{
    std::function<void(const BuildGrid& g, GridPos boxMin, GridPos boxMax, std::vector<BlueprintItemEntry>& outEntries)> collect_fn;
    std::function<void(GridPos minCell, std::vector<BlueprintItemEntry>& entries)> normalize_fn;
    std::function<bool(const BuildGrid& g, const BlueprintItemEntry& entry, GridPos pasteOrigin, uint8_t blueprintRotation, GridPos targetPos)> validate_fn;
    std::function<void(BuildGrid& g, const BlueprintItemEntry& entry, GridPos pasteOrigin, uint8_t blueprintRotation, GridPos targetPos)> place_fn;
};

void RegisterBlueprintExternalHooks(const BlueprintExternalHooks& hooks);
bool IsBlueprintPasteActive();
void CancelBlueprintMode();
void UpdateBlueprintSystem(const Camera3D& cam, Vector3 playerPos, float playerRadius, class inventori& inv, bool anyMenuOpen);
void DrawBlueprint3D(const Camera3D& cam);
void DrawBlueprintHUD(const class inventori* invPtr = nullptr);
extern std::vector<bloks_const_data> blocks_id;
extern std::vector<foundation_const_data> foundation_types;
extern GridTarget opened_block_target;
extern bool has_opened_block;
void LoadBlocksData();
void UnloadBlocksModels();
void RegisterActiveSoundEmitter(const std::string& soundPath, Vector3 worldPos);
void QueueGridSoundEmitter(size_t workerId, const std::string& soundPath, Vector3 worldPos);
void QueueGridTurretAmmoInsert(size_t workerId, uint32_t gridId, GridPos targetCell, unsigned itemId, unsigned count);
void SimulateSingleGridTick(BuildGrid& g, float dt, size_t workerId);
void FlushGridSimulationEvents();
void UpdateBuildingLoopSounds(const Vector3& listenerPos, float dt);
void PlayRandomBuildSound();
void ApplyDamageToBuilding(uint32_t gridId, GridPos cell, int damage);
void RotateBuildPlacementCW();
void RotateBuildPlacementCCW();
void UpdateBuildRotationHold(float dt);
unsigned ResolveBlockItemId(const bloks& b);
bool can_place_block(unsigned item_id);
bool summon_block(slot& hand, Vector3 aimWorldPos);
bool raycast_block(const Camera3D& cam, float maxDist, GridTarget& outTarget, float& outDist);
void dismantle_block(GridTarget target, class inventori& inv, Vector3 dropPos);
void draw_block_preview(const bloks_const_data& info, Vector3 aimWorldPos);
void draw_block_gui(class inventori& inv, Vector3 dropPos);
void draw_block_hud_tooltip(const Camera3D& cam);
void resolve_blocks_collision(Vector3& playerPos, Vector3& playerVel, int& playerHp, float playerRadius);
void LoadFoundationsData();
void UnloadFoundationsModels();
bool can_place_foundation(unsigned item_id);
bool summon_foundation(slot& hand, Vector3 aimWorldPos);
bool raycast_foundation(const Camera3D& cam, float maxDist, GridTarget& outTarget, float& outDist);
void dismantle_foundation(GridTarget target, class inventori& inv, Vector3 dropPos);
void draw_foundation_preview(const foundation_const_data& info, Vector3 aimWorldPos);
void draw_all_foundations(const Camera3D& cam);
void draw_all_foundations();
bool is_sphere_clear_of_meteors(Vector3 worldCenter, float radius);
bool find_snap_grid(Vector3 aimWorldPos, float maxSnapDist, uint32_t& outGridId, GridPos& outLocalPos);