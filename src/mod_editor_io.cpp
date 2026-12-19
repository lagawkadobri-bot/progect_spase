#include "mod_editor.hpp"
#include "structurs.hpp"
#include <sstream>
#include <fstream>
#include <algorithm>
#include <cctype>
#include <unordered_set>

static std::string TrimEd(const std::string& s)
{
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

static std::string EncodeUnderscore(const std::string& s)
{
    std::string out = s.empty() ? "Object" : s;
    for (size_t i = 0; i < out.size(); i++)
    {
        if (out[i] == ' ' || out[i] == '\t' || out[i] == '\r' || out[i] == '\n') out[i] = '_';
    }
    return out;
}

static std::string DecodeUnderscore(const std::string& s)
{
    std::string out = s;
    for (size_t i = 0; i < out.size(); i++)
    {
        if (out[i] == '_') out[i] = ' ';
    }
    return out;
}

static std::string ToLowerAscii(const std::string& s)
{
    std::string out = s;
    for (size_t i = 0; i < out.size(); i++)
    {
        out[i] = (char)std::tolower((unsigned char)out[i]);
    }
    return out;
}

bool CreateNewModTemplate(const std::string& modName)
{
    std::string cleanName = TrimEd(modName);
    if (cleanName.empty()) return false;

    std::filesystem::path modDir = std::filesystem::path("mods") / std::filesystem::u8path(cleanName);
    std::error_code ec;
    std::filesystem::create_directories(modDir / "assets", ec);
    std::filesystem::create_directories(modDir / "models", ec);
    std::filesystem::create_directories(modDir / "sounds", ec);

    auto writeIfMissing = [&](const std::string& fname, const std::string& content) {
        std::filesystem::path fp = modDir / fname;
        if (!std::filesystem::exists(fp))
        {
            std::ofstream f(fp, std::ios::binary);
            if (f.is_open()) f << content;
        }
    };

    writeIfMissing("gamerules.txt",
        "start_hp = 200\nstart_energy = 100\nmax_energy = 100\nmax_heat = 15\n"
        "base_speed = 7.0\nsprint_speed = 14.0\nstart_core_slots = 1\nstart_hand_slots = 2\n"
        "allow_map = 1\nallow_tech_tree = 1\nallow_inventory = 1\nallow_modules_ui = 1\n"
        "default_view_mode = 0\nallowed_view_modes = 0 1 2 3\n");
    writeIfMissing("ui_theme.txt",
        "menu_title_text = " + cleanName + "\nmenu_title_image = none\nmenu_bg_image = none\n");
    writeIfMissing("items.txt",
        "1 none none none 0 100\n");
    writeIfMissing("crawt.txt", "");
    writeIfMissing("craft_folders.txt", "");
    writeIfMissing("mobs.txt", "");
    writeIfMissing("zawod.txt", "");
    writeIfMissing("conv.txt", "");
    writeIfMissing("power.txt", "");
    writeIfMissing("hands.txt", "");
    writeIfMissing("modules.txt", "");
    writeIfMissing("turrets.txt", "");
    writeIfMissing("ores.txt", "");
    writeIfMissing("biomes.txt", "");
    writeIfMissing("planets.txt", "");
    writeIfMissing("science.txt", "");
    writeIfMissing("tech.txt", "");

    return true;
}

void LoadWorkspaceFromActiveMod(ModEditorWorkspace& ws)
{
    ReloadEquipmentConfigs();
    ws.rules = gamerules;
    ws.theme = ui_theme;
    ws.hands = hand_defs;
    ws.modules = module_defs;

    ws.items.clear();
    {
        std::ifstream f = OpenModConfig("items.txt");
        std::string line;
        while (std::getline(f, line))
        {
            std::string t = TrimEd(line);
            if (t.empty() || t[0] == '#' || t.compare(0, 2, "//") == 0) continue;
            std::istringstream iss(t);
            EdItemEntry it;
            if (iss >> it.id)
            {
                it.name = GetItemDisplayName(it.id);
                if (!(iss >> it.tex_path)) it.tex_path = "none";
                if (!(iss >> it.pickup_snd)) it.pickup_snd = "none";
                if (!(iss >> it.place_snd)) it.place_snd = "none";
                if (!(iss >> it.is_fluid)) it.is_fluid = 0;
                if (!(iss >> it.max_stack)) it.max_stack = 100;
                ws.items.push_back(it);
            }
        }
    }

    ws.crafts.clear();
    {
        std::ifstream f = OpenModConfig("crawt.txt");
        std::string line;
        while (std::getline(f, line))
        {
            std::string t = TrimEd(line);
            if (t.empty() || t[0] == '#' || t.compare(0, 2, "//") == 0) continue;
            std::istringstream iss(t);
            EdCraftEntry c;
            if (iss >> c.in1_id >> c.in1_cnt >> c.in2_id >> c.in2_cnt >> c.in3_id >> c.in3_cnt
                    >> c.out1_id >> c.out1_cnt >> c.out2_id >> c.out2_cnt >> c.time_ticks)
            {
                if (!(iss >> c.folder_id)) c.folder_id = 0;
                if (!(iss >> c.factory_only)) c.factory_only = 0;
                if (!(iss >> c.sound_path)) c.sound_path = "none";
                ws.crafts.push_back(c);
            }
        }
    }

    ws.craft_folders.clear();
    {
        std::ifstream f = OpenModConfig("craft_folders.txt");
        std::string line;
        while (std::getline(f, line))
        {
            std::string t = TrimEd(line);
            if (t.empty() || t[0] == '#' || t.compare(0, 2, "//") == 0) continue;
            std::istringstream iss(t);
            EdCraftFolderEntry cf;
            if (iss >> cf.open_id >> cf.parent_id >> cf.icon_id)
            {
                std::string rawName;
                std::getline(iss, rawName);
                std::string full = DecodeUnderscore(TrimEd(rawName));
                std::istringstream wss(full);
                std::vector<std::string> words;
                std::string w;
                while (wss >> w) words.push_back(w);
                cf.line1.clear();
                cf.line2.clear();
                for (size_t wi = 0; wi < words.size(); wi++)
                {
                    if (wi < 2) { if (!cf.line1.empty()) cf.line1 += " "; cf.line1 += words[wi]; }
                    else { if (!cf.line2.empty()) cf.line2 += " "; cf.line2 += words[wi]; }
                }
                if (cf.line1.empty()) cf.line1 = "Папка";
                ws.craft_folders.push_back(cf);
            }
        }
    }

    ws.mobs.clear();
    {
        std::ifstream f = OpenModConfig("mobs.txt");
        std::string line;
        EdMobEntry cur;
        bool inSec = false;
        while (std::getline(f, line))
        {
            std::string t = TrimEd(line);
            if (t.empty() || t[0] == '#' || t.compare(0, 2, "//") == 0) continue;
            if (t == "[MOB]")
            {
                if (inSec) ws.mobs.push_back(cur);
                cur = EdMobEntry{};
                inSec = true;
                continue;
            }
            if (!inSec) continue;
            size_t eq = t.find('=');
            if (eq == std::string::npos) continue;
            std::string k = TrimEd(t.substr(0, eq));
            std::string v = TrimEd(t.substr(eq + 1));
            std::istringstream vss(v);
            if (k == "id") vss >> cur.id;
            else if (k == "name") cur.name = DecodeUnderscore(v);
            else if (k == "ai_type") vss >> cur.ai_type;
            else if (k == "max_hp") vss >> cur.max_hp;
            else if (k == "move_speed") vss >> cur.move_speed;
            else if (k == "aggro_range") vss >> cur.aggro_range;
            else if (k == "hitbox_radius") vss >> cur.hitbox_radius;
            else if (k == "scan_points") vss >> cur.scan_points;
            else if (k == "drop") vss >> cur.drop_item_id >> cur.drop_count;
            else if (k == "model_idle") cur.model_idle = v;
            else if (k == "model_move") cur.model_move = v;
            else if (k == "sound_aggro") cur.sound_aggro = v;
            else if (k == "sound_death") cur.sound_death = v;
            else if (k == "attack1" || k == "attack2" || k == "attack3")
            {
                int slotIdx = (k == "attack1") ? 0 : ((k == "attack2") ? 1 : 2);
                vss >> cur.attacks[slotIdx].mode >> cur.attacks[slotIdx].damage >> cur.attacks[slotIdx].cooldown
                    >> cur.attacks[slotIdx].range >> cur.attacks[slotIdx].speed >> cur.attacks[slotIdx].radius
                    >> cur.attacks[slotIdx].summon_mob_id >> cur.attacks[slotIdx].summon_count
                    >> cur.attacks[slotIdx].model_path >> cur.attacks[slotIdx].sound_path;
            }
        }
        if (inSec) ws.mobs.push_back(cur);
    }

    auto isModelOrNoneToken = [](const std::string& tok) -> bool {
        if (tok == "none" || tok == "NONE") return true;
        return tok.find('.') != std::string::npos || tok.find('/') != std::string::npos || tok.find('\\') != std::string::npos;
    };

    auto loadBuildingsList = [&](const std::string& filename, std::vector<EdBuildingEntry>& target) {
        target.clear();
        std::ifstream f = OpenModConfig(filename);
        std::string line;
        int autoIdx = 1;
        while (std::getline(f, line))
        {
            std::string t = TrimEd(line);
            if (t.empty() || t[0] == '#' || t.compare(0, 2, "//") == 0) continue;
            std::istringstream iss(t);
            EdBuildingEntry b;
            b.type_id = autoIdx++;
            if (!(iss >> b.item_id)) continue;
            b.name = GetItemDisplayName(b.item_id);

            std::vector<std::string> tokens;
            std::string tok;
            while (iss >> tok) tokens.push_back(tok);

            // Находим токены путей к моделям/звукам (.glb / none) и числовые параметры
            int strFound = 0;
            std::vector<float> nums;
            for (const std::string& tk : tokens)
            {
                if (isModelOrNoneToken(tk))
                {
                    if (strFound == 0) b.model_path = tk;
                    else if (strFound == 1) b.model_active_path = tk;
                    else if (strFound == 2) b.sound_work = tk;
                    strFound++;
                }
                else
                {
                    try { nums.push_back(std::stof(tk)); } catch (...) {}
                }
            }

            if (filename == "power.txt")
            {
                // item_id rad sup_rad link_rad pwr_use model_path [req_found]
                if (nums.size() >= 1) b.range = nums[0];
                if (nums.size() >= 4) b.power_kw = nums[3];
            }
            else if (filename == "foundations.txt")
            {
                // item_id max_hp model_path ...
                if (nums.size() >= 1) b.max_hp = (int)nums[0];
            }
            else if (filename == "conv.txt" || filename == "inserters.txt")
            {
                // item_id speed model_path ...
                if (nums.size() >= 1) b.speed = nums[0];
                if (nums.size() >= 2) b.power_kw = nums[1];
            }
            else if (filename == "drills.txt")
            {
                // item_id speed range pwr_use model_path ...
                if (nums.size() >= 1) b.speed = nums[0];
                if (nums.size() >= 2) b.range = nums[1];
                if (nums.size() >= 3) b.power_kw = nums[2];
            }
            else
            {
                // zawod.txt / labs.txt: item_id size_x size_y size_z speed pwr_use model_path ...
                if (nums.size() >= 3)
                {
                    b.size_x = std::max(1, (int)nums[0]);
                    b.size_y = std::max(1, (int)nums[1]);
                    b.size_z = std::max(1, (int)nums[2]);
                }
                if (nums.size() >= 4) b.speed = nums[3];
                if (nums.size() >= 5) b.power_kw = nums[4];
            }
            target.push_back(b);
        }
    };

    loadBuildingsList("foundations.txt", ws.foundations);
    loadBuildingsList("zawod.txt", ws.factories);
    loadBuildingsList("conv.txt", ws.conveyors);
    loadBuildingsList("inserters.txt", ws.inserters);
    loadBuildingsList("drills.txt", ws.drills);
    loadBuildingsList("power.txt", ws.power_poles);
    loadBuildingsList("labs.txt", ws.labs);

    ws.turrets.clear();
    {
        std::ifstream f = OpenModConfig("turrets.txt");
        std::string line;
        while (std::getline(f, line))
        {
            std::string t = TrimEd(line);
            if (t.empty() || t[0] == '#' || t.compare(0, 2, "//") == 0) continue;
            std::istringstream iss(t);
            EdTurretEntry tr;
            std::string rawName;
            if (iss >> tr.type_id >> tr.item_id >> rawName)
            {
                tr.name = DecodeUnderscore(rawName);
                iss >> tr.max_hp >> tr.range >> tr.fire_rate >> tr.damage >> tr.power_kw >> tr.ammo_item_id;
                if (!(iss >> tr.model_base)) tr.model_base = "none";
                if (!(iss >> tr.model_head)) tr.model_head = "none";
if (!(iss >> tr.sound_fire)) tr.sound_fire = "none";
ws.turrets.push_back(tr);
}
}
}
ws.ores.clear();
{
std::ifstream f = OpenModConfig("ores.txt");
std::string line;
while (std::getline(f, line))
{
std::string t = TrimEd(line);
if (t.empty() || t[0] == '#' || t.compare(0, 2, "//") == 0) continue;
std::istringstream iss(t);
EdOreEntry o;
std::string rawName;
if (iss >> o.ore_id >> rawName >> o.drop_item_id)
{
o.name = DecodeUnderscore(rawName);
iss >> o.min_drop >> o.max_drop >> o.base_hp >> o.scan_time >> o.scan_points;
if (!(iss >> o.tex_3d)) o.tex_3d = "none";
if (!(iss >> o.tex_2d)) o.tex_2d = "none";
ws.ores.push_back(o);
}
}
}
ws.biomes.clear();
{
std::ifstream f = OpenModConfig("biomes.txt");
std::string line;
while (std::getline(f, line))
{
std::string t = TrimEd(line);
if (t.empty() || t[0] == '#' || t.compare(0, 2, "//") == 0) continue;
std::istringstream iss(t);
EdBiomeEntry bm;
std::string rawName;
if (iss >> bm.biome_id >> rawName >> bm.noise_min >> bm.noise_max)
{
bm.name = DecodeUnderscore(rawName);
if (!(iss >> bm.skybox_path)) bm.skybox_path = "none";
if (!(iss >> bm.meteors_list)) bm.meteors_list = "1:100";
if (!(iss >> bm.music_1)) bm.music_1 = "none";
if (!(iss >> bm.music_2)) bm.music_2 = "none";
if (!(iss >> bm.music_3)) bm.music_3 = "none";
ws.biomes.push_back(bm);
}
}
}

ws.planets.clear();
{
std::ifstream f = OpenModConfig("planets.txt");
std::string line;
while (std::getline(f, line))
{
std::string t = TrimEd(line);
if (t.empty() || t[0] == '#' || t.compare(0, 2, "//") == 0) continue;
std::istringstream iss(t);
EdPlanetEntry pl;
std::string rawName;
if (iss >> pl.planet_id >> rawName)
{
pl.name = DecodeUnderscore(rawName);
iss >> pl.radius >> pl.gravity >> pl.primary_ore_id >> pl.tint_r >> pl.tint_g >> pl.tint_b;
if (!(iss >> pl.tex_surface)) pl.tex_surface = "none";
ws.planets.push_back(pl);
}
}
}
ws.sciences.clear();
{
std::ifstream f = OpenModConfig("science.txt");
std::string line;
while (std::getline(f, line))
{
std::string t = TrimEd(line);
if (t.empty() || t[0] == '#' || t.compare(0, 2, "//") == 0) continue;
std::istringstream iss(t);
EdScienceEntry sc;
if (iss >> sc.in_item_id >> sc.in_count >> sc.out_sci_id >> sc.out_sci_count >> sc.time_sec)
{
ws.sciences.push_back(sc);
}
}
}
ws.techs.clear();
{
std::ifstream f = OpenModConfig("tech.txt");
std::string line;
while (std::getline(f, line))
{

std::string t = TrimEd(line);
if (t.empty() || t[0] == '#' || t.compare(0, 2, "//") == 0) continue;
std::istringstream iss(t);
EdTechNodeEntry tn;
std::string rawName;
int reqCnt = 0;
if (iss >> tn.id >> rawName >> tn.pos_x >> tn.pos_y >> tn.card_scale >> tn.icon_item_id >> tn.parent_tech_id >> tn.unlock_recipe_id >> reqCnt)
{
tn.name = DecodeUnderscore(rawName);
for (int r = 0; r < reqCnt; r++)
{
EdTechReqLine rl;
if (iss >> rl.type >> rl.id >> rl.count) tn.reqs.push_back(rl);
}
ws.techs.push_back(tn);
}
}
}
ValidateModWorkspace(ws);
}
void SaveWorkspaceToActiveMod(const ModEditorWorkspace& ws)
{
if (active_mod_dir.empty()) return;
std::error_code ec;
std::filesystem::create_directories(active_mod_dir, ec);
// 1. gamerules.txt
{
std::ofstream f(active_mod_dir / "gamerules.txt", std::ios::binary);
if (f.is_open())
{
f << "start_hp = " << ws.rules.start_hp << "\n"
<< "start_energy = " << ws.rules.start_energy << "\n"
<< "max_energy = " << ws.rules.max_energy << "\n"
<< "max_heat = " << ws.rules.max_heat << "\n"
<< "heat_cool_interval = " << ws.rules.heat_cool_interval << "\n"
<< "damage_mult = " << ws.rules.damage_mult << "\n"
<< "craft_speed_mult = " << ws.rules.craft_speed_mult << "\n"
<< "base_speed = " << ws.rules.base_speed << "\n"
<< "sprint_speed = " << ws.rules.sprint_speed << "\n"
<< "energy_regen_tick = " << ws.rules.energy_regen_tick << "\n"
<< "energy_cost_move = " << ws.rules.energy_cost_move << "\n"
<< "energy_cost_sprint = " << ws.rules.energy_cost_sprint << "\n"
<< "energy_cost_scan = " << ws.rules.energy_cost_scan << "\n"
<< "start_core_slots = " << ws.rules.start_core_slots << "\n"
<< "start_hand_slots = " << ws.rules.start_hand_slots << "\n"
<< "allow_map = " << (ws.rules.allow_map ? 1 : 0) << "\n"
<< "allow_tech_tree = " << (ws.rules.allow_tech_tree ? 1 : 0) << "\n"
<< "allow_inventory = " << (ws.rules.allow_inventory ? 1 : 0) << "\n"
<< "allow_modules_ui = " << (ws.rules.allow_modules_ui ? 1 : 0) << "\n"
<< "default_view_mode = " << static_cast<int>(ws.rules.default_view_mode) << "\n"
<< "allowed_view_modes =";
for (int i = 0; i < 4; i++) if (ws.rules.allowed_view_modes[i]) f << " " << i;
f << "\n"
<< "lock_chunk_render_radius = " << ws.rules.lock_chunk_render_radius << "\n"
<< "lock_map_render_radius = " << ws.rules.lock_map_render_radius << "\n"
<< "lock_lod_3d_dist = " << ws.rules.lock_lod_3d_dist << "\n"
<< "lock_lod_2d_dist = " << ws.rules.lock_lod_2d_dist << "\n"
<< "lock_mob_sim_dist = " << ws.rules.lock_mob_sim_dist << "\n"
<< "lock_enemy_render_dist = " << ws.rules.lock_enemy_render_dist << "\n"
<< "lock_logistics_dist = " << ws.rules.lock_logistics_dist << "\n"
<< "lock_target_fps = " << ws.rules.lock_target_fps << "\n"
<< "lock_fullscreen = " << ws.rules.lock_fullscreen << "\n"
<< "lock_master_volume = " << ws.rules.lock_master_volume << "\n"
<< "lock_music_volume = " << ws.rules.lock_music_volume << "\n"
<< "model_idle = " << ws.rules.model_idle << "\n"
<< "model_hurt = " << ws.rules.model_hurt << "\n"
<< "model_move_fwd = " << ws.rules.model_move_fwd << "\n"
<< "model_move_back = " << ws.rules.model_move_back << "\n"
<< "model_move_left = " << ws.rules.model_move_left << "\n"
<< "model_move_right = " << ws.rules.model_move_right << "\n"
<< "model_move_fl = " << ws.rules.model_move_fl << "\n"
<< "model_move_fr = " << ws.rules.model_move_fr << "\n"
<< "model_move_bl = " << ws.rules.model_move_bl << "\n"
<< "model_move_br = " << ws.rules.model_move_br << "\n"
<< "model_move_sprint = " << ws.rules.model_move_sprint << "\n";
if (!ws.rules.hurt_sounds.empty())
{
f << "hurt_sounds =";
for (const auto& s : ws.rules.hurt_sounds) f << " " << s;
f << "\n";
}
if (!ws.rules.hit_soft_sounds.empty())
{
f << "hit_soft_sounds =";
for (const auto& s : ws.rules.hit_soft_sounds) f << " " << s;
f << "\n";
}
if (!ws.rules.hit_hard_sounds.empty())
{
f << "hit_hard_sounds =";
for (const auto& s : ws.rules.hit_hard_sounds) f << " " << s;
f << "\n";
}
}
}

// 2. ui_theme.txt
{
std::ofstream f(active_mod_dir / "ui_theme.txt", std::ios::binary);
if (f.is_open())
{
f << "menu_title_text = " << ws.theme.menu_title_text << "\n"
<< "menu_title_image = " << ws.theme.menu_title_image << "\n"
<< "menu_bg_image = " << ws.theme.menu_bg_image << "\n"
<< "button_tex_normal = " << ws.theme.button_tex_normal << "\n"
<< "button_tex_hover = " << ws.theme.button_tex_hover << "\n"
<< "button_tex_disabled = " << ws.theme.button_tex_disabled << "\n"
<< "btn_text_normal = " << (int)ws.theme.btn_text_normal.r << " " << (int)ws.theme.btn_text_normal.g << " " << (int)ws.theme.btn_text_normal.b << " " << (int)ws.theme.btn_text_normal.a << "\n"
<< "btn_text_hover = " << (int)ws.theme.btn_text_hover.r << " " << (int)ws.theme.btn_text_hover.g << " " << (int)ws.theme.btn_text_hover.b << " " << (int)ws.theme.btn_text_hover.a << "\n"
<< "btn_text_disabled = " << (int)ws.theme.btn_text_disabled.r << " " << (int)ws.theme.btn_text_disabled.g << " " << (int)ws.theme.btn_text_disabled.b << " " << (int)ws.theme.btn_text_disabled.a << "\n"
<< "inv_bg_tex = " << ws.theme.inv_bg_tex << "\n"
<< "hotbar_bg_tex = " << ws.theme.hotbar_bg_tex << "\n"
<< "equip_panel_bg = " << ws.theme.equip_panel_bg << "\n"
<< "equip_tab_btn_tex = " << ws.theme.equip_tab_btn_tex << "\n"
<< "equip_core_ring_tex = " << ws.theme.equip_core_ring_tex << "\n"
<< "equip_module_slot_tex = " << ws.theme.equip_module_slot_tex << "\n"
<< "equip_hand_slot_tex = " << ws.theme.equip_hand_slot_tex << "\n"
<< "equip_bind_slot_tex = " << ws.theme.equip_bind_slot_tex << "\n"
<< "equip_ammo_panel_bg = " << ws.theme.equip_ammo_panel_bg << "\n"
<< "equip_ammo_slot_tex = " << ws.theme.equip_ammo_slot_tex << "\n";
}
}
// 3. items.txt (id texPath pickupSound placeSound isFluid maxStack)
{
std::ofstream f(active_mod_dir / "items.txt", std::ios::binary);
for (const auto& it : ws.items)
{
f << it.id << " "
<< it.tex_path << " "
<< it.pickup_snd << " " << it.place_snd << " "
<< it.is_fluid << " " << it.max_stack << "\n";
}
}
// 4. crawt.txt & craft_folders.txt
{
std::ofstream f(active_mod_dir / "crawt.txt", std::ios::binary);
for (const auto& c : ws.crafts)
{
f << c.in1_id << " " << c.in1_cnt << " "
<< c.in2_id << " " << c.in2_cnt << " "
<< c.in3_id << " " << c.in3_cnt << " "
<< c.out1_id << " " << c.out1_cnt << " "
<< c.out2_id << " " << c.out2_cnt << " "
<< c.time_ticks << " " << c.folder_id << " "
<< c.factory_only << " " << c.sound_path << "\n";
}
}
{
std::ofstream f(active_mod_dir / "craft_folders.txt", std::ios::binary);
for (const auto& cf : ws.craft_folders)
{
std::string combined = cf.line1 + (cf.line2.empty() ? "" : (" " + cf.line2));
f << cf.open_id << " " << cf.parent_id << " " << cf.icon_id << " " << EncodeUnderscore(combined) << "\n";
}
}

// 5. mobs.txt
{
std::ofstream f(active_mod_dir / "mobs.txt", std::ios::binary);
for (const auto& m : ws.mobs)
{
f << "[MOB]\n"
<< "id = " << m.id << "\n"
<< "name = " << EncodeUnderscore(m.name) << "\n"
<< "ai_type = " << m.ai_type << "\n"
<< "max_hp = " << m.max_hp << "\n"
<< "move_speed = " << m.move_speed << "\n"
<< "aggro_range = " << m.aggro_range << "\n"
<< "hitbox_radius = " << m.hitbox_radius << "\n"
<< "scan_points = " << m.scan_points << "\n"
<< "drop = " << m.drop_item_id << " " << m.drop_count << "\n"
<< "model_idle = " << m.model_idle << "\n"
<< "model_move = " << m.model_move << "\n"
<< "sound_aggro = " << m.sound_aggro << "\n"
<< "sound_death = " << m.sound_death << "\n";
for (int a = 0; a < 3; a++)
{
const auto& atk = m.attacks[a];
f << "attack" << (a + 1) << " = " << atk.mode << " " << atk.damage << " " << atk.cooldown << " "
<< atk.range << " " << atk.speed << " " << atk.radius << " "
<< atk.summon_mob_id << " " << atk.summon_count << " "
<< atk.model_path << " " << atk.sound_path << "\n";
}
f << "\n";
}
}
// 6. Постройки (7 файлов в реальном игровом формате, начинающемся с item_id)
auto saveBuildingsList = [&](const std::string& fname, const std::vector<EdBuildingEntry>& list) {
std::ofstream f(active_mod_dir / fname, std::ios::binary);
for (const auto& b : list)
{
if (fname == "power.txt")
{
f << b.item_id << " " << (int)std::round(b.range) << " " << (int)std::round(b.range) << " "
<< (int)std::round(b.range) << " " << b.power_kw << " " << b.model_path << "\n";
}
else if (fname == "foundations.txt")
{
f << b.item_id << " " << b.max_hp << " " << b.model_path << "\n";
}
else if (fname == "conv.txt" || fname == "inserters.txt")
{
f << b.item_id << " " << b.speed << " " << b.power_kw << " " << b.model_path << "\n";
}
else if (fname == "drills.txt")
{
f << b.item_id << " " << b.speed << " " << b.range << " " << b.power_kw << " " << b.model_path << "\n";
}
else
{
f << b.item_id << " " << b.size_x << " " << b.size_y << " " << b.size_z << " "
<< b.speed << " " << b.power_kw << " " << b.model_path << "\n";
}
}
};

saveBuildingsList("foundations.txt", ws.foundations);
saveBuildingsList("zawod.txt", ws.factories);
saveBuildingsList("conv.txt", ws.conveyors);
saveBuildingsList("inserters.txt", ws.inserters);
saveBuildingsList("drills.txt", ws.drills);
saveBuildingsList("power.txt", ws.power_poles);
saveBuildingsList("labs.txt", ws.labs);

// 7. turrets.txt, ores.txt, biomes.txt, planets.txt
{
std::ofstream f(active_mod_dir / "turrets.txt", std::ios::binary);
for (const auto& tr : ws.turrets)
{
f << tr.type_id << " " << tr.item_id << " " << EncodeUnderscore(tr.name) << " "
<< tr.max_hp << " " << tr.range << " " << tr.fire_rate << " " << tr.damage << " "
<< tr.power_kw << " " << tr.ammo_item_id << " "
<< tr.model_base << " " << tr.model_head << " " << tr.sound_fire << "\n";
}
}
{
std::ofstream f(active_mod_dir / "ores.txt", std::ios::binary);
for (const auto& o : ws.ores)
{
f << o.ore_id << " " << EncodeUnderscore(o.name) << " " << o.drop_item_id << " "
<< o.min_drop << " " << o.max_drop << " " << o.base_hp << " "
<< o.scan_time << " " << o.scan_points << " " << o.tex_3d << " " << o.tex_2d << "\n";
}
}
{
std::ofstream f(active_mod_dir / "biomes.txt", std::ios::binary);
for (const auto& bm : ws.biomes)
{
f << bm.biome_id << " " << EncodeUnderscore(bm.name) << " "
<< bm.noise_min << " " << bm.noise_max << " "
<< bm.skybox_path << " " << bm.meteors_list << " "
<< bm.music_1 << " " << bm.music_2 << " " << bm.music_3 << "\n";
}
}

{
std::ofstream f(active_mod_dir / "planets.txt", std::ios::binary);
for (const auto& pl : ws.planets)
{
f << pl.planet_id << " " << EncodeUnderscore(pl.name) << " " << pl.radius << " " << pl.gravity << " "
<< pl.primary_ore_id << " " << pl.tint_r << " " << pl.tint_g << " " << pl.tint_b << " "
<< pl.tex_surface << "\n";
}
}
// 8. hands.txt & modules.txt
{
std::ofstream f(active_mod_dir / "hands.txt", std::ios::binary);
for (const auto& h : ws.hands)
{
f << "[HAND]\n"
<< "item_id = " << h.item_id << "\n"
<< "mob_attack_ref = " << h.mob_id << " " << h.mob_attack_slot << "\n"
<< "is_mining_tool = " << (h.is_mining_tool ? 1 : 0) << "\n"
<< "cooldown_ticks = " << h.cooldown_ticks << "\n"
<< "heat_gain = " << h.heat_gain << "\n"
<< "heat_interval_ticks = " << h.heat_interval_ticks << "\n"
<< "heat_penalty_ticks = " << h.heat_penalty_ticks << "\n"
<< "energy_cost = " << h.energy_cost << "\n"
<< "energy_interval_ticks = " << h.energy_interval_ticks << "\n"
<< "overheat_effect = " << h.overheat_effect.delta_hp << " " << h.overheat_effect.delta_energy << " " << h.overheat_effect.delta_heat << "\n"
<< "ammo_item_id = " << h.ammo_item_id << "\n"
<< "ammo_consume_sec = " << h.ammo_consume_sec << "\n"
<< "durability_shots = " << h.durability_shots << "\n"
<< "durability_loss = " << h.durability_loss << "\n"
<< "model_idle = " << h.model_idle << "\n"
<< "model_fire = " << h.model_fire << "\n"
<< "model_face_fx = " << h.model_face_fx << "\n";
if (!h.sounds.empty())
{
f << "sounds =";
for (const auto& s : h.sounds) f << " " << s;
f << "\n";
}
f << "\n";
}
}
{
std::ofstream f(active_mod_dir / "modules.txt", std::ios::binary);
for (const auto& m : ws.modules)
{
f << "[MODULE]\n"
<< "item_id = " << m.item_id << "\n"
<< "cooldown_sec = " << m.cooldown_sec << "\n"
<< "ammo_item_id = " << m.ammo_item_id << "\n"
<< "ammo_consume_sec = " << m.ammo_consume_sec << "\n"
<< "durability_uses = " << m.durability_uses << "\n"
<< "durability_loss = " << m.durability_loss << "\n"
<< "bonus_core_slots = " << m.bonus_core_slots << "\n"
<< "bonus_hand_slots = " << m.bonus_hand_slots << "\n"
<< "player_scale_mult = " << m.player_scale_mult << "\n"
<< "max_equipped = " << m.max_equipped << "\n"
<< "trigger = " << m.trigger.case_id << " " << m.trigger.op << " " << m.trigger.val1 << " " << m.trigger.val2 << "\n"
<< "action = " << m.action.action_id << " " << m.action.param1 << " " << m.action.param2 << " " << m.action.duration_sec << "\n\n";
}
}
// 9. science.txt & tech.txt
{
std::ofstream f(active_mod_dir / "science.txt", std::ios::binary);
for (const auto& sc : ws.sciences)
{
f << sc.in_item_id << " " << sc.in_count << " " << sc.out_sci_id << " " << sc.out_sci_count << " " << sc.time_sec << "\n";
}
}
{
std::ofstream f(active_mod_dir / "tech.txt", std::ios::binary);
for (const auto& tn : ws.techs)
{
            f << tn.id << " " << EncodeUnderscore(tn.name) << " "
              << tn.pos_x << " " << tn.pos_y << " " << tn.card_scale << " "
              << tn.icon_item_id << " " << tn.parent_tech_id << " " << tn.unlock_recipe_id << " "
              << tn.reqs.size();
            for (const auto& rl : tn.reqs)
            {
                f << " " << rl.type << " " << rl.id << " " << rl.count;
            }
            f << "\n";
        }
    }

    // 10. Сборщик мусора: удаляем неиспользуемые файлы и пустые подпапки из active_mod_dir / "assets"
    std::unordered_set<std::string> usedAssets;
    CollectUsedModAssets(ws, usedAssets);

    std::filesystem::path assetsRoot = active_mod_dir / "assets";
    if (std::filesystem::exists(assetsRoot, ec) && std::filesystem::is_directory(assetsRoot, ec))
    {
        std::vector<std::filesystem::path> allDirs;
        for (auto it = std::filesystem::recursive_directory_iterator(assetsRoot, ec);
             it != std::filesystem::recursive_directory_iterator(); it.increment(ec))
        {
            if (ec) break;
            if (it->is_directory(ec))
            {
                allDirs.push_back(it->path());
            }
            else if (it->is_regular_file(ec))
            {
                std::filesystem::path rel = std::filesystem::relative(it->path(), active_mod_dir, ec);
                std::string relGeneric = rel.generic_u8string();
                bool isProtectedSystemAsset =
                    (relGeneric.compare(0, 12, "assets/drop/") == 0) ||
                    (relGeneric.compare(0, 11, "assets/lab/") == 0) ||
                    (relGeneric.compare(0, 14, "assets/meteor/") == 0) ||
                    (relGeneric == "assets/font.ttf");

                if (!isProtectedSystemAsset && usedAssets.find(relGeneric) == usedAssets.end())
                {
                    std::filesystem::remove(it->path(), ec);
                }
            }
        }
        std::sort(allDirs.begin(), allDirs.end(), [](const std::filesystem::path& a, const std::filesystem::path& b) {
            return a.u8string().size() > b.u8string().size();
        });
        for (const auto& d : allDirs)
        {
            if (std::filesystem::is_empty(d, ec))
            {
                std::filesystem::remove(d, ec);
            }
        }
    }
}

void CollectUsedModAssets(const ModEditorWorkspace& ws, std::unordered_set<std::string>& outUsed)
{
    outUsed.clear();
    auto addPath = [&](const std::string& p) {
        if (p.empty() || p == "none" || p == "NONE") return;
        std::string norm = p;
        std::replace(norm.begin(), norm.end(), '\\', '/');
        outUsed.insert(norm);
    };

    addPath(ws.rules.model_idle);
    addPath(ws.rules.model_hurt);
    addPath(ws.rules.model_move_fwd);
    addPath(ws.rules.model_move_back);
    addPath(ws.rules.model_move_left);
    addPath(ws.rules.model_move_right);
    addPath(ws.rules.model_move_fl);
    addPath(ws.rules.model_move_fr);
    addPath(ws.rules.model_move_bl);
    addPath(ws.rules.model_move_br);
    addPath(ws.rules.model_move_sprint);
    for (const auto& s : ws.rules.hurt_sounds) addPath(s);
    for (const auto& s : ws.rules.hit_soft_sounds) addPath(s);
    for (const auto& s : ws.rules.hit_hard_sounds) addPath(s);

    addPath(ws.theme.menu_title_image);
    addPath(ws.theme.menu_bg_image);
    addPath(ws.theme.button_tex_normal);
    addPath(ws.theme.button_tex_hover);
    addPath(ws.theme.button_tex_disabled);
    addPath(ws.theme.inv_bg_tex);
    addPath(ws.theme.hotbar_bg_tex);
    addPath(ws.theme.equip_panel_bg);
    addPath(ws.theme.equip_tab_btn_tex);
    addPath(ws.theme.equip_core_ring_tex);
    addPath(ws.theme.equip_module_slot_tex);
    addPath(ws.theme.equip_hand_slot_tex);
    addPath(ws.theme.equip_bind_slot_tex);
    addPath(ws.theme.equip_ammo_panel_bg);
    addPath(ws.theme.equip_ammo_slot_tex);

    for (const auto& it : ws.items)
    {
        addPath(it.tex_path);
        addPath(it.drop_tex_path);
        addPath(it.pickup_snd);
        addPath(it.place_snd);
    }
    for (const auto& c : ws.crafts) addPath(c.sound_path);
    for (const auto& m : ws.mobs)
    {
        addPath(m.model_idle);
        addPath(m.model_move);
        addPath(m.sound_aggro);
        addPath(m.sound_death);
        for (int a = 0; a < 3; a++)
        {
            addPath(m.attacks[a].model_path);
            addPath(m.attacks[a].sound_path);
        }
    }
    auto addBld = [&](const std::vector<EdBuildingEntry>& list) {
        for (const auto& b : list)
        {
            addPath(b.model_path);
            addPath(b.model_active_path);
            addPath(b.sound_work);
        }
    };
    addBld(ws.foundations);
    addBld(ws.factories);
    addBld(ws.conveyors);
    addBld(ws.inserters);
    addBld(ws.drills);
    addBld(ws.power_poles);
    addBld(ws.labs);

    for (const auto& tr : ws.turrets)
    {
        addPath(tr.model_base);
        addPath(tr.model_head);
        addPath(tr.sound_fire);
    }
    for (const auto& o : ws.ores)
    {
        addPath(o.tex_3d);
        addPath(o.tex_2d);
    }
    for (const auto& bm : ws.biomes)
    {
        addPath(bm.skybox_path);
        addPath(bm.music_1);
        addPath(bm.music_2);
        addPath(bm.music_3);
    }
    for (const auto& pl : ws.planets) addPath(pl.tex_surface);
    for (const auto& h : ws.hands)
    {
        addPath(h.model_idle);
        addPath(h.model_fire);
        addPath(h.model_face_fx);
        for (const auto& s : h.sounds) addPath(s);
    }
}

void CleanupBrokenReferences(ModEditorWorkspace& ws)

{
auto itemExists = [&](unsigned id) -> bool {
if (id == 0) return true;
for (const auto& it : ws.items) if (it.id == id) return true;
return false;
};
for (auto& c : ws.crafts)
{
if (!itemExists(c.in1_id)) { c.in1_id = 0; c.in1_cnt = 0; }
if (!itemExists(c.in2_id)) { c.in2_id = 0; c.in2_cnt = 0; }
if (!itemExists(c.in3_id)) { c.in3_id = 0; c.in3_cnt = 0; }
if (!itemExists(c.out1_id)) { c.out1_id = 0; c.out1_cnt = 0; }
if (!itemExists(c.out2_id)) { c.out2_id = 0; c.out2_cnt = 0; }
}
for (auto& cf : ws.craft_folders)
{
if (!itemExists(cf.icon_id)) cf.icon_id = 0;
}
for (auto& h : ws.hands)
{
if (!itemExists(h.item_id)) h.item_id = 0;
if (!itemExists(h.ammo_item_id)) h.ammo_item_id = 0;
}
for (auto& m : ws.modules)
{
if (!itemExists(m.item_id)) m.item_id = 0;
if (!itemExists(m.ammo_item_id)) m.ammo_item_id = 0;
}
for (auto& tn : ws.techs)
{
if (!itemExists(tn.icon_item_id)) tn.icon_item_id = 0;
if (tn.parent_tech_id != 0)
{
bool pFound = false;
for (const auto& other : ws.techs) if (other.id == tn.parent_tech_id) { pFound = true; break; }
if (!pFound) tn.parent_tech_id = 0;
}
for (int r = (int)tn.reqs.size() - 1; r >= 0; r--)
{
if (tn.reqs[r].type == 0 && !itemExists(tn.reqs[r].id))
{
tn.reqs.erase(tn.reqs.begin() + r);
}
}
}
}
void ValidateModWorkspace(ModEditorWorkspace& ws)
{
ws.errors.clear();
auto itemExists = [&](unsigned id) -> bool {
if (id == 0) return false;
for (const auto& it : ws.items) if (it.id == id) return true;
return false;
};
// 1. Проверка дубликатов item_id в items.txt
for (size_t i = 0; i < ws.items.size(); i++)
{
for (size_t j = i + 1; j < ws.items.size(); j++)
{
if (ws.items[i].id == ws.items[j].id)
{
ws.errors.push_back({ EditorCategory::ITEMS, (int)j, "item_id",
TextFormat("Дубликат ID предмета #%u", ws.items[j].id) });
}
}
}
// 2. Проверка конфликта item_id между постройками и турелями
std::unordered_map<unsigned, std::string> buildingItemOwners;
auto checkBuildingList = [&](EditorCategory cat, const char* catLabel, const std::vector<EdBuildingEntry>& list) {
for (size_t i = 0; i < list.size(); i++)
{
unsigned iid = list[i].item_id;
if (!itemExists(iid))
{
ws.errors.push_back({ cat, (int)i, "item_id",
TextFormat("%s #%d ссылается на несуществующий item_id #%u", catLabel, list[i].type_id, iid) });
}
else if (buildingItemOwners.count(iid))
{
ws.errors.push_back({ cat, (int)i, "item_id",
TextFormat("Конфликт item_id #%u: уже занят (%s)", iid, buildingItemOwners[iid].c_str()) });
}
else
{
buildingItemOwners[iid] = catLabel;
}
}
};
checkBuildingList(EditorCategory::BLD_FOUNDATIONS, "Фундамент", ws.foundations);
checkBuildingList(EditorCategory::BLD_FACTORIES, "Завод", ws.factories);
checkBuildingList(EditorCategory::BLD_CONVEYORS, "Конвейер", ws.conveyors);
checkBuildingList(EditorCategory::BLD_INSERTERS, "Манипулятор", ws.inserters);
checkBuildingList(EditorCategory::BLD_DRILLS, "Бур", ws.drills);
checkBuildingList(EditorCategory::BLD_POWER_POLES, "ЛЭП", ws.power_poles);
checkBuildingList(EditorCategory::BLD_LABS, "Лаборатория", ws.labs);
for (size_t i = 0; i < ws.turrets.size(); i++)
{
unsigned iid = ws.turrets[i].item_id;
if (!itemExists(iid))
{
ws.errors.push_back({ EditorCategory::TURRETS, (int)i, "item_id",
TextFormat("Турель #%d ссылается на несуществующий item_id #%u", ws.turrets[i].type_id, iid) });
}
else if (buildingItemOwners.count(iid))
{
ws.errors.push_back({ EditorCategory::TURRETS, (int)i, "item_id",
TextFormat("Конфликт item_id #%u: уже занят (%s)", iid, buildingItemOwners[iid].c_str()) });
}
else
{
buildingItemOwners[iid] = "Турель";
}
}
// 3. Проверка ссылок в крафтах, руках и модулях
for (size_t i = 0; i < ws.crafts.size(); i++)
{
if (ws.crafts[i].out1_id == 0 || !itemExists(ws.crafts[i].out1_id))
{
ws.errors.push_back({ EditorCategory::CRAFTS, (int)i, "out1_id",
TextFormat("Крафт #%d: неверный результат out1_id #%u", (int)i + 1, ws.crafts[i].out1_id) });
}
}
for (size_t i = 0; i < ws.hands.size(); i++)
{
if (!itemExists(ws.hands[i].item_id))
{
ws.errors.push_back({ EditorCategory::HANDS, (int)i, "item_id",
TextFormat("Рука #%d: несуществующий item_id #%u", (int)i + 1, ws.hands[i].item_id) });
}
}
for (size_t i = 0; i < ws.modules.size(); i++)
{
if (!itemExists(ws.modules[i].item_id))
{
ws.errors.push_back({ EditorCategory::MODULES, (int)i, "item_id",
TextFormat("Модуль #%d: несуществующий item_id #%u", (int)i + 1, ws.modules[i].item_id) });
}
}
}
bool HandleExplorerFileDrop(ModEditorWorkspace& ws, const std::string& droppedFilePath,
const std::string& targetSlotKey, int expectedAssetKind)
{
std::filesystem::path srcPath = std::filesystem::u8path(droppedFilePath);
if (!std::filesystem::exists(srcPath) || !std::filesystem::is_regular_file(srcPath)) return false;
std::string ext = ToLowerAscii(srcPath.extension().u8string());
// expectedAssetKind: 0 = авто, 1 = 3D, 2 = 2D, 3 = аудио
bool is3d = (ext == ".glb" || ext == ".gltf" || ext == ".obj" || ext == ".iqm" || ext == ".vox" || ext == ".m3d");
bool is2d = (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".tga" || ext == ".gif");
bool isAudio = (ext == ".wav" || ext == ".ogg" || ext == ".mp3" || ext == ".flac");
bool valid = false;
if (expectedAssetKind == 1) valid = is3d;
else if (expectedAssetKind == 2) valid = is2d;
else if (expectedAssetKind == 3) valid = isAudio;
else valid = (is3d || is2d || isAudio);
if (!valid)
{
ws.invalid_format_popup = true;
ws.invalid_format_ext = ext.empty() ? "(без расширения)" : ext;
return false;
}

// Для 2D-картинок предварительно проверяем декодирование байтов через LoadImageFromMemory
if (is2d)
{
std::ifstream chkIn(srcPath, std::ios::binary | std::ios::ate);
bool decodedOk = false;
if (chkIn.is_open())
{
std::streamsize sz = chkIn.tellg();
if (sz > 0 && sz <= 64 * 1024 * 1024)
{
chkIn.seekg(0, std::ios::beg);
std::vector<unsigned char> buf((size_t)sz);
if (chkIn.read(reinterpret_cast<char*>(buf.data()), sz))
{
const char* tryExts[6] = { ext.c_str(), ".png", ".jpg", ".bmp", ".tga", ".gif" };
for (int k = 0; k < 6; k++)
{
Image testImg = LoadImageFromMemory(tryExts[k], buf.data(), (int)buf.size());
if (testImg.data != nullptr)
{
UnloadImage(testImg);
decodedOk = true;
break;
}
}
}
}
}
if (!decodedOk)
{
ws.invalid_format_popup = true;
ws.invalid_format_ext = ext + " (повреждён или неподдерживаемый кодек)";
return false;
}
}
const char* catFolder = "misc";
int objId = ws.selected_index + 1;
switch (ws.active_category)
{
case EditorCategory::GAMERULES:       catFolder = "player"; objId = 0; break;
case EditorCategory::UI_THEME:        catFolder = "ui"; objId = 0; break;
case EditorCategory::ITEMS:           catFolder = "items"; if (ws.selected_index < (int)ws.items.size()) objId = (int)ws.items[ws.selected_index].id; break;
case EditorCategory::CRAFTS:          catFolder = "crafts"; break;
case EditorCategory::MOBS:            catFolder = "mobs"; if (ws.selected_index < (int)ws.mobs.size()) objId = ws.mobs[ws.selected_index].id; break;
case EditorCategory::BLD_FOUNDATIONS: catFolder = "foundations"; if (ws.selected_index < (int)ws.foundations.size()) objId = ws.foundations[ws.selected_index].type_id; break;
case EditorCategory::BLD_FACTORIES:   catFolder = "factories"; if (ws.selected_index < (int)ws.factories.size()) objId = ws.factories[ws.selected_index].type_id; break;
case EditorCategory::BLD_CONVEYORS:   catFolder = "conveyors"; if (ws.selected_index < (int)ws.conveyors.size()) objId = ws.conveyors[ws.selected_index].type_id; break;
case EditorCategory::BLD_INSERTERS:   catFolder = "inserters"; if (ws.selected_index < (int)ws.inserters.size()) objId = ws.inserters[ws.selected_index].type_id; break;
case EditorCategory::BLD_DRILLS:      catFolder = "drills"; if (ws.selected_index < (int)ws.drills.size()) objId = ws.drills[ws.selected_index].type_id; break;
case EditorCategory::BLD_POWER_POLES: catFolder = "power_poles"; if (ws.selected_index < (int)ws.power_poles.size()) objId = ws.power_poles[ws.selected_index].type_id; break;
case EditorCategory::BLD_LABS:        catFolder = "labs"; if (ws.selected_index < (int)ws.labs.size()) objId = ws.labs[ws.selected_index].type_id; break;
case EditorCategory::TURRETS:         catFolder = "turrets"; if (ws.selected_index < (int)ws.turrets.size()) objId = ws.turrets[ws.selected_index].type_id; break;
case EditorCategory::SPACE_ORES:      catFolder = "ores"; if (ws.selected_index < (int)ws.ores.size()) objId = ws.ores[ws.selected_index].ore_id; break;
case EditorCategory::SPACE_PLANETS:   catFolder = "planets"; if (ws.selected_index < (int)ws.planets.size()) objId = ws.planets[ws.selected_index].planet_id; break;
case EditorCategory::HANDS:           catFolder = "hands"; if (ws.selected_index < (int)ws.hands.size()) objId = (int)ws.hands[ws.selected_index].item_id; break;
default: break;
}
static unsigned drop_name_counter = 1;
std::string rawStem = srcPath.stem().u8string();
if (rawStem.empty()) rawStem = targetSlotKey.empty() ? (is3d ? "model" : (is2d ? "tex" : "sound")) : targetSlotKey;

std::string safeStem;
for (size_t i = 0; i < rawStem.size(); )
{
    unsigned char c = (unsigned char)rawStem[i];
    if (c < 0x80)
    {
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))
            safeStem.push_back((char)std::tolower(c));
        else if (safeStem.empty() || safeStem.back() != '_')
            safeStem.push_back('_');
        i += 1;
    }
    else if (c == 0xD0 || c == 0xD1)
    {
        int cp = 0;
        if (i + 1 < rawStem.size())
        {
            unsigned char c2 = (unsigned char)rawStem[i + 1];
            cp = ((c & 0x1F) << 6) | (c2 & 0x3F);
            i += 2;
        }
        else { i += 1; }

        const char* tr = nullptr;
        switch (cp)
        {
            case 0x0410: case 0x0430: tr = "a"; break;
            case 0x0411: case 0x0431: tr = "b"; break;
            case 0x0412: case 0x0432: tr = "v"; break;
            case 0x0413: case 0x0433: tr = "g"; break;
            case 0x0414: case 0x0434: tr = "d"; break;
            case 0x0415: case 0x0435: case 0x0401: case 0x0451: tr = "e"; break;
            case 0x0416: case 0x0436: tr = "zh"; break;
            case 0x0417: case 0x0437: tr = "z"; break;
            case 0x0418: case 0x0438: case 0x0419: case 0x0439: tr = "i"; break;
            case 0x041A: case 0x043A: tr = "k"; break;
            case 0x041B: case 0x043B: tr = "l"; break;
            case 0x041C: case 0x043C: tr = "m"; break;
            case 0x041D: case 0x043D: tr = "n"; break;
            case 0x041E: case 0x043E: tr = "o"; break;
            case 0x041F: case 0x043F: tr = "p"; break;
            case 0x0420: case 0x0440: tr = "r"; break;
            case 0x0421: case 0x0441: tr = "s"; break;
            case 0x0422: case 0x0442: tr = "t"; break;
            case 0x0423: case 0x0443: tr = "u"; break;
            case 0x0424: case 0x0444: tr = "f"; break;
            case 0x0425: case 0x0445: tr = "kh"; break;
            case 0x0426: case 0x0446: tr = "ts"; break;
            case 0x0427: case 0x0447: tr = "ch"; break;
            case 0x0428: case 0x0448: tr = "sh"; break;
            case 0x0429: case 0x0449: tr = "shch"; break;
            case 0x042B: case 0x044B: tr = "y"; break;
            case 0x042D: case 0x044D: tr = "e"; break;
            case 0x042E: case 0x044E: tr = "yu"; break;
            case 0x042F: case 0x044F: tr = "ya"; break;
            default: break;
        }
        if (tr) safeStem += tr;
    }
    else
    {
        i += 1;
    }
}
while (!safeStem.empty() && safeStem.back() == '_') safeStem.pop_back();
while (!safeStem.empty() && safeStem.front() == '_') safeStem.erase(safeStem.begin());
if (safeStem.empty()) safeStem = "asset";
std::string safeFileName = safeStem + "_" + std::to_string(drop_name_counter++) + ext;

