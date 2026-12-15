#pragma once
#include "buildings.hpp"

extern std::vector<drill_const_data> drill_types;
extern std::vector<power_const_data> power_types;

extern GridTarget opened_drill_target;
extern bool has_opened_drill;

extern GridTarget inspected_power_target;
extern bool has_inspected_power;

void LoadDrillsData();
void UnloadDrillsModels();
bool can_place_drill(unsigned item_id);
bool summon_drill(slot& hand, Vector3 aimWorldPos, uint8_t dir);
bool raycast_drill(const Camera3D& cam, float maxDist, GridTarget& outTarget, float& outDist);
void dismantle_drill(GridTarget target, class inventori& inv, Vector3 dropPos);
void tick_all_drills();
void SimulateSingleGridDrills(BuildGrid& g, float dt, size_t workerId);
void FlushDrillMiningEvents();
void draw_all_drills(const Camera3D* cam = nullptr);
void draw_drill_preview(const drill_const_data& info, Vector3 aimWorldPos, uint8_t dir);
void draw_drill_gui(class inventori& inv);
void draw_drill_hud_tooltip(const Camera3D& cam);

void LoadPowerData();
void UnloadPowerModels();
bool can_place_power(unsigned item_id);
bool summon_power(slot& hand, Vector3 aimWorldPos);
bool raycast_power(const Camera3D& cam, float maxDist, GridTarget& outTarget, float& outDist);
void dismantle_power(GridTarget target, class inventori& inv, Vector3 dropPos);
void rebuild_power_networks(BuildGrid& g);
void attach_building_to_power(BuildGrid& g, GridPos anchor, BlockSize sz, int power_usage, bool is_working, uint32_t& out_net_id, bool& out_has_power);
void update_network_power_delta(BuildGrid& g, uint32_t net_id, int delta);
void tick_power_grids();
void SimulateSinglePowerGridTick(BuildGrid& g, float dt);
void SimulateGridMiningPowerLab(BuildGrid& g, float dt, size_t workerId);
void FlushMiningPowerLabEvents();
void draw_all_power_poles(const Camera3D* cam = nullptr);
void draw_power_preview(const power_const_data& info, Vector3 aimWorldPos);
void draw_power_hud_tooltip(const Camera3D& cam);

void collect_drills_for_blueprint(const BuildGrid& g, GridPos boxMin, GridPos boxMax, std::vector<BlueprintItemEntry>& outEntries);
bool validate_drill_blueprint(const BuildGrid& g, const BlueprintItemEntry& entry, GridPos pasteOrigin, uint8_t blueprintRotation, GridPos targetPos);
void place_drill_from_blueprint(BuildGrid& g, const BlueprintItemEntry& entry, GridPos pasteOrigin, uint8_t blueprintRotation, GridPos targetPos);

void collect_power_for_blueprint(const BuildGrid& g, GridPos boxMin, GridPos boxMax, std::vector<BlueprintItemEntry>& outEntries);
bool validate_power_blueprint(const BuildGrid& g, const BlueprintItemEntry& entry, GridPos pasteOrigin, uint8_t blueprintRotation, GridPos targetPos);
void place_power_from_blueprint(BuildGrid& g, const BlueprintItemEntry& entry, GridPos pasteOrigin, uint8_t blueprintRotation, GridPos targetPos);

void RegisterMiningPowerBlueprintHooks();
void RegisterPowerMiningScienceBlueprintHooks();
