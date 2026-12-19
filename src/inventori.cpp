#include "structurs.hpp"
#include "equipment.hpp"
extern Texture2D inventori_texture;

Vector2 last_clicked_craft_btn_center = { 0.0f, 0.0f };

std::vector<std::string> item_pickup_sound_paths;
std::vector<std::string> item_place_sound_paths;

static std::unordered_map<std::string, Sound> cached_inv_sounds;

void UnloadInventorySoundsCache()
{
    for (auto& kv : cached_inv_sounds)
    {
        if (kv.second.frameCount > 0)
        {
            UnloadSound(kv.second);
        }
    }
    cached_inv_sounds.clear();
}

static void PlayCachedInventorySound(const std::string& rawPath)
{
    if (rawPath.empty() || rawPath == "none" || rawPath == "NONE") return;
    if (!IsAudioDeviceReady()) return;

    auto it = cached_inv_sounds.find(rawPath);
    if (it == cached_inv_sounds.end())
    {
        std::string foundPath = ResolveModAssetPath(rawPath);
        if (foundPath.empty()) foundPath = ResolveModAssetPath(std::string("sounds/") + rawPath);

        if (foundPath.empty())
        {
            cached_inv_sounds.emplace(rawPath, Sound{ 0 });
            return;
        }
        Sound s = LoadSound(foundPath.c_str());
        it = cached_inv_sounds.emplace(rawPath, s).first;
    }

    if (it->second.frameCount > 0)
    {
        PlaySound(it->second);
    }
}

static void PlayItemPickupSound(unsigned itemId)
{
    if (itemId == 0) return;
    if (itemId < item_pickup_sound_paths.size())
    {
        PlayCachedInventorySound(item_pickup_sound_paths[itemId]);
    }
}

static void PlayItemPlaceSound(unsigned itemId)
{
    if (itemId == 0) return;
    if (itemId < item_place_sound_paths.size())
    {
        PlayCachedInventorySound(item_place_sound_paths[itemId]);
    }
}

static float GetInvUiScale()
{
    float sx = (float)GetScreenWidth() / 1920.0f;
    float sy = (float)GetScreenHeight() / 1080.0f;
    float sc = std::min(sx, sy);
    return (sc < 0.45f) ? 0.45f : sc;
}

static inventori* active_player_inventory = nullptr;

    inventori::inventori()
    {
        active_player_inventory = this;
        for (size_t i = 0; i < bacpac.size(); i++)
        {
            bacpac[i].id = 0;
            bacpac[i].predmet = 0;
        }
    }
    // Твоя логика добавления предметов (ост ается без изменений)
slot inventori::add(slot item)
{
    if (item.id == 0 || item.predmet == 0) return { 0, 0 };

    // Газы и жидкости без колб аннигилируют при попытке попасть в рюкзак
    if (is_fluid_item((unsigned)item.id))
    {
        return { 0, 0 };
    }

    unsigned maxStack = GetItemMaxStack((unsigned)item.id);
    if (maxStack == 0) maxStack = 100;

    for (int i = 0; i < 40; i++)
    {
        if (item.id == bacpac[i].id && (unsigned)bacpac[i].predmet < maxStack)
        {
            unsigned total = (unsigned)bacpac[i].predmet + (unsigned)item.predmet;
            if (total <= maxStack)
            {
                bacpac[i].predmet = (uint16_t)total;
                item.predmet = 0;
                break;
            }
            else
            {
                unsigned a = total - maxStack;
                bacpac[i].predmet = (uint16_t)maxStack;
                item.predmet = (uint16_t)a;
            }
        }
    }
    if (item.predmet > 0)
    {
        for (int i = 0; i < 40; i++)
        {
            if (bacpac[i].predmet == 0)
            {
                bacpac[i].id = item.id;
                if ((unsigned)item.predmet <= maxStack)
                {
                    bacpac[i].predmet = item.predmet;
                    item.predmet = 0;
                    break;
                }
                else
                {
                    unsigned a = (unsigned)item.predmet - maxStack;
                    bacpac[i].predmet = (uint16_t)maxStack;
                    item.predmet = (uint16_t)a;
                }
            }
        }
    }

    if (item.predmet > 0)
    {
        return { item };
    }
    return { 0, 0 };
}

slot inventori::add_prefer_hotbar(slot item)
{
    if (item.id == 0 || item.predmet == 0) return { 0, 0 };
    if (is_fluid_item((unsigned)item.id)) return { 0, 0 };

    unsigned maxStack = GetItemMaxStack((unsigned)item.id);
    if (maxStack == 0) maxStack = 100;

    slot& activeSlot = get_active_slot();
    if (activeSlot.predmet == 0)
    {
        activeSlot.id = item.id;
        unsigned moveCnt = std::min((unsigned)item.predmet, maxStack);
        activeSlot.predmet = (uint16_t)moveCnt;
        item.predmet -= (uint16_t)moveCnt;
        hotbar_banner_item_id = (unsigned)activeSlot.id;
        hotbar_banner_timer = 2.5f;
    }
    else if (activeSlot.id == item.id && (unsigned)activeSlot.predmet < maxStack)
    {
        unsigned space = maxStack - (unsigned)activeSlot.predmet;
        unsigned moveCnt = std::min((unsigned)item.predmet, space);
        activeSlot.predmet += (uint16_t)moveCnt;
        item.predmet -= (uint16_t)moveCnt;
    }

    if (item.predmet > 0)
    {
        return add(item);
    }
    return { 0, 0 };
}

bool AddItemPreferHotbar(unsigned itemId, unsigned count)
{
    if (itemId == 0 || count == 0 || active_player_inventory == nullptr) return false;
    if (is_fluid_item(itemId)) return true;

    unsigned maxStack = GetItemMaxStack(itemId);
    if (maxStack == 0) maxStack = 100;

    unsigned remaining = count;
    while (remaining > 0)
    {
        uint16_t chunk = (remaining > maxStack) ? (uint16_t)maxStack : (uint16_t)remaining;
        slot rem = active_player_inventory->add_prefer_hotbar(slot(itemId, chunk));
        uint16_t added = chunk - rem.predmet;
        if (added == 0) return false;
        remaining -= added;
    }
    return true;
}

    //