std::filesystem::path relDir = std::filesystem::path("assets") / catFolder / std::to_string(objId);
std::filesystem::path dstDir = active_mod_dir / relDir;
std::error_code ec;
std::filesystem::create_directories(dstDir, ec);
std::filesystem::path dstFile = dstDir / std::filesystem::u8path(safeFileName);
std::filesystem::copy_file(srcPath, dstFile, std::filesystem::copy_options::overwrite_existing, ec);
if (ec) return false;
std::string relAssetStr = (relDir / std::filesystem::u8path(safeFileName)).generic_u8string();
// Привязываем относительный путь к целевому слоту текущего объекта
if (ws.active_category == EditorCategory::ITEMS && ws.selected_index < (int)ws.items.size())
{
auto& it = ws.items[ws.selected_index];
if (targetSlotKey == "drop_tex_path") it.drop_tex_path = relAssetStr;
else if (targetSlotKey == "pickup_snd") it.pickup_snd = relAssetStr;
else if (targetSlotKey == "place_snd") it.place_snd = relAssetStr;
else if (is2d) it.tex_path = relAssetStr;
else if (isAudio) it.pickup_snd = relAssetStr;
}
else if (ws.active_category == EditorCategory::MOBS && ws.selected_index < (int)ws.mobs.size())
{
auto& m = ws.mobs[ws.selected_index];
if (targetSlotKey == "model_move") m.model_move = relAssetStr;
else if (targetSlotKey == "sound_aggro") m.sound_aggro = relAssetStr;
else if (targetSlotKey == "sound_death") m.sound_death = relAssetStr;
else if (targetSlotKey == "atk1_model") m.attacks[0].model_path = relAssetStr;
else if (targetSlotKey == "atk1_sound") m.attacks[0].sound_path = relAssetStr;
else if (targetSlotKey == "atk2_model") m.attacks[1].model_path = relAssetStr;
else if (targetSlotKey == "atk2_sound") m.attacks[1].sound_path = relAssetStr;
else if (targetSlotKey == "atk3_model") m.attacks[2].model_path = relAssetStr;
else if (targetSlotKey == "atk3_sound") m.attacks[2].sound_path = relAssetStr;
else if (is3d) m.model_idle = relAssetStr;
else if (isAudio) m.sound_aggro = relAssetStr;
}
else if (ws.active_category == EditorCategory::HANDS && ws.selected_index < (int)ws.hands.size())
{
auto& h = ws.hands[ws.selected_index];
if (targetSlotKey == "model_fire") h.model_fire = relAssetStr;
else if (targetSlotKey == "model_face_fx") h.model_face_fx = relAssetStr;
else if (is3d) h.model_idle = relAssetStr;
else if (isAudio)
{
if (h.sounds.empty()) h.sounds.push_back(relAssetStr);
else h.sounds[0] = relAssetStr;
}
}
else if (ws.active_category == EditorCategory::TURRETS && ws.selected_index < (int)ws.turrets.size())
{
auto& tr = ws.turrets[ws.selected_index];
if (targetSlotKey == "model_head") tr.model_head = relAssetStr;
else if (targetSlotKey == "sound_fire") tr.sound_fire = relAssetStr;
else if (is3d) tr.model_base = relAssetStr;
else if (isAudio) tr.sound_fire = relAssetStr;
}
else if (ws.active_category == EditorCategory::SPACE_PLANETS && ws.selected_index < (int)ws.planets.size())
{
if (is2d) ws.planets[ws.selected_index].tex_surface = relAssetStr;
}
else if (ws.active_category == EditorCategory::SPACE_ORES && ws.selected_index < (int)ws.ores.size())
{
if (targetSlotKey == "tex_2d") ws.ores[ws.selected_index].tex_2d = relAssetStr;
else if (is2d) ws.ores[ws.selected_index].tex_3d = relAssetStr;
}
else if (ws.active_category == EditorCategory::SPACE_BIOMES && ws.selected_index < (int)ws.biomes.size())
{
auto& bm = ws.biomes[ws.selected_index];
if (targetSlotKey == "music_1") bm.music_1 = relAssetStr;
else if (targetSlotKey == "music_2") bm.music_2 = relAssetStr;
else if (targetSlotKey == "music_3") bm.music_3 = relAssetStr;
else if (is2d) bm.skybox_path = relAssetStr;
else if (isAudio) bm.music_1 = relAssetStr;
}

