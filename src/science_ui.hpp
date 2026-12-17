#pragma once
#include "buildings.hpp"

struct ScienceRule
{
    unsigned in_item_id = 0;
    unsigned in_count = 1;
    unsigned out_sci_id = 0;
    unsigned out_sci_count = 1;
    float time_sec = 1.0f;
    bool unlocked = false;
};

struct player_scan_stats
{
    unsigned scanned_meteors = 0;
    unsigned scanned_passive_fauna = 0;
    unsigned scanned_aggr_fauna = 0;
};

struct TechRequirementLine
{
    unsigned id = 0;
    unsigned current = 0;
    unsigned required = 10;
    uint8_t kind = 0; // 0 = наука, 1 = предмет, 2 = скан
};

struct TechNode
{
    unsigned id = 0;
    float pos_x = 0.0f;
    float pos_y = 0.0f;
    float scale_mult = 1.0f;

    std::vector<unsigned> prerequisites;
    std::vector<unsigned> unlock_crafts;
    std::vector<unsigned> unlock_factories;
    std::vector<unsigned> unlock_sciences;
    int unlock_core_slots = 0;
    int unlock_hand_slots = 0;

    bool need_science = false;
    bool need_items = false;
    bool need_scan = false;
    std::vector<TechRequirementLine> req_lines;

    std::string title_desc;
    bool completed = false;
};

struct SaveFileInfo
{
    std::filesystem::path filepath;
    std::string filename;
    std::string mod_name;
    std::string date_str;
    long long timestamp = 0;
    bool mod_mismatch = false;
};

extern std::vector<ScienceRule> science_rules;
extern std::vector<lab_const_data> lab_types;
extern std::vector<Texture2D> lab_textures;
extern std::unordered_map<unsigned, unsigned> science_points;
extern std::vector<TechNode> tech_tree;
extern std::vector<unsigned> research_queue;
extern player_scan_stats scan_stats;

extern GridTarget opened_lab_target;
extern bool has_opened_lab;
extern bool has_opened_tech_tree;

void LoadScienceData();
void LoadLabsData();
void UnloadLabsModels();
void LoadLabTextures();

bool can_place_lab(unsigned item_id);
bool summon_lab(slot& hand, Vector3 aimWorldPos, uint8_t rotation = 0);
bool raycast_lab(const Camera3D& cam, float maxDist, GridTarget& outTarget, float& outDist);
void dismantle_lab(GridTarget target, class inventori& inv, Vector3 dropPos);
bool insert_item_to_lab(BuildGrid& g, GridPos pos, unsigned item_id, unsigned count = 1);
void tick_all_labs();
void SimulateSingleGridLabs(BuildGrid& g, float dt, size_t workerId);
void FlushLabScienceEvents();
void draw_all_labs(const Camera3D* cam = nullptr);
void draw_lab_preview(const lab_const_data& info, Vector3 aimWorldPos, uint8_t rotation = 0);
void draw_lab_gui(class inventori& inv, Vector3 dropPos);
void draw_lab_hud_tooltip(const Camera3D& cam);

void collect_labs_for_blueprint(const BuildGrid& g, GridPos boxMin, GridPos boxMax, std::vector<BlueprintItemEntry>& outEntries);
bool validate_lab_blueprint(const BuildGrid& g, const BlueprintItemEntry& entry, GridPos pasteOrigin, uint8_t blueprintRotation, GridPos targetPos);
void place_lab_from_blueprint(BuildGrid& g, const BlueprintItemEntry& entry, GridPos pasteOrigin, uint8_t blueprintRotation, GridPos targetPos);

void LoadTechTreeData();
void UnloadTechSounds();
void sync_unlocked_recipes();
bool active_tech_needs_science(unsigned sci_id);
void add_science_to_active_tech(unsigned sci_id, unsigned amount);
void add_scan_to_active_tech(unsigned scan_kind_id, unsigned amount);
void draw_tech_tree_gui(class inventori& inv);
void draw_tech_hud_widget(int openTechKey = KEY_K);
void TriggerTechCompletedPopup(const std::string& techName);

void ResetWorldForNewGame(class gg& player);
bool SaveGameToFile(const class gg& player, const std::string& customName = "");
bool LoadGameFromFile(const std::filesystem::path& filepath, class gg& player);
void UpdateAutoSaveTimer(const class gg& player);
std::vector<SaveFileInfo> GetSaveFilesList();