int inventori::update_drag_and_drop(Vector3 dropPos)
{
    float uiScale = GetInvUiScale();
    int slotSize = std::max(24, (int)std::round(60.0f * uiScale));
    int padding = std::max(4, (int)std::round(10.0f * uiScale));
    int columns = 8;
    int rows = 5;

    // Координаты хотбара (последняя строка рюкзака: индексы 32..39)
    int barPad = std::max(4, (int)std::round(10.0f * uiScale));
    int barExtraH = std::max(8, (int)std::round(20.0f * uiScale));
    int barBottomMargin = std::max(6, (int)std::round(15.0f * uiScale));
    int barWidth = columns * (slotSize + padding) + barPad;
    int barHeight = slotSize + barExtraH;
    int hotStartX = (GetScreenWidth() - barWidth) / 2 + barPad;
    int hotStartY = GetScreenHeight() - barHeight - barBottomMargin;

    int invGridW = columns * (slotSize + padding);
    int invGridH = rows * (slotSize + padding);
    int startX = (int)(GetScreenWidth() / 2.4f) - (invGridW / 3);
    if (has_opened_block || has_opened_inserter || has_opened_drill || has_opened_lab)
    {
        startX = (GetScreenWidth() - invGridW) / 2; // Основной инвентарь строго по центру экрана
    }

    float screenH = (float)GetScreenHeight();
    float hotbarTotalH = (float)(barHeight + barBottomMargin);
    float closedStartY = screenH / 3.0f;
    float openStartY = std::max(closedStartY, screenH - hotbarTotalH - (float)invGridH - 18.0f);
    int startY = (int)std::round(Lerp(closedStartY, openStartY, player_equipment.panel_anim_t));

    Vector2 mousePos = GetMousePosition();
    bool isShiftHeld = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);


    // 1. НАЖАТИЕ МЫШИ: Мгновенная переадресация по Shift+ЛКМ или взятие предмета
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !is_dragging)
    {
        for (int i = 0; i < 40; i++)
        {
            int col = i % columns;
            int row = i / columns;
            int x = startX + col * (slotSize + padding);
            int y = startY + row * (slotSize + padding);

            if (mousePos.x >= x && mousePos.x <= (x + slotSize) &&
                mousePos.y >= y && mousePos.y <= (y + slotSize))
            {
                if (bacpac[i].predmet > 0)
                {
                    // Мгновенная переадресация стака в открытый завод по Shift+ЛКМ
                    if (isShiftHeld && has_opened_block)
                    {
                        auto gIt = world_grids.find(opened_block_target.grid_id);
                        if (gIt != world_grids.end())
                        {
                            auto it = gIt->second.blocks.find(opened_block_target.pos);
                            if (it != gIt->second.blocks.end())
                            {
                                bloks& b = it->second;
                                const crawt* rec = b.get_recipe();
                                if (rec)
                                {
                                    auto moveToInput = [&](unsigned reqId, uint16_t& inStorage) {
                                        if (reqId != 0 && (unsigned)bacpac[i].id == reqId && inStorage < 100 && bacpac[i].predmet > 0)
                                        {
                                            unsigned space = 100 - inStorage;
                                            unsigned moveCnt = ((unsigned)bacpac[i].predmet < space) ? (unsigned)bacpac[i].predmet : space;
                                            inStorage += (uint16_t)moveCnt;
                                            bacpac[i].predmet -= (uint16_t)moveCnt;
                                            if (bacpac[i].predmet == 0) bacpac[i].id = 0;
                                        }
                                    };

                                    moveToInput((unsigned)rec->in1.id, b.in1);
                                    moveToInput((unsigned)rec->in2.id, b.in2);
                                    moveToInput((unsigned)rec->in3.id, b.in3);
                                }
                            }
                        }
                        return 0;
                    }

                    // Мгновенная установка фильтра манипулятора по Shift+ЛКМ (с предварительным опустошением руки!)
                    if (isShiftHeld && has_opened_inserter)
                    {
                        auto gIt = world_grids.find(opened_inserter_target.grid_id);
                        if (gIt != world_grids.end())
                        {
                            auto it = gIt->second.inserters.find(opened_inserter_target.pos);
                            if (it != gIt->second.inserters.end())
                            {
                                inserter_node& ins = it->second;
                                if (ins.count > 0 && ins.item_id != 0)
                                {
                                    slot rem = add(slot((uint32_t)ins.item_id, (uint8_t)ins.count));
                                    if (rem.id != 0 && rem.predmet > 0)
                                    {
                                        droped.push_back(drop(dropPos, rem));
                                    }
                                    ins.count = 0;
                                    ins.moving = 0;
                                    ins.timer = 0.0f;
                                }

                                ins.item_id = bacpac[i].id;
                                ins.filter_on = 1;
                            }
                        }
                        return 0;
                    }

                    is_dragging = true;
                    drag_source_index = i;
                    dragged_item = bacpac[i];
                    drag_angle = 0.0f;
                    drag_angular_vel = 0.0f;
                    PlayItemPickupSound((unsigned)dragged_item.id);
                    bacpac[i] = { 0, 0 };
                    break;
                }
            }
        }
    }

    // 2. ОТПУСКАНИЕ МЫШИ: Если панель экипировки открыта и курсор над ней — даём ей первой обработать вставку
    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT) && is_dragging &&
        !has_opened_block && !has_opened_inserter && !has_opened_drill && !has_opened_lab &&
        player_equipment.panel_anim_t > 0.01f)
    {
        float tabH = std::max(24.0f, std::round(34.0f * uiScale));
        float tabY = (float)startY - tabH - 6.0f;
        float pw = std::min((float)GetScreenWidth() - 40.0f, 920.0f * uiScale);
        float px = ((float)GetScreenWidth() - pw) * 0.5f;
        float panelTop = 16.0f;
        float panelBottom = std::max(panelTop + 140.0f, tabY - 8.0f);
        if (CheckCollisionPointRec(mousePos, { px, panelTop, pw, panelBottom - panelTop }))
        {
            return 0; // DrawEquipmentPanel внутри inv.draw() завершит вставку в этом же кадре
        }
    }

    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT) && is_dragging)
    {
        int target_slot_index = -1;

        // Проверяем 40 ячеек основного рюкзака
        for (int i = 0; i < 40; i++)
        {
            int col = i % columns;
            int row = i / columns;
            int x = startX + col * (slotSize + padding);
            int y = startY + row * (slotSize + padding);

            if (mousePos.x >= x && mousePos.x <= (x + slotSize) &&
                mousePos.y >= y && mousePos.y <= (y + slotSize))
            {
                target_slot_index = i;
                break;
            }
        }

        // Если не попали в окно рюкзака — проверяем 8 ячеек нижней панели хотбара (индексы 32..39)
        if (target_slot_index == -1)
        {
            for (int h = 0; h < columns; h++)
            {
                int hx = hotStartX + h * (slotSize + padding);
                int hy = hotStartY;

                if (mousePos.x >= hx && mousePos.x <= (hx + slotSize) &&
                    mousePos.y >= hy && mousePos.y <= (hy + slotSize))
                {
                    target_slot_index = 32 + h;
                    break;
                }
            }
        }

        if (target_slot_index != -1)
        {
            unsigned placedItemId = (unsigned)dragged_item.id;
            if (is_fluid_item(placedItemId))
            {
                dragged_item = { 0, 0 };
                is_dragging = false;
                drag_source_index = -1;
                drag_angle = 0.0f;
                drag_angular_vel = 0.0f;
                return 0;
            }

            if (bacpac[target_slot_index].predmet == 0)
            {
                bacpac[target_slot_index] = dragged_item;
                PlayItemPlaceSound(placedItemId);
            }
            else if (bacpac[target_slot_index].id == dragged_item.id)
            {
                unsigned maxSt = GetItemMaxStack(placedItemId);
                if (maxSt == 0) maxSt = 100;
                unsigned total = (unsigned)bacpac[target_slot_index].predmet + (unsigned)dragged_item.predmet;
                if (total <= maxSt)
                {
                    bacpac[target_slot_index].predmet = (uint16_t)total;
                }
                else
                {
                    bacpac[target_slot_index].predmet = (uint16_t)maxSt;
                    slot rem(dragged_item.id, (uint16_t)(total - maxSt));
                    if (drag_source_index >= 0) bacpac[drag_source_index] = rem;
                    else
                    {
                        slot left = add(rem);
                        if (left.id != 0 && left.predmet > 0) droped.push_back(drop(dropPos, left));
                    }
                }
                PlayItemPlaceSound(placedItemId);
            }
            else
            {
                if (drag_source_index >= 0)
                {
                    bacpac[drag_source_index] = bacpac[target_slot_index];
                    bacpac[target_slot_index] = dragged_item;
                    PlayItemPlaceSound(placedItemId);
                }
                else
                {
                    slot rem = add(dragged_item);
                    if (rem.predmet > 0)
                    {
                        dragged_item = rem;
                        return 0; // Оставляем остаток в руке, чтобы не выкидывать в космос случайно
                    }
                    PlayItemPlaceSound(placedItemId);
                }
            }
        }
        else
        {
            PlayItemPlaceSound((unsigned)dragged_item.id);
            is_dragging = false;
            drag_source_index = -1;
            drag_angle = 0.0f;
            drag_angular_vel = 0.0f;
            return 1;
        }

        is_dragging = false;
        drag_source_index = -1;
        drag_angle = 0.0f;
        drag_angular_vel = 0.0f;
    }

    return 0;
}

