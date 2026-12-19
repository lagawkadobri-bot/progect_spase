#include "structurs.hpp"
#include "equipment.hpp"
#include "settings.hpp"
#include <sstream>
#include <cstdlib>

static Sound snd_tech_queue = { 0 };
static Sound snd_tech_complete = { 0 };
static bool tech_sounds_loaded = false;

static void EnsureTechSoundsLoaded()
{
    if (tech_sounds_loaded || !IsAudioDeviceReady()) return;
    std::string queueSoundPath = ResolveModAssetPath("sounds/tech_queue.wav");
    if (FileExistsUtf8(queueSoundPath))
    {
        snd_tech_queue = LoadSound(queueSoundPath.c_str());
    }
    std::string completeSoundPath = ResolveModAssetPath("sounds/tech_complete.wav");
    if (FileExistsUtf8(completeSoundPath))
    {
        snd_tech_complete = LoadSound(completeSoundPath.c_str());
    }
    tech_sounds_loaded = true;
}

void UnloadTechSounds()
{
    if (!tech_sounds_loaded) return;
    if (snd_tech_queue.frameCount > 0) UnloadSound(snd_tech_queue);
    if (snd_tech_complete.frameCount > 0) UnloadSound(snd_tech_complete);
    snd_tech_queue = { 0 };
    snd_tech_complete = { 0 };
    tech_sounds_loaded = false;
}

std::vector<TechNode> tech_tree;
player_scan_stats scan_stats;
std::vector<unsigned> research_queue;

static void check_tech_completion(TechNode& node);

bool has_opened_tech_tree = false;

// Применяет все изученные технологии к глобальному списку рецептов cr, наукам и папкам
void sync_unlocked_recipes()
{
    for (size_t i = 0; i < cr.size(); i++)
    {
        cr[i].unlocked = false;
    }

    for (size_t i = 0; i < science_rules.size(); i++)
    {
        science_rules[i].unlocked = false;
    }

    int totalBonusCoreSlots = 0;
    int totalBonusHandSlots = 0;

    for (size_t t = 0; t < tech_tree.size(); t++)
    {
        if (!tech_tree[t].completed) continue;

        totalBonusCoreSlots += tech_tree[t].unlock_core_slots;
        totalBonusHandSlots += tech_tree[t].unlock_hand_slots;

        for (size_t c = 0; c < tech_tree[t].unlock_crafts.size(); c++)
        {
            unsigned recId = tech_tree[t].unlock_crafts[c];
            if (recId < cr.size()) cr[recId].unlocked = true;
        }

        for (size_t f = 0; f < tech_tree[t].unlock_factories.size(); f++)
        {
            unsigned facTypeId = tech_tree[t].unlock_factories[f];
            if (facTypeId < blocks_id.size())
            {
                for (size_t r = 0; r < blocks_id[facTypeId].allowed_recipes.size(); r++)
                {
                    unsigned recId = blocks_id[facTypeId].allowed_recipes[r];
                    if (recId < cr.size()) cr[recId].unlocked = true;
                }
            }
        }

        for (size_t s = 0; s < tech_tree[t].unlock_sciences.size(); s++)
        {
            unsigned sciRuleIdx = tech_tree[t].unlock_sciences[s];
            if (sciRuleIdx < science_rules.size()) science_rules[sciRuleIdx].unlocked = true;
        }
    }

    int targetCoreSlots = std::max(1, gamerules.start_core_slots + totalBonusCoreSlots);
    int targetHandSlots = std::max(1, gamerules.start_hand_slots + totalBonusHandSlots);
    if (player_equipment.core_slot_count != targetCoreSlots ||
        player_equipment.hand_slot_count != targetHandSlots)
    {
        player_equipment.ResizeSlots(targetCoreSlots, targetHandSlots);
    }

    // Пересчитываем видимость папок
    for (size_t i = 0; i < craft_folders.size(); i++)
    {
        craft_folders[i].visible = false;
    }

    for (size_t i = 0; i < craft_folders.size(); i++)
    {
        uint8_t targetFolder = craft_folders[i].open_id;
        if (targetFolder == 0) continue;

        for (size_t r = 0; r < cr.size(); r++)
        {
            if (cr[r].unlocked && !cr[r].factory_only && cr[r].folder_id == targetFolder)
            {
                craft_folders[i].visible = true;
                break;
            }
        }
    }

    bool changed = true;
    while (changed)
    {
        changed = false;
        for (size_t i = 0; i < craft_folders.size(); i++)
        {
            if (craft_folders[i].visible) continue;
            uint8_t targetFolder = craft_folders[i].open_id;
            if (targetFolder == 0) continue;

            for (size_t j = 0; j < craft_folders.size(); j++)
            {
                if (craft_folders[j].visible && craft_folders[j].parent_id == targetFolder)
                {
                    craft_folders[i].visible = true;
                    changed = true;
                    break;
                }
            }
        }
    }
}

void add_scan_to_active_tech(unsigned scan_kind_id, unsigned amount)
{
    if (scan_kind_id == 0 || amount == 0 || research_queue.empty()) return;
    unsigned activeId = research_queue.front();

    for (size_t t = 0; t < tech_tree.size(); t++)
    {
        if (tech_tree[t].id == activeId)
        {
            if (tech_tree[t].completed) return;
            for (size_t r = 0; r < tech_tree[t].req_lines.size(); r++)
            {
                if (tech_tree[t].req_lines[r].kind == 2 &&
                    tech_tree[t].req_lines[r].id == scan_kind_id &&
                    tech_tree[t].req_lines[r].current < tech_tree[t].req_lines[r].required)
                {
                    tech_tree[t].req_lines[r].current += amount;
                    if (tech_tree[t].req_lines[r].current > tech_tree[t].req_lines[r].required)
                    {
                        tech_tree[t].req_lines[r].current = tech_tree[t].req_lines[r].required;
                    }
                    break;
                }
            }
            check_tech_completion(tech_tree[t]);
            return;
        }
    }
}

