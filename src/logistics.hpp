#pragma once
#include "buildings.hpp"

extern std::vector<conv_const_data> conv_types;
extern std::vector<inserter_const_data> inserter_types;

extern uint8_t build_conv_dir;
extern uint8_t build_conv_roll;

extern GridTarget opened_inserter_target;
extern bool has_opened_inserter;

void ClearFluidItems();
void RegisterFluidItem(unsigned item_id);
bool is_fluid_item(unsigned item_id);

void LoadConveyorsData();
void UnloadConveyorsModels();
bool can_place_conveyor(unsigned item_id);
bool can_place_conveyor_at(const BuildGrid& g, GridPos target);
bool summon_conveyor(slot& hand, Vector3 aimWorldPos, uint8_t dir, uint8_t roll);
bool IsConveyorLineBuilding();
void CancelConveyorLineBuild();
void UpdateConveyorLineBuild(bool buildDown, bool buildReleased, bool cancelOrMenuOpen, class inventori& inv, Vector3 aimWorldPos, uint8_t dir, uint8_t roll);
void draw_conveyor_line_preview();
bool TryRotatePlacedLogisticsAtLook(const Camera3D& cam, bool ccw);
bool insert_item_to_conveyor(BuildGrid& g, GridPos pos, unsigned item_id, unsigned count = 1, bool from_inserter = false, GridPos fromPos = { 999999, 999999, 999999 });
void ping_unconnected_conveyors(BuildGrid& g);
void tick_grid_conveyors(BuildGrid& g, float dt, size_t workerId = SIZE_MAX);
void tick_all_conveyors();
void draw_all_conveyors(const Camera3D& cam);
void draw_conveyor_preview(Vector3 aimWorldPos, uint8_t dir, uint8_t roll);
bool raycast_conveyor(const Camera3D& cam, float maxDist, GridTarget& outTarget, float& outDist);
void dismantle_conveyor(GridTarget target, class inventori& inv, Vector3 dropPos);
void draw_conveyor_hud_tooltip(const Camera3D& cam);

void LoadInsertersData();
void UnloadInsertersModels();
bool can_place_inserter(unsigned item_id);
bool summon_inserter(slot& hand, Vector3 aimWorldPos, uint8_t dir, uint8_t roll);
void tick_grid_inserters(BuildGrid& g, float dt, size_t workerId = SIZE_MAX);
void tick_all_inserters();
void draw_all_inserters(const Camera3D& cam);
void draw_all_inserters();
void draw_inserter_preview(Vector3 aimWorldPos, uint8_t dir, uint8_t roll);
bool raycast_inserter(const Camera3D& cam, float maxDist, GridTarget& outTarget, float& outDist);
void dismantle_inserter(GridTarget target, class inventori& inv, Vector3 dropPos);
void draw_inserter_filter_gui(class inventori& inv, Vector3 dropPos);
void draw_inserter_hud_tooltip(const Camera3D& cam);