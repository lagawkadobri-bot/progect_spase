#include "structurs.hpp"
#include "planets.hpp"
#include "mobs.hpp"
#include "turrets.hpp"
#include "equipment.hpp"
#include <sstream>
#include <ctime>
#include <iomanip>
#include <thread>

extern MobManager mob_manager;
extern TurretManager turret_manager;

std::filesystem::path active_mod_dir;
std::string active_mod_name = "Base";

static std::filesystem::path PathFromUtf8(const std::string& utf8)
{
    return std::filesystem::u8path(utf8);
}

static std::string PathToUtf8(const std::filesystem::path& p)
{
    return p.u8string();
}

static std::string EncodeSpaces(const std::string& s)
{
    std::string out = s.empty() ? "None" : s;
    for (size_t i = 0; i < out.size(); i++)
    {
        if (out[i] == ' ' || out[i] == '\t' || out[i] == '\r' || out[i] == '\n') out[i] = '_';
    }
    return out;
}

static std::string DecodeSpaces(const std::string& s)
{
    std::string out = s;
    for (size_t i = 0; i < out.size(); i++)
    {
        if (out[i] == '_') out[i] = ' ';
    }
    return out;
}

std::vector< std::string > GetAvailableMods()
{
    std::vector< std::string > list;
    std::filesystem::path modsRoot("mods");
    if (!std::filesystem::exists(modsRoot))
    {
        std::filesystem::create_directories(modsRoot);
    }

    for (const auto& entry : std::filesystem::directory_iterator(modsRoot))
    {
        if (entry.is_directory())
        {
            list.push_back(PathToUtf8(entry.path().filename()));
        }
    }
    std::sort(list.begin(), list.end());
    return list;
}

void SelectMod(const std::string& modName)
{
    std::filesystem::path modsRoot("mods");
    std::filesystem::path candidate = modsRoot / PathFromUtf8(modName);
    if (std::filesystem::exists(candidate) && std::filesystem::is_directory(candidate))
    {
        active_mod_dir = candidate;
        active_mod_name = modName;
    }
}

void InitModsSystem()
{
    std::vector< std::string > mods = GetAvailableMods();
    if (mods.empty())
    {
        std::filesystem::path defDir = std::filesystem::path("mods") / PathFromUtf8("Базовая сборка");
        std::filesystem::create_directories(defDir);
        active_mod_dir = defDir;
        active_mod_name = "Базовая сборка";
    }
    else
    {
        SelectMod(mods.front());
    }
}

std::ifstream OpenModConfig(const std::string& filename)
{
    if (!active_mod_dir.empty())
    {
        std::filesystem::path p = active_mod_dir / filename;
        std::ifstream f(p);
        if (f.is_open()) return f;
    }

    std::vector< std::string > mods = GetAvailableMods();
    if (!mods.empty())
    {
        std::filesystem::path fallback = std::filesystem::path("mods") / PathFromUtf8(mods.front()) / filename;
        std::ifstream f(fallback);
        if (f.is_open()) return f;
    }

    return std::ifstream(filename);
}

bool FileExistsUtf8(const std::string& utf8Path)
{
    if (utf8Path.empty()) return false;
    std::error_code ec;
    std::filesystem::path p = PathFromUtf8(utf8Path);
    return std::filesystem::exists(p, ec) && std::filesystem::is_regular_file(p, ec);
}

std::string ResolveModAssetPath(const std::string& relPath)
{
    if (relPath.empty() || relPath == "none" || relPath == "NONE") return "";

    std::filesystem::path rel = PathFromUtf8(relPath);

    if (!active_mod_dir.empty())
    {
        std::filesystem::path modCandidate = active_mod_dir / rel;
        std::string modStr = PathToUtf8(modCandidate);
        if (FileExistsUtf8(modStr)) return modStr;
    }

    if (FileExistsUtf8(relPath)) return relPath;

    std::string upOne = PathToUtf8(std::filesystem::path("..") / rel);
    if (FileExistsUtf8(upOne)) return upOne;

    std::string upTwo = PathToUtf8(std::filesystem::path("../..") / rel);
    if (FileExistsUtf8(upTwo)) return upTwo;

    return "";
}