else if (ws.active_category == EditorCategory::UI_THEME)
{
if (targetSlotKey == "menu_title_image") ws.theme.menu_title_image = relAssetStr;
else if (targetSlotKey == "menu_bg_image") ws.theme.menu_bg_image = relAssetStr;
else if (targetSlotKey == "button_tex_normal") ws.theme.button_tex_normal = relAssetStr;
else if (targetSlotKey == "button_tex_hover") ws.theme.button_tex_hover = relAssetStr;
else if (targetSlotKey == "button_tex_disabled") ws.theme.button_tex_disabled = relAssetStr;
else if (targetSlotKey == "inv_bg_tex") ws.theme.inv_bg_tex = relAssetStr;
else if (targetSlotKey == "hotbar_bg_tex") ws.theme.hotbar_bg_tex = relAssetStr;
else if (targetSlotKey == "equip_panel_bg") ws.theme.equip_panel_bg = relAssetStr;
else if (targetSlotKey == "equip_tab_btn_tex") ws.theme.equip_tab_btn_tex = relAssetStr;
else if (targetSlotKey == "equip_core_ring_tex") ws.theme.equip_core_ring_tex = relAssetStr;
else if (targetSlotKey == "equip_module_slot_tex") ws.theme.equip_module_slot_tex = relAssetStr;
else if (targetSlotKey == "equip_hand_slot_tex") ws.theme.equip_hand_slot_tex = relAssetStr;
else if (targetSlotKey == "equip_bind_slot_tex") ws.theme.equip_bind_slot_tex = relAssetStr;
else if (targetSlotKey == "equip_ammo_panel_bg") ws.theme.equip_ammo_panel_bg = relAssetStr;
else if (targetSlotKey == "equip_ammo_slot_tex") ws.theme.equip_ammo_slot_tex = relAssetStr;
}
else
{
auto applyBld = [&](std::vector<EdBuildingEntry>& list) {
if (ws.selected_index >= 0 && ws.selected_index < (int)list.size())
{
if (targetSlotKey == "model_active_path") list[ws.selected_index].model_active_path = relAssetStr;
else if (targetSlotKey == "sound_work") list[ws.selected_index].sound_work = relAssetStr;
else if (is3d) list[ws.selected_index].model_path = relAssetStr;
else if (isAudio) list[ws.selected_index].sound_work = relAssetStr;
}
};
if (ws.active_category == EditorCategory::BLD_FOUNDATIONS) applyBld(ws.foundations);
else if (ws.active_category == EditorCategory::BLD_FACTORIES) applyBld(ws.factories);
else if (ws.active_category == EditorCategory::BLD_CONVEYORS) applyBld(ws.conveyors);
else if (ws.active_category == EditorCategory::BLD_INSERTERS) applyBld(ws.inserters);
else if (ws.active_category == EditorCategory::BLD_DRILLS) applyBld(ws.drills);
else if (ws.active_category == EditorCategory::BLD_POWER_POLES) applyBld(ws.power_poles);
else if (ws.active_category == EditorCategory::BLD_LABS) applyBld(ws.labs);
}
InvalidateEditor2DCacheEntry(relAssetStr);
return true;
}
