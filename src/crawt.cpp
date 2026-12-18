#include "structurs.hpp"
#include "equipment.hpp"
#include <sstream>

std::vector<crawt> cr;
std::vector<out_data> potok_cr;
std::vector<CraftFolder> craft_folders;

static std::unordered_map<std::string, Sound> cached_craft_sounds;

void UnloadCraftSoundsCache()
{
    for (auto& kv : cached_craft_sounds)
    {
        if (kv.second.frameCount > 0)
        {
            UnloadSound(kv.second);
        }
    }
    cached_craft_sounds.clear();
}

void see()
{
    UnloadCraftSoundsCache();
    cr.clear();
    std::ifstream file = OpenModConfig("crawt.txt");

    if (!file.is_open()) return;

    std::string line;
    while (std::getline(file, line))
    {
        size_t f = line.find_first_not_of(" \t\r\n");
        if (f == std::string::npos) continue;
        if (line[f] == '#' || line.compare(f, 2, "//") == 0) continue;

        std::istringstream iss(line);
        unsigned in1_id = 0, in1_cnt = 0;
        unsigned in2_id = 0, in2_cnt = 0;
        unsigned in3_id = 0, in3_cnt = 0;
        unsigned out1_id = 0, out1_cnt = 0;
        unsigned out2_id = 0, out2_cnt = 0;
        unsigned t = 10;

        if (!(iss >> in1_id >> in1_cnt >> in2_id >> in2_cnt >> in3_id >> in3_cnt
                  >> out1_id >> out1_cnt >> out2_id >> out2_cnt >> t))
        {
            continue;
        }

        crawt r;
        r.in1 = slot(in1_id, (uint8_t)in1_cnt);
        r.in2 = slot(in2_id, (uint8_t)in2_cnt);
        r.in3 = slot(in3_id, (uint8_t)in3_cnt);
        r.out1 = slot(out1_id, (uint8_t)out1_cnt);
        r.out2 = slot(out2_id, (uint8_t)out2_cnt);
        r.time = (t > 0) ? t : 1;
        r.unlocked = false;

        unsigned f_id = 0;
        int fac_only = 0;
        if (iss >> f_id)
        {
            r.folder_id = (uint8_t)f_id;
            if (iss >> fac_only)
            {
                r.factory_only = (fac_only != 0);
                std::string sndPath;
                if (iss >> sndPath && !sndPath.empty())
                {
                    r.craft_sound_path = sndPath;
                }
            }
        }
        else
        {
            r.folder_id = 0;
            r.factory_only = false;
        }

        cr.push_back(r);
    }
    file.close();
}

void PlayCraftSound(const std::string& rawPath)
{
    if (rawPath.empty() || rawPath == "none" || rawPath == "NONE") return;
    if (!IsAudioDeviceReady()) return;

    auto it = cached_craft_sounds.find(rawPath);
    if (it == cached_craft_sounds.end())
    {
        std::string foundPath = ResolveModAssetPath(rawPath);
        if (foundPath.empty()) foundPath = ResolveModAssetPath(std::string("sounds/") + rawPath);

        if (foundPath.empty())
        {
            cached_craft_sounds.emplace(rawPath, Sound{ 0 });
            return;
        }
        Sound s = LoadSound(foundPath.c_str());
        it = cached_craft_sounds.emplace(rawPath, s).first;
    }

    if (it->second.frameCount > 0)
    {
        PlaySound(it->second);
    }
}

void LoadCraftFoldersData()
{
    craft_folders.clear();
    std::ifstream file = OpenModConfig("craft_folders.txt");
    if (!file.is_open()) return;

    std::string line;
    while (std::getline(file, line))
    {
        size_t f = line.find_first_not_of(" \t\r\n");
        if (f == std::string::npos) continue;
        if (line[f] == '#' || line.compare(f, 2, "//") == 0) continue;

        std::istringstream iss(line);
        unsigned openId = 0, parentId = 0, iconId = 0;
        if (!(iss >> openId >> parentId >> iconId)) continue;

        std::string rawName;
        std::getline(iss, rawName);
        size_t ns = rawName.find_first_not_of(" \t");
        if (ns != std::string::npos) rawName = rawName.substr(ns);
        for (size_t i = 0; i < rawName.size(); i++)
        {
            if (rawName[i] == '_') rawName[i] = ' ';
        }

        CraftFolder cf;
        cf.open_id = (uint8_t)openId;
        cf.parent_id = (uint8_t)parentId;
        cf.icon_id = iconId;
        cf.visible = false;

        // Разбиваем название по пробелам (по 2 слова на строку для компактного отображения)
        std::istringstream wss(rawName);
        std::vector<std::string> words;
        std::string w;
        while (wss >> w) words.push_back(w);

        for (size_t i = 0; i < words.size(); i++)
        {
            if (i < 2)
            {
                if (!cf.line1.empty()) cf.line1 += " ";
                cf.line1 += words[i];
            }
            else
            {
                if (!cf.line2.empty()) cf.line2 += " ";
                cf.line2 += words[i];
            }
        }
        if (cf.line1.empty()) cf.line1 = TextFormat("Folder #%u", openId);

        craft_folders.push_back(std::move(cf));
    }
    file.close();
}