Texture2D LoadTextureUtf8Safe(const std::string& path, bool genMipmaps, int filter)
{
    if (!FileExistsUtf8(path)) return Texture2D{ 0 };

    std::filesystem::path u8p = PathFromUtf8(path);
    std::ifstream in(u8p, std::ios::binary | std::ios::ate);
    if (!in.is_open()) return Texture2D{ 0 };

    std::streamsize sz = in.tellg();
    if (sz <= 0 || sz > 64 * 1024 * 1024) return Texture2D{ 0 };
    in.seekg(0, std::ios::beg);

    std::vector<unsigned char> buf((size_t)sz);
    if (!in.read(reinterpret_cast<char*>(buf.data()), sz)) return Texture2D{ 0 };

    // Определяем реальный формат по магическим байтам в начале файла
    const char* detectedExt = nullptr;
    if (buf.size() >= 4 && buf[0] == 0x89 && buf[1] == 0x50 && buf[2] == 0x4E && buf[3] == 0x47)
        detectedExt = ".png";
    else if (buf.size() >= 4 && buf[0] == 0x47 && buf[1] == 0x49 && buf[2] == 0x46 && buf[3] == 0x38)
        detectedExt = ".gif";
    else if (buf.size() >= 2 && buf[0] == 0x42 && buf[1] == 0x4D)
        detectedExt = ".bmp";
    else if (buf.size() >= 3 && buf[0] == 0xFF && buf[1] == 0xD8 && buf[2] == 0xFF)
        detectedExt = ".jpg";

    Image img = { 0 };
    if (detectedExt != nullptr)
    {
        img = LoadImageFromMemory(detectedExt, buf.data(), (int)buf.size());
    }

    if (img.data == nullptr)
    {
        std::string ext = u8p.extension().u8string();
        for (size_t i = 0; i < ext.size(); i++) ext[i] = (char)std::tolower((unsigned char)ext[i]);
        if (!ext.empty()) img = LoadImageFromMemory(ext.c_str(), buf.data(), (int)buf.size());
    }

    if (img.data == nullptr)
    {
        static const char* fallbackExts[5] = { ".png", ".jpg", ".bmp", ".tga", ".gif" };
        for (int k = 0; k < 5 && img.data == nullptr; k++)
        {
            img = LoadImageFromMemory(fallbackExts[k], buf.data(), (int)buf.size());
        }
    }

    if (img.data == nullptr) return Texture2D{ 0 };

    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);

    if (tex.id != 0)
    {
        if (genMipmaps)
        {
            GenTextureMipmaps(&tex);
        }
        SetTextureFilter(tex, filter);
    }
    return tex;
}

static std::string BinaryToHex(const std::string& bin)
{
    static const char hexChars[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(bin.size() * 2);
    for (unsigned char c : bin)
    {
        out.push_back(hexChars[(c >> 4) & 0x0F]);
        out.push_back(hexChars[c & 0x0F]);
    }
    return out;
}

static std::string HexToBinary(const std::string& hex)
{
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        return 0;
    };
    std::string out;
    out.reserve(hex.size() / 2);
    for (size_t i = 0; i + 1 < hex.size(); i += 2)
    {
        unsigned char b = (unsigned char)((hexVal(hex[i]) << 4) | hexVal(hex[i + 1]));
        out.push_back((char)b);
    }
    return out;
}

bool SaveGameToFile(const gg& player, const std::string& customName)
{
    std::filesystem::path savesDir("saves");
    if (!std::filesystem::exists(savesDir))
    {
        std::filesystem::create_directories(savesDir);
    }

    std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &now);
#else
    localtime_r(&now, &tmBuf);