void LoadTechTreeData()
{
    EnsureTechSoundsLoaded();
    tech_tree.clear();
    std::ifstream file = OpenModConfig("tech.txt");
    if (!file.is_open())
    {
        sync_unlocked_recipes();
        return;
    }

    std::string line;
    while (std::getline(file, line))
    {
        size_t first = line.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) continue;
        if (line[first] == '#' || line.compare(first, 2, "//") == 0) continue;

        std::istringstream iss(line);
        TechNode node;
        int preCnt = 0, craftCnt = 0, facCnt = 0, sciUnlockCnt = 0;
        int fSci = 0, fItem = 0, fScan = 0;

        if (!(iss >> node.id >> node.pos_x >> node.pos_y >> node.scale_mult >> preCnt)) continue;

        for (int i = 0; i < preCnt && i < 10; i++)
        {
            unsigned pid = 0;
            if (iss >> pid) node.prerequisites.push_back(pid);
        }

        if (!(iss >> craftCnt)) continue;
        for (int i = 0; i < craftCnt && i < 10; i++)
        {
            unsigned cid = 0;
            if (iss >> cid) node.unlock_crafts.push_back(cid);
        }

        if (!(iss >> facCnt)) continue;
        for (int i = 0; i < facCnt && i < 10; i++)
        {
            unsigned fid = 0;
            if (iss >> fid) node.unlock_factories.push_back(fid);
        }

        if (!(iss >> sciUnlockCnt)) continue;
        for (int i = 0; i < sciUnlockCnt && i < 10; i++)
        {
            unsigned sid = 0;
            if (iss >> sid) node.unlock_sciences.push_back(sid);
        }

        if (!(iss >> fSci >> fItem >> fScan)) continue;
        node.need_science = (fSci != 0);
        node.need_items = (fItem != 0);
        node.need_scan = (fScan != 0);

        if (node.need_science)
        {
            int sciCnt = 0;
            iss >> sciCnt;
            for (int i = 0; i < sciCnt && i < 8; i++)
            {
                unsigned sId = 0, sAmt = 0;
                if (iss >> sId >> sAmt)
                {
                    node.req_lines.push_back({ (uint8_t)sId, 0, sAmt, 0 });
                }
            }
        }

        if (node.need_items)
        {
            int itemCnt = 0;
            iss >> itemCnt;
            for (int i = 0; i < itemCnt && i < 8; i++)
            {
                unsigned iId = 0, iAmt = 0;
                if (iss >> iId >> iAmt)
                {
                    node.req_lines.push_back({ iId, 0, iAmt, 1 });
                }
            }
        }

        if (node.need_scan)
        {
            int needMet = 0, needPas = 0, needAgg = 0;
            unsigned reqMet = 0, reqPas = 0, reqAgg = 0;
            if (iss >> needMet >> reqMet >> needPas >> reqPas >> needAgg >> reqAgg)
            {
                if (needMet != 0 && reqMet > 0) node.req_lines.push_back({ 1, 0, reqMet, 2 });
                if (needPas != 0 && reqPas > 0) node.req_lines.push_back({ 2, 0, reqPas, 2 });
                if (needAgg != 0 && reqAgg > 0) node.req_lines.push_back({ 3, 0, reqAgg, 2 });
            }
        }

        std::string tailStr;
        std::getline(iss, tailStr);
        std::istringstream tailIss(tailStr);
        std::vector<std::string> tailTokens;
        std::string tok;
        while (tailIss >> tok)
        {
            tailTokens.push_back(tok);
        }

        std::string rawDesc;
        for (size_t tk = 0; tk < tailTokens.size(); tk++)
        {
            const std::string& cur = tailTokens[tk];
            if ((cur == "core_slots" || cur == "core_slots:") && tk + 1 < tailTokens.size())
            {
                node.unlock_core_slots += std::atoi(tailTokens[tk + 1].c_str());
                tk++;
                continue;
            }
            if ((cur == "hand_slots" || cur == "hand_slots:") && tk + 1 < tailTokens.size())
            {
                node.unlock_hand_slots += std::atoi(tailTokens[tk + 1].c_str());
                tk++;
                continue;
            }
            if (cur.rfind("core_slots=", 0) == 0 || cur.rfind("core_slots:", 0) == 0)
            {
                node.unlock_core_slots += std::atoi(cur.c_str() + 11);
                continue;
            }
            if (cur.rfind("hand_slots=", 0) == 0 || cur.rfind("hand_slots:", 0) == 0)
            {
                node.unlock_hand_slots += std::atoi(cur.c_str() + 11);
                continue;
            }

            if (!rawDesc.empty()) rawDesc += ' ';
            rawDesc += cur;
        }

        for (size_t k = 0; k < rawDesc.size(); k++)
        {
            if (rawDesc[k] == '_') rawDesc[k] = ' ';
        }
        node.title_desc = rawDesc.empty() ? TextFormat("Tech #%u", node.id) : rawDesc;

        if (node.req_lines.empty()) node.completed = true;

        tech_tree.push_back(node);
    }

    file.close();
    sync_unlocked_recipes();
}