bool gg::crawter(unsigned id, unsigned count)
{
    if (id >= cr.size() || !cr[id].unlocked || cr[id].factory_only || count == 0 || count > 100 || potok_cr.size() >= 24)
        return false;

    const crawt& r = cr[id];
    if (r.in1.id != 0 && !inv.can_min_amount((unsigned)r.in1.id, (unsigned)r.in1.predmet * count)) return false;
    if (r.in2.id != 0 && !inv.can_min_amount((unsigned)r.in2.id, (unsigned)r.in2.predmet * count)) return false;
    if (r.in3.id != 0 && !inv.can_min_amount((unsigned)r.in3.id, (unsigned)r.in3.predmet * count)) return false;

    if (r.in1.id != 0) inv.do_min_amount((unsigned)r.in1.id, (unsigned)r.in1.predmet * count);
    if (r.in2.id != 0) inv.do_min_amount((unsigned)r.in2.id, (unsigned)r.in2.predmet * count);
    if (r.in3.id != 0) inv.do_min_amount((unsigned)r.in3.id, (unsigned)r.in3.predmet * count);

    out_data task;
    task.recipe_id = id;
    task.time = (float)r.time;
    task.count = (uint16_t)count;
    task.out1 = r.out1;
    task.out2 = r.out2;
    potok_cr.push_back(task);
    PlayCraftSound(r.craft_sound_path);
    return true;
}

out_2slot tik_crawt(float speed_mult)
{
    out_2slot res = { { 0, 0 }, { 0, 0 } };
    if (potok_cr.empty()) return res;

    out_data& cur = potok_cr.front();
    float step = (speed_mult > 0.1f) ? speed_mult : 1.0f;
    cur.time -= step;

    if (cur.time <= 0.0f)
    {
        unsigned finishedRecipeId = cur.recipe_id;
        res.i1 = cur.out1;
        res.i2 = cur.out2;
        if (cur.count > 0) cur.count -= 1;

        if (finishedRecipeId < cr.size())
        {
            PlayCraftSound(cr[finishedRecipeId].craft_sound_path);
        }

        if (cur.count == 0)
        {
            potok_cr.erase(potok_cr.begin());
        }
        else if (cur.recipe_id < cr.size())
        {
            cur.time = (float)cr[cur.recipe_id].time;
        }
    }
    return res;
}