bool inventori::can_min_amount(unsigned item_id, unsigned amount)
{
    if (item_id == 0 || amount == 0) return true;
    unsigned total = 0;
    for (int i = 0; i < 40; i++)
    {
        if ((unsigned)bacpac[i].id == item_id)
        {
            total += bacpac[i].predmet;
            if (total >= amount) return true;
        }
    }
    return false;
}
// Только списание: вызываем, когда can_min вернул true для всех ресурсов
void inventori::do_min_amount(unsigned item_id, unsigned amount)
{
    if (item_id == 0 || amount == 0) return;
    for (int i = 39; i >= 0; i--)
    {
        if ((unsigned)bacpac[i].id == item_id)
        {
            if (amount < bacpac[i].predmet)
            {
                bacpac[i].predmet -= (uint8_t)amount;
                return;
            }
            else
            {
                amount -= bacpac[i].predmet;
                bacpac[i] = { 0, 0 };
                if (amount == 0) return;
            }
        }
    }
}

bool inventori::can_min(slot m)
{
    return can_min_amount((unsigned)m.id, (unsigned)m.predmet);
}

void inventori::do_min(slot m)
{
    do_min_amount((unsigned)m.id, (unsigned)m.predmet);
}

void inventori::draw(Vector3 dropPos)
{
    float uiScale = GetInvUiScale();
    int slotSize = std::max(24, (int)std::round(60.0f * uiScale));
    int padding = std::max(4, (int)std::round(10.0f * uiScale));
    int bgPad = std::max(4, (int)std::round(10.0f * uiScale));
    int columns = 8;
    int rows = 5;
    
    int invGridW = columns * (slotSize + padding);
    int startX = (int)(GetScreenWidth() / 2.4f) - (invGridW / 3);
    if (has_opened_block || has_opened_inserter || has_opened_drill || has_opened_lab)
    {
        startX = (GetScreenWidth() - invGridW) / 2; // Основной инвентарь строго по центру экрана
    }

    float dtAnim = GetFrameTime();
    if (dtAnim > 0.05f) dtAnim = 0.05f;
    player_equipment.UpdatePanelAnimation(dtAnim);

    int barExtraH = std::max(8, (int)std::round(20.0f * uiScale));
    int barBottomMargin = std::max(6, (int)std::round(15.0f * uiScale));
    float hotbarTotalH = (float)(slotSize + barExtraH + barBottomMargin);

    int invGridH = rows * (slotSize + padding);
    float screenH = (float)GetScreenHeight();
    float closedStartY = screenH / 3.0f;
    float openStartY = std::max(closedStartY, screenH - hotbarTotalH - (float)invGridH - 18.0f);
    float curStartY = Lerp(closedStartY, openStartY, player_equipment.panel_anim_t);
    int startY = (int)std::round(curStartY);

    float tabH = std::max(24.0f, std::round(34.0f * uiScale));
    float tabW = (float)(invGridW - padding);
    float tabX = (float)startX;
    float tabY = curStartY - tabH - 6.0f;

    // Кнопка-полоска [ РУКИ И МОДУЛИ ], приклеенная сверху к ширине инвентаря
    bool inMachineUi = has_opened_block || has_opened_inserter || has_opened_drill || has_opened_lab;
    if (!inMachineUi && gamerules.allow_modules_ui)
    {
        Rectangle toggleBtn = { tabX, tabY, tabW, tabH };
        bool hoverBtn = CheckCollisionPointRec(GetMousePosition(), toggleBtn);

        if (ui_theme.tex_equip_tab_btn.id != 0)
        {
            DrawTexturePro(ui_theme.tex_equip_tab_btn,
                           { 0, 0, (float)ui_theme.tex_equip_tab_btn.width, (float)ui_theme.tex_equip_tab_btn.height },
                           toggleBtn, { 0, 0 }, 0.0f, hoverBtn ? Color{ 255, 245, 210, 255 } : WHITE);
        }
        else
        {
            Color fill = player_equipment.panel_open ? Color{ 38, 62, 96, 245 } : Color{ 22, 30, 46, 235 };
            if (hoverBtn) fill = Color{ 48, 76, 118, 250 };
            DrawRectangleRec(toggleBtn, fill);
            DrawRectangleLinesEx(toggleBtn, 1.8f, hoverBtn ? GOLD : SKYBLUE);
        }

        const char* btnLabel = player_equipment.panel_open ? "[ СКРЫТЬ РУКИ И МОДУЛИ ]" : "[ РУКИ И МОДУЛИ ]";
        int btnFont = std::max(11, (int)std::round(16.0f * uiScale));
        Vector2 tSz = (gameFont.texture.id != 0)
            ? MeasureTextEx(gameFont, btnLabel, (float)btnFont, 1.0f)
            : Vector2{ (float)MeasureText(btnLabel, btnFont), (float)btnFont };
        DrawTextRu(btnLabel, (int)(tabX + (tabW - tSz.x) * 0.5f), (int)(tabY + (tabH - tSz.y) * 0.5f), btnFont, GOLD);

        if (hoverBtn && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        {
            player_equipment.panel_open = !player_equipment.panel_open;
        }
    }
    else
    {
        player_equipment.panel_open = false;
        player_equipment.panel_anim_t = 0.0f;
    }

    Texture2D activeInvBg = (ui_theme.tex_inv_bg.id != 0) ? ui_theme.tex_inv_bg : inventori_texture;
    if (activeInvBg.id != 0)
    {
        Rectangle source = { 0.0f, 0.0f, (float)activeInvBg.width, (float)activeInvBg.height };
        Rectangle dest = {
            (float)(startX - bgPad),
            (float)(startY - bgPad),
            (float)(columns * (slotSize + padding) + bgPad),
            (float)(rows * (slotSize + padding) + bgPad)
        };
        DrawTexturePro(activeInvBg, source, dest, { 0.0f, 0.0f }, 0.0f, WHITE);
    }

    int idFontSize = std::max(12, (int)std::round(30.0f * uiScale));
    int cntFontSize = std::max(10, (int)std::round(16.0f * uiScale));

    for (int i = 0; i < 40; i++)
    {
        if (bacpac[i].predmet != 0)
        {
            int col = i % columns;
            int row = i / columns;
            int x = startX + col * (slotSize + padding);
            int y = startY + row * (slotSize + padding);
            
            unsigned id = bacpac[i].id;

            Rectangle slotRect = { (float)x, (float)y, (float)slotSize, (float)slotSize };
            if (CheckCollisionPointRec(GetMousePosition(), slotRect))
            {
                hovered_tooltip_item_id = id;
            }

            if (id < item_textures.size() && item_textures[id].id != 0)
            {
                Texture2D tex = item_textures[id];
                Rectangle src = { 0.0f, 0.0f, (float)tex.width, (float)tex.height };
                Rectangle dst = { (float)x + 2.0f * uiScale, (float)y + 2.0f * uiScale, (float)slotSize - 4.0f * uiScale, (float)slotSize - 4.0f * uiScale };
                DrawTexturePro(tex, src, dst, { 0.0f, 0.0f }, 0.0f, WHITE);
            }
            else
            {
                DrawTextRu(TextFormat("%d", bacpac[i].id), x + (int)(22.0f * uiScale), y + (int)(10.0f * uiScale), idFontSize, WHITE);
            }

            DrawTextRu(TextFormat("x%d", bacpac[i].predmet), x + (int)(5.0f * uiScale), y + slotSize - cntFontSize - 2, cntFontSize, LIGHTGRAY);
        }
    }

    if (!inMachineUi && player_equipment.panel_anim_t > 0.01f)
    {
        player_equipment.DrawEquipmentPanel(tabY, dragged_item, is_dragging, drag_source_index, bacpac, dropPos);
    }

    if (is_dragging)
    {
        float dt = GetFrameTime();
        if (dt > 0.05f) dt = 0.05f;
        if (dt < 0.0001f) dt = 0.016f;

        Vector2 mousePos = GetMousePosition();
        Vector2 mouseDelta = GetMouseDelta();

        // Физика подвешенного на нити маятника
        const float springK = 140.0f;
        const float damping = 10.5f;
        const float impulseFactor = 0.85f;

        drag_angular_vel += (mouseDelta.x * impulseFactor) - (springK * drag_angle + damping * drag_angular_vel) * dt;
        drag_angle += drag_angular_vel * dt;
        drag_angle = std::clamp(drag_angle, -42.0f, 42.0f);

        unsigned id = dragged_item.id;
        float iconW = (float)slotSize - 4.0f * uiScale;
        float iconH = (float)slotSize - 4.0f * uiScale;

        if (id < item_textures.size() && item_textures[id].id != 0)
        {
            Texture2D tex = item_textures[id];
            Rectangle src = { 0.0f, 0.0f, (float)tex.width, (float)tex.height };
            // Точка опоры — верхний центр иконки (подвес на курсоре)
            Rectangle dst = { mousePos.x, mousePos.y - iconH * 0.25f, iconW, iconH };
            Vector2 origin = { iconW * 0.5f, 0.0f };
            DrawTexturePro(tex, src, dst, origin, drag_angle, WHITE);
        }
        else
        {
            float rad = drag_angle * DEG2RAD;
            float swingOffsetX = -std::sin(rad) * (iconH * 0.5f);
            DrawTextRu(TextFormat("%d", dragged_item.id), (int)(mousePos.x + swingOffsetX - 15.0f * uiScale), (int)(mousePos.y - 10.0f * uiScale), std::max(14, (int)std::round(35.0f * uiScale)), ORANGE);
        }

        DrawTextRu(TextFormat("x%d", dragged_item.predmet), (int)(mousePos.x + 10.0f * uiScale), (int)(mousePos.y + 10.0f * uiScale), std::max(11, (int)std::round(18.0f * uiScale)), YELLOW);
    }
}

int inventori::draw_craft_list(const std::vector<crawt>& cr)
{
    int clicked_recipe = -1;

    float uiScale = GetInvUiScale();
    const int slotSize = std::max(24, (int)std::round(60.0f * uiScale));
    const int padding = std::max(4, (int)std::round(10.0f * uiScale));
    const int bgPad = std::max(4, (int)std::round(10.0f * uiScale));
    const int columns = 8;
    const int rows = 5;

    int barExtraH = std::max(8, (int)std::round(20.0f * uiScale));
    int barBottomMargin = std::max(6, (int)std::round(15.0f * uiScale));
    float hotbarTotalH = (float)(slotSize + barExtraH + barBottomMargin);

    int invGridH = rows * (slotSize + padding);
    float screenH = (float)GetScreenHeight();
    float closedStartY = screenH / 3.0f;
    float openStartY = std::max(closedStartY, screenH - hotbarTotalH - (float)invGridH - 18.0f);

    int startX = (int)(GetScreenWidth() / 2.4f) - ((columns * (slotSize + padding)) / 3);
    int startY = (int)std::round(Lerp(closedStartY, openStartY, player_equipment.panel_anim_t));

    int panelWidth = (int)std::round(390.0f * uiScale);
    int panelHeight = rows * (slotSize + padding) + bgPad;
    int gap = (int)std::round(25.0f * uiScale);

    int panelX = startX - panelWidth - gap;
    int panelY = startY;

    Rectangle panelRect = { (float)(panelX - bgPad), (float)(panelY - bgPad), (float)panelWidth, (float)panelHeight };
    if (inventori_crawt.id != 0 )
    {
        Rectangle srcBg = { 0.0f, 0.0f, (float)inventori_crawt.width, (float)inventori_crawt.height };
        DrawTexturePro(inventori_crawt, srcBg, panelRect, { 0.0f, 0.0f }, 0.0f, WHITE);
    }
    else
    {
        DrawRectangleRec(panelRect, Fade(BLACK, 0.6f));
    }

    int titleFont = std::max(12, (int)std::round(20.0f * uiScale));
    DrawTextRu("CRAFTING", panelX, panelY - titleFont - (int)std::round(10.0f * uiScale), titleFont, SKYBLUE);

    Vector2 mousePos = GetMousePosition();

    // Кнопка на шаг назад (стрелка вправо в правом верхнем углу окна крафта, если не в папке 0)
    if (current_craft_folder != 0)
    {
        float btnW = 38.0f * uiScale;
        float btnH = 24.0f * uiScale;
        Rectangle backBtn = { (float)(panelX + panelWidth - (int)(48.0f * uiScale)), (float)(panelY - (int)(34.0f * uiScale)), btnW, btnH };
        bool hoverBack = CheckCollisionPointRec(mousePos, backBtn);

        DrawRectangleRec(backBtn, hoverBack ? SKYBLUE : Fade(DARKBLUE, 0.85f));
        DrawRectangleLinesEx(backBtn, 1.5f, WHITE);
        DrawTextRu("<-", (int)(backBtn.x + 11.0f * uiScale), (int)(backBtn.y + 3.0f * uiScale), std::max(11, (int)std::round(18.0f * uiScale)), WHITE);


        if (hoverBack && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        {
            uint8_t parentFolder = 0;
            for (size_t f = 0; f < craft_folders.size(); f++)
            {
                if (craft_folders[f].open_id == current_craft_folder)
                {
                    parentFolder = craft_folders[f].parent_id;
                    break;
                }
            }
            current_craft_folder = parentFolder;
            craft_scroll_row = 0;
        }
    }

    // Собираем общий список отображаемых строк в текущей папке: сначала видимые папки, затем открытые крафты
    struct CraftListEntry
    {
        bool is_folder = false;
        int index = -1;
    };
    std::vector<CraftListEntry> entries;

    for (int f = 0; f < (int)craft_folders.size(); f++)
    {
        if (craft_folders[f].visible && craft_folders[f].parent_id == current_craft_folder)
        {
            entries.push_back({ true, f });
        }
    }

    for (int r = 0; r < (int)cr.size(); r++)
    {
        if (cr[r].unlocked && !cr[r].factory_only && cr[r].folder_id == current_craft_folder)
        {
            entries.push_back({ false, r });
        }
    }


    int rowHeight = std::max(24, (int)std::round(52.0f * uiScale));
    int rowPadding = std::max(3, (int)std::round(6.0f * uiScale));
    int visibleRows = std::max(1, (panelHeight - bgPad) / (rowHeight + rowPadding));

    int maxScroll = (int)entries.size() - visibleRows;
    if (maxScroll < 0) maxScroll = 0;
    if (craft_scroll_row > maxScroll) craft_scroll_row = maxScroll;
    if (craft_scroll_row < 0) craft_scroll_row = 0;

    if (CheckCollisionPointRec(mousePos, panelRect))
    {
        float wheel = GetMouseWheelMove();
        if (wheel != 0.0f)
        {
            craft_scroll_row -= (int)wheel;
            if (craft_scroll_row < 0) craft_scroll_row = 0;
            if (craft_scroll_row > maxScroll) craft_scroll_row = maxScroll;
        }
    }

    int miniIdFont = std::max(9, (int)std::round(15.0f * uiScale));
    int miniCntFont = std::max(8, (int)std::round(12.0f * uiScale));

    auto drawMiniSlot = [&](slot item, int ix, int iy, int size, Color borderColor, bool showCount)
    {
        Rectangle miniRect = { (float)ix, (float)iy, (float)size, (float)size };
        if (item.id != 0 && CheckCollisionPointRec(GetMousePosition(), miniRect))
        {
            hovered_tooltip_item_id = (unsigned)item.id;
        }
        DrawRectangle(ix, iy, size, size, Fade(BLACK, 0.45f));
        DrawRectangleLines(ix, iy, size, size, borderColor);

        unsigned itemId = (unsigned)item.id;
        unsigned itemCount = (unsigned)item.predmet;

        bool hasTex = (itemId < item_textures.size() && item_textures[itemId].id != 0);
        if (hasTex)
        {
            Texture2D tex = item_textures[itemId];
            Rectangle src = { 0.0f, 0.0f, (float)tex.width, (float)tex.height };
            Rectangle dst = { (float)ix + 2.0f * uiScale, (float)iy + 2.0f * uiScale, (float)size - 4.0f * uiScale, (float)size - 4.0f * uiScale };
            DrawTexturePro(tex, src, dst, { 0.0f, 0.0f }, 0.0f, WHITE);
        }
        else
        {
            DrawTextRu(TextFormat("%u", itemId), ix + (int)(6.0f * uiScale), iy + (int)(6.0f * uiScale), miniIdFont, WHITE);
        }

        if (showCount)
        {
            DrawTextRu(TextFormat("x%u", itemCount), ix + (int)(3.0f * uiScale), iy + size - miniCntFont - 2, miniCntFont, WHITE);
        }
    };

    int folderFont1 = std::max(10, (int)std::round(15.0f * uiScale));
    int folderFontSingle = std::max(10, (int)std::round(16.0f * uiScale));
    int timeFont = std::max(9, (int)std::round(14.0f * uiScale));
    int arrowFont = std::max(10, (int)std::round(15.0f * uiScale));

    for (int i = 0; i < visibleRows; i++)
    {
        int entryIdx = craft_scroll_row + i;
        if (entryIdx >= (int)entries.size()) break;

        int rx = panelX;
        int ry = panelY + i * (rowHeight + rowPadding);
        int rw = panelWidth - (int)std::round(20.0f * uiScale);
        int rh = rowHeight;

        Rectangle rowRect = { (float)rx, (float)ry, (float)rw, (float)rh };
        bool isHovered = CheckCollisionPointRec(mousePos, rowRect);

        int iconSize = std::max(18, (int)std::round(40.0f * uiScale));
        int iconY = ry + (rh - iconSize) / 2;

        // --- ВАРИАНТ 1: ЭТО ПАПКА ---
        if (entries[entryIdx].is_folder)
        {
            const CraftFolder& folder = craft_folders[entries[entryIdx].index];

            if (isHovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
            {
                current_craft_folder = folder.open_id;
                craft_scroll_row = 0;
                break;
            }

            if (inventori_crawt_slot.id != 0)
            {
                Color slotTint = isHovered ? Color{ 200, 230, 255, 255 } : Color{ 210, 220, 240, 255 };
                Rectangle srcSlot = { 0.0f, 0.0f, (float)inventori_crawt_slot.width, (float)inventori_crawt_slot.height };
                DrawTexturePro(inventori_crawt_slot, srcSlot, rowRect, { 0.0f, 0.0f }, 0.0f, slotTint);
            }
            else
            {
                Color bgCol = isHovered ? Fade(SKYBLUE, 0.45f) : Fade(DARKBLUE, 0.45f);
                DrawRectangleRec(rowRect, bgCol);
                DrawRectangleLines(rx, ry, rw, rh, isHovered ? WHITE : SKYBLUE);
            }

            // Иконка папки в том же месте, где иконка результата крафта
            drawMiniSlot(slot(folder.icon_id, 1), rx + (int)(6.0f * uiScale), iconY, iconSize, SKYBLUE, false);

            // Текст в 2 строки (по 2 слова на строку)
            int textX = rx + (int)(6.0f * uiScale) + iconSize + (int)(10.0f * uiScale);
            if (!folder.line2.empty())
            {
                DrawTextRu(folder.line1.c_str(), textX, ry + (int)(8.0f * uiScale), folderFont1, WHITE);
                DrawTextRu(folder.line2.c_str(), textX, ry + (int)(27.0f * uiScale), folderFont1, LIGHTGRAY);
            }
            else
            {
                DrawTextRu(folder.line1.c_str(), textX, ry + (int)(18.0f * uiScale), folderFontSingle, WHITE);
            }

            continue;
        }

        // --- ВАРИАНТ 2: ЭТО ОБЫЧНЫЙ КРАФТ ---
        int recipeIndex = entries[entryIdx].index;
        const crawt& r = cr[recipeIndex];
        bool canCraft = can_min(r.in1) && can_min(r.in2) && can_min(r.in3);

        if (isHovered)
        {
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))
            {
                clicked_recipe = recipeIndex;
                last_clicked_craft_btn_center = { rowRect.x + rowRect.width * 0.5f, rowRect.y + rowRect.height * 0.5f };
            }
        }

        if (inventori_crawt_slot.id != 0)
        {
            Color slotTint = canCraft ? WHITE : Color{ 160, 160, 160, 255 };
            if (isHovered)
            {
                slotTint = canCraft ? Color{ 200, 255, 200, 255 } : Color{ 220, 220, 220, 255 };
            }

            Rectangle srcSlot = { 0.0f, 0.0f, (float)inventori_crawt_slot.width, (float)inventori_crawt_slot.height };
            DrawTexturePro(inventori_crawt_slot, srcSlot, rowRect, { 0.0f, 0.0f }, 0.0f, slotTint);
        }
        else
        {
            Color bgCol = canCraft ? Fade(DARKGREEN, 0.55f) : Fade(DARKGRAY, 0.35f);
            if (isHovered) bgCol = canCraft ? Fade(GREEN, 0.75f) : Fade(GRAY, 0.5f);

            Color lineCol = GRAY;
            if (isHovered) lineCol = WHITE;
            else if (canCraft) lineCol = GREEN;

            DrawRectangleRec(rowRect, bgCol);
            DrawRectangleLines(rx, ry, rw, rh, lineCol);
        }

        int curX = rx + (int)(6.0f * uiScale);
        drawMiniSlot(r.out1, curX, iconY, iconSize, GOLD, true);
        curX += iconSize + (int)(4.0f * uiScale);

        if (r.out2.id != 0 && r.out2.predmet > 0)
        {
            drawMiniSlot(r.out2, curX, iconY, iconSize, ORANGE, true);
            curX += iconSize + (int)(6.0f * uiScale);
        }

        DrawTextRu(TextFormat("%.1fs", (float)r.time / 10.0f), curX, ry + (int)(19.0f * uiScale), timeFont, LIGHTGRAY);
        curX += (int)(38.0f * uiScale);
        DrawTextRu("<-", curX, ry + (int)(18.0f * uiScale), arrowFont, WHITE);

        int reqX = curX + (int)(24.0f * uiScale);
        int reqStep = iconSize + (int)(6.0f * uiScale);
        if (r.in1.id != 0)
        {
            drawMiniSlot(r.in1, reqX, iconY, iconSize, can_min(r.in1) ? GREEN : RED, true);
            reqX += reqStep;
        }
        if (r.in2.id != 0)
        {
            drawMiniSlot(r.in2, reqX, iconY, iconSize, can_min(r.in2) ? GREEN : RED, true);
            reqX += reqStep;
        }
        if (r.in3.id != 0)
        {
            drawMiniSlot(r.in3, reqX, iconY, iconSize, can_min(r.in3) ? GREEN : RED, true);
        }
    }

    if ((int)entries.size() > visibleRows)
    {
        int barX = panelX + panelWidth - (int)(16.0f * uiScale);
        int barY = panelY;
        int barH = visibleRows * (rowHeight + rowPadding) - rowPadding;
        int barW = std::max(3, (int)std::round(4.0f * uiScale));

        DrawRectangle(barX, barY, barW, barH, Fade(GRAY, 0.3f));

        float ratio = (float)visibleRows / (float)entries.size();
        int thumbH = (int)(barH * ratio);
        if (thumbH < (int)(20.0f * uiScale)) thumbH = (int)(20.0f * uiScale);

        float scrollPercent = (maxScroll > 0) ? ((float)craft_scroll_row / (float)maxScroll) : 0.0f;
        int thumbY = barY + (int)((barH - thumbH) * scrollPercent);

        DrawRectangle(barX, thumbY, barW, thumbH, SKYBLUE);
    }

    return clicked_recipe;
}

slot& inventori::get_active_slot()
{
    if (hot_id < 1) hot_id = 1;
    if (hot_id > 8) hot_id = 8;
    return bacpac[32 + (hot_id - 1)];
}

const slot& inventori::get_active_slot() const
{
    int idx = hot_id;
    if (idx < 1) idx = 1;
    if (idx > 8) idx = 8;
    return bacpac[32 + (idx - 1)];
}

// Обновление выбранного слота (вызывать только при закрытом рюкзаке)
void inventori::update_hot_bar()
{
    uint8_t prevHotId = hot_id;

    // 1. Выбор по цифрам от 1 до 8
    for (int key = 0; key < 8; key++)
    {
        if (IsKeyPressed(KEY_ONE + key))
        {
            hot_id = (uint8_t)(key + 1);
        }
    }

    // 2. Переключение колёсиком мыши с зацикливанием по кругу
    if (IsActionPressed(ACT_HOTBAR_PREV))
    {
        hot_id--;
        if (hot_id < 1) hot_id = 8;
    }
    if (IsActionPressed(ACT_HOTBAR_NEXT))
    {
        hot_id++;
        if (hot_id > 8) hot_id = 1;
    }

    const slot& curSlot = get_active_slot();
    unsigned curItemId = (curSlot.predmet > 0) ? (unsigned)curSlot.id : 0u;

    if (hot_id != prevHotId)
    {
        if (curItemId != 0)
        {
            hotbar_banner_item_id = curItemId;
            hotbar_banner_timer = 2.5f;
        }
        else
        {
            hotbar_banner_item_id = 0;
            hotbar_banner_timer = 0.0f;
        }
    }
    else if (curItemId != 0 && curItemId != hotbar_banner_item_id)
    {
        hotbar_banner_item_id = curItemId;
        hotbar_banner_timer = 2.5f;
    }
    else if (curItemId == 0)
    {
        hotbar_banner_item_id = 0;
        hotbar_banner_timer = 0.0f;
    }
}

// Отрисовка хотбара в нижней части экрана
void inventori::draw_hot_bar()
{
    float uiScale = GetInvUiScale();
    const int slotSize = std::max(24, (int)std::round(60.0f * uiScale));
    const int padding = std::max(4, (int)std::round(10.0f * uiScale));
    const int columns = 8;

    int barPad = std::max(4, (int)std::round(10.0f * uiScale));
    int barExtraH = std::max(8, (int)std::round(20.0f * uiScale));
    int barBottomMargin = std::max(6, (int)std::round(15.0f * uiScale));

    int barWidth = columns * (slotSize + padding) + barPad;
    int barHeight = slotSize + barExtraH;

    int startX = (GetScreenWidth() - barWidth) / 2 + barPad;
    int startY = GetScreenHeight() - barHeight - barBottomMargin;

    // 1. Отрисовка фоновой текстуры hot
    Texture2D activeHotBg = (ui_theme.tex_hotbar_bg.id != 0) ? ui_theme.tex_hotbar_bg : hot;
    if (activeHotBg.id != 0)
    {
        Rectangle src = { 0.0f, 0.0f, (float)activeHotBg.width, (float)activeHotBg.height };
        Rectangle dst = {
            (float)(startX - barPad),
            (float)(startY - barPad),
            (float)barWidth,
            (float)barHeight
        };
        DrawTexturePro(activeHotBg, src, dst, { 0.0f, 0.0f }, 0.0f, WHITE);
    }
    else
    {
        DrawRectangle(startX - barPad, startY - barPad, barWidth, barHeight, Fade(BLACK, 0.6f));
    }

    int idFontSize = std::max(12, (int)std::round(30.0f * uiScale));
    int cntFontSize = std::max(10, (int)std::round(16.0f * uiScale));
    int numFontSize = std::max(9, (int)std::round(14.0f * uiScale));

    // 2. Отрисовка 8 слотов с привязкой по ссылке к последней строке рюкзака (индексы 32..39)
    for (int i = 0; i < columns; i++)
    {
        slot& linkedSlot = bacpac[32 + i];

        int x = startX + i * (slotSize + padding);
        int y = startY;

        unsigned itemId = (unsigned)linkedSlot.id;
        unsigned itemCount = (unsigned)linkedSlot.predmet;

        if (itemCount > 0 && itemId != 0)
        {
            Rectangle hRect = { (float)x, (float)y, (float)slotSize, (float)slotSize };
            if (CheckCollisionPointRec(GetMousePosition(), hRect))
            {
                hovered_tooltip_item_id = itemId;
            }
            if (itemId < item_textures.size() && item_textures[itemId].id != 0)
            {
                Texture2D tex = item_textures[itemId];
                Rectangle src = { 0.0f, 0.0f, (float)tex.width, (float)tex.height };
                Rectangle dst = { (float)x + 2.0f * uiScale, (float)y + 2.0f * uiScale, (float)slotSize - 4.0f * uiScale, (float)slotSize - 4.0f * uiScale };
                DrawTexturePro(tex, src, dst, { 0.0f, 0.0f }, 0.0f, WHITE);
            }
            else
            {
                DrawTextRu(TextFormat("%u", itemId), x + (int)(22.0f * uiScale), y + (int)(10.0f * uiScale), idFontSize, WHITE);
            }

            DrawTextRu(TextFormat("x%u", itemCount), x + (int)(5.0f * uiScale), y + slotSize - cntFontSize - 2, cntFontSize, LIGHTGRAY);
        }

        // Номер горячей клавиши (1..8) в правом верхнем углу ячейки
        DrawTextRu(TextFormat("%d", i + 1), x + slotSize - (int)(14.0f * uiScale), y + (int)(4.0f * uiScale), numFontSize, GRAY);

        // Выделение активного слота рамкой
        if ((i + 1) == hot_id)
        {
            float borderOff = 2.0f * uiScale;
            DrawRectangleLinesEx({ (float)x - borderOff, (float)y - borderOff, (float)slotSize + borderOff * 2.0f, (float)slotSize + borderOff * 2.0f }, std::max(1.5f, 3.0f * uiScale), GOLD);
        }
    }

    // 3. Название выбранного предмета над хотбаром в стиле Minecraft
    if (hotbar_banner_timer > 0.0f && hotbar_banner_item_id != 0)
    {
        float dt = GetFrameTime();
        if (dt > 0.05f) dt = 0.05f;
        if (dt < 0.0f) dt = 0.0f;
        hotbar_banner_timer = std::max(0.0f, hotbar_banner_timer - dt);

        if (hotbar_banner_timer > 0.0f)
        {
            float alpha = (hotbar_banner_timer < 0.5f) ? (hotbar_banner_timer / 0.5f) : 1.0f;
            const std::string& itemName = GetItemDisplayName(hotbar_banner_item_id);
            const char* titleTxt = itemName.c_str();
            int titleFontSize = std::max(14, (int)std::round(20.0f * uiScale));

            Vector2 txtSize = (gameFont.texture.id != 0)
                ? MeasureTextEx(gameFont, titleTxt, (float)titleFontSize, 1.0f)
                : Vector2{ (float)MeasureText(titleTxt, titleFontSize), (float)titleFontSize };

            int textX = (int)((GetScreenWidth() - txtSize.x) * 0.5f);
            int textY = startY - barPad - (int)txtSize.y - std::max(8, (int)std::round(14.0f * uiScale));

            int bgPadX = std::max(6, (int)std::round(10.0f * uiScale));
            int bgPadY = std::max(3, (int)std::round(4.0f * uiScale));
            DrawRectangle(textX - bgPadX, textY - bgPadY, (int)txtSize.x + bgPadX * 2, (int)txtSize.y + bgPadY * 2, Fade(BLACK, 0.45f * alpha));
            DrawTextRu(titleTxt, textX, textY, titleFontSize, Fade(WHITE, alpha));
        }
    }
}