static bool is_tech_unlocked_for_research(const TechNode& node)
{
    if (node.prerequisites.empty()) return true;
    for (size_t i = 0; i < node.prerequisites.size(); i++)
    {
        unsigned reqId = node.prerequisites[i];
        bool foundCompleted = false;
        for (size_t t = 0; t < tech_tree.size(); t++)
        {
            if (tech_tree[t].id == reqId && tech_tree[t].completed)
            {
                foundCompleted = true;
                break;
            }
        }
        if (!foundCompleted) return false;
    }
    return true;
}

bool active_tech_needs_science(unsigned sci_id)
{
    if (sci_id == 0 || research_queue.empty()) return false;
    unsigned activeId = research_queue.front();

    for (size_t t = 0; t < tech_tree.size(); t++)
    {
        if (tech_tree[t].id == activeId)
        {
            if (tech_tree[t].completed) return false;
            for (size_t r = 0; r < tech_tree[t].req_lines.size(); r++)
            {
                if (tech_tree[t].req_lines[r].kind == 0 &&
                    tech_tree[t].req_lines[r].id == sci_id &&
                    tech_tree[t].req_lines[r].current < tech_tree[t].req_lines[r].required)
                {
                    return true;
                }
            }
            return false;
        }
    }
    return false;
}

static const std::thread::id g_mainThreadId = std::this_thread::get_id();
static std::atomic<bool> pending_tech_complete_sound{ false };

static void check_tech_completion(TechNode& node)
{
    if (node.completed) return;
    for (size_t i = 0; i < node.req_lines.size(); i++)
    {
        if (node.req_lines[i].current < node.req_lines[i].required) return;
    }
    node.completed = true;
    if (std::this_thread::get_id() != g_mainThreadId)
    {
        pending_tech_complete_sound.store(true, std::memory_order_release);
    }
    else
    {
        EnsureTechSoundsLoaded();
        if (snd_tech_complete.frameCount > 0) PlaySound(snd_tech_complete);
    }
    TriggerTechCompletedPopup(node.title_desc);

    for (size_t q = 0; q < research_queue.size(); q++)
    {
        if (research_queue[q] == node.id)
        {
            research_queue.erase(research_queue.begin() + q);
            break;
        }
    }

    sync_unlocked_recipes();
}

void add_science_to_active_tech(unsigned sci_id, unsigned amount)
{
    if (sci_id == 0 || amount == 0 || research_queue.empty()) return;
    unsigned activeId = research_queue.front();

    for (size_t t = 0; t < tech_tree.size(); t++)
    {
        if (tech_tree[t].id == activeId)
        {
            if (tech_tree[t].completed) return;
            for (size_t r = 0; r < tech_tree[t].req_lines.size(); r++)
            {
                if (tech_tree[t].req_lines[r].kind == 0 &&
                    tech_tree[t].req_lines[r].id == sci_id &&
                    tech_tree[t].req_lines[r].current < tech_tree[t].req_lines[r].required)
                {
                    tech_tree[t].req_lines[r].current += amount;
                    if (tech_tree[t].req_lines[r].current > tech_tree[t].req_lines[r].required)
                    {
                        tech_tree[t].req_lines[r].current = tech_tree[t].req_lines[r].required;
                    }
                    break;
                }
            }
            check_tech_completion(tech_tree[t]);
            return;
        }
    }
}

static const char* GetTechBindKeyName(int key)
{
    if (key <= 0) return "NONE";
    if (key >= KEY_A && key <= KEY_Z)
    {
        return TextFormat("%c", 'A' + (key - KEY_A));
    }
    if (key >= KEY_ZERO && key <= KEY_NINE)
    {
        return TextFormat("%c", '0' + (key - KEY_ZERO));
    }
    if (key >= KEY_F1 && key <= KEY_F12)
    {
        return TextFormat("F%d", 1 + (key - KEY_F1));
    }
    switch (key)
    {
        case KEY_TAB:           return "TAB";
        case KEY_SPACE:         return "SPACE";
        case KEY_ENTER:         return "ENTER";
        case KEY_ESCAPE:        return "ESC";
        case KEY_BACKSPACE:     return "BACKSPACE";
        case KEY_LEFT_SHIFT:    return "LSHIFT";
        case KEY_RIGHT_SHIFT:   return "RSHIFT";
        case KEY_LEFT_CONTROL:  return "LCTRL";
        case KEY_RIGHT_CONTROL: return "RCTRL";
        case KEY_LEFT_ALT:      return "LALT";
        case KEY_RIGHT_ALT:     return "RALT";
        case KEY_UP:            return "UP";
        case KEY_DOWN:          return "DOWN";
        case KEY_LEFT:          return "LEFT";
        case KEY_RIGHT:         return "RIGHT";
        default:
        {
            const char* keyName = GetKeyName(key);
            if (keyName && keyName[0] != '\0') return keyName;
            return TextFormat("KEY_%d", key);
        }
    }
}