int inventori::draw_craft_queue(const std::vector<potok_crawt>& queue, const std::vector<crawt>& recipes)
{
    if (queue.empty()) return -1;

    float uiScale = std::min((float)GetScreenWidth() / 1920.0f, (float)GetScreenHeight() / 1080.0f);
    if (uiScale < 0.45f) uiScale = 0.45f;

    int cancelIdx = -1;
    const int slotSize = std::max(20, (int)std::round(44.0f * uiScale));
    const int pad = std::max(3, (int)std::round(6.0f * uiScale));
    const int columns = 8;

    int invSlotSize = std::max(24, (int)std::round(60.0f * uiScale));
    int invPad = std::max(4, (int)std::round(10.0f * uiScale));

    int barExtraH = std::max(8, (int)std::round(20.0f * uiScale));
    int barBottomMargin = std::max(6, (int)std::round(15.0f * uiScale));
    float hotbarTotalH = (float)(invSlotSize + barExtraH + barBottomMargin);
    int invGridH = 5 * (invSlotSize + invPad);
    float screenH = (float)GetScreenHeight();
    float closedStartY = screenH / 3.0f;
    float openStartY = std::max(closedStartY, screenH - hotbarTotalH - (float)invGridH - 18.0f);

    int invGridW = columns * (invSlotSize + invPad);
    int startX = (int)(GetScreenWidth() / 2.4f) - (invGridW / 3);
    int startY = (int)std::round(Lerp(closedStartY, openStartY, player_equipment.panel_anim_t));
    int panelWidth = (int)std::round(390.0f * uiScale);
    int panelX = startX - panelWidth - (int)std::round(25.0f * uiScale);
    int qStartY = startY + 5 * (invSlotSize + invPad) + (int)std::round(12.0f * uiScale);

    Vector2 mouse = GetMousePosition();
    int maxShow = std::min(7, (int)queue.size());
    int idFont = std::max(9, (int)std::round(14.0f * uiScale));
    int cntFont = std::max(8, (int)std::round(12.0f * uiScale));

    for (int i = 0; i < maxShow; i++)
    {
        int qx = panelX + i * (slotSize + pad);
        int qy = qStartY;
        Rectangle r = { (float)qx, (float)qy, (float)slotSize, (float)slotSize };
        bool hover = CheckCollisionPointRec(mouse, r);

        DrawRectangleRec(r, hover ? Fade(RED, 0.55f) : Fade(BLACK, 0.65f));
        DrawRectangleLinesEx(r, 1.5f, hover ? RED : (i == 0 ? GOLD : SKYBLUE));

        unsigned itemId = (unsigned)queue[i].out1.id;
        if (itemId != 0 && itemId < item_textures.size() && item_textures[itemId].id != 0)
        {
            Texture2D tex = item_textures[itemId];
            DrawTexturePro(tex, { 0, 0, (float)tex.width, (float)tex.height },
                           { (float)qx + 3.0f * uiScale, (float)qy + 3.0f * uiScale, (float)slotSize - 6.0f * uiScale, (float)slotSize - 6.0f * uiScale }, { 0, 0 }, 0.0f, WHITE);
        }
        else
        {
            DrawTextRu(TextFormat("#%u", itemId), qx + (int)(6.0f * uiScale), qy + (int)(10.0f * uiScale), idFont, WHITE);
        }

        if (i == 0 && queue[i].recipe_id < recipes.size() && recipes[queue[i].recipe_id].time > 0)
        {
            float total = (float)recipes[queue[i].recipe_id].time;
            float ratio = Clamp(1.0f - (queue[i].time / total), 0.0f, 1.0f);
            int barH = std::max(2, (int)std::round(3.0f * uiScale));
            DrawRectangle(qx + 2, qy + slotSize - barH - 2, (int)((slotSize - 4) * ratio), barH, GREEN);
        }

        DrawTextRu(TextFormat("x%d", (int)queue[i].count), qx + (int)(3.0f * uiScale), qy + slotSize - cntFont - 2, cntFont, GOLD);

        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        {
            cancelIdx = i;
        }
    }

    return cancelIdx;
}

struct CraftSpark2D
{
    Vector2 pos;
    Vector2 vel;
    float life;
    float maxLife;
    float size;
    Color color;
};

static std::vector<CraftSpark2D> craft_sparks_2d;

void SpawnCraftSparks(Vector2 center, int totalIngredientsCount)
{
    int count = 10 + 2 * std::max(0, totalIngredientsCount);
    if (count > 250) count = 250;

    static const Color sparkPalette[4] = {
        { 255, 220, 90, 255 },
        { 255, 165, 45, 255 },
        { 255, 245, 180, 255 },
        { 120, 215, 255, 255 }
    };

    for (int i = 0; i < count; i++)
    {
        float ang = ((float)GetRandomValue(0, 3599) / 10.0f) * DEG2RAD;
        float spd = (float)GetRandomValue(95, 340);
        float maxL = (float)GetRandomValue(35, 75) / 100.0f;

        CraftSpark2D sp;
        sp.pos = center;
        sp.vel = { std::cos(ang) * spd, std::sin(ang) * spd };
        sp.life = maxL;
        sp.maxLife = maxL;
        sp.size = (float)GetRandomValue(22, 42) / 10.0f;
        sp.color = sparkPalette[GetRandomValue(0, 3)];
        craft_sparks_2d.push_back(sp);
    }
}

void UpdateAndDrawCraftSparks()
{
    if (craft_sparks_2d.empty()) return;

    float dt = GetFrameTime();
    if (dt > 0.05f) dt = 0.05f;
    if (dt < 0.0f) dt = 0.0f;

    for (int i = (int)craft_sparks_2d.size() - 1; i >= 0; i--)
    {
        CraftSpark2D& sp = craft_sparks_2d[i];
        sp.life -= dt;
        if (sp.life <= 0.0f)
        {
            craft_sparks_2d[i] = craft_sparks_2d.back();
            craft_sparks_2d.pop_back();
            continue;
        }

        sp.vel.y += 280.0f * dt; // Лёгкая гравитация для дуги искр
        sp.vel.x *= (1.0f - 1.8f * dt);
        sp.vel.y *= (1.0f - 1.2f * dt);

        Vector2 prevPos = sp.pos;
        sp.pos.x += sp.vel.x * dt;
        sp.pos.y += sp.vel.y * dt;

        float alpha = std::clamp(sp.life / sp.maxLife, 0.0f, 1.0f);
        Color col = Fade(sp.color, alpha);
        DrawLineEx(prevPos, sp.pos, sp.size * 0.7f, col);
        DrawCircleV(sp.pos, sp.size * 0.55f, Fade(WHITE, alpha * 0.85f));
    }
}