#endif

    char dateStr[64] = { 0 };
    std::strftime(dateStr, sizeof(dateStr), "%Y-%m-%d_%H-%M-%S", &tmBuf);

    std::string fileName = customName.empty()
        ? TextFormat("save_%s.txt", dateStr)
        : customName;

    std::filesystem::path fullPath = savesDir / PathFromUtf8(fileName);
    std::ostringstream out;

    // 1. Заголовок
    out << "# HEADER\n";
    out << EncodeSpaces(active_mod_name) << " " << dateStr << " " << (long long)now << "\n\n";

    // 2. Параметры игрока и инвентарь
    out << "# PLAYER\n";
    out << world_seed << "\n";
    out << player.data.xyz.x << " " << player.data.xyz.y << " " << player.data.xyz.z << "\n";
    out << player.data.view_dir.x << " " << player.data.view_dir.y << " " << player.data.view_dir.z << "\n";
    out << player.data.camera.up.x << " " << player.data.camera.up.y << " " << player.data.camera.up.z << "\n";
    out << (int)player.data.hp << " " << player.data.energy << " " << player.data.max_energy << " "
        << player.data.dmg << " " << (int)player.data.sped_crawt << " " << player.inv.hot_id << "\n";
    out << scan_stats.scanned_meteors << " " << scan_stats.scanned_passive_fauna << " " << scan_stats.scanned_aggr_fauna << "\n";

    for (int i = 0; i < 40; i++)
    {
        out << (unsigned)player.inv.bacpac[i].id << " " << (unsigned)player.inv.bacpac[i].predmet << "\n";
    }

    out << "# CRAFT_QUEUE " << potok_cr.size() << "\n";
    for (size_t i = 0; i < potok_cr.size(); i++)
    {
        out << potok_cr[i].recipe_id << " " << potok_cr[i].time << " " << (int)potok_cr[i].count << "\n";
    }

    out << "# EQUIPMENT " << player_equipment.core_slot_count << " " << player_equipment.hand_slot_count << " " << player_equipment.ammo_slots.size() << "\n";
    for (int c = 0; c < player_equipment.core_slot_count; c++)
    {
        const slot& s = player_equipment.core_slots[c].item;
        out << "CORE " << (unsigned)s.id << " " << (unsigned)s.predmet << "\n";
    }
    for (int h = 0; h < player_equipment.hand_slot_count; h++)
    {
        const EquippedHandSlot& hs = player_equipment.hand_slots[h];
        out << "HAND " << (unsigned)hs.item.id << " " << (unsigned)hs.item.predmet << " "
            << hs.bind.code << " " << (hs.bind.is_mouse ? 1 : 0) << "\n";
    }
    for (size_t a = 0; a < player_equipment.ammo_slots.size(); a++)
    {
        const AmmoReserveSlot& am = player_equipment.ammo_slots[a];
        out << "AMMO " << am.required_item_id << " " << (unsigned)am.stored.id << " " << (unsigned)am.stored.predmet << "\n";
    }

    // 3. Древо технологий и очередь исследований
    out << "\n# TECH_QUEUE " << research_queue.size() << "\n";
    for (size_t i = 0; i < research_queue.size(); i++) out << research_queue[i] << " ";
    out << "\n";

    out << "# TECH_TREE " << tech_tree.size() << "\n";
    for (size_t i = 0; i < tech_tree.size(); i++)
    {
        const TechNode& tn = tech_tree[i];
        out << tn.id << " " << (tn.completed ? 1 : 0) << " " << tn.req_lines.size();
        for (size_t r = 0; r < tn.req_lines.size(); r++)
        {
            out << " " << tn.req_lines[r].current;
        }
        out << "\n";
    }

    // 4. Платформы (BuildGrids) и все постройки внутри каждой платформы
    out << "\n# BUILD_GRIDS " << world_grids.size() << "\n";
    for (const auto& gPair : world_grids)
    {
        const BuildGrid& g = gPair.second;
        out << "\n# GRID_BEGIN " << g.id << " "
            << g.origin.x << " " << g.origin.y << " " << g.origin.z << " "
            << g.rotation.x << " " << g.rotation.y << " " << g.rotation.z << " " << g.rotation.w << " "
            << g.planet_id << " " << (g.on_planet ? 1 : 0) << "\n";

        out << "# FOUNDATIONS " << g.foundations.size() << "\n";
        for (const auto& f : g.foundations)
        {
            out << f.first.x << " " << f.first.y << " " << f.first.z << " " << f.second.type_id << " " << f.second.pillar_height << "\n";
        }

        out << "# POWER_POLES " << g.power_poles.size() << "\n";
        for (const auto& p : g.power_poles)
        {
            out << p.first.x << " " << p.first.y << " " << p.first.z << " " << p.second.type_id << "\n";
        }

        out << "# POWER_GRIDS " << g.power_grids.size() << "\n";
        for (size_t i = 1; i < g.power_grids.size(); i++)
        {
            GridPos repPos = { 0, 0, 0 };
            bool foundPole = false;
            for (const auto& pole : g.power_poles)
            {
                if (pole.second.net_id == i)
                {
                    repPos = pole.first;
                    foundPole = true;
                    break;
                }
            }
            if (foundPole)
            {
                out << repPos.x << " " << repPos.y << " " << repPos.z << " "
                    << g.power_grids[i].reserve << " " << (g.power_grids[i].powered ? 1 : 0) << "\n";
            }
        }

        out << "# BLOCKS " << g.blocks.size() << "\n";
        for (const auto& p : g.blocks)
        {
            const bloks& b = p.second;
            out << p.first.x << " " << p.first.y << " " << p.first.z << " "
                << b.get_type() << " " << (int)b.in1 << " " << (int)b.in2 << " " << (int)b.in3 << " "
                << (unsigned)b.out1_slot.id << " " << (unsigned)b.out1_slot.predmet << " "
                << (unsigned)b.out2_slot.id << " " << (unsigned)b.out2_slot.predmet << " "
                << b.get_time_left() << " " << (b.is_active() ? 1 : 0) << " "
                << (int)(b.dir & 0x03) << "\n";
        }

        out << "# CONVEYORS " << g.conveyors.size() << "\n";
        for (const auto& p : g.conveyors)
        {
            const conv_handle& h = p.second;
            const conv_payload& pl = (h.pool_idx < g.conv_pool.size()) ? g.conv_pool[h.pool_idx] : conv_payload{};
            out << p.first.x << " " << p.first.y << " " << p.first.z << " "
                << h.type_id << " " << h.dir << " " << h.roll << " " << h.connected << " "
                << pl.s1 << " " << pl.s2 << " " << pl.s3 << " " << pl.s4 << " "
                << pl.timer_lane1 << " " << pl.timer_lane2 << " " << pl.hp << "\n";
        }

        out << "# INSERTERS " << g.inserters.size() << "\n";
        for (const auto& p : g.inserters)
        {
            const inserter_node& ins = p.second;
            out << p.first.x << " " << p.first.y << " " << p.first.z << " "
                << ins.type_id << " " << (int)ins.dir << " " << (int)ins.roll << " "
                << ins.filter_on << " " << ins.moving << " " << ins.item_id << " "
                << (int)ins.count << " " << ins.timer << "\n";
        }

        out << "# DRILLS " << g.drills.size() << "\n";
        for (const auto& p : g.drills)
        {
            const drill_node& d = p.second;
            out << p.first.x << " " << p.first.y << " " << p.first.z << " "
                << d.type_id << " " << (int)d.dir << " " << d.timer << " " << d.current_reach;
            for (int s = 0; s < 5; s++)
            {
                out << " " << d.storage[s].id << " " << d.storage[s].count;
            }
            out << "\n";
        }

        out << "# LABS " << g.science_labs.size() << "\n";
        for (const auto& p : g.science_labs)
        {
            const lab_node& l = p.second;
            out << p.first.x << " " << p.first.y << " " << p.first.z << " "
                << l.type_id << " " << (unsigned)l.in_slot.id << " " << (unsigned)l.in_slot.predmet << " "
                << l.timer << " " << (l.is_researching ? 1 : 0) << "\n";
        }

        out << "# GRID_END\n";
    }

    // 5. Мир (посещённые чанки, изменённые метеориты, метки, дроп)
    out << "\n# VISITED_CHUNKS " << visited_chunks.size() << "\n";
    for (const GridPos& ch : visited_chunks)
    {
        out << ch.x << " " << ch.y << " " << ch.z << "\n";
    }

    out << "\n# MODIFIED_METEORS " << modified_meteors.size() << "\n";
    for (const auto& p : modified_meteors)
    {
        const KnownMeteor& km = p.second;
        out << km.pos.x << " " << km.pos.y << " " << km.pos.z << " "
            << km.hp << " " << km.radius << " " << km.ore_idx << " " << (km.scanned ? 1 : 0) << "\n";
    }