void draw_tech_hud_widget(int openTechKey)
{
    if (pending_tech_complete_sound.exchange(false, std::memory_order_acq_rel))
    {
        EnsureTechSoundsLoaded();
        if (snd_tech_complete.frameCount > 0) PlaySound(snd_tech_complete);
    }

    if (has_opened_tech_tree) return;

    int screenW = GetScreenWidth();
    int boxW = 280;
    int boxX = screenW - boxW - 16;
    int boxY = 56;

    const char* keyLabel = GetTechBindKeyName(openTechKey);

    if (research_queue.empty())
    {
        float pulse = 0.5f + 0.5f * sinf((float)GetTime() * 3.0f);
        float alpha = 0.45f + 0.55f * pulse;

        int boxH = 66;
        Rectangle panelRect = { (float)boxX, (float)boxY, (float)boxW, (float)boxH };
        DrawRectangleRec(panelRect, Fade(Color{ 14, 18, 28, 255 }, 0.78f));
        DrawRectangleLinesEx(panelRect, 1.5f, Fade(SKYBLUE, alpha));

        DrawTextRu(TextFormat("ИССЛЕДОВАНИЯ [%s]", keyLabel), boxX + 10, boxY + 8, 13, Fade(GOLD, alpha));
        DrawTextRu(TextFormat("Нажмите [%s] для выбора исследования", keyLabel), boxX + 10, boxY + 32, 12, Fade(WHITE, alpha));
        return;
    }

    unsigned activeId = research_queue.front();
    const TechNode* activeNode = nullptr;
    for (size_t t = 0; t < tech_tree.size(); t++)
    {
        if (tech_tree[t].id == activeId)
        {
            activeNode = &tech_tree[t];
            break;
        }
    }

    if (!activeNode) return;

    int reqCount = (int)activeNode->req_lines.size();
    int boxH = 44 + std::max(1, reqCount) * 20;
    Rectangle panelRect = { (float)boxX, (float)boxY, (float)boxW, (float)boxH };

    DrawRectangleRec(panelRect, Fade(Color{ 14, 18, 28, 255 }, 0.82f));
    DrawRectangleLinesEx(panelRect, 1.5f, GOLD);

    DrawTextRu(TextFormat("ИССЛЕДОВАНИЕ (%d/3) [%s]", (int)research_queue.size(), keyLabel), boxX + 10, boxY + 6, 12, GOLD);
    DrawTextRu(activeNode->title_desc.c_str(), boxX + 10, boxY + 22, 13, WHITE);

    for (int r = 0; r < reqCount; r++)
    {
        const TechRequirementLine& req = activeNode->req_lines[r];
        int ry = boxY + 42 + r * 20;
        int barX = boxX + 10;
        int barW = boxW - 20;
        int barH = 15;

        float ratio = (req.required > 0) ? ((float)req.current / (float)req.required) : 1.0f;
        if (ratio > 1.0f) ratio = 1.0f;

        DrawRectangle(barX, ry, barW, barH, Fade(BLACK, 0.65f));
        DrawRectangle(barX, ry, (int)(barW * ratio), barH, (req.current >= req.required) ? DARKGREEN : (req.kind == 0 ? PURPLE : BLUE));
        DrawRectangleLines(barX, ry, barW, barH, GRAY);

        const char* prefix = (req.kind == 0) ? "Наука" : ((req.kind == 1) ? "Предмет" : "Скан");
        DrawTextRu(TextFormat("%s #%u: %u/%u", prefix, req.id, req.current, req.required), barX + 6, ry + 2, 11, WHITE);
    }
}

