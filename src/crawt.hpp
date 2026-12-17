#pragma once
#include "core_types.hpp"

struct crawt
{
    slot in1;
    slot in2;
    slot in3;
    slot out1;
    slot out2;
    unsigned time = 0;
    uint8_t folder_id = 0;
    bool unlocked = false;
    bool factory_only = false;
    std::string craft_sound_path = "none";
};

struct CraftFolder
{
    uint8_t open_id = 0;
    uint8_t parent_id = 0;
    unsigned icon_id = 0;
    std::string line1;
    std::string line2;
    bool visible = false;
};

struct out_data
{
    unsigned recipe_id = 0;
    float time = 0.0f;
    uint16_t count = 0;
    slot out1;
    slot out2;
};

using potok_crawt = out_data;

extern std::vector<crawt> cr;
extern std::vector<out_data> potok_cr;
extern std::vector<CraftFolder> craft_folders;

void see();
void LoadCraftFoldersData();
out_2slot tik_crawt(float speed_mult);
void PlayCraftSound(const std::string& rawPath);
void UnloadCraftSoundsCache();