out << "\n# MARKERS " << map_markers.size() << "\n";
for (size_t i = 0; i < map_markers.size(); i++)
{
const MapMarker& mk = map_markers[i];
out << mk.pos.x << " " << mk.pos.y << " " << mk.pos.z << " "
<< (int)mk.color.r << " " << (int)mk.color.g << " " << (int)mk.color.b << " " << (int)mk.color.a << " "
<< (mk.track_on_hud ? 1 : 0) << " " << EncodeSpaces(mk.text) << "\n";
}
out << "\n# DROPS " << droped.size() << "\n";
for (size_t i = 0; i < droped.size(); i++)
{
out << droped[i].xyz.x << " " << droped[i].xyz.y << " " << droped[i].xyz.z << " "
<< (unsigned)droped[i].slote.id << " " << (unsigned)droped[i].slote.predmet << "\n";
}

for (size_t p = 0; p < world_planets.size(); p++)
{
    std::ostringstream terrainBinStream(std::ios::binary);
    SavePlanetTerrainMods(world_planets[p], terrainBinStream);
    std::string rawTerrainBytes = terrainBinStream.str();
    if (!rawTerrainBytes.empty())
    {
        out << "\n# PLANET_TERRAIN_RLE " << world_planets[p].id << "\n";
        out << BinaryToHex(rawTerrainBytes) << "\n";
    }

    if (!world_planets[p].removed_ores.empty())
    {
        out << "\n# PLANET_ORES_REMOVED " << world_planets[p].id << " " << world_planets[p].removed_ores.size() << "\n";
        for (uint32_t nid : world_planets[p].removed_ores)
        {
            out << nid << "\n";
        }
    }
}

const std::vector<MobInstance>& activeMobs = mob_manager.GetActiveMobs();
out << "\n# MOBS " << activeMobs.size() << "\n";
for (size_t i = 0; i < activeMobs.size(); i++)
{
    const MobInstance& m = activeMobs[i];
    out << m.type_id << " " << m.uid << " " << m.summoner_uid << " "
        << m.pos.x << " " << m.pos.y << " " << m.pos.z << " "
        << m.vel.x << " " << m.vel.y << " " << m.vel.z << " "
        << m.forward.x << " " << m.forward.y << " " << m.forward.z << " "
        << m.up.x << " " << m.up.y << " " << m.up.z << " "
        << m.orientation.x << " " << m.orientation.y << " " << m.orientation.z << " " << m.orientation.w << " "
        << m.hp << " " << (int)m.state << " "
        << m.spawn_pos.x << " " << m.spawn_pos.y << " " << m.spawn_pos.z << " "
        << m.planet_id << "\n";
}

const auto& allTurrets = turret_manager.GetAllTurrets();
out << "\n# TURRETS " << allTurrets.size() << "\n";
for (size_t i = 0; i < allTurrets.size(); i++)
{
    const TurretInstance& t = allTurrets[i];
    out << t.uid << " " << t.type_id << " " << t.grid_id << " "
        << t.anchor.x << " " << t.anchor.y << " " << t.anchor.z << " "
        << (int)t.rotation << " " << t.hp << " " << t.ammo_count << " "
        << (int)static_cast<uint8_t>(t.target_mode) << " "
        << t.yaw_rad << " " << t.pitch_rad << "\n";
}

std::string serializedData = out.str();
std::thread([fullPath, payload = std::move(serializedData)]() {
    std::ofstream fileOut(fullPath, std::ios::binary);
    if (fileOut.is_open())
    {
        fileOut.write(payload.data(), (std::streamsize)payload.size());
        fileOut.close();
    }
}).detach();