void draw_tech_tree_gui(inventori& inv)
{
    if (!has_opened_tech_tree) return;

    int screenW = GetScreenWidth();
    int screenH = GetScreenHeight();

    static Camera2D techCam = { { 0.0f, 0.0f }, { 0.0f, 0.0f }, 0.0f, 1.0f };
    static bool camInitialized = false;
    if (!camInitialized)
    {
        techCam.offset = { screenW * 0.5f, screenH * 0.5f };
        techCam.target = { 250.0f, 0.0f };
        techCam.zoom = 1.0f;
        camInitialized = true;
    }
    techCam.offset = { screenW * 0.5f, screenH * 0.5f };

    float dt = GetFrameTime();
    float panSpeed = 650.0f / techCam.zoom;
    if (IsKeyDown(KEY_W) || IsKeyDown(KEY_UP))    techCam.target.y -= panSpeed * dt;
    if (IsKeyDown(KEY_S) || IsKeyDown(KEY_DOWN))  techCam.target.y += panSpeed * dt;
    if (IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT))  techCam.target.x -= panSpeed * dt;
    if (IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT)) techCam.target.x += panSpeed * dt;

    if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT) || IsMouseButtonDown(MOUSE_BUTTON_MIDDLE))
    {
        Vector2 delta = GetMouseDelta();
        techCam.target.x -= delta.x / techCam.zoom;
        techCam.target.y -= delta.y / techCam.zoom;
    }

    float wheel = GetMouseWheelMove();
    if (wheel != 0.0f)
    {
        techCam.zoom += wheel * 0.12f * techCam.zoom;
        if (techCam.zoom < 0.3f) techCam.zoom = 0.3f;
        if (techCam.zoom > 2.5f) techCam.zoom = 2.5f;
    }

    // Ограничиваем максимальный уход камеры от карточек древа
    float minX = -1000.0f;
    float minY = -1000.0f;
    float maxX = 1000.0f;
    float maxY = 1000.0f;
    if (!tech_tree.empty())
    {
        minX = 1e30f;
        minY = 1e30f;
        maxX = -1e30f;
        maxY = -1e30f;
        for (size_t i = 0; i < tech_tree.size(); i++)
        {
            const TechNode& n = tech_tree[i];
            float sc = (n.scale_mult > 0.2f) ? n.scale_mult : 1.0f;
            float cW = 360.0f * sc;
            float topH = 44.0f * sc;
            float rowH = 30.0f * sc;
            float midH = (n.req_lines.empty() ? 24.0f : (float)n.req_lines.size() * rowH + 8.0f * sc);
            float sqSize = 26.0f * sc;
            float botH = (sqSize * 2.0f) + 14.0f * sc;
            float cH = topH + midH + botH;

            float padX = cW * 2.0f;
            float padY = cH * 2.0f;

            float nMinX = (float)n.pos_x - cW * 0.5f - padX;
            float nMaxX = (float)n.pos_x + cW * 0.5f + padX;
            float nMinY = (float)n.pos_y - cH * 0.5f - padY;
            float nMaxY = (float)n.pos_y + cH * 0.5f + padY;

            if (nMinX < minX) minX = nMinX;
            if (nMaxX > maxX) maxX = nMaxX;
            if (nMinY < minY) minY = nMinY;
            if (nMaxY > maxY) maxY = nMaxY;
        }
    }
    techCam.target.x = std::clamp(techCam.target.x, minX, maxX);
    techCam.target.y = std::clamp(techCam.target.y, minY, maxY);

    DrawUiPanelBg(ui_textures.tech_bg, { 0.0f, 0.0f, (float)screenW, (float)screenH }, WHITE, Fade(Color{ 10, 14, 22, 255 }, 0.94f), DARKGRAY);

    Vector2 mouseScreen = GetMousePosition();
    bool mouseOnHud = (mouseScreen.y <= 36.0f) || (mouseScreen.x <= 300.0f && mouseScreen.y <= 210.0f);
    Vector2 mouseWorld = GetScreenToWorld2D(mouseScreen, techCam);

    BeginMode2D(techCam);

        for (size_t i = 0; i < tech_tree.size(); i++)
        {
            const TechNode& child = tech_tree[i];
            Vector2 childCenter = { (float)child.pos_x, (float)child.pos_y };

            for (size_t p = 0; p < child.prerequisites.size(); p++)
            {
                unsigned parentId = child.prerequisites[p];
                for (size_t j = 0; j < tech_tree.size(); j++)
                {
                    if (tech_tree[j].id == parentId)
                    {
                        Vector2 parentCenter = { (float)tech_tree[j].pos_x, (float)tech_tree[j].pos_y };
                        Color lineCol = tech_tree[j].completed ? GREEN : Fade(SKYBLUE, 0.45f);
                        DrawLineEx(parentCenter, childCenter, 3.0f, lineCol);
                        break;
                    }
                }
            }
        }

        for (size_t i = 0; i < tech_tree.size(); i++)
        {
            TechNode& node = tech_tree[i];
            bool canResearch = is_tech_unlocked_for_research(node);

            int queuePos = -1;
            for (int q = 0; q < (int)research_queue.size(); q++)
            {
                if (research_queue[q] == node.id) { queuePos = q; break; }
            }

            float sc = (node.scale_mult > 0.2f) ? node.scale_mult : 1.0f;
            float cardW = 360.0f * sc;
            float topH = 44.0f * sc;
            float rowH = 30.0f * sc;
            float midH = (node.req_lines.empty() ? 24.0f : (float)node.req_lines.size() * rowH + 8.0f * sc);
            float sqSize = 26.0f * sc;
            float botH = (sqSize * 2.0f) + 14.0f * sc;
            float cardH = topH + midH + botH;

            float x0 = (float)node.pos_x - cardW * 0.5f;
            float y0 = (float)node.pos_y - cardH * 0.5f;

            Rectangle cardRect = { x0, y0, cardW, cardH };
            Color bgCol = node.completed ? Color{ 20, 48, 32, 245 }
                        : (queuePos == 0 ? Color{ 38, 28, 62, 245 }
                        : (canResearch ? Color{ 24, 34, 52, 245 } : Color{ 25, 25, 30, 220 }));
            Color borderCol = node.completed ? GREEN
                            : (queuePos == 0 ? GOLD
                            : (queuePos > 0 ? PURPLE : (canResearch ? SKYBLUE : DARKGRAY)));

            Color cardTint = node.completed ? Color{ 180, 255, 190, 255 }
                           : (queuePos == 0 ? Color{ 255, 240, 190, 255 }
                           : (canResearch ? WHITE : Color{ 150, 150, 160, 230 }));
            DrawUiPanelBg(ui_textures.tech_card, cardRect, cardTint, bgCol, borderCol);
            if (queuePos == 0 || node.completed)
            {
                DrawRectangleLinesEx(cardRect, (queuePos == 0) ? 3.0f : 2.0f, borderCol);
            }

            int fontTitle = (int)(13 * sc);
            if (fontTitle < 8) fontTitle = 8;
            DrawTextRu(node.title_desc.c_str(), (int)(x0 + 8 * sc), (int)(y0 + 8 * sc), fontTitle, node.completed ? GREEN : WHITE);

            if (node.unlock_core_slots != 0 || node.unlock_hand_slots != 0)
            {
                int fontBonus = std::max(8, (int)(10 * sc));
                std::string bonusLabel;
                if (node.unlock_core_slots != 0)
                {
                    bonusLabel += TextFormat("%+d ЯДРО", node.unlock_core_slots);
                }
                if (node.unlock_hand_slots != 0)
                {
                    if (!bonusLabel.empty()) bonusLabel += " | ";
                    bonusLabel += TextFormat("%+d РУКА", node.unlock_hand_slots);
                }
                DrawTextRu(bonusLabel.c_str(), (int)(x0 + 8 * sc), (int)(y0 + 25 * sc), fontBonus, node.completed ? GREEN : SKYBLUE);
            }

            // Кнопка постановки в очередь исследований (в правом верхнем углу карточки)
            if (!node.completed && canResearch)
            {
                float qBtnW = 72.0f * sc;
                float qBtnH = 22.0f * sc;
                Rectangle qBtn = { x0 + cardW - qBtnW - 6.0f * sc, y0 + 6.0f * sc, qBtnW, qBtnH };
                bool hoverQ = !mouseOnHud && CheckCollisionPointRec(mouseWorld, qBtn);

                if (queuePos != -1)
                {
                    DrawRectangleRec(qBtn, (queuePos == 0) ? GOLD : PURPLE);
                    DrawRectangleLinesEx(qBtn, 1.0f, WHITE);
                    DrawTextRu(TextFormat("QUEUE #%d", queuePos + 1), (int)(qBtn.x + 6 * sc), (int)(qBtn.y + 4 * sc), (int)(10 * sc), BLACK);
                }
                else if (research_queue.size() < 3)
                {
                    DrawRectangleRec(qBtn, hoverQ ? SKYBLUE : DARKBLUE);
                    DrawRectangleLinesEx(qBtn, 1.0f, WHITE);
                    DrawTextRu("RESEARCH", (int)(qBtn.x + 6 * sc), (int)(qBtn.y + 4 * sc), (int)(10 * sc), WHITE);

                    if (hoverQ && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
                    {
                        research_queue.push_back(node.id);
                        EnsureTechSoundsLoaded();
                        if (snd_tech_queue.frameCount > 0) PlaySound(snd_tech_queue);
                    }
                }
            }

            float div1Y = y0 + topH;
            DrawLineEx({ x0, div1Y }, { x0 + cardW, div1Y }, 1.5f, borderCol);

            if (node.req_lines.empty())
            {
                DrawTextRu("UNLOCKED", (int)(x0 + 10 * sc), (int)(div1Y + 5 * sc), fontTitle, GREEN);
            }
            else
            {
                for (size_t r = 0; r < node.req_lines.size(); r++)
                {
                    TechRequirementLine& req = node.req_lines[r];
                    float ry = div1Y + 4.0f * sc + r * rowH;
                    float iconSz = 22.0f * sc;
                    float ix = x0 + 8.0f * sc;

                    if (req.kind == 0)
                    {
                        if (req.id < lab_textures.size() && lab_textures[req.id].id != 0)
                        {
                            Texture2D tex = lab_textures[req.id];
                            DrawTexturePro(tex, { 0, 0, (float)tex.width, (float)tex.height }, { ix, ry, iconSz, iconSz }, { 0, 0 }, 0.0f, WHITE);
                        }
                        else
                        {
                            DrawRectangle((int)ix, (int)ry, (int)iconSz, (int)iconSz, Fade(PURPLE, 0.6f));
                            DrawTextRu(TextFormat("S%u", req.id), (int)ix + 2, (int)ry + 3, (int)(10 * sc), WHITE);
                        }
                    }
                    else if (req.kind == 1)
                    {
                        Rectangle reqIconRect = { ix, ry, iconSz, iconSz };
                        if (!mouseOnHud && CheckCollisionPointRec(mouseWorld, reqIconRect))
                        {
                            hovered_tooltip_item_id = req.id;
                        }
                        if (req.id < item_textures.size() && item_textures[req.id].id != 0)
                        {
                            Texture2D tex = item_textures[req.id];
                            DrawTexturePro(tex, { 0, 0, (float)tex.width, (float)tex.height }, { ix, ry, iconSz, iconSz }, { 0, 0 }, 0.0f, WHITE);
                        }
                        else
                        {
                            DrawRectangle((int)ix, (int)ry, (int)iconSz, (int)iconSz, Fade(ORANGE, 0.5f));
                            DrawTextRu(TextFormat("%u", req.id), (int)ix + 2, (int)ry + 3, (int)(11 * sc), WHITE);
                        }
                    }
                    else
                    {
                        const char* sTag = (req.id == 1) ? "SCN:M" : ((req.id == 2) ? "SCN:P" : "SCN:A");
                        DrawRectangle((int)ix, (int)ry, (int)(iconSz * 1.5f), (int)iconSz, Fade(PURPLE, 0.6f));
                        DrawTextRu(sTag, (int)ix + 2, (int)ry + 4, (int)(10 * sc), WHITE);
                        ix += iconSz * 0.5f;
                    }

                    float btnW = 58.0f * sc;
                    float barX = ix + iconSz + 6.0f * sc;
                    float barW = cardW - (barX - x0) - btnW - 14.0f * sc;
                    float barH = iconSz;

                    float ratio = (req.required > 0) ? ((float)req.current / (float)req.required) : 1.0f;
                    if (ratio > 1.0f) ratio = 1.0f;

                    DrawRectangle((int)barX, (int)ry, (int)barW, (int)barH, Fade(BLACK, 0.6f));
                    DrawRectangle((int)barX, (int)ry, (int)(barW * ratio), (int)barH, (req.current >= req.required) ? DARKGREEN : (req.kind == 0 ? PURPLE : BLUE));
                    DrawRectangleLines((int)barX, (int)ry, (int)barW, (int)barH, GRAY);

                    const char* progTxt = TextFormat("%u/%u", req.current, req.required);
                    int txtW = MeasureText(progTxt, (int)(12 * sc));
                    DrawTextRu(progTxt, (int)(barX + (barW - txtW) * 0.5f), (int)(ry + 4 * sc), (int)(12 * sc), WHITE);

                    Rectangle btnRect = { barX + barW + 6.0f * sc, ry, btnW, barH };
                    bool isDone = (req.current >= req.required);

                    if (req.kind == 0)
                    {
                        // Наука заполняется только лабораториями в активную технологию
                        DrawRectangleRec(btnRect, isDone ? DARKGREEN : Fade(PURPLE, 0.35f));
                        DrawRectangleLinesEx(btnRect, 1.0f, GRAY);
                        DrawTextRu(isDone ? "OK" : "LAB", (int)(btnRect.x + 14 * sc), (int)(btnRect.y + 4 * sc), (int)(11 * sc), LIGHTGRAY);
                    }
                    else
                    {
bool hoverBtn = !mouseOnHud && canResearch && !node.completed && !isDone && CheckCollisionPointRec(mouseWorld, btnRect);
Color btnCol = isDone ? DARKGREEN : (hoverBtn ? SKYBLUE : (canResearch ? DARKBLUE : DARKGRAY));
DrawRectangleRec(btnRect, btnCol);
DrawRectangleLinesEx(btnRect, 1.0f, WHITE);
DrawTextRu(isDone ? "OK" : "FILL", (int)(btnRect.x + 12 * sc), (int)(btnRect.y + 4 * sc), (int)(11 * sc), WHITE);
if (hoverBtn && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
{
unsigned needed = req.required - req.current;
if (req.kind == 1)
{
for (int slotIdx = 0; slotIdx < 40 && needed > 0; slotIdx++)
{
if ((unsigned)inv.bacpac[slotIdx].id == req.id && inv.bacpac[slotIdx].predmet > 0)
{
unsigned take = ((unsigned)inv.bacpac[slotIdx].predmet < needed) ? (unsigned)inv.bacpac[slotIdx].predmet : needed;
req.current += take;
needed -= take;
inv.bacpac[slotIdx].predmet -= (uint8_t)take;
if (inv.bacpac[slotIdx].predmet == 0) inv.bacpac[slotIdx].id = 0;
}
}
}
else if (req.kind == 2)
{
unsigned avail = (req.id == 1) ? scan_stats.scanned_meteors
: ((req.id == 2) ? scan_stats.scanned_passive_fauna : scan_stats.scanned_aggr_fauna);
if (avail > req.current)
{
unsigned addScan = std::min(needed, avail - req.current);
req.current += addScan;
}
}
check_tech_completion(node);
}
}
}
}
float div2Y = div1Y + midH;
DrawLineEx({ x0, div2Y }, { x0 + cardW, div2Y }, 1.5f, borderCol);
float padX = (cardW - 10.0f * sqSize) / 11.0f;
for (int c = 0; c < 10; c++)
{
float sx = x0 + padX + c * (sqSize + padX);
float sy = div2Y + 4.0f * sc;

DrawRectangle((int)sx, (int)sy, (int)sqSize, (int)sqSize, Fade(BLACK, 0.5f));
DrawRectangleLines((int)sx, (int)sy, (int)sqSize, (int)sqSize, GRAY);


if (c < (int)node.unlock_crafts.size())
{
unsigned recId = node.unlock_crafts[c];
if (recId < cr.size())
{
unsigned outId = (unsigned)cr[recId].out1.id;

Rectangle cRect = { sx, sy, sqSize, sqSize };
if (!mouseOnHud && CheckCollisionPointRec(mouseWorld, cRect))
{
    hovered_tooltip_item_id = outId;
}

if (outId < item_textures.size() && item_textures[outId].id != 0)
{
Texture2D tex = item_textures[outId];
DrawTexturePro(tex, { 0, 0, (float)tex.width, (float)tex.height }, { sx + 2, sy + 2, sqSize - 4, sqSize - 4 }, { 0, 0 }, 0.0f, WHITE);
}
else
{
DrawTextRu(TextFormat("%u", outId), (int)sx + 3, (int)sy + 5, (int)(10 * sc), WHITE);
}
}
}
}
for (int f = 0; f < 10; f++)
{
float sx = x0 + padX + f * (sqSize + padX);
float sy = div2Y + 8.0f * sc + sqSize;
DrawRectangle((int)sx, (int)sy, (int)sqSize, (int)sqSize, Fade(BLACK, 0.5f));
DrawRectangleLines((int)sx, (int)sy, (int)sqSize, (int)sqSize, ORANGE);
if (f < (int)node.unlock_factories.size())
{
unsigned facIdx = node.unlock_factories[f];
if (facIdx < blocks_id.size())
{
unsigned facItemId = blocks_id[facIdx].id_predmet;

Rectangle fRect = { sx, sy, sqSize, sqSize };
if (!mouseOnHud && CheckCollisionPointRec(mouseWorld, fRect))
{
    hovered_tooltip_item_id = facItemId;
}

if (facItemId == 0 && !blocks_id[facIdx].allowed_recipes.empty())
{
unsigned rId = blocks_id[facIdx].allowed_recipes.front();
if (rId < cr.size()) facItemId = (unsigned)cr[rId].out1.id;
}
if (facItemId < item_textures.size() && item_textures[facItemId].id != 0)
{
Texture2D tex = item_textures[facItemId];
DrawTexturePro(tex, { 0, 0, (float)tex.width, (float)tex.height }, { sx + 2, sy + 2, sqSize - 4, sqSize - 4 }, { 0, 0 }, 0.0f, WHITE);
}
else
{
DrawTextRu(TextFormat("%u", facItemId), (int)sx + 3, (int)sy + 5, (int)(10 * sc), WHITE);
}
DrawTextRu("+", (int)(sx + sqSize - 8 * sc), (int)(sy + 1 * sc), (int)(12 * sc), GREEN);
}
}
}
}
EndMode2D();
// Верхняя панель подсказок
DrawRectangle(0, 0, screenW, 36, Fade(BLACK, 0.85f));
DrawTextRu("TECHNOLOGY TREE | [WASD / RMB Drag] Move | [Wheel] Zoom | [K / TAB] Close", 16, 10, 16, GOLD);
// Панель очереди исследований (до 3 слотов) слева сверху
// Панель очереди исследований (до 3 слотов) слева сверху
int qPanelX = 16;
int qPanelY = 48;
int qPanelW = 270;
int qPanelH = 148;
DrawUiPanelBg(ui_textures.tech_queue, { (float)qPanelX, (float)qPanelY, (float)qPanelW, (float)qPanelH }, WHITE, Fade(BLACK, 0.85f), GOLD);
DrawTextRu(TextFormat("RESEARCH QUEUE (%d/3) - Click to cancel", (int)research_queue.size()), qPanelX + 10, qPanelY + 8, 12, GOLD);

for (int q = 0; q < 3; q++)
{
int slotY = qPanelY + 30 + q * 36;
Rectangle qRect = { (float)(qPanelX + 10), (float)slotY, (float)(qPanelW - 20), 30.0f };
if (q < (int)research_queue.size())
{
unsigned tId = research_queue[q];
const char* tName = TextFormat("Tech #%u", tId);
for (size_t t = 0; t < tech_tree.size(); t++)
{
if (tech_tree[t].id == tId) { tName = tech_tree[t].title_desc.c_str(); break; }
}
bool hoverSlot = CheckCollisionPointRec(mouseScreen, qRect);
DrawRectangleRec(qRect, hoverSlot ? Fade(RED, 0.45f) : (q == 0 ? Fade(PURPLE, 0.55f) : Fade(DARKBLUE, 0.55f)));
DrawRectangleLinesEx(qRect, 1.0f, (q == 0) ? GOLD : SKYBLUE);
DrawTextRu(TextFormat("%d. %s", q + 1, tName), (int)qRect.x + 8, (int)qRect.y + 8, 12, WHITE);
if (hoverSlot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
{
research_queue.erase(research_queue.begin() + q);
break;
}
}
else
{
DrawRectangleRec(qRect, Fade(DARKGRAY, 0.25f));
DrawRectangleLinesEx(qRect, 1.0f, DARKGRAY);
DrawTextRu(TextFormat("%d. [Empty]", q + 1), (int)qRect.x + 8, (int)qRect.y + 8, 12, GRAY);
}
}

    // Стрелка-указатель в сторону центра (0, 0) древа, если он за пределами видимой области
    Vector2 originScreen = GetWorldToScreen2D({ 0.0f, 0.0f }, techCam);
    float viewLeft = 18.0f;
    float viewTop = 52.0f;
    float viewRight = (float)screenW - 18.0f;
    float viewBottom = (float)screenH - 18.0f;

    if (viewRight > viewLeft && viewBottom > viewTop &&
        (originScreen.x < viewLeft || originScreen.x > viewRight ||
         originScreen.y < viewTop || originScreen.y > viewBottom))
    {
        Vector2 screenCenter = { (float)screenW * 0.5f, (float)screenH * 0.5f };
        Vector2 dir = { originScreen.x - screenCenter.x, originScreen.y - screenCenter.y };
        float len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
        if (len > 0.001f)
        {
            dir.x /= len;
            dir.y /= len;

            float padEdge = 36.0f;
            float boundLeft = viewLeft + padEdge;
            float boundRight = viewRight - padEdge;
            float boundTop = viewTop + padEdge;
            float boundBottom = viewBottom - padEdge;

            float tMax = 1e30f;
            if (dir.x > 0.0001f)  tMax = std::min(tMax, (boundRight - screenCenter.x) / dir.x);
            if (dir.x < -0.0001f) tMax = std::min(tMax, (boundLeft - screenCenter.x) / dir.x);
            if (dir.y > 0.0001f)  tMax = std::min(tMax, (boundBottom - screenCenter.y) / dir.y);
            if (dir.y < -0.0001f) tMax = std::min(tMax, (boundTop - screenCenter.y) / dir.y);

            Vector2 tip = { screenCenter.x + dir.x * tMax, screenCenter.y + dir.y * tMax };
            Vector2 perp = { -dir.y, dir.x };

            float arrowLen = 18.0f;
            float arrowHalfW = 9.0f;
            Vector2 baseCenter = { tip.x - dir.x * arrowLen, tip.y - dir.y * arrowLen };
            Vector2 pLeft = { baseCenter.x + perp.x * arrowHalfW, baseCenter.y + perp.y * arrowHalfW };
            Vector2 pRight = { baseCenter.x - perp.x * arrowHalfW, baseCenter.y - perp.y * arrowHalfW };

            DrawTriangle(tip, pRight, pLeft, GOLD);
            DrawTriangleLines(tip, pRight, pLeft, SKYBLUE);

            const char* centerLabel = "Центр (0, 0)";
            int labelFont = 13;
            int labelW = MeasureText(centerLabel, labelFont);
            Vector2 textAnchor = { tip.x - dir.x * 26.0f, tip.y - dir.y * 26.0f };
            float tx = std::clamp(textAnchor.x - labelW * 0.5f, viewLeft + 4.0f, viewRight - (float)labelW - 4.0f);
            float ty = std::clamp(textAnchor.y - labelFont * 0.5f, viewTop + 4.0f, viewBottom - (float)labelFont - 4.0f);

            DrawRectangle((int)tx - 5, (int)ty - 3, labelW + 10, labelFont + 6, Fade(Color{ 14, 18, 28, 255 }, 0.88f));
            DrawRectangleLines((int)tx - 5, (int)ty - 3, labelW + 10, labelFont + 6, SKYBLUE);
            DrawTextRu(centerLabel, (int)tx, (int)ty, labelFont, GOLD);
        }
    }
}