return true;
}
void UpdateAutoSaveTimer(const gg& player)
{
static float autoSaveAccum = 0.0f;
static int autoSaveSlot = 1;
autoSaveAccum += GetFrameTime();
if (autoSaveAccum >= 600.0f)
{
autoSaveAccum = 0.0f;
SaveGameToFile(player, TextFormat("autosave_%d.txt", autoSaveSlot));
autoSaveSlot++;
if (autoSaveSlot > 3) autoSaveSlot = 1;
}
}
std::vector< SaveFileInfo > GetSaveFilesList()
{
std::vector< SaveFileInfo > list;
std::filesystem::path savesDir("saves");
if (!std::filesystem::exists(savesDir)) return list;
for (const auto& entry : std::filesystem::directory_iterator(savesDir))
{
if (!entry.is_regular_file() || entry.path().extension() != ".txt") continue;
std::ifstream in(entry.path());
if (!in.is_open()) continue;
std::string line;
while (std::getline(in, line))
{
if (line.empty() || line == "#") continue;
std::istringstream iss(line);
std::string modToken, dateToken;
long long ts = 0;
if (iss >> modToken >> dateToken >> ts)
{
SaveFileInfo info;
info.filepath = entry.path();
info.filename = PathToUtf8(entry.path().stem());
info.mod_name = DecodeSpaces(modToken);
info.date_str = DecodeSpaces(dateToken);
info.timestamp = ts;
info.mod_mismatch = (info.mod_name != active_mod_name);
list.push_back(info);
break;
}
}
}
std::sort(list.begin(), list.end(), [](const SaveFileInfo& a, const SaveFileInfo& b) {
return a.timestamp > b.timestamp;
});
return list;
}
bool LoadGameFromFile(const std::filesystem::path& filepath, gg& player)
{
std::ifstream in(filepath);
if (!in.is_open()) return false;
std::vector< std::string > lines;
std::string line;
while (std::getline(in, line))
{
size_t f = line.find_first_not_of(" \t\r\n");
if (f == std::string::npos) continue;
if (line[f] == '#') continue;
lines.push_back(line.substr(f));
}
in.close();
if (lines.size() < 7) return false;
ResetWorldForNewGame(player);
player.ApplyRulesDefaults();
player.reset_physics();
mob_manager.ClearAllMobs();
turret_manager.ClearAllTurrets();
visited_chunks.clear();
modified_meteors.clear();
for (int s = 0; s < NUM_SHARDS; s++)
{
shards[s].chunks.clear();
shards[s].dirty = true;
}
 
size_t idx = 1; // Пропускаем строку заголовка
world_seed = std::stoi(lines[idx++]);
{
std::istringstream iss(lines[idx++]);
iss >> player.data.xyz.x >> player.data.xyz.y >> player.data.xyz.z;
}
{
std::istringstream iss(lines[idx++]);
iss >> player.data.view_dir.x >> player.data.view_dir.y >> player.data.view_dir.z;
}
{
std::istringstream iss(lines[idx++]);
iss >> player.data.camera.up.x >> player.data.camera.up.y >> player.data.camera.up.z;
}
{
std::istringstream iss(lines[idx++]);
int hp = gamerules.start_hp, spdC = 1;
iss >> hp >> player.data.energy >> player.data.max_energy >> player.data.dmg >> spdC >> player.inv.hot_id;
player.max_hp = std::max(1, gamerules.start_hp);
player.data.hp = std::clamp(hp, 0, player.max_hp);
player.data.sped_crawt = (uint8_t)spdC;
}
{
std::istringstream iss(lines[idx++]);
iss >> scan_stats.scanned_meteors >> scan_stats.scanned_passive_fauna >> scan_stats.scanned_aggr_fauna;
}
for (int i = 0; i < 40 && idx < lines.size(); i++)
{
std::istringstream iss(lines[idx++]);
unsigned id = 0, cnt = 0;
iss >> id >> cnt;
player.inv.bacpac[i] = slot(id, (uint8_t)cnt);
}
struct SavedGridState { GridPos anchor; float reserve; bool powered; };
std::vector< SavedGridState > savedGrids;
BuildGrid curGrid;
bool inGridBlock = false;
int currentPlanetSectionId = -1;
size_t loadedCoreCursor = 0;
size_t loadedHandCursor = 0;
in.open(filepath);
std::string section;
while (std::getline(in, line))
{
size_t f = line.find_first_not_of(" \t\r\n");
if (f == std::string::npos) continue;
std::string trimmed = line.substr(f);
if (trimmed[0] == '#')
{
std::istringstream hss(trimmed.substr(1));
hss >> section;
if (section == "PLANET_TERRAIN_RLE" || section == "PLANET_ORES_REMOVED")
{
    currentPlanetSectionId = -1;
    hss >> currentPlanetSectionId;
}
if (section == "EQUIPMENT")
{
loadedCoreCursor = 0;
loadedHandCursor = 0;
int savedCoreCnt = gamerules.start_core_slots;
int savedHandCnt = gamerules.start_hand_slots;
size_t savedAmmoCnt = 0;
if (hss >> savedCoreCnt >> savedHandCnt)
{
hss >> savedAmmoCnt;
player_equipment.ResizeSlots(savedCoreCnt, savedHandCnt);
for (auto& cs : player_equipment.core_slots) cs.item = { 0, 0 };
for (auto& hs : player_equipment.hand_slots) hs.item = { 0, 0 };
player_equipment.ammo_slots.clear();
}
}
else if (section == "TECH_QUEUE")
{
int qCnt = 0;
hss >> qCnt;
if (qCnt > 0 && std::getline(in, line))
{
std::istringstream qss(line);
for (int q = 0; q < qCnt; q++)
{
unsigned tid = 0;
if (qss >> tid) research_queue.push_back(tid);
}
}
}
else if (section == "GRID_BEGIN")
{
curGrid = BuildGrid{};
savedGrids.clear();
int onPl = 0;
hss >> curGrid.id
>> curGrid.origin.x >> curGrid.origin.y >> curGrid.origin.z
>> curGrid.rotation.x >> curGrid.rotation.y >> curGrid.rotation.z >> curGrid.rotation.w
>> curGrid.planet_id >> onPl;
curGrid.on_planet = (onPl != 0);
inGridBlock = true;
}
else if (section == "GRID_END" && inGridBlock)
{
rebuild_power_networks(curGrid);
for (const auto& sg : savedGrids)
{
auto pIt = curGrid.power_poles.find(sg.anchor);
if (pIt != curGrid.power_poles.end())
{
uint32_t actualNetId = pIt->second.net_id;
if (actualNetId > 0 && actualNetId < curGrid.power_grids.size())
{
curGrid.power_grids[actualNetId].reserve = sg.reserve;
curGrid.power_grids[actualNetId].powered = sg.powered;
}
}
}
for (auto& pair : curGrid.power_poles)
{
uint32_t nid = pair.second.net_id;
pair.second.has_power = (nid > 0 && nid < curGrid.power_grids.size()) ? curGrid.power_grids[nid].powered : false;
}
for (auto& pair : curGrid.blocks)
{
pair.second.set_grid_id(curGrid.id);
const bloks_const_data* info = pair.second.get_info();
BlockSize sz = info ? info->get_size() : BlockSize{ 1, 1, 1 };
uint32_t nid = 0;
bool dummyPwr = false;
attach_building_to_power(curGrid, pair.first, sz, 0, false, nid, dummyPwr);
bool isPowered = (nid > 0 && nid < curGrid.power_grids.size()) ? curGrid.power_grids[nid].powered : false;
pair.second.set_power_state(nid, isPowered);
}
ping_unconnected_conveyors(curGrid);
if (curGrid.id >= next_build_grid_id) next_build_grid_id = curGrid.id + 1;
world_grids.emplace(curGrid.id, std::move(curGrid));
inGridBlock = false;
}
continue;
}
std::istringstream iss(trimmed);
if (section == "EQUIPMENT")
{
std::string kind;
if (iss >> kind)
{
if (kind == "CORE")
{
unsigned id = 0, cnt = 0;
if (iss >> id >> cnt)
{
if (loadedCoreCursor < player_equipment.core_slots.size())
{
player_equipment.core_slots[loadedCoreCursor].item = slot(id, (uint16_t)cnt);
loadedCoreCursor++;
}
}
}
else if (kind == "HAND")
{
unsigned id = 0, cnt = 0;
int bCode = -1, bMouse = 0;
if (iss >> id >> cnt >> bCode >> bMouse)
{
if (loadedHandCursor < player_equipment.hand_slots.size())
{
player_equipment.hand_slots[loadedHandCursor].item = slot(id, (uint16_t)cnt);
player_equipment.hand_slots[loadedHandCursor].bind = { bCode, bMouse != 0 };
loadedHandCursor++;
}
}
}
else if (kind == "AMMO")
{
unsigned reqId = 0, stId = 0, stCnt = 0;
if (iss >> reqId >> stId >> stCnt)
{
AmmoReserveSlot am;
am.required_item_id = reqId;
am.stored = slot(stId, (uint16_t)stCnt);
player_equipment.ammo_slots.push_back(am);
}
}
}
}
else if (section == "CRAFT_QUEUE")
{
out_data od;
int cnt = 1;
if (iss >> od.recipe_id >> od.time >> cnt && od.recipe_id < cr.size())
{
od.count = (uint16_t)std::max(0, cnt);
od.out1 = cr[od.recipe_id].out1;
od.out2 = cr[od.recipe_id].out2;
potok_cr.push_back(od);
}
}
else if (section == "TECH_TREE")
{
unsigned tid = 0, reqCnt = 0;
int comp = 0;
if (iss >> tid >> comp >> reqCnt)
{
for (size_t t = 0; t < tech_tree.size(); t++)
{
if (tech_tree[t].id == tid)
{
tech_tree[t].completed = (comp != 0);
for (unsigned r = 0; r < reqCnt && r < tech_tree[t].req_lines.size(); r++)
{
iss >> tech_tree[t].req_lines[r].current;
}
break;
}
}
}
}
else if (section == "FOUNDATIONS" && inGridBlock)
{
    GridPos gp;
    uint32_t tid = 0;
    float pH = 0.0f;
    if (iss >> gp.x >> gp.y >> gp.z >> tid && tid < foundation_types.size())
    {
        if (!(iss >> pH)) pH = 0.0f;
        foundation_node fn;
        fn.type_id = tid;
        fn.pillar_height = pH;
        curGrid.foundations.emplace(gp, fn);
    }
}
else if (section == "POWER_POLES" && inGridBlock)
{
GridPos gp;
uint32_t tid = 0;
if (iss >> gp.x >> gp.y >> gp.z >> tid && tid < power_types.size())
{
power_node pn;
pn.type_id = tid;
curGrid.power_poles.emplace(gp, pn);
}
}
else if (section == "POWER_GRIDS" && inGridBlock)
{
GridPos gp;
float res = 0.0f;
int pwr = 0;
if (iss >> gp.x >> gp.y >> gp.z >> res >> pwr)
{
savedGrids.push_back({ gp, res, pwr != 0 });
}
}
else if (section == "BLOCKS" && inGridBlock)
{
GridPos gp;
unsigned tid = 0, o1id = 0, o1c = 0, o2id = 0, o2c = 0;
int i1 = 0, i2 = 0, i3 = 0, act = 0, bDir = 0;
float tLeft = 0.0f;
if (iss >> gp.x >> gp.y >> gp.z >> tid >> i1 >> i2 >> i3 >> o1id >> o1c >> o2id >> o2c >> tLeft >> act)
{
if (!(iss >> bDir)) bDir = 0;
if (tid < blocks_id.size())
{
bloks b(tid);
b.set_grid_id(curGrid.id);
b.dir = (uint8_t)(bDir & 0x03);
b.in1 = (uint16_t)std::clamp(i1, 0, 65535);
b.in2 = (uint16_t)std::clamp(i2, 0, 65535);
b.in3 = (uint16_t)std::clamp(i3, 0, 65535);
b.out1_slot = slot(o1id, (uint16_t)std::min(o1c, 65535u));
b.out2_slot = slot(o2id, (uint16_t)std::min(o2c, 65535u));
b.restore_craft_state(tLeft, act != 0);
curGrid.blocks.emplace(gp, b);
}
}
}
else if (section == "CONVEYORS" && inGridBlock)
{
GridPos gp;
uint32_t tid = 0, dir = 0, roll = 0, conn = 0;
conv_payload pl{};
if (iss >> gp.x >> gp.y >> gp.z >> tid >> dir >> roll >> conn >> pl.s1 >> pl.s2 >> pl.s3 >> pl.s4 >> pl.timer_lane1 >> pl.timer_lane2)
{
unsigned savedHp = 0;
if (iss >> savedHp)
{
pl.hp = (uint16_t)std::min(savedHp, 65535u);
}
if (tid < conv_types.size())
{
conv_handle h;
h.pool_idx = (uint32_t)curGrid.conv_pool.size();
h.type_id = tid;
h.dir = dir & 0x07;
h.roll = roll & 0x03;
h.connected = conn & 0x01;
curGrid.conv_pool.push_back(pl);
curGrid.conveyors.emplace(gp, h);
}
}
}
else if (section == "INSERTERS" && inGridBlock)
{
GridPos gp;
uint32_t tid = 0, fOn = 0, mov = 0, itId = 0;
int dir = 0, roll = 0, cnt = 0;
float tmr = 0.0f;
if (iss >> gp.x >> gp.y >> gp.z >> tid >> dir >> roll >> fOn >> mov >> itId >> cnt >> tmr)
{
if (tid < inserter_types.size())
{
inserter_node ins;
ins.type_id = tid;
ins.dir = (uint8_t)dir;
ins.roll = (uint8_t)roll;
ins.filter_on = fOn & 1;
ins.moving = mov & 1;
ins.item_id = itId;
ins.count = (int8_t)cnt;
ins.timer = tmr;
curGrid.inserters.emplace(gp, ins);
}
}
}
else if (section == "DRILLS" && inGridBlock)
{
GridPos gp;
uint32_t tid = 0;
int dir = 0;
float tmr = 0.0f, reach = 0.0f;
if (iss >> gp.x >> gp.y >> gp.z >> tid >> dir >> tmr >> reach && tid < drill_types.size())
{
drill_node d;
d.type_id = tid;
d.dir = (uint8_t)dir;
d.timer = tmr;
d.current_reach = reach;
for (int s = 0; s < 5; s++)
{
iss >> d.storage[s].id >> d.storage[s].count;
}
curGrid.drills.emplace(gp, d);
}
}
else if (section == "LABS" && inGridBlock)
{
GridPos gp;
uint32_t tid = 0;
unsigned inId = 0, inCnt = 0;
float tmr = 0.0f;
int res = 0;
if (iss >> gp.x >> gp.y >> gp.z >> tid >> inId >> inCnt >> tmr >> res && tid < lab_types.size())
{
lab_node l;
l.type_id = tid;
l.in_slot = slot(inId, (uint8_t)inCnt);
l.timer = tmr;
l.is_researching = (res != 0);
curGrid.science_labs.emplace(gp, l);
}
}
else if (section == "VISITED_CHUNKS")
{
    GridPos ch;
    if (iss >> ch.x >> ch.y >> ch.z)
    {
        visited_chunks.insert(ch);
    }
}
else if (section == "MODIFIED_METEORS")
{
    KnownMeteor km;
    int sc = 0;
    if (iss >> km.pos.x >> km.pos.y >> km.pos.z >> km.hp >> km.radius >> km.ore_idx >> sc)
    {
        km.scanned = (sc != 0);
        modified_meteors.emplace(km.pos, km);
    }
}
else if (section == "MARKERS")
{
MapMarker mk;
int r = 255, g = 215, b = 0, a = 255, trk = 1;
std::string rawTxt;
if (iss >> mk.pos.x >> mk.pos.y >> mk.pos.z >> r >> g >> b >> a >> trk >> rawTxt)
{
mk.color = { (unsigned char)r, (unsigned char)g, (unsigned char)b, (unsigned char)a };
mk.track_on_hud = (trk != 0);
TextCopy(mk.text, DecodeSpaces(rawTxt).c_str());
map_markers.push_back(mk);
}
}
else if (section == "DROPS")
{
    Vector3 dp;
    unsigned id = 0, cnt = 0;
    if (iss >> dp.x >> dp.y >> dp.z >> id >> cnt)
    {
        droped.push_back(drop(dp, slot(id, (uint8_t)cnt)));
    }
}
else if (section == "PLANET_REMOVED")
{
    // Секция устарела после обновления структуры PlanetData — безопасно пропускаем при загрузке старых сейвов
}
else if (section == "PLANET_TERRAIN_RLE")
{
    std::string hexPayload;
    if (iss >> hexPayload && !hexPayload.empty())
    {
        std::string binBytes = HexToBinary(hexPayload);
        std::istringstream binIn(binBytes, std::ios::binary);
        for (size_t p = 0; p < world_planets.size(); p++)
        {
            if (currentPlanetSectionId == -1 || (int)world_planets[p].id == currentPlanetSectionId)
            {
                LoadPlanetTerrainMods(world_planets[p], binIn);
                break;
            }
        }
    }
}
else if (section == "PLANET_ORES_REMOVED")
{
    uint32_t nid = 0;
    if (iss >> nid)
    {
        for (size_t p = 0; p < world_planets.size(); p++)
        {
            if (currentPlanetSectionId == -1 || (int)world_planets[p].id == currentPlanetSectionId)
            {
                world_planets[p].removed_ores.insert(nid);
            }
        }
    }
}
else if (section == "MOBS")
{
    int typeId = 0, hp = 100, stateInt = 0, planetId = -1;
    uint64_t savedUid = 0, savedSummonerUid = 0;
    Vector3 pos{ 0.0f, 0.0f, 0.0f }, vel{ 0.0f, 0.0f, 0.0f };
    Vector3 fwd{ 1.0f, 0.0f, 0.0f }, up{ 0.0f, 1.0f, 0.0f }, spawnPos{ 0.0f, 0.0f, 0.0f };
    Quaternion orient{ 0.0f, 0.0f, 0.0f, 1.0f };

    if (iss >> typeId >> savedUid >> savedSummonerUid
            >> pos.x >> pos.y >> pos.z
            >> vel.x >> vel.y >> vel.z
            >> fwd.x >> fwd.y >> fwd.z
            >> up.x >> up.y >> up.z
            >> orient.x >> orient.y >> orient.z >> orient.w
            >> hp >> stateInt
            >> spawnPos.x >> spawnPos.y >> spawnPos.z
            >> planetId)
    {
        uint64_t spawnedUid = mob_manager.SpawnMob(typeId, pos, savedSummonerUid, savedUid);
        if (spawnedUid != 0)
        {
            auto& mobs = mob_manager.GetActiveMobsMutable();
            if (!mobs.empty())
            {
                MobInstance& m = mobs.back();
                m.pos = pos;
                m.vel = vel;
                m.forward = fwd;
                m.up = up;
                m.orientation = orient;
                m.hp = hp;
                m.state = static_cast<MobAIState>(stateInt);
                m.spawn_pos = spawnPos;
                m.planet_id = planetId;
            }
        }
    }
}
else if (section == "TURRETS")
{
    TurretInstance t;
    int rotInt = 0, modeInt = 0;
    if (iss >> t.uid >> t.type_id >> t.grid_id
            >> t.anchor.x >> t.anchor.y >> t.anchor.z
            >> rotInt >> t.hp >> t.ammo_count >> modeInt
            >> t.yaw_rad >> t.pitch_rad)
    {
        t.rotation = (uint8_t)(rotInt & 0x03);
        t.target_mode = static_cast<TurretTargetMode>(modeInt);
        turret_manager.RestoreTurret(t);
    }
}
}
in.close();
for (const auto& gPair : world_grids)
{
    turret_manager.SyncPowerWithGrid(gPair.first);
}
sync_unlocked_recipes();
{
std::vector<slot> equipOverflow;
player_equipment.RecalculateConstantModules(&equipOverflow);
player_equipment.SyncAmmoSlotsWithEquipment(equipOverflow);
for (const slot& ov : equipOverflow)
{
if (ov.id != 0 && ov.predmet > 0) droped.push_back(drop(player.data.xyz, ov));
}
}
player.reset_physics();

if (std::isnan(player.data.xyz.x) || std::isnan(player.data.xyz.y) || std::isnan(player.data.xyz.z) ||
    std::isinf(player.data.xyz.x) || std::isinf(player.data.xyz.y) || std::isinf(player.data.xyz.z))
{
    player.data.xyz = { 0.0f, 2.0f, 0.0f };
}
if (Vector3LengthSqr(player.data.view_dir) <= 0.0001f ||
    std::isnan(player.data.view_dir.x) || std::isnan(player.data.view_dir.y) || std::isnan(player.data.view_dir.z))
{
    player.data.view_dir = { 0.0f, 0.0f, 1.0f };
}
else
{
    player.data.view_dir = Vector3Normalize(player.data.view_dir);
}

player.data.camera.position = player.data.xyz;
player.data.camera.target = Vector3Add(player.data.xyz, player.data.view_dir);
SpawnMeteors(player.data.xyz, true);
return true;
}
