#include "mod_editor.hpp"
#include "structurs.hpp"
#include <cmath>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <unordered_set>

static std::unordered_map<std::string, Texture2D> editor_2d_tex_cache;

static std::string ToLowerExt(const std::string& p)
{
    size_t dot = p.find_last_of('.');
    if (dot == std::string::npos) return "";
    std::string ext = p.substr(dot);
    for (size_t i = 0; i < ext.size(); i++) ext[i] = (char)std::tolower((unsigned char)ext[i]);
    return ext;
}

static Texture2D GetEditor2DTexture(const std::string& relPath)
{
    if (relPath.empty() || relPath == "none" || relPath == "NONE") return Texture2D{ 0 };
    auto it = editor_2d_tex_cache.find(relPath);
    if (it != editor_2d_tex_cache.end()) return it->second;

    std::string resolved = ResolveModAssetPath(relPath);
    Texture2D tex = LoadTextureUtf8Safe(resolved);
    editor_2d_tex_cache.emplace(relPath, tex);
    return tex;
}

void InvalidateEditor2DCacheEntry(const std::string& relPath)
{
    if (relPath.empty()) return;
    auto it = editor_2d_tex_cache.find(relPath);
    if (it != editor_2d_tex_cache.end())
    {
        if (it->second.id != 0) UnloadTexture(it->second);
        editor_2d_tex_cache.erase(it);
    }
}

void PruneUnusedPreviewAssets(ModEditorWorkspace& ws)
{
    std::unordered_set<std::string> used;
    CollectUsedModAssets(ws, used);

    for (auto it = editor_2d_tex_cache.begin(); it != editor_2d_tex_cache.end(); )
    {
        if (used.find(it->first) == used.end())
        {
            if (it->second.id != 0) UnloadTexture(it->second);
            it = editor_2d_tex_cache.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void UnloadEditorPreviewCache(ModEditorWorkspace& ws)
{
    for (auto& kv : editor_2d_tex_cache)
    {
        if (kv.second.id != 0) UnloadTexture(kv.second);
    }
    editor_2d_tex_cache.clear();

    if (ws.gif_tex.id != 0)
    {
        UnloadTexture(ws.gif_tex);
        ws.gif_tex = { 0 };
    }
    if (ws.gif_image.data != nullptr)
    {
        UnloadImage(ws.gif_image);
        ws.gif_image = { 0 };
    }
    ws.loaded_gif_path.clear();
    ws.gif_frames = 0;
    ws.gif_cur_frame = 0;
}

static bool EditorPreviewButton(Rectangle rect, const char* label, bool active = false)
{
    Vector2 mouse = GetMousePosition();
    bool hover = CheckCollisionPointRec(mouse, rect);
    Color bg = active ? Color{ 44, 72, 108, 245 } : (hover ? Color{ 34, 46, 68, 245 } : Color{ 20, 26, 38, 235 });
    Color brd = active ? GOLD : (hover ? SKYBLUE : DARKGRAY);
    DrawRectangleRec(rect, bg);
    DrawRectangleLinesEx(rect, 1.5f, brd);

    int fSz = 15;
    Vector2 sz = (gameFont.texture.id != 0)
        ? MeasureTextEx(gameFont, label, (float)fSz, 1.0f)
        : Vector2{ (float)MeasureText(label, fSz), (float)fSz };
    DrawTextRu(label, (int)(rect.x + (rect.width - sz.x) * 0.5f), (int)(rect.y + (rect.height - sz.y) * 0.5f), fSz, active ? GOLD : WHITE);

    return hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

static void DrawEditorCoordinateAxes(float axisLen)
{
    // Ось X (+X красный, -X тёмно-красный)
    DrawLine3D({ 0.0f, 0.0f, 0.0f }, { axisLen, 0.0f, 0.0f }, RED);
    DrawLine3D({ 0.0f, 0.0f, 0.0f }, { -axisLen, 0.0f, 0.0f }, Fade(MAROON, 0.65f));
    DrawCylinderEx({ axisLen, 0.0f, 0.0f }, { axisLen + 0.45f, 0.0f, 0.0f }, 0.14f, 0.01f, 8, RED);

    // Ось Y (+Y зелёный, -Y тёмно-зелёный)
    DrawLine3D({ 0.0f, 0.0f, 0.0f }, { 0.0f, axisLen, 0.0f }, GREEN);
    DrawLine3D({ 0.0f, 0.0f, 0.0f }, { 0.0f, -axisLen, 0.0f }, Fade(DARKGREEN, 0.65f));
    DrawCylinderEx({ 0.0f, axisLen, 0.0f }, { 0.0f, axisLen + 0.45f, 0.0f }, 0.14f, 0.01f, 8, GREEN);

    // Ось Z (+Z синий, -Z тёмно-синий)
    DrawLine3D({ 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, axisLen }, SKYBLUE);
    DrawLine3D({ 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, -axisLen }, Fade(DARKBLUE, 0.65f));
    DrawCylinderEx({ 0.0f, 0.0f, axisLen }, { 0.0f, 0.0f, axisLen + 0.45f }, 0.14f, 0.01f, 8, SKYBLUE);

    // Метровые деления (насечки каждые 1.0 м)
    int maxTicks = std::min(25, (int)axisLen);
    for (int m = 1; m <= maxTicks; m++)
    {
        float fm = (float)m;
        float tickSz = (m % 5 == 0) ? 0.16f : 0.08f;
        DrawLine3D({ fm, -tickSz, 0.0f }, { fm, tickSz, 0.0f }, RED);
        DrawLine3D({ -fm, -tickSz, 0.0f }, { -fm, tickSz, 0.0f }, MAROON);

        DrawLine3D({ -tickSz, fm, 0.0f }, { tickSz, fm, 0.0f }, GREEN);
        DrawLine3D({ -tickSz, -fm, 0.0f }, { tickSz, -fm, 0.0f }, DARKGREEN);

        DrawLine3D({ -tickSz, 0.0f, fm }, { tickSz, 0.0f, fm }, SKYBLUE);
        DrawLine3D({ -tickSz, 0.0f, -fm }, { tickSz, 0.0f, -fm }, DARKBLUE);
    }
}

static float ComputeCurrentObjectHitboxExtent(const ModEditorWorkspace& ws)
{
    switch (ws.active_category)
    {
        case EditorCategory::GAMERULES:
            return 1.5f;
        case EditorCategory::MOBS:
            if (ws.selected_index >= 0 && ws.selected_index < (int)ws.mobs.size())
                return std::max(0.5f, ws.mobs[ws.selected_index].hitbox_radius);
            break;
        case EditorCategory::SPACE_ORES:
            return 2.5f;
        case EditorCategory::SPACE_PLANETS:
            if (ws.selected_index >= 0 && ws.selected_index < (int)ws.planets.size())
                return std::clamp(ws.planets[ws.selected_index].radius * 0.02f, 3.0f, 18.0f);
            break;
        case EditorCategory::TURRETS:
            return 1.8f;
        case EditorCategory::HANDS:
            return 0.9f;
        case EditorCategory::BLD_FOUNDATIONS:
        case EditorCategory::BLD_FACTORIES:
        case EditorCategory::BLD_CONVEYORS:
        case EditorCategory::BLD_INSERTERS:
        case EditorCategory::BLD_DRILLS:
        case EditorCategory::BLD_POWER_POLES:
        case EditorCategory::BLD_LABS:
        {
            const std::vector<EdBuildingEntry>* list = nullptr;
            if (ws.active_category == EditorCategory::BLD_FOUNDATIONS) list = &ws.foundations;
            else if (ws.active_category == EditorCategory::BLD_FACTORIES) list = &ws.factories;
            else if (ws.active_category == EditorCategory::BLD_CONVEYORS) list = &ws.conveyors;
            else if (ws.active_category == EditorCategory::BLD_INSERTERS) list = &ws.inserters;
            else if (ws.active_category == EditorCategory::BLD_DRILLS) list = &ws.drills;
            else if (ws.active_category == EditorCategory::BLD_POWER_POLES) list = &ws.power_poles;
            else if (ws.active_category == EditorCategory::BLD_LABS) list = &ws.labs;

            if (list && ws.selected_index >= 0 && ws.selected_index < (int)list->size())
            {
                const auto& b = (*list)[ws.selected_index];
                float maxDim = (float)std::max({ 1, b.size_x, b.size_y, b.size_z }) * 2.0f;
                return maxDim * 0.6f;
            }
            break;
        }
        default:
            break;
    }
    return 2.0f;
}

static void SpawnEditorTestAttack(ModEditorWorkspace& ws, int atkSlotIdx)
{
    Vector3 forward = Vector3Normalize(Vector3Subtract(ws.cam_target, ws.preview_cam.position));
    if (Vector3LengthSqr(forward) < 0.001f) forward = { 0.0f, 0.0f, 1.0f };

    float spd = 24.0f;
    float rad = 0.35f;
    Color col = (atkSlotIdx == 0) ? GOLD : ((atkSlotIdx == 1) ? ORANGE : SKYBLUE);

    if (ws.active_category == EditorCategory::MOBS && ws.selected_index >= 0 && ws.selected_index < (int)ws.mobs.size())
    {
        const auto& atk = ws.mobs[ws.selected_index].attacks[std::clamp(atkSlotIdx, 0, 2)];
        if (atk.speed > 1.0f) spd = std::min(60.0f, atk.speed * 0.5f);
        if (atk.radius > 0.05f) rad = std::clamp(atk.radius, 0.15f, 2.5f);
        if (!atk.sound_path.empty() && atk.sound_path != "none") PlayEquipmentConfigSound(atk.sound_path);
    }

    for (int k = -1; k <= 1; k++)
    {
        float ang = (float)k * 0.14f;
        Vector3 dir = { std::sin(ang), 0.05f, std::cos(ang) };
        dir = Vector3Normalize(dir);
        EditorTestProjectile p;
        p.pos = { 0.0f, 0.6f, 0.8f };
        p.vel = Vector3Scale(dir, spd);
        p.life = 2.2f;
        p.radius = rad;
        p.color = col;
        ws.test_projectiles.push_back(p);
    }
}

static void Draw2DOrGifPreview(ModEditorWorkspace& ws, Rectangle area, const std::string& relPath, const char* title)
{
    DrawRectangleRec(area, Color{ 14, 18, 28, 255 });
    DrawRectangleLinesEx(area, 1.5f, SKYBLUE);
    DrawTextRu(title, (int)area.x + 16, (int)area.y + 14, 20, GOLD);

    if (relPath.empty() || relPath == "none" || relPath == "NONE")
    {
        DrawTextRu("Текстура не назначена. Перетащите .png / .jpg / .gif из Проводника!",
                   (int)area.x + 24, (int)(area.y + area.height * 0.5f), 17, LIGHTGRAY);
        return;
    }

    std::string ext = ToLowerExt(relPath);
    Texture2D texToDraw = { 0 };

    if (ext == ".gif")
    {
        if (ws.loaded_gif_path != relPath)
        {
            if (ws.gif_tex.id != 0) { UnloadTexture(ws.gif_tex); ws.gif_tex = { 0 }; }
            if (ws.gif_image.data != nullptr) { UnloadImage(ws.gif_image); ws.gif_image = { 0 }; }
            ws.loaded_gif_path = relPath;
            ws.gif_frames = 0;
            ws.gif_cur_frame = 0;
            ws.gif_timer = 0.0f;

            std::string resolved = ResolveModAssetPath(relPath);
            if (!resolved.empty())
            {
                int frames = 0;
                ws.gif_image = LoadImageAnim(resolved.c_str(), &frames);
                if (ws.gif_image.data != nullptr && frames > 0)
                {
                    ws.gif_frames = frames;
                    ws.gif_tex = LoadTextureFromImage(ws.gif_image);
                }
            }
        }

        if (ws.gif_tex.id != 0 && ws.gif_frames > 1)
        {
            ws.gif_timer += GetFrameTime();
            if (ws.gif_timer >= 0.08f)
            {
                ws.gif_timer = 0.0f;
                ws.gif_cur_frame = (ws.gif_cur_frame + 1) % ws.gif_frames;
                size_t frameBytes = (size_t)ws.gif_image.width * (size_t)ws.gif_image.height * 4;
                unsigned char* framePtr = (unsigned char*)ws.gif_image.data + frameBytes * (size_t)ws.gif_cur_frame;
                UpdateTexture(ws.gif_tex, framePtr);
            }
        }
        texToDraw = ws.gif_tex;
    }
    else
    {
        texToDraw = GetEditor2DTexture(relPath);
    }

    if (texToDraw.id != 0)
    {
        float maxW = area.width * 0.62f;
        float maxH = area.height * 0.62f;
        float sc = std::min(maxW / (float)texToDraw.width, maxH / (float)texToDraw.height);
        float dw = (float)texToDraw.width * sc;
        float dh = (float)texToDraw.height * sc;
        Rectangle dst = { area.x + (area.width - dw) * 0.5f, area.y + (area.height - dh) * 0.5f, dw, dh };
DrawRectangleLinesEx({ dst.x - 4, dst.y - 4, dw + 8, dh + 8 }, 1.5f, Fade(SKYBLUE, 0.5f));
DrawTexturePro(texToDraw, { 0, 0, (float)texToDraw.width, (float)texToDraw.height }, dst, { 0, 0 }, 0.0f, WHITE);
DrawTextRu(TextFormat("%s (%dx%d)", relPath.c_str(), texToDraw.width, texToDraw.height),
(int)area.x + 16, (int)(area.y + area.height - 32), 16, LIGHTGRAY);
}
else
{
DrawTextRu(TextFormat("Не удалось загрузить файл: %s", relPath.c_str()),
(int)area.x + 24, (int)(area.y + area.height * 0.5f), 17, RED);
}
}
static void DrawInteractiveTechTreeCanvas(ModEditorWorkspace& ws, Rectangle area)
{
DrawRectangleRec(area, Color{ 10, 14, 22, 255 });
DrawRectangleLinesEx(area, 1.5f, SKYBLUE);
Vector2 mouse = GetMousePosition();
bool inCanvas = CheckCollisionPointRec(mouse, area);
// Панорамирование холста ПКМ или СКМ
if (inCanvas && (IsMouseButtonDown(MOUSE_BUTTON_RIGHT) || IsMouseButtonDown(MOUSE_BUTTON_MIDDLE)))
{
Vector2 delta = GetMouseDelta();
ws.tech_pan.x += delta.x;
ws.tech_pan.y += delta.y;
}
BeginScissorMode((int)area.x, (int)area.y, (int)area.width, (int)area.height);
// Сетка холста
int gridStep = 40;
int offX = ((int)ws.tech_pan.x) % gridStep;
int offY = ((int)ws.tech_pan.y) % gridStep;
for (int gx = (int)area.x + offX; gx < (int)(area.x + area.width); gx += gridStep)
DrawLine(gx, (int)area.y, gx, (int)(area.y + area.height), Fade(DARKGRAY, 0.25f));
for (int gy = (int)area.y + offY; gy < (int)(area.y + area.height); gy += gridStep)
DrawLine((int)area.x, gy, (int)(area.x + area.width), gy, Fade(DARKGRAY, 0.25f));
// Линии зависимостей между технологиями
for (size_t i = 0; i < ws.techs.size(); i++)
{
const auto& tn = ws.techs[i];
if (tn.parent_tech_id == 0) continue;
for (size_t p = 0; p < ws.techs.size(); p++)
{
if (ws.techs[p].id == tn.parent_tech_id)
{
float w1 = 170.0f * ws.techs[p].card_scale;
float h1 = 68.0f * ws.techs[p].card_scale;
float w2 = 170.0f * tn.card_scale;
float h2 = 68.0f * tn.card_scale;
Vector2 pStart = { area.x + ws.tech_pan.x + ws.techs[p].pos_x + w1 * 0.5f, area.y + ws.tech_pan.y + ws.techs[p].pos_y + h1 * 0.5f };
Vector2 pEnd = { area.x + ws.tech_pan.x + tn.pos_x + w2 * 0.5f, area.y + ws.tech_pan.y + tn.pos_y + h2 * 0.5f };
DrawLineEx(pStart, pEnd, 2.5f, SKYBLUE);
break;
}
}
}
// Карточки технологий (перетаскивание ЛКМ и изменение масштаба колёсиком при наведении)
if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) ws.dragging_tech_idx = -1;
for (int i = 0; i < (int)ws.techs.size(); i++)
{
auto& tn = ws.techs[i];
float cw = 170.0f * std::clamp(tn.card_scale, 0.5f, 2.5f);
float ch = 68.0f * std::clamp(tn.card_scale, 0.5f, 2.5f);
Rectangle card = { area.x + ws.tech_pan.x + tn.pos_x, area.y + ws.tech_pan.y + tn.pos_y, cw, ch };
bool isSel = (ws.selected_index == i);
bool hover = inCanvas && CheckCollisionPointRec(mouse, card);
if (hover)
{
float wheel = GetMouseWheelMove();
if (wheel != 0.0f)
{
tn.card_scale = std::clamp(tn.card_scale + wheel * 0.1f, 0.5f, 2.5f);
}
if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
{
ws.selected_index = i;
ws.dragging_tech_idx = i;
ws.dragging_tech_offset = { mouse.x - card.x, mouse.y - card.y };
}
}
if (ws.dragging_tech_idx == i && IsMouseButtonDown(MOUSE_BUTTON_LEFT))
{
tn.pos_x = std::round((mouse.x - ws.dragging_tech_offset.x - area.x - ws.tech_pan.x) / 5.0f) * 5.0f;
tn.pos_y = std::round((mouse.y - ws.dragging_tech_offset.y - area.y - ws.tech_pan.y) / 5.0f) * 5.0f;
}
DrawRectangleRec(card, isSel ? Color{ 34, 54, 84, 245 } : Color{ 20, 26, 38, 240 });
DrawRectangleLinesEx(card, isSel ? 2.5f : 1.5f, isSel ? GOLD : (hover ? SKYBLUE : GRAY));
DrawTextRu(TextFormat("#%u %s", tn.id, tn.name.c_str()), (int)(card.x + 8), (int)(card.y + 8),
std::max(11, (int)(15 * tn.card_scale)), isSel ? GOLD : WHITE);
DrawTextRu(TextFormat("Масштаб: %.1fx", tn.card_scale), (int)(card.x + 8), (int)(card.y + ch - 20 * tn.card_scale),
std::max(9, (int)(12 * tn.card_scale)), LIGHTGRAY);
}
EndScissorMode();
DrawTextRu("ДРЕВО ТЕХНОЛОГИЙ: ЛКМ — двигать карточку | Колесо на карточке — масштаб | ПКМ — двигать холст",
(int)area.x + 14, (int)area.y + 10, 14, GOLD);
}
void UpdateAndDrawEditorPreview(ModEditorWorkspace& ws, Rectangle previewRect, bool hasPendingDrop)
{
    bool hoverPrevDrop = hasPendingDrop && CheckCollisionPointRec(GetMousePosition(), previewRect);
    auto drawDropHighlightOverlay = [&]() {
        if (hoverPrevDrop)
        {
            DrawRectangleRec(previewRect, Fade(GREEN, 0.22f));
            DrawRectangleLinesEx(previewRect, 3.0f, GREEN);
            DrawTextRu("Отпустите файл для загрузки в активный объект",
                       (int)(previewRect.x + previewRect.width * 0.5f - 180.0f),
                       (int)(previewRect.y + previewRect.height * 0.5f), 20, GREEN);
        }
    };

// Категории 2D-превью и Древа технологий
if (ws.active_category == EditorCategory::TECH_TREE)
{
DrawInteractiveTechTreeCanvas(ws, previewRect);
drawDropHighlightOverlay();
return;
}
if (ws.active_category == EditorCategory::ITEMS)
{
std::string texPath = (ws.selected_index >= 0 && ws.selected_index < (int)ws.items.size())
? ws.items[ws.selected_index].tex_path : "none";
Draw2DOrGifPreview(ws, previewRect, texPath, "2D-ПРЕВЬЮ ИКОНКИ ПРЕДМЕТА");
drawDropHighlightOverlay();
return;
}
if (ws.active_category == EditorCategory::UI_THEME)
{
Draw2DOrGifPreview(ws, previewRect, ws.theme.menu_title_image, "2D-ПРЕВЬЮ ЛОГОТИПА ГЛАВНОГО МЕНЮ");
drawDropHighlightOverlay();
return;
}
if (ws.active_category == EditorCategory::CRAFTS || ws.active_category == EditorCategory::CRAFT_FOLDERS ||
ws.active_category == EditorCategory::MODULES || ws.active_category == EditorCategory::SCIENCE ||
ws.active_category == EditorCategory::SPACE_BIOMES)
{
unsigned previewItemId = 0;
if (ws.active_category == EditorCategory::CRAFTS && ws.selected_index < (int)ws.crafts.size())
previewItemId = ws.crafts[ws.selected_index].out1_id;
else if (ws.active_category == EditorCategory::CRAFT_FOLDERS && ws.selected_index < (int)ws.craft_folders.size())
previewItemId = ws.craft_folders[ws.selected_index].icon_id;
else if (ws.active_category == EditorCategory::MODULES && ws.selected_index < (int)ws.modules.size())
previewItemId = ws.modules[ws.selected_index].item_id;
else if (ws.active_category == EditorCategory::SCIENCE && ws.selected_index < (int)ws.sciences.size())
previewItemId = ws.sciences[ws.selected_index].out_sci_id;
std::string foundTex = "none";
for (const auto& it : ws.items) if (it.id == previewItemId) { foundTex = it.tex_path; break; }
Draw2DOrGifPreview(ws, previewRect, foundTex, "ПРЕВЬЮ СВЯЗАННОГО ПРЕДМЕТА");
drawDropHighlightOverlay();
return;
}
if (ws.active_category == EditorCategory::TECH_TREE)
{
DrawInteractiveTechTreeCanvas(ws, previewRect);
return;
}
if (ws.active_category == EditorCategory::ITEMS)
{
std::string texPath = (ws.selected_index >= 0 && ws.selected_index < (int)ws.items.size())
? ws.items[ws.selected_index].tex_path : "none";
Draw2DOrGifPreview(ws, previewRect, texPath, "2D-ПРЕВЬЮ ИКОНКИ ПРЕДМЕТА");
return;
}
if (ws.active_category == EditorCategory::UI_THEME)
{
Draw2DOrGifPreview(ws, previewRect, ws.theme.menu_title_image, "2D-ПРЕВЬЮ ЛОГОТИПА ГЛАВНОГО МЕНЮ");
return;
}
if (ws.active_category == EditorCategory::CRAFTS || ws.active_category == EditorCategory::CRAFT_FOLDERS ||
ws.active_category == EditorCategory::MODULES || ws.active_category == EditorCategory::SCIENCE ||
ws.active_category == EditorCategory::SPACE_BIOMES)
{
unsigned previewItemId = 0;
if (ws.active_category == EditorCategory::CRAFTS && ws.selected_index < (int)ws.crafts.size())
previewItemId = ws.crafts[ws.selected_index].out1_id;
else if (ws.active_category == EditorCategory::CRAFT_FOLDERS && ws.selected_index < (int)ws.craft_folders.size())
previewItemId = ws.craft_folders[ws.selected_index].icon_id;
else if (ws.active_category == EditorCategory::MODULES && ws.selected_index < (int)ws.modules.size())
previewItemId = ws.modules[ws.selected_index].item_id;
else if (ws.active_category == EditorCategory::SCIENCE && ws.selected_index < (int)ws.sciences.size())
previewItemId = ws.sciences[ws.selected_index].out_sci_id;
std::string foundTex = "none";
for (const auto& it : ws.items) if (it.id == previewItemId) { foundTex = it.tex_path; break; }
Draw2DOrGifPreview(ws, previewRect, foundTex, "ПРЕВЬЮ СВЯЗАННОГО ПРЕДМЕТА");
return;
}
// 3D-ПРЕВЬЮ СЦЕНА
DrawRectangleRec(previewRect, Color{ 10, 13, 20, 255 });
DrawRectangleLinesEx(previewRect, 1.5f, SKYBLUE);
Vector2 mouse = GetMousePosition();
bool in3D = CheckCollisionPointRec(mouse, previewRect);
float dt = std::min(0.05f, GetFrameTime());
// Центрирование камеры на (0,0,0) с отдалением по ширине хитбокса по C или Home
if (IsKeyPressed(KEY_C) || IsKeyPressed(KEY_HOME))
{
ws.cam_target = { 0.0f, 0.0f, 0.0f };
float ext = ComputeCurrentObjectHitboxExtent(ws);
ws.cam_dist = std::max(3.5f, ext * 2.8f);
}
if (in3D)
{
if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT))
{
Vector2 d = GetMouseDelta();
ws.cam_yaw -= d.x * 0.006f;
ws.cam_pitch = std::clamp(ws.cam_pitch + d.y * 0.006f, -1.45f, 1.45f);
}
if (IsMouseButtonDown(MOUSE_BUTTON_MIDDLE))
{
Vector2 d = GetMouseDelta();
ws.cam_target.x -= d.x * 0.02f;
ws.cam_target.y += d.y * 0.02f;
}
float wh = GetMouseWheelMove();
if (wh != 0.0f)
{
ws.cam_dist = std::clamp(ws.cam_dist - wh * 0.85f, 1.5f, 80.0f);
}
}
ws.preview_cam.up = { 0.0f, 1.0f, 0.0f };
ws.preview_cam.fovy = 60.0f;
ws.preview_cam.projection = CAMERA_PERSPECTIVE;
ws.preview_cam.target = ws.cam_target;
ws.preview_cam.position = {
ws.cam_target.x + std::cos(ws.cam_pitch) * std::sin(ws.cam_yaw) * ws.cam_dist,
ws.cam_target.y + std::sin(ws.cam_pitch) * ws.cam_dist,
ws.cam_target.z + std::cos(ws.cam_pitch) * std::cos(ws.cam_yaw) * ws.cam_dist
};
// Обновляем полёт тестовых снарядов
for (int i = (int)ws.test_projectiles.size() - 1; i >= 0; i--)
{
ws.test_projectiles[i].life -= dt;
if (ws.test_projectiles[i].life <= 0.0f)
{
ws.test_projectiles.erase(ws.test_projectiles.begin() + i);
continue;
}
ws.test_projectiles[i].pos = Vector3Add(ws.test_projectiles[i].pos, Vector3Scale(ws.test_projectiles[i].vel, dt));
}
BeginScissorMode((int)previewRect.x + 2, (int)previewRect.y + 2, (int)previewRect.width - 4, (int)previewRect.height - 4);
BeginMode3D(ws.preview_cam);
DrawGrid(20, 1.0f);
DrawEditorCoordinateAxes(6.0f);
float hitboxExt = ComputeCurrentObjectHitboxExtent(ws);
if (ws.active_category == EditorCategory::GAMERULES)
{
AnimatedGlbModel* mdl = GetOrLoadAnimatedGlb(ws.rules.model_idle);
if (mdl)
{
UpdateAndDrawAnimatedGlb(mdl, ws.preview_anim_time, 1.0f, MatrixIdentity(), WHITE);
}
else
{
DrawCapsule({ 0.0f, -0.7f, 0.0f }, { 0.0f, 0.7f, 0.0f }, 0.7f, 10, 8, Fade(SKYBLUE, 0.85f));
DrawCapsuleWires({ 0.0f, -0.7f, 0.0f }, { 0.0f, 0.7f, 0.0f }, 0.72f, 10, 8, WHITE);
}
if (ws.show_hitbox)
{
DrawSphere({ 0.0f, 0.0f, 0.0f }, 1.5f, Fade(LIME, 0.35f));
DrawSphereWires({ 0.0f, 0.0f, 0.0f }, 1.5f, 12, 12, Fade(GREEN, 0.6f));
}
}
else if (ws.active_category == EditorCategory::MOBS && ws.selected_index >= 0 && ws.selected_index < (int)ws.mobs.size())
{
const auto& m = ws.mobs[ws.selected_index];
AnimatedGlbModel* mdl = GetOrLoadAnimatedGlb(m.model_idle);
if (mdl)
{
UpdateAndDrawAnimatedGlb(mdl, ws.preview_anim_time, 1.0f, MatrixIdentity(), WHITE);
}
else
{
DrawSphere({ 0.0f, 0.0f, 0.0f }, std::max(0.4f, m.hitbox_radius * 0.85f), Fade(ORANGE, 0.85f));
DrawSphereWires({ 0.0f, 0.0f, 0.0f }, std::max(0.4f, m.hitbox_radius * 0.85f), 10, 10, GOLD);
}
if (ws.show_hitbox)
{
DrawSphere({ 0.0f, 0.0f, 0.0f }, m.hitbox_radius, Fade(RED, 0.35f));
DrawSphereWires({ 0.0f, 0.0f, 0.0f }, m.hitbox_radius, 12, 12, Fade(RED, 0.6f));
}
}
else if (ws.active_category == EditorCategory::HANDS && ws.selected_index >= 0 && ws.selected_index < (int)ws.hands.size())
{
const auto& h = ws.hands[ws.selected_index];
const std::string& p = (!ws.test_projectiles.empty() && h.model_fire != "none") ? h.model_fire : h.model_idle;
AnimatedGlbModel* mdl = GetOrLoadAnimatedGlb(p);
if (mdl)
{
UpdateAndDrawAnimatedGlb(mdl, ws.preview_anim_time, 1.2f, MatrixIdentity(), WHITE);
}
else
{
DrawCube({ 0.0f, 0.0f, 0.2f }, 0.35f, 0.35f, 1.1f, GOLD);
DrawCubeWires({ 0.0f, 0.0f, 0.2f }, 0.36f, 0.36f, 1.12f, WHITE);
}
if (ws.show_hitbox)
{
DrawCube({ 0.0f, 0.0f, 0.0f }, 0.9f, 0.9f, 1.3f, Fade(SKYBLUE, 0.35f));
DrawCubeWires({ 0.0f, 0.0f, 0.0f }, 0.9f, 0.9f, 1.3f, Fade(SKYBLUE, 0.6f));
}
}
else if (ws.active_category == EditorCategory::TURRETS && ws.selected_index >= 0 && ws.selected_index < (int)ws.turrets.size())
{
const auto& tr = ws.turrets[ws.selected_index];
AnimatedGlbModel* baseMdl = GetOrLoadAnimatedGlb(tr.model_base);
AnimatedGlbModel* headMdl = GetOrLoadAnimatedGlb(tr.model_head);
if (baseMdl) UpdateAndDrawAnimatedGlb(baseMdl, ws.preview_anim_time, 1.0f, MatrixIdentity(), WHITE);
if (headMdl) UpdateAndDrawAnimatedGlb(headMdl, ws.preview_anim_time, 1.0f, MatrixTranslate(0.0f, 0.8f, 0.0f), WHITE);
if (!baseMdl && !headMdl)
{
DrawCylinder({ 0.0f, 0.0f, 0.0f }, 0.9f, 1.0f, 0.8f, 12, DARKGRAY);
DrawCube({ 0.0f, 1.1f, 0.3f }, 0.6f, 0.5f, 1.4f, GOLD);
}
if (ws.show_hitbox)
{
DrawCube({ 0.0f, 1.0f, 0.0f }, 2.0f, 2.0f, 2.0f, Fade(LIME, 0.35f));
DrawCubeWires({ 0.0f, 1.0f, 0.0f }, 2.0f, 2.0f, 2.0f, Fade(GREEN, 0.6f));
}
}
else if (ws.active_category == EditorCategory::SPACE_ORES && ws.selected_index >= 0 && ws.selected_index < (int)ws.ores.size())
{
const auto& o = ws.ores[ws.selected_index];
Texture2D tex = GetEditor2DTexture(o.tex_3d);
if (tex.id != 0) DrawBillboard(ws.preview_cam, tex, { 0.0f, 0.0f, 0.0f }, 3.5f, WHITE);
else DrawSphere({ 0.0f, 0.0f, 0.0f }, 2.0f, GOLD);
if (ws.show_hitbox)
{
DrawSphere({ 0.0f, 0.0f, 0.0f }, 2.2f, Fade(SKYBLUE, 0.35f));
DrawSphereWires({ 0.0f, 0.0f, 0.0f }, 2.2f, 12, 12, Fade(SKYBLUE, 0.6f));
}
}
else if (ws.active_category == EditorCategory::SPACE_PLANETS && ws.selected_index >= 0 && ws.selected_index < (int)ws.planets.size())
{
const auto& pl = ws.planets[ws.selected_index];
Color pCol = { (unsigned char)pl.tint_r, (unsigned char)pl.tint_g, (unsigned char)pl.tint_b, 255 };
DrawSphere({ 0.0f, 0.0f, 0.0f }, hitboxExt, pCol);
DrawSphereWires({ 0.0f, 0.0f, 0.0f }, hitboxExt * 1.01f, 16, 16, Fade(WHITE, 0.35f));
if (ws.show_hitbox)
{
DrawSphere({ 0.0f, 0.0f, 0.0f }, hitboxExt * 1.12f, Fade(SKYBLUE, 0.25f));
}
}
else
{
// Постройки
const std::vector<EdBuildingEntry>* list = nullptr;
if (ws.active_category == EditorCategory::BLD_FOUNDATIONS) list = &ws.foundations;
else if (ws.active_category == EditorCategory::BLD_FACTORIES) list = &ws.factories;
else if (ws.active_category == EditorCategory::BLD_CONVEYORS) list = &ws.conveyors;
else if (ws.active_category == EditorCategory::BLD_INSERTERS) list = &ws.inserters;
else if (ws.active_category == EditorCategory::BLD_DRILLS) list = &ws.drills;
else if (ws.active_category == EditorCategory::BLD_POWER_POLES) list = &ws.power_poles;
else if (ws.active_category == EditorCategory::BLD_LABS) list = &ws.labs;
if (list && ws.selected_index >= 0 && ws.selected_index < (int)list->size())
{
const auto& b = (*list)[ws.selected_index];
float wx = (float)std::max(1, b.size_x) * 2.0f;
float wy = (float)std::max(1, b.size_y) * 2.0f;
float wz = (float)std::max(1, b.size_z) * 2.0f;
AnimatedGlbModel* mdl = GetOrLoadAnimatedGlb(b.model_path);
if (mdl)
{
UpdateAndDrawAnimatedGlb(mdl, ws.preview_anim_time, 1.0f, MatrixIdentity(), WHITE);
}
else
{
DrawCube({ 0.0f, wy * 0.5f, 0.0f }, wx * 0.9f, wy * 0.9f, wz * 0.9f, Color{ 70, 120, 175, 235 });
DrawCubeWires({ 0.0f, wy * 0.5f, 0.0f }, wx * 0.9f, wy * 0.9f, wz * 0.9f, WHITE);
}
if (ws.show_hitbox)
{
DrawCube({ 0.0f, wy * 0.5f, 0.0f }, wx, wy, wz, Fade(LIME, 0.35f));
DrawCubeWires({ 0.0f, wy * 0.5f, 0.0f }, wx, wy, wz, Fade(GREEN, 0.6f));
}
}
}
// Отрисовка летящих тестовых снарядов
for (size_t i = 0; i < ws.test_projectiles.size(); i++)
{
DrawSphere(ws.test_projectiles[i].pos, ws.test_projectiles[i].radius, ws.test_projectiles[i].color);
}
EndMode3D();
EndScissorMode();
// Верхняя панель инструментов 3D-превью
float barX = previewRect.x + 12.0f;
float barY = previewRect.y + 12.0f;
if (EditorPreviewButton({ barX, barY, 130.0f, 30.0f }, ws.show_hitbox ? "Хитбокс: ВКЛ" : "Хитбокс: ВЫКЛ", ws.show_hitbox))
{
ws.show_hitbox = !ws.show_hitbox;
}

float nextBtnX = barX + 138.0f;
if (ws.active_category == EditorCategory::MOBS && ws.selected_index >= 0 && ws.selected_index < (int)ws.mobs.size())
{
const auto& mob = ws.mobs[ws.selected_index];
for (int a = 0; a < 3; a++)
{
if (mob.attacks[a].mode > 0)
{
if (EditorPreviewButton({ nextBtnX, barY, 122.0f, 30.0f }, TextFormat("Тест атаки %d", a + 1), false))
{
SpawnEditorTestAttack(ws, a);
}
nextBtnX += 128.0f;
}
}
}
else if (ws.active_category == EditorCategory::TURRETS && ws.selected_index >= 0 && ws.selected_index < (int)ws.turrets.size())
{
const auto& tr = ws.turrets[ws.selected_index];
if (tr.damage > 0.0f && tr.fire_rate > 0.0f)
{
if (EditorPreviewButton({ nextBtnX, barY, 122.0f, 30.0f }, "Тест атаки", false))
{
SpawnEditorTestAttack(ws, 0);
}
}
}
else if (ws.active_category == EditorCategory::HANDS && ws.selected_index >= 0 && ws.selected_index < (int)ws.hands.size())
{
const auto& hd = ws.hands[ws.selected_index];
if (hd.mob_id >= 0)
{
if (EditorPreviewButton({ nextBtnX, barY, 122.0f, 30.0f }, "Тест атаки", false))
{
SpawnEditorTestAttack(ws, std::clamp(hd.mob_attack_slot - 1, 0, 2));
}
}
}

DrawTextRu("Оси: +X (Красн) | +Y (Зел) | +Z (Син) | ПКМ — вращать | Колесо — зум | C / Home — центр",
(int)previewRect.x + 12, (int)(previewRect.y + previewRect.height - 24), 14, LIGHTGRAY);
drawDropHighlightOverlay();
}
struct EdTextEditState
{
    std::string active_key;
    std::string buffer;
    int input_mode = 0; // 0 = имя (буквы/цифры/пробел/_), 1 = целое число, 2 = дробное число, 3 = путь к файлу
    bool just_started = false;
};

static EdTextEditState ed_edit;

static bool IsAllowedCharForMode(int cp, int mode)
{
    if (mode == 1) // только целые числа (и минус)
    {
        return (cp >= '0' && cp <= '9') || cp == '-';
    }
    if (mode == 2) // дробные числа
    {
        return (cp >= '0' && cp <= '9') || cp == '.' || cp == '-';
    }
    if (mode == 3) // относительный путь к файлу
    {
        return (cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') ||
               cp == '_' || cp == '-' || cp == '.' || cp == '/' || cp == ' ' ||
               (cp >= 0x0410 && cp <= 0x044F) || cp == 0x0401 || cp == 0x0451;
    }
    // mode == 0: строковые имена/ники (только русские/английские буквы, цифры, пробел и _)
    return (cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') ||
           cp == ' ' || cp == '_' ||
           (cp >= 0x0410 && cp <= 0x044F) || cp == 0x0401 || cp == 0x0451;
}

static void ProcessEditorTextTyping()
{
    if (ed_edit.active_key.empty()) return;
    if (ed_edit.just_started)
    {
        ed_edit.just_started = false;
        return;
    }

    int cp = GetCharPressed();
    while (cp > 0)
    {
        if (IsAllowedCharForMode(cp, ed_edit.input_mode) && ed_edit.buffer.size() < 96)
        {
            if (cp == '.' && ed_edit.input_mode == 2 && ed_edit.buffer.find('.') != std::string::npos)
            {
                // запрещаем вторую точку в числе
            }
            else if (cp == '-' && (ed_edit.input_mode == 1 || ed_edit.input_mode == 2) && !ed_edit.buffer.empty())
            {
                // минус только в начале числа
            }
            else if (cp < 0x80)
            {
                ed_edit.buffer.push_back((char)cp);
            }
            else
            {
                int uLen = 0;
                const char* u8 = CodepointToUTF8(cp, &uLen);
                if (u8 && uLen > 0) ed_edit.buffer.append(u8, (size_t)uLen);
            }
        }
        cp = GetCharPressed();
    }

    if (IsKeyPressed(KEY_BACKSPACE) && !ed_edit.buffer.empty())
    {
        while (!ed_edit.buffer.empty() && ((unsigned char)ed_edit.buffer.back() & 0xC0) == 0x80)
            ed_edit.buffer.pop_back();
        if (!ed_edit.buffer.empty()) ed_edit.buffer.pop_back();
    }
}

static bool DrawEdStringRow(ModEditorWorkspace& ws, float x, float& curY, float w, const char* label,
                            const std::string& fieldKey, std::string& valRef, int mode = 0)
{
    Rectangle row = { x, curY, w, 30.0f };
    curY += 34.0f;

    bool isErr = (ws.highlight_field_key == fieldKey);
    DrawTextRu(label, (int)row.x + 6, (int)row.y + 6, 15, isErr ? RED : LIGHTGRAY);

    Rectangle box = { row.x + w * 0.44f, row.y + 2.0f, w * 0.54f, 26.0f };
    Vector2 mouse = GetMousePosition();
    bool hover = CheckCollisionPointRec(mouse, box);
    bool editing = (ed_edit.active_key == fieldKey);

    if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !editing)
    {
        ed_edit.active_key = fieldKey;
        ed_edit.buffer = valRef;
        ed_edit.input_mode = mode;
        ed_edit.just_started = true;
        editing = true;
    }

    if (editing && (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || (!hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))))
    {
        if (!ed_edit.buffer.empty()) valRef = ed_edit.buffer;
        ed_edit.active_key.clear();
        editing = false;
        return true;
    }

    DrawRectangleRec(box, editing ? Color{ 34, 48, 74, 255 } : Color{ 16, 20, 30, 245 });
    DrawRectangleLinesEx(box, isErr || editing ? 2.0f : 1.2f, isErr ? RED : (editing ? GOLD : (hover ? SKYBLUE : DARKGRAY)));
    std::string shown = editing ? (ed_edit.buffer + "_") : valRef;
    DrawTextRu(shown.c_str(), (int)box.x + 6, (int)box.y + 5, 15, editing ? GOLD : WHITE);
    return false;
}

static bool DrawEdIntSliderRow(ModEditorWorkspace& ws, float x, float& curY, float w, const char* label,
                               const std::string& fieldKey, int& valRef, int minV, int maxV)
{
    Rectangle row = { x, curY, w, 32.0f };
    curY += 36.0f;
    bool changed = false;

    bool isErr = (ws.highlight_field_key == fieldKey);
    DrawTextRu(label, (int)row.x + 6, (int)row.y + 7, 15, isErr ? RED : LIGHTGRAY);

    float sliderX = row.x + w * 0.42f;
    float sliderW = w * 0.34f;
    float boxX = sliderX + sliderW + 8.0f;
    float boxW = w * 0.22f;

    Rectangle bar = { sliderX, row.y + 10.0f, sliderW, 10.0f };
    DrawRectangleRec(bar, Color{ 18, 22, 32, 255 });
    DrawRectangleLinesEx(bar, 1.2f, SKYBLUE);

    float ratio = (maxV > minV) ? std::clamp((float)(valRef - minV) / (float)(maxV - minV), 0.0f, 1.0f) : 0.0f;
    DrawRectangle((int)bar.x, (int)bar.y, (int)(bar.width * ratio), (int)bar.height, Fade(SKYBLUE, 0.5f));
    DrawRectangle((int)(bar.x + bar.width * ratio - 4), (int)bar.y - 3, 8, 16, GOLD);

    Vector2 mouse = GetMousePosition();
    Rectangle hitBar = { bar.x - 4, bar.y - 6, bar.width + 8, bar.height + 12 };
    if (ed_edit.active_key != fieldKey && CheckCollisionPointRec(mouse, hitBar) && IsMouseButtonDown(MOUSE_BUTTON_LEFT))
    {
        float nr = std::clamp((mouse.x - bar.x) / bar.width, 0.0f, 1.0f);
        valRef = minV + (int)std::round(nr * (float)(maxV - minV));
        changed = true;
    }

    Rectangle box = { boxX, row.y + 3.0f, boxW, 26.0f };
    bool hover = CheckCollisionPointRec(mouse, box);
    bool editing = (ed_edit.active_key == fieldKey);
    if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !editing)
    {
        ed_edit.active_key = fieldKey;
        ed_edit.buffer = std::to_string(valRef);
        ed_edit.input_mode = 1;
        ed_edit.just_started = true;
        editing = true;
    }
    if (editing && (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || (!hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))))
    {
        try { if (!ed_edit.buffer.empty() && ed_edit.buffer != "-") valRef = std::stoi(ed_edit.buffer); } catch (...) {}
        ed_edit.active_key.clear();
        editing = false;
        changed = true;
    }

    DrawRectangleRec(box, editing ? Color{ 34, 48, 74, 255 } : Color{ 16, 20, 30, 245 });
    DrawRectangleLinesEx(box, isErr || editing ? 2.0f : 1.2f, isErr ? RED : (editing ? GOLD : DARKGRAY));
    std::string shown = editing ? (ed_edit.buffer + "_") : std::to_string(valRef);
    DrawTextRu(shown.c_str(), (int)box.x + 6, (int)box.y + 5, 15, editing ? GOLD : WHITE);
    return changed;
}

static bool DrawEdFloatSliderRow(ModEditorWorkspace& ws, float x, float& curY, float w, const char* label,
                                 const std::string& fieldKey, float& valRef, float minV, float maxV)
{
    Rectangle row = { x, curY, w, 32.0f };
    curY += 36.0f;
    bool changed = false;

    bool isErr = (ws.highlight_field_key == fieldKey);
    DrawTextRu(label, (int)row.x + 6, (int)row.y + 7, 15, isErr ? RED : LIGHTGRAY);

    float sliderX = row.x + w * 0.42f;
    float sliderW = w * 0.34f;
    float boxX = sliderX + sliderW + 8.0f;
    float boxW = w * 0.22f;

    Rectangle bar = { sliderX, row.y + 10.0f, sliderW, 10.0f };
    DrawRectangleRec(bar, Color{ 18, 22, 32, 255 });
    DrawRectangleLinesEx(bar, 1.2f, SKYBLUE);

    float ratio = (maxV > minV) ? std::clamp((valRef - minV) / (maxV - minV), 0.0f, 1.0f) : 0.0f;
    DrawRectangle((int)bar.x, (int)bar.y, (int)(bar.width * ratio), (int)bar.height, Fade(SKYBLUE, 0.5f));
    DrawRectangle((int)(bar.x + bar.width * ratio - 4), (int)bar.y - 3, 8, 16, GOLD);

    Vector2 mouse = GetMousePosition();
    Rectangle hitBar = { bar.x - 4, bar.y - 6, bar.width + 8, bar.height + 12 };
    if (ed_edit.active_key != fieldKey && CheckCollisionPointRec(mouse, hitBar) && IsMouseButtonDown(MOUSE_BUTTON_LEFT))
    {
        float nr = std::clamp((mouse.x - bar.x) / bar.width, 0.0f, 1.0f);
        valRef = std::round((minV + nr * (maxV - minV)) * 10.0f) / 10.0f;
        changed = true;
    }

    Rectangle box = { boxX, row.y + 3.0f, boxW, 26.0f };
    bool hover = CheckCollisionPointRec(mouse, box);
    bool editing = (ed_edit.active_key == fieldKey);
    if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !editing)
    {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.2f", valRef);
        ed_edit.active_key = fieldKey;
        ed_edit.buffer = buf;
        ed_edit.input_mode = 2;
        ed_edit.just_started = true;
        editing = true;
    }
    if (editing && (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || (!hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))))
    {
        try { if (!ed_edit.buffer.empty() && ed_edit.buffer != "." && ed_edit.buffer != "-") valRef = std::stof(ed_edit.buffer); } catch (...) {}
        ed_edit.active_key.clear();
        editing = false;
        changed = true;
    }

    char disp[32];
    std::snprintf(disp, sizeof(disp), "%.2f", valRef);
    DrawRectangleRec(box, editing ? Color{ 34, 48, 74, 255 } : Color{ 16, 20, 30, 245 });
    DrawRectangleLinesEx(box, isErr || editing ? 2.0f : 1.2f, isErr ? RED : (editing ? GOLD : DARKGRAY));
    std::string shown = editing ? (ed_edit.buffer + "_") : std::string(disp);
    DrawTextRu(shown.c_str(), (int)box.x + 6, (int)box.y + 5, 15, editing ? GOLD : WHITE);
    return changed;
}

static void DrawEdAssetDropSlot(ModEditorWorkspace& ws, float x, float& curY, float w, const char* label,
                                const std::string& slotKey, std::string& pathRef, int assetKind,
                                const std::vector<std::string>& pendingDrops)
{
    Rectangle row = { x, curY, w, 34.0f };
curY += 38.0f;
DrawTextRu(label, (int)row.x + 6, (int)row.y + 8, 15, LIGHTGRAY);
Rectangle slotBox = { row.x + w * 0.44f, row.y + 2.0f, w * 0.54f - 28.0f, 30.0f };
Rectangle clearBtn = { slotBox.x + slotBox.width + 4.0f, row.y + 2.0f, 24.0f, 30.0f };
Vector2 mouse = GetMousePosition();
bool hover = CheckCollisionPointRec(mouse, slotBox);
// Если в этом кадре бросили файл из Проводника прямо на этот слот
if (hover && !pendingDrops.empty())
{
HandleExplorerFileDrop(ws, pendingDrops[0], slotKey, assetKind);
}
bool fileHover = hover && !pendingDrops.empty();
Color boxFill = fileHover ? Fade(GREEN, 0.32f) : (hover ? Color{ 22, 48, 36, 245 } : Color{ 18, 24, 36, 245 });
Color boxBrd = hover ? GREEN : SKYBLUE;
DrawRectangleRec(slotBox, boxFill);
DrawRectangleLinesEx(slotBox, hover ? 2.0f : 1.4f, boxBrd);
const char* tag = (assetKind == 1) ? "[3D]" : ((assetKind == 2) ? "[2D]" : "[SND]");
const char* shownTxt = fileHover ? "Отпустите файл для загрузки" : TextFormat("%s %s", tag, pathRef.c_str());
DrawTextRu(shownTxt, (int)slotBox.x + 6, (int)slotBox.y + 7, 14,
fileHover ? GREEN : ((pathRef == "none") ? GRAY : WHITE));
bool hoverClr = CheckCollisionPointRec(mouse, clearBtn);
DrawRectangleRec(clearBtn, hoverClr ? Fade(RED, 0.55f) : Color{ 28, 22, 26, 235 });
DrawRectangleLinesEx(clearBtn, 1.2f, hoverClr ? RED : DARKGRAY);
DrawTextRu("X", (int)clearBtn.x + 7, (int)clearBtn.y + 7, 14, WHITE);
if (hoverClr && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
{
pathRef = "none";
}
}
static bool DrawEdSectionHeader(float x, float& curY, float w, const char* title, bool& isOpen)
{
Rectangle hdr = { x + 4.0f, curY, w - 8.0f, 28.0f };
curY += 32.0f;
Vector2 mouse = GetMousePosition();
bool hover = CheckCollisionPointRec(mouse, hdr);
DrawRectangleRec(hdr, hover ? Color{ 34, 52, 82, 250 } : Color{ 24, 34, 52, 245 });
DrawRectangleLinesEx(hdr, 1.4f, isOpen ? GOLD : SKYBLUE);
DrawTextRu(TextFormat("%s %s", isOpen ? "v" : ">", title), (int)hdr.x + 10, (int)hdr.y + 6, 16, GOLD);
if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
{
isOpen = !isOpen;
}
return isOpen;
}
static const char* GetCategoryDisplayName(EditorCategory cat)
{
switch (cat)
{
case EditorCategory::GAMERULES:       return "Правила игры (gamerules)";
case EditorCategory::UI_THEME:        return "Интерфейс (ui_theme)";
case EditorCategory::ITEMS:           return "Предметы (items)";
case EditorCategory::CRAFTS:          return "Крафты (crawt)";
case EditorCategory::CRAFT_FOLDERS:   return "Папки крафта";
case EditorCategory::MOBS:            return "Мобы (mobs)";
case EditorCategory::BLD_FOUNDATIONS: return "  Фундаменты";
case EditorCategory::BLD_FACTORIES:   return "  Заводы";
case EditorCategory::BLD_CONVEYORS:   return "  Конвейеры";
case EditorCategory::BLD_INSERTERS:   return "  Манипуляторы";
case EditorCategory::BLD_DRILLS:      return "  Буры";
case EditorCategory::BLD_POWER_POLES: return "  ЛЭП";
case EditorCategory::BLD_LABS:        return "  Лаборатории";
case EditorCategory::TURRETS:         return "Турели (turrets)";
case EditorCategory::SPACE_ORES:      return "  Руды (ores)";
case EditorCategory::SPACE_BIOMES:    return "  Биомы (biomes)";
case EditorCategory::SPACE_PLANETS:   return "  Планеты (planets)";
case EditorCategory::HANDS:           return "Руки (hands)";
case EditorCategory::MODULES:         return "Модули (modules)";
case EditorCategory::SCIENCE:         return "Наука (science)";
case EditorCategory::TECH_TREE:       return "Технологии (tech_tree)";
default: return "Категория";
}
}
static void CreateNewObjectInActiveCategory(ModEditorWorkspace& ws)
{
ed_edit.active_key.clear();
switch (ws.active_category)
{
case EditorCategory::ITEMS:
{
unsigned nextId = 1;
for (const auto& it : ws.items) if (it.id >= nextId) nextId = it.id + 1;
EdItemEntry e; e.id = nextId; e.name = TextFormat("Предмет %u", nextId);
ws.items.push_back(e);
ws.selected_index = (int)ws.items.size() - 1;
break;
}
case EditorCategory::CRAFTS:
{
EdCraftEntry c;
if (!ws.items.empty()) { c.in1_id = ws.items[0].id; c.in1_cnt = 1; c.out1_id = ws.items[0].id; c.out1_cnt = 1; }
ws.crafts.push_back(c);
ws.selected_index = (int)ws.crafts.size() - 1;
break;
}
case EditorCategory::CRAFT_FOLDERS:
{
int nextId = 1;
for (const auto& cf : ws.craft_folders) if (cf.open_id >= nextId) nextId = cf.open_id + 1;
EdCraftFolderEntry cf; cf.open_id = nextId; cf.line1 = "Папка"; cf.line2 = TextFormat("#%d", nextId);
ws.craft_folders.push_back(cf);
ws.selected_index = (int)ws.craft_folders.size() - 1;
break;
}
case EditorCategory::MOBS:
{
int nextId = 1;
for (const auto& m : ws.mobs) if (m.id >= nextId) nextId = m.id + 1;
EdMobEntry m; m.id = nextId; m.name = TextFormat("Моб %d", nextId);
ws.mobs.push_back(m);
ws.selected_index = (int)ws.mobs.size() - 1;
break;
}
case EditorCategory::TURRETS:
{
int nextId = 1;
for (const auto& tr : ws.turrets) if (tr.type_id >= nextId) nextId = tr.type_id + 1;
EdTurretEntry tr; tr.type_id = nextId; tr.name = TextFormat("Турель %d", nextId);
ws.turrets.push_back(tr);
ws.selected_index = (int)ws.turrets.size() - 1;
break;
}
case EditorCategory::SPACE_ORES:
{
int nextId = 1;
for (const auto& o : ws.ores) if (o.ore_id >= nextId) nextId = o.ore_id + 1;
EdOreEntry o; o.ore_id = nextId; o.name = TextFormat("Руда %d", nextId);
ws.ores.push_back(o);
ws.selected_index = (int)ws.ores.size() - 1;
break;
}
case EditorCategory::SPACE_BIOMES:
{
int nextId = 1;
for (const auto& b : ws.biomes) if (b.biome_id >= nextId) nextId = b.biome_id + 1;
EdBiomeEntry b; b.biome_id = nextId; b.name = TextFormat("Биом %d", nextId);
ws.biomes.push_back(b);
ws.selected_index = (int)ws.biomes.size() - 1;
break;
}
case EditorCategory::SPACE_PLANETS:
{
int nextId = 1;
for (const auto& pl : ws.planets) if (pl.planet_id >= nextId) nextId = pl.planet_id + 1;
EdPlanetEntry pl; pl.planet_id = nextId; pl.name = TextFormat("Планета %d", nextId);
ws.planets.push_back(pl);
ws.selected_index = (int)ws.planets.size() - 1;
break;
}
case EditorCategory::HANDS:
{
HandAbilityDef h;
if (!ws.items.empty()) h.item_id = ws.items[0].id;
ws.hands.push_back(h);
ws.selected_index = (int)ws.hands.size() - 1;
break;
}
case EditorCategory::MODULES:
{
PassiveModuleDef m;
if (!ws.items.empty()) m.item_id = ws.items[0].id;
ws.modules.push_back(m);
ws.selected_index = (int)ws.modules.size() - 1;
break;
}
case EditorCategory::SCIENCE:
{
EdScienceEntry sc;
if (!ws.items.empty()) { sc.in_item_id = ws.items[0].id; sc.out_sci_id = ws.items[0].id; }
ws.sciences.push_back(sc);
ws.selected_index = (int)ws.sciences.size() - 1;
break;
}
case EditorCategory::TECH_TREE:
{
unsigned nextId = 1;
for (const auto& tn : ws.techs) if (tn.id >= nextId) nextId = tn.id + 1;
EdTechNodeEntry tn; tn.id = nextId; tn.name = TextFormat("Технология %u", nextId);
tn.pos_x = 120.0f + (float)(nextId % 5) * 200.0f;
tn.pos_y = 120.0f + (float)(nextId / 5) * 110.0f;
ws.techs.push_back(tn);
ws.selected_index = (int)ws.techs.size() - 1;
break;
}
default:
{
auto addBld = [&](std::vector<EdBuildingEntry>& list, const char* prefix) {
int nextId = 1;
for (const auto& b : list) if (b.type_id >= nextId) nextId = b.type_id + 1;
EdBuildingEntry b; b.type_id = nextId; b.name = TextFormat("%s %d", prefix, nextId);
list.push_back(b);
ws.selected_index = (int)list.size() - 1;
};
if (ws.active_category == EditorCategory::BLD_FOUNDATIONS) addBld(ws.foundations, "Фундамент");
else if (ws.active_category == EditorCategory::BLD_FACTORIES) addBld(ws.factories, "Завод");
else if (ws.active_category == EditorCategory::BLD_CONVEYORS) addBld(ws.conveyors, "Конвейер");
else if (ws.active_category == EditorCategory::BLD_INSERTERS) addBld(ws.inserters, "Манипулятор");
else if (ws.active_category == EditorCategory::BLD_DRILLS) addBld(ws.drills, "Бур");
else if (ws.active_category == EditorCategory::BLD_POWER_POLES) addBld(ws.power_poles, "ЛЭП");
else if (ws.active_category == EditorCategory::BLD_LABS) addBld(ws.labs, "Лаборатория");
break;
}
}
ws.folder_expanded[(int)ws.active_category] = true;
ValidateModWorkspace(ws);
}
static void PushDeletedSnapshot(ModEditorWorkspace& ws, EditorDeletedSnapshot&& snap)
{
    ws.undo_stack.push_back(std::move(snap));
    if (ws.undo_stack.size() > 3)
    {
        ws.undo_stack.erase(ws.undo_stack.begin());
    }
}

static void DeleteSelectedObjectInActiveCategory(ModEditorWorkspace& ws)
{
    ed_edit.active_key.clear();
    EditorDeletedSnapshot snap;
    snap.category = ws.active_category;
    snap.insert_index = ws.selected_index;
    bool deletedAny = false;

    auto eraseWithSnap = [&](auto& vec, auto& fieldRef) {
        if (ws.selected_index >= 0 && ws.selected_index < (int)vec.size())
        {
            fieldRef = vec[ws.selected_index];
            vec.erase(vec.begin() + ws.selected_index);
            if (ws.selected_index >= (int)vec.size()) ws.selected_index = std::max(0, (int)vec.size() - 1);
            deletedAny = true;
        }
    };

    switch (ws.active_category)
    {
        case EditorCategory::ITEMS:           eraseWithSnap(ws.items, snap.item); break;
        case EditorCategory::CRAFTS:          eraseWithSnap(ws.crafts, snap.craft); break;
        case EditorCategory::CRAFT_FOLDERS:   eraseWithSnap(ws.craft_folders, snap.craft_folder); break;
        case EditorCategory::MOBS:            eraseWithSnap(ws.mobs, snap.mob); break;
        case EditorCategory::BLD_FOUNDATIONS: eraseWithSnap(ws.foundations, snap.building); break;
        case EditorCategory::BLD_FACTORIES:   eraseWithSnap(ws.factories, snap.building); break;
        case EditorCategory::BLD_CONVEYORS:   eraseWithSnap(ws.conveyors, snap.building); break;
        case EditorCategory::BLD_INSERTERS:   eraseWithSnap(ws.inserters, snap.building); break;
        case EditorCategory::BLD_DRILLS:      eraseWithSnap(ws.drills, snap.building); break;
        case EditorCategory::BLD_POWER_POLES: eraseWithSnap(ws.power_poles, snap.building); break;
        case EditorCategory::BLD_LABS:        eraseWithSnap(ws.labs, snap.building); break;
        case EditorCategory::TURRETS:         eraseWithSnap(ws.turrets, snap.turret); break;
        case EditorCategory::SPACE_ORES:      eraseWithSnap(ws.ores, snap.ore); break;
        case EditorCategory::SPACE_BIOMES:    eraseWithSnap(ws.biomes, snap.biome); break;
        case EditorCategory::SPACE_PLANETS:   eraseWithSnap(ws.planets, snap.planet); break;
        case EditorCategory::HANDS:           eraseWithSnap(ws.hands, snap.hand); break;
        case EditorCategory::MODULES:         eraseWithSnap(ws.modules, snap.module); break;
        case EditorCategory::SCIENCE:         eraseWithSnap(ws.sciences, snap.science); break;
        case EditorCategory::TECH_TREE:       eraseWithSnap(ws.techs, snap.tech); break;
        default: break;
    }

    if (deletedAny)
    {
        PushDeletedSnapshot(ws, std::move(snap));
        CleanupBrokenReferences(ws);
        ValidateModWorkspace(ws);
    }
}

static void UndoLastDeletedObject(ModEditorWorkspace& ws)
{
    if (ws.undo_stack.empty()) return;
    ed_edit.active_key.clear();

    EditorDeletedSnapshot snap = std::move(ws.undo_stack.back());
    ws.undo_stack.pop_back();

    auto restoreToVec = [&](auto& vec, const auto& val) {
        int pos = std::clamp(snap.insert_index, 0, (int)vec.size());
        vec.insert(vec.begin() + pos, val);
        ws.active_category = snap.category;
        ws.folder_expanded[(int)snap.category] = true;
        ws.selected_index = pos;
    };

    switch (snap.category)
    {
        case EditorCategory::ITEMS:           restoreToVec(ws.items, snap.item); break;
        case EditorCategory::CRAFTS:          restoreToVec(ws.crafts, snap.craft); break;
        case EditorCategory::CRAFT_FOLDERS:   restoreToVec(ws.craft_folders, snap.craft_folder); break;
        case EditorCategory::MOBS:            restoreToVec(ws.mobs, snap.mob); break;
        case EditorCategory::BLD_FOUNDATIONS: restoreToVec(ws.foundations, snap.building); break;
        case EditorCategory::BLD_FACTORIES:   restoreToVec(ws.factories, snap.building); break;
        case EditorCategory::BLD_CONVEYORS:   restoreToVec(ws.conveyors, snap.building); break;
        case EditorCategory::BLD_INSERTERS:   restoreToVec(ws.inserters, snap.building); break;
        case EditorCategory::BLD_DRILLS:      restoreToVec(ws.drills, snap.building); break;
        case EditorCategory::BLD_POWER_POLES: restoreToVec(ws.power_poles, snap.building); break;
        case EditorCategory::BLD_LABS:        restoreToVec(ws.labs, snap.building); break;
        case EditorCategory::TURRETS:         restoreToVec(ws.turrets, snap.turret); break;
        case EditorCategory::SPACE_ORES:      restoreToVec(ws.ores, snap.ore); break;
        case EditorCategory::SPACE_BIOMES:    restoreToVec(ws.biomes, snap.biome); break;
        case EditorCategory::SPACE_PLANETS:   restoreToVec(ws.planets, snap.planet); break;
        case EditorCategory::HANDS:           restoreToVec(ws.hands, snap.hand); break;
        case EditorCategory::MODULES:         restoreToVec(ws.modules, snap.module); break;
        case EditorCategory::SCIENCE:         restoreToVec(ws.sciences, snap.science); break;
        case EditorCategory::TECH_TREE:       restoreToVec(ws.techs, snap.tech); break;
        default: break;
    }

    ValidateModWorkspace(ws);
    ws.save_banner_timer = 2.0f;
    ws.save_banner_text = "Удаление отменено (Ctrl+Z)";
}
static int GetCategoryEntriesCount(const ModEditorWorkspace& ws, EditorCategory cat)
{
switch (cat)
{
case EditorCategory::GAMERULES:       return 1;
case EditorCategory::UI_THEME:        return 1;
case EditorCategory::ITEMS:           return (int)ws.items.size();
case EditorCategory::CRAFTS:          return (int)ws.crafts.size();
case EditorCategory::CRAFT_FOLDERS:   return (int)ws.craft_folders.size();
case EditorCategory::MOBS:            return (int)ws.mobs.size();
case EditorCategory::BLD_FOUNDATIONS: return (int)ws.foundations.size();
case EditorCategory::BLD_FACTORIES:   return (int)ws.factories.size();
case EditorCategory::BLD_CONVEYORS:   return (int)ws.conveyors.size();
case EditorCategory::BLD_INSERTERS:   return (int)ws.inserters.size();
case EditorCategory::BLD_DRILLS:      return (int)ws.drills.size();
case EditorCategory::BLD_POWER_POLES: return (int)ws.power_poles.size();
case EditorCategory::BLD_LABS:        return (int)ws.labs.size();
case EditorCategory::TURRETS:         return (int)ws.turrets.size();
case EditorCategory::SPACE_ORES:      return (int)ws.ores.size();
case EditorCategory::SPACE_BIOMES:    return (int)ws.biomes.size();
case EditorCategory::SPACE_PLANETS:   return (int)ws.planets.size();
case EditorCategory::HANDS:           return (int)ws.hands.size();
case EditorCategory::MODULES:         return (int)ws.modules.size();
case EditorCategory::SCIENCE:         return (int)ws.sciences.size();
case EditorCategory::TECH_TREE:       return (int)ws.techs.size();
default: return 0;
}
}
static std::string GetCategoryEntryLabel(const ModEditorWorkspace& ws, EditorCategory cat, int idx)
{
switch (cat)
{
case EditorCategory::GAMERULES:       return "Глобальные правила (gamerules.txt)";
case EditorCategory::UI_THEME:        return "Тема меню и модулей (ui_theme.txt)";
case EditorCategory::ITEMS:           return TextFormat("#%u %s", ws.items[idx].id, ws.items[idx].name.c_str());
case EditorCategory::CRAFTS:          return TextFormat("Рецепт #%d -> #%u (x%u)", idx + 1, ws.crafts[idx].out1_id, ws.crafts[idx].out1_cnt);
case EditorCategory::CRAFT_FOLDERS:   return TextFormat("Папка #%d: %s %s", ws.craft_folders[idx].open_id, ws.craft_folders[idx].line1.c_str(), ws.craft_folders[idx].line2.c_str());
case EditorCategory::MOBS:            return TextFormat("#%d %s (HP:%d)", ws.mobs[idx].id, ws.mobs[idx].name.c_str(), ws.mobs[idx].max_hp);
case EditorCategory::BLD_FOUNDATIONS: return TextFormat("#%d %s", ws.foundations[idx].type_id, ws.foundations[idx].name.c_str());
case EditorCategory::BLD_FACTORIES:   return TextFormat("#%d %s", ws.factories[idx].type_id, ws.factories[idx].name.c_str());
case EditorCategory::BLD_CONVEYORS:   return TextFormat("#%d %s", ws.conveyors[idx].type_id, ws.conveyors[idx].name.c_str());
case EditorCategory::BLD_INSERTERS:   return TextFormat("#%d %s", ws.inserters[idx].type_id, ws.inserters[idx].name.c_str());
case EditorCategory::BLD_DRILLS:      return TextFormat("#%d %s", ws.drills[idx].type_id, ws.drills[idx].name.c_str());
case EditorCategory::BLD_POWER_POLES: return TextFormat("#%d %s", ws.power_poles[idx].type_id, ws.power_poles[idx].name.c_str());
case EditorCategory::BLD_LABS:        return TextFormat("#%d %s", ws.labs[idx].type_id, ws.labs[idx].name.c_str());
case EditorCategory::TURRETS:         return TextFormat("#%d %s", ws.turrets[idx].type_id, ws.turrets[idx].name.c_str());
case EditorCategory::SPACE_ORES:      return TextFormat("#%d %s", ws.ores[idx].ore_id, ws.ores[idx].name.c_str());
case EditorCategory::SPACE_BIOMES:    return TextFormat("#%d %s", ws.biomes[idx].biome_id, ws.biomes[idx].name.c_str());
case EditorCategory::SPACE_PLANETS:   return TextFormat("#%d %s", ws.planets[idx].planet_id, ws.planets[idx].name.c_str());
case EditorCategory::HANDS:           return TextFormat("Рука #%d (item #%u)", idx + 1, ws.hands[idx].item_id);
case EditorCategory::MODULES:         return TextFormat("Модуль #%d (item #%u)", idx + 1, ws.modules[idx].item_id);
case EditorCategory::SCIENCE:         return TextFormat("Пакет #%u -> #%u (%.1fс)", ws.sciences[idx].in_item_id, ws.sciences[idx].out_sci_id, ws.sciences[idx].time_sec);
case EditorCategory::TECH_TREE:       return TextFormat("#%u %s", ws.techs[idx].id, ws.techs[idx].name.c_str());
default: return "";
}
}
static void DrawInspectorContent(ModEditorWorkspace& ws, Rectangle area, const std::vector<std::string>& pendingDrops)
{
DrawRectangleRec(area, Color{ 14, 18, 28, 255 });
DrawRectangleLinesEx(area, 1.5f, SKYBLUE);
Vector2 mouse = GetMousePosition();
if (CheckCollisionPointRec(mouse, area))
{
float wh = GetMouseWheelMove();
if (wh != 0.0f) ws.inspector_scroll = std::max(0, ws.inspector_scroll - (int)(wh * 36.0f));
}
BeginScissorMode((int)area.x + 2, (int)area.y + 2, (int)area.width - 4, (int)area.height - 4);
float x = area.x + 8.0f;
float w = area.width - 16.0f;
float curY = area.y + 10.0f - (float)ws.inspector_scroll;
bool needValidate = false;
if (ws.active_category == EditorCategory::GAMERULES)
{
if (DrawEdSectionHeader(x, curY, w, "БАЗА И ХАРАКТЕРИСТИКИ ИГРОКА", ws.sec_base_open))
{
DrawEdIntSliderRow(ws, x, curY, w, "Стартовое HP", "start_hp", ws.rules.start_hp, 10, 1000);
DrawEdIntSliderRow(ws, x, curY, w, "Макс. энергия", "max_energy", ws.rules.max_energy, 10, 1000);
DrawEdIntSliderRow(ws, x, curY, w, "Макс. нагрев", "max_heat", ws.rules.max_heat, 1, 100);
DrawEdFloatSliderRow(ws, x, curY, w, "Базовая скорость", "base_speed", ws.rules.base_speed, 1.0f, 50.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Скорость спринта", "sprint_speed", ws.rules.sprint_speed, 2.0f, 100.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Множитель урона", "damage_mult", ws.rules.damage_mult, 0.1f, 20.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Множитель крафта", "craft_speed_mult", ws.rules.craft_speed_mult, 0.1f, 20.0f);
DrawEdIntSliderRow(ws, x, curY, w, "Слотов ядра", "start_core_slots", ws.rules.start_core_slots, 1, 16);
DrawEdIntSliderRow(ws, x, curY, w, "Слотов рук", "start_hand_slots", ws.rules.start_hand_slots, 1, 12);
}
if (DrawEdSectionHeader(x, curY, w, "РАЗРЕШЕНИЯ, КАМЕРА И БЛОКИРОВКИ (-1 = ОТКЛ)", ws.sec_atk_open[0]))
{
int aMap = ws.rules.allow_map ? 1 : 0;
if (DrawEdIntSliderRow(ws, x, curY, w, "Разрешить карту (0/1)", "allow_map", aMap, 0, 1)) ws.rules.allow_map = (aMap != 0);
int aTech = ws.rules.allow_tech_tree ? 1 : 0;
if (DrawEdIntSliderRow(ws, x, curY, w, "Разрешить древо (0/1)", "allow_tech_tree", aTech, 0, 1)) ws.rules.allow_tech_tree = (aTech != 0);
int aInv = ws.rules.allow_inventory ? 1 : 0;
if (DrawEdIntSliderRow(ws, x, curY, w, "Разрешить рюкзак (0/1)", "allow_inventory", aInv, 0, 1)) ws.rules.allow_inventory = (aInv != 0);
int aModUi = ws.rules.allow_modules_ui ? 1 : 0;
if (DrawEdIntSliderRow(ws, x, curY, w, "Окно модулей (0/1)", "allow_modules_ui", aModUi, 0, 1)) ws.rules.allow_modules_ui = (aModUi != 0);

int defVm = static_cast<int>(ws.rules.default_view_mode);
if (DrawEdIntSliderRow(ws, x, curY, w, "Камера по умолч. (0..3)", "default_view_mode", defVm, 0, 3))
ws.rules.default_view_mode = static_cast<CameraViewMode>(std::clamp(defVm, 0, 3));
for (int vm = 0; vm < 4; vm++)
{
int vmAllowed = ws.rules.allowed_view_modes[vm] ? 1 : 0;
if (DrawEdIntSliderRow(ws, x, curY, w, TextFormat("Режим камеры %d (0/1)", vm), TextFormat("allowed_vm_%d", vm), vmAllowed, 0, 1))
ws.rules.allowed_view_modes[vm] = (vmAllowed != 0);
}

DrawEdIntSliderRow(ws, x, curY, w, "Lock: Чанки прорисовки", "lock_chunk_render_radius", ws.rules.lock_chunk_render_radius, -1, 15);
DrawEdIntSliderRow(ws, x, curY, w, "Lock: Чанки карты", "lock_map_render_radius", ws.rules.lock_map_render_radius, -1, 25);
DrawEdFloatSliderRow(ws, x, curY, w, "Lock: Дальность 3D (м)", "lock_lod_3d_dist", ws.rules.lock_lod_3d_dist, -1.0f, 10000.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Lock: Порог 2D (м)", "lock_lod_2d_dist", ws.rules.lock_lod_2d_dist, -1.0f, 10000.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Lock: Симуляция мобов", "lock_mob_sim_dist", ws.rules.lock_mob_sim_dist, -1.0f, 4000.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Lock: Отрисовка мобов", "lock_enemy_render_dist", ws.rules.lock_enemy_render_dist, -1.0f, 4000.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Lock: Детали логистики", "lock_logistics_dist", ws.rules.lock_logistics_dist, -1.0f, 200.0f);
DrawEdIntSliderRow(ws, x, curY, w, "Lock: Лимит FPS", "lock_target_fps", ws.rules.lock_target_fps, -1, 500);
DrawEdIntSliderRow(ws, x, curY, w, "Lock: Фуллскрин (-1/0/1)", "lock_fullscreen", ws.rules.lock_fullscreen, -1, 1);
DrawEdFloatSliderRow(ws, x, curY, w, "Lock: Общая громкость", "lock_master_volume", ws.rules.lock_master_volume, -1.0f, 1.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Lock: Громкость музыки", "lock_music_volume", ws.rules.lock_music_volume, -1.0f, 1.0f);
}
if (DrawEdSectionHeader(x, curY, w, "3D-МОДЕЛИ ПЕРСОНАЖА (.GLB)", ws.sec_extra_open))
{
DrawEdAssetDropSlot(ws, x, curY, w, "Модель покоя", "model_idle", ws.rules.model_idle, 1, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Модель урона", "model_hurt", ws.rules.model_hurt, 1, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Полёт вперёд", "model_move_fwd", ws.rules.model_move_fwd, 1, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Полёт назад", "model_move_back", ws.rules.model_move_back, 1, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Полёт влево", "model_move_left", ws.rules.model_move_left, 1, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Полёт вправо", "model_move_right", ws.rules.model_move_right, 1, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Спринт", "model_move_sprint", ws.rules.model_move_sprint, 1, pendingDrops);
}
}
else if (ws.active_category == EditorCategory::UI_THEME)
{
if (DrawEdSectionHeader(x, curY, w, "ГЛАВНОЕ МЕНЮ И ПАУЗА", ws.sec_base_open))
{
DrawEdStringRow(ws, x, curY, w, "Заголовок меню", "menu_title_text", ws.theme.menu_title_text, 0);
DrawEdAssetDropSlot(ws, x, curY, w, "Логотип меню (2D/GIF)", "menu_title_image", ws.theme.menu_title_image, 2, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Фон меню", "menu_bg_image", ws.theme.menu_bg_image, 2, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Кнопка обычная", "button_tex_normal", ws.theme.button_tex_normal, 2, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Кнопка наведение", "button_tex_hover", ws.theme.button_tex_hover, 2, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Кнопка неактивна", "button_tex_disabled", ws.theme.button_tex_disabled, 2, pendingDrops);
}
if (DrawEdSectionHeader(x, curY, w, "ИНВЕНТАРЬ, ЯРЛЫК И ОКНО МОДУЛЕЙ", ws.sec_extra_open))
{
DrawEdAssetDropSlot(ws, x, curY, w, "Фон рюкзака (inventori)", "inv_bg_tex", ws.theme.inv_bg_tex, 2, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Фон хотбара (hot)", "hotbar_bg_tex", ws.theme.hotbar_bg_tex, 2, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Кнопка-ярлык модулей", "equip_tab_btn_tex", ws.theme.equip_tab_btn_tex, 2, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Фон панели модулей", "equip_panel_bg", ws.theme.equip_panel_bg, 2, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Круг ядра", "equip_core_ring_tex", ws.theme.equip_core_ring_tex, 2, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Слот модуля", "equip_module_slot_tex", ws.theme.equip_module_slot_tex, 2, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Слот руки", "equip_hand_slot_tex", ws.theme.equip_hand_slot_tex, 2, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Слот клавиши руки", "equip_bind_slot_tex", ws.theme.equip_bind_slot_tex, 2, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Фон отсека патронов", "equip_ammo_panel_bg", ws.theme.equip_ammo_panel_bg, 2, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Слот боеприпасов", "equip_ammo_slot_tex", ws.theme.equip_ammo_slot_tex, 2, pendingDrops);
}
}
else if (ws.active_category == EditorCategory::ITEMS && ws.selected_index >= 0 && ws.selected_index < (int)ws.items.size())
{
auto& it = ws.items[ws.selected_index];
int idInt = (int)it.id;
if (DrawEdSectionHeader(x, curY, w, "БАЗА ПРЕДМЕТА", ws.sec_base_open))
{
if (DrawEdIntSliderRow(ws, x, curY, w, "ID предмета", "item_id", idInt, 1, 65535)) { it.id = (unsigned)std::max(1, idInt); needValidate = true; }
DrawEdStringRow(ws, x, curY, w, "Название", "name", it.name, 0);
DrawEdIntSliderRow(ws, x, curY, w, "Жидкость (0/1)", "is_fluid", it.is_fluid, 0, 1);
DrawEdIntSliderRow(ws, x, curY, w, "Макс. стак", "max_stack", it.max_stack, 1, 65535);
DrawEdAssetDropSlot(ws, x, curY, w, "Иконка (2D/GIF)", "tex_path", it.tex_path, 2, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Текстура дропа", "drop_tex_path", it.drop_tex_path, 2, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Звук взятия", "pickup_snd", it.pickup_snd, 3, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Звук укладки", "place_snd", it.place_snd, 3, pendingDrops);
}
}
else if (ws.active_category == EditorCategory::CRAFTS && ws.selected_index >= 0 && ws.selected_index < (int)ws.crafts.size())
{
auto& c = ws.crafts[ws.selected_index];
if (DrawEdSectionHeader(x, curY, w, "ПАРАМЕТРЫ РЕЦЕПТА", ws.sec_base_open))
{
int o1 = (int)c.out1_id, o1c = (int)c.out1_cnt;
int i1 = (int)c.in1_id, i1c = (int)c.in1_cnt;
int i2 = (int)c.in2_id, i2c = (int)c.in2_cnt;
int i3 = (int)c.in3_id, i3c = (int)c.in3_cnt;
if (DrawEdIntSliderRow(ws, x, curY, w, "Результат ID", "out1_id", o1, 1, 65535)) { c.out1_id = (unsigned)std::max(1, o1); needValidate = true; }
if (DrawEdIntSliderRow(ws, x, curY, w, "Результат шт.", "out1_cnt", o1c, 1, 1000)) c.out1_cnt = (unsigned)std::max(1, o1c);
if (DrawEdIntSliderRow(ws, x, curY, w, "Вход 1 ID", "in1_id", i1, 0, 65535)) c.in1_id = (unsigned)std::max(0, i1);
if (DrawEdIntSliderRow(ws, x, curY, w, "Вход 1 шт.", "in1_cnt", i1c, 0, 1000)) c.in1_cnt = (unsigned)std::max(0, i1c);
if (DrawEdIntSliderRow(ws, x, curY, w, "Вход 2 ID", "in2_id", i2, 0, 65535)) c.in2_id = (unsigned)std::max(0, i2);
if (DrawEdIntSliderRow(ws, x, curY, w, "Вход 2 шт.", "in2_cnt", i2c, 0, 1000)) c.in2_cnt = (unsigned)std::max(0, i2c);
if (DrawEdIntSliderRow(ws, x, curY, w, "Вход 3 ID", "in3_id", i3, 0, 65535)) c.in3_id = (unsigned)std::max(0, i3);
if (DrawEdIntSliderRow(ws, x, curY, w, "Вход 3 шт.", "in3_cnt", i3c, 0, 1000)) c.in3_cnt = (unsigned)std::max(0, i3c);
DrawEdIntSliderRow(ws, x, curY, w, "Время (тики 0.1с)", "time_ticks", c.time_ticks, 1, 3600);
DrawEdIntSliderRow(ws, x, curY, w, "ID папки", "folder_id", c.folder_id, 0, 255);
DrawEdIntSliderRow(ws, x, curY, w, "Только завод (0/1)", "factory_only", c.factory_only, 0, 1);
DrawEdAssetDropSlot(ws, x, curY, w, "Звук крафта", "sound_path", c.sound_path, 3, pendingDrops);
}
}
else if (ws.active_category == EditorCategory::MOBS && ws.selected_index >= 0 && ws.selected_index < (int)ws.mobs.size())
{
auto& m = ws.mobs[ws.selected_index];
if (DrawEdSectionHeader(x, curY, w, "БАЗА МОБА", ws.sec_base_open))
{
DrawEdIntSliderRow(ws, x, curY, w, "ID моба", "mob_id", m.id, 1, 500);
DrawEdStringRow(ws, x, curY, w, "Имя моба", "name", m.name, 0);
DrawEdIntSliderRow(ws, x, curY, w, "ИИ (0=мирн 1=агр)", "ai_type", m.ai_type, 0, 1);
DrawEdIntSliderRow(ws, x, curY, w, "Макс. HP", "max_hp", m.max_hp, 1, 2000);
DrawEdFloatSliderRow(ws, x, curY, w, "Скорость", "move_speed", m.move_speed, 0.5f, 60.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Радиус агра", "aggro_range", m.aggro_range, 5.0f, 300.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Радиус хитбокса", "hitbox_radius", m.hitbox_radius, 0.3f, 20.0f);
DrawEdAssetDropSlot(ws, x, curY, w, "Модель покоя", "model_idle", m.model_idle, 1, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Модель движения", "model_move", m.model_move, 1, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Звук агра", "sound_aggro", m.sound_aggro, 3, pendingDrops);
}
for (int a = 0; a < 3; a++)
{
const char* titles[3] = { "АТАКА 1", "АТАКА 2", "АТАКА 3" };
if (DrawEdSectionHeader(x, curY, w, titles[a], ws.sec_atk_open[a]))
{
auto& atk = m.attacks[a];
DrawEdIntSliderRow(ws, x, curY, w, "Тип (0..4)", "atk_mode", atk.mode, 0, 4);
DrawEdFloatSliderRow(ws, x, curY, w, "Урон", "atk_dmg", atk.damage, 0.0f, 200.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Перезарядка (с)", "atk_cd", atk.cooldown, 0.1f, 30.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Дальность", "atk_rng", atk.range, 1.0f, 250.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Скорость снаряда", "atk_spd", atk.speed, 1.0f, 150.0f);
DrawEdAssetDropSlot(ws, x, curY, w, "Модель снаряда", TextFormat("atk%d_model", a + 1), atk.model_path, 1, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Звук атаки", TextFormat("atk%d_sound", a + 1), atk.sound_path, 3, pendingDrops);
}
}
}
else if (ws.active_category == EditorCategory::HANDS && ws.selected_index >= 0 && ws.selected_index < (int)ws.hands.size())
{
auto& h = ws.hands[ws.selected_index];
int iid = (int)h.item_id, aid = (int)h.ammo_item_id;
if (DrawEdSectionHeader(x, curY, w, "ПАРАМЕТРЫ РУКИ / ОРУЖИЯ", ws.sec_base_open))
{
if (DrawEdIntSliderRow(ws, x, curY, w, "ID предмета", "item_id", iid, 1, 65535)) { h.item_id = (unsigned)std::max(1, iid); needValidate = true; }
DrawEdIntSliderRow(ws, x, curY, w, "ID моба атаки", "mob_id", h.mob_id, -1, 1000);
DrawEdIntSliderRow(ws, x, curY, w, "Слот атаки (1..3)", "mob_attack_slot", h.mob_attack_slot, 1, 3);
int mineInt = h.is_mining_tool ? 1 : 0;
if (DrawEdIntSliderRow(ws, x, curY, w, "Бур добычи (0/1)", "is_mining_tool", mineInt, 0, 1)) h.is_mining_tool = (mineInt != 0);
DrawEdIntSliderRow(ws, x, curY, w, "Кулдаун (тики)", "cooldown_ticks", h.cooldown_ticks, 1, 600);
DrawEdIntSliderRow(ws, x, curY, w, "Нагрев за выстрел", "heat_gain", h.heat_gain, 0, 50);
DrawEdIntSliderRow(ws, x, curY, w, "Расход энергии", "energy_cost", h.energy_cost, 0, 500);
if (DrawEdIntSliderRow(ws, x, curY, w, "Патрон item_id", "ammo_item_id", aid, 0, 65535)) h.ammo_item_id = (unsigned)std::max(0, aid);
DrawEdFloatSliderRow(ws, x, curY, w, "Расход патрона (с)", "ammo_consume_sec", h.ammo_consume_sec, 0.0f, 60.0f);
DrawEdIntSliderRow(ws, x, curY, w, "Прочность (выстр.)", "durability_shots", h.durability_shots, 0, 10000);
DrawEdAssetDropSlot(ws, x, curY, w, "Модель покоя", "model_idle", h.model_idle, 1, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Модель выстрела", "model_fire", h.model_fire, 1, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Вспышка у камеры", "model_face_fx", h.model_face_fx, 1, pendingDrops);
}
}
else if (ws.active_category == EditorCategory::MODULES && ws.selected_index >= 0 && ws.selected_index < (int)ws.modules.size())
{
auto& m = ws.modules[ws.selected_index];
int iid = (int)m.item_id, aid = (int)m.ammo_item_id;
if (DrawEdSectionHeader(x, curY, w, "ПАРАМЕТРЫ ПАССИВНОГО МОДУЛЯ", ws.sec_base_open))
{
if (DrawEdIntSliderRow(ws, x, curY, w, "ID предмета", "item_id", iid, 1, 65535)) { m.item_id = (unsigned)std::max(1, iid); needValidate = true; }
DrawEdFloatSliderRow(ws, x, curY, w, "Перезарядка (с)", "cooldown_sec", m.cooldown_sec, 0.0f, 300.0f);
if (DrawEdIntSliderRow(ws, x, curY, w, "Патрон item_id", "ammo_item_id", aid, 0, 65535)) m.ammo_item_id = (unsigned)std::max(0, aid);
DrawEdIntSliderRow(ws, x, curY, w, "+Слоты ядра", "bonus_core_slots", m.bonus_core_slots, -4, 12);
DrawEdIntSliderRow(ws, x, curY, w, "+Слоты рук", "bonus_hand_slots", m.bonus_hand_slots, -4, 10);
DrawEdFloatSliderRow(ws, x, curY, w, "Масштаб игрока", "player_scale_mult", m.player_scale_mult, -0.7f, 4.0f);
DrawEdIntSliderRow(ws, x, curY, w, "Макс. в ядре", "max_equipped", m.max_equipped, 0, 16);
DrawEdIntSliderRow(ws, x, curY, w, "Триггер case (0..7)", "trig_case", m.trigger.case_id, 0, 7);
DrawEdFloatSliderRow(ws, x, curY, w, "Триггер val1", "trig_v1", m.trigger.val1, 0.0f, 1000.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Триггер val2", "trig_v2", m.trigger.val2, 0.0f, 1000.0f);
DrawEdIntSliderRow(ws, x, curY, w, "Действие ID (1..9)", "act_id", m.action.action_id, 1, 9);
DrawEdFloatSliderRow(ws, x, curY, w, "Действие param1", "act_p1", m.action.param1, -1000.0f, 5000.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Действие param2", "act_p2", m.action.param2, 0.0f, 100.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Длительность (с)", "act_dur", m.action.duration_sec, 0.0f, 300.0f);
}
}
else if (ws.active_category == EditorCategory::TECH_TREE && ws.selected_index >= 0 && ws.selected_index < (int)ws.techs.size())
{
auto& tn = ws.techs[ws.selected_index];
int tid = (int)tn.id, iconId = (int)tn.icon_item_id, parId = (int)tn.parent_tech_id, recId = (int)tn.unlock_recipe_id;
if (DrawEdSectionHeader(x, curY, w, "КАРТОЧКА ТЕХНОЛОГИИ", ws.sec_base_open))
{
if (DrawEdIntSliderRow(ws, x, curY, w, "ID технологии", "tech_id", tid, 1, 10000)) tn.id = (unsigned)std::max(1, tid);
DrawEdStringRow(ws, x, curY, w, "Название", "name", tn.name, 0);
DrawEdFloatSliderRow(ws, x, curY, w, "Позиция X", "pos_x", tn.pos_x, -2000.0f, 4000.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Позиция Y", "pos_y", tn.pos_y, -2000.0f, 4000.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Масштаб карточки", "card_scale", tn.card_scale, 0.5f, 2.5f);
if (DrawEdIntSliderRow(ws, x, curY, w, "Иконка item_id", "icon_item_id", iconId, 0, 65535)) tn.icon_item_id = (unsigned)std::max(0, iconId);
if (DrawEdIntSliderRow(ws, x, curY, w, "Родитель tech_id", "parent_tech_id", parId, 0, 10000)) tn.parent_tech_id = (unsigned)std::max(0, parId);
if (DrawEdIntSliderRow(ws, x, curY, w, "Открыть крафт #", "unlock_recipe_id", recId, 0, 10000)) tn.unlock_recipe_id = (unsigned)std::max(0, recId);
}
}
else if (ws.active_category == EditorCategory::TURRETS && ws.selected_index >= 0 && ws.selected_index < (int)ws.turrets.size())
{
auto& tr = ws.turrets[ws.selected_index];
int iid = (int)tr.item_id, aid = (int)tr.ammo_item_id;
if (DrawEdSectionHeader(x, curY, w, "ПАРАМЕТРЫ ТУРЕЛИ", ws.sec_base_open))
{
DrawEdIntSliderRow(ws, x, curY, w, "Type ID", "type_id", tr.type_id, 1, 1000);
if (DrawEdIntSliderRow(ws, x, curY, w, "Item ID", "item_id", iid, 1, 65535)) { tr.item_id = (unsigned)std::max(1, iid); needValidate = true; }
DrawEdStringRow(ws, x, curY, w, "Название", "name", tr.name, 0);
DrawEdIntSliderRow(ws, x, curY, w, "Макс. HP", "max_hp", tr.max_hp, 10, 2000);
DrawEdFloatSliderRow(ws, x, curY, w, "Дальность", "range", tr.range, 10.0f, 500.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Скорострельность", "fire_rate", tr.fire_rate, 0.1f, 20.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Урон", "damage", tr.damage, 1.0f, 200.0f);
if (DrawEdIntSliderRow(ws, x, curY, w, "Патрон item_id", "ammo_item_id", aid, 0, 65535)) tr.ammo_item_id = (unsigned)std::max(0, aid);
DrawEdAssetDropSlot(ws, x, curY, w, "Модель базы", "model_base", tr.model_base, 1, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Модель башни", "model_head", tr.model_head, 1, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Звук выстрела", "sound_fire", tr.sound_fire, 3, pendingDrops);
}
}
else if (ws.active_category == EditorCategory::SPACE_ORES && ws.selected_index >= 0 && ws.selected_index < (int)ws.ores.size())
{
auto& o = ws.ores[ws.selected_index];
int did = (int)o.drop_item_id;
if (DrawEdSectionHeader(x, curY, w, "ПАРАМЕТРЫ РУДЫ", ws.sec_base_open))
{
DrawEdIntSliderRow(ws, x, curY, w, "Ore ID", "ore_id", o.ore_id, 1, 500);
DrawEdStringRow(ws, x, curY, w, "Название", "name", o.name, 0);
if (DrawEdIntSliderRow(ws, x, curY, w, "Дроп item_id", "drop_item_id", did, 1, 65535)) o.drop_item_id = (unsigned)std::max(1, did);
DrawEdIntSliderRow(ws, x, curY, w, "Мин. дроп", "min_drop", o.min_drop, 1, 100);
DrawEdIntSliderRow(ws, x, curY, w, "Макс. дроп", "max_drop", o.max_drop, 1, 500);
DrawEdIntSliderRow(ws, x, curY, w, "Базовое HP", "base_hp", o.base_hp, 10, 50000);
DrawEdAssetDropSlot(ws, x, curY, w, "Текстура 3D", "tex_3d", o.tex_3d, 2, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Текстура 2D", "tex_2d", o.tex_2d, 2, pendingDrops);
}
}
else if (ws.active_category == EditorCategory::SPACE_PLANETS && ws.selected_index >= 0 && ws.selected_index < (int)ws.planets.size())
{
auto& pl = ws.planets[ws.selected_index];
if (DrawEdSectionHeader(x, curY, w, "ПАРАМЕТРЫ ПЛАНЕТЫ", ws.sec_base_open))
{
DrawEdIntSliderRow(ws, x, curY, w, "Planet ID", "planet_id", pl.planet_id, 1, 200);
DrawEdStringRow(ws, x, curY, w, "Название", "name", pl.name, 0);
DrawEdFloatSliderRow(ws, x, curY, w, "Радиус (м)", "radius", pl.radius, 80.0f, 3000.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Гравитация", "gravity", pl.gravity, 0.1f, 5.0f);
DrawEdIntSliderRow(ws, x, curY, w, "Цвет R", "tint_r", pl.tint_r, 0, 255);
DrawEdIntSliderRow(ws, x, curY, w, "Цвет G", "tint_g", pl.tint_g, 0, 255);
DrawEdIntSliderRow(ws, x, curY, w, "Цвет B", "tint_b", pl.tint_b, 0, 255);
DrawEdAssetDropSlot(ws, x, curY, w, "Текстура коры", "tex_surface", pl.tex_surface, 2, pendingDrops);
}
}
else if (ws.active_category == EditorCategory::CRAFT_FOLDERS && ws.selected_index >= 0 && ws.selected_index < (int)ws.craft_folders.size())
{
auto& cf = ws.craft_folders[ws.selected_index];
int iconId = (int)cf.icon_id;
if (DrawEdSectionHeader(x, curY, w, "ПАРАМЕТРЫ ПАПКИ КРАФТА", ws.sec_base_open))
{
DrawEdIntSliderRow(ws, x, curY, w, "Open ID", "open_id", cf.open_id, 1, 255);
DrawEdIntSliderRow(ws, x, curY, w, "Parent ID", "parent_id", cf.parent_id, 0, 255);
if (DrawEdIntSliderRow(ws, x, curY, w, "Icon Item ID", "icon_id", iconId, 0, 65535)) cf.icon_id = (unsigned)std::max(0, iconId);
DrawEdStringRow(ws, x, curY, w, "Строка 1 (до 2 слов)", "line1", cf.line1, 0);
DrawEdStringRow(ws, x, curY, w, "Строка 2 (до 2 слов)", "line2", cf.line2, 0);
}
}
else if (ws.active_category == EditorCategory::SPACE_BIOMES && ws.selected_index >= 0 && ws.selected_index < (int)ws.biomes.size())
{
auto& bm = ws.biomes[ws.selected_index];
if (DrawEdSectionHeader(x, curY, w, "ПАРАМЕТРЫ БИОМА", ws.sec_base_open))
{
DrawEdIntSliderRow(ws, x, curY, w, "Biome ID", "biome_id", bm.biome_id, 1, 200);
DrawEdStringRow(ws, x, curY, w, "Название", "name", bm.name, 0);
DrawEdFloatSliderRow(ws, x, curY, w, "Noise Min", "noise_min", bm.noise_min, -1.0f, 1.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Noise Max", "noise_max", bm.noise_max, -1.0f, 1.0f);
DrawEdStringRow(ws, x, curY, w, "Метеоры (id:вес,...)", "meteors_list", bm.meteors_list, 3);
DrawEdAssetDropSlot(ws, x, curY, w, "Skybox (2D)", "skybox_path", bm.skybox_path, 2, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Музыка 1", "music_1", bm.music_1, 3, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Музыка 2", "music_2", bm.music_2, 3, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Музыка 3", "music_3", bm.music_3, 3, pendingDrops);
}
}
else if (ws.active_category == EditorCategory::SCIENCE && ws.selected_index >= 0 && ws.selected_index < (int)ws.sciences.size())
{
auto& sc = ws.sciences[ws.selected_index];
int inId = (int)sc.in_item_id, outId = (int)sc.out_sci_id;
if (DrawEdSectionHeader(x, curY, w, "ПАРАМЕТРЫ ИССЛЕДОВАНИЯ (SCIENCE)", ws.sec_base_open))
{
if (DrawEdIntSliderRow(ws, x, curY, w, "Входной item_id", "in_item_id", inId, 1, 65535)) sc.in_item_id = (unsigned)std::max(1, inId);
DrawEdIntSliderRow(ws, x, curY, w, "Входное кол-во", "in_count", sc.in_count, 1, 1000);
if (DrawEdIntSliderRow(ws, x, curY, w, "Выходной sci_id", "out_sci_id", outId, 1, 65535)) sc.out_sci_id = (unsigned)std::max(1, outId);
DrawEdIntSliderRow(ws, x, curY, w, "Выходное кол-во", "out_sci_count", sc.out_sci_count, 1, 1000);
DrawEdFloatSliderRow(ws, x, curY, w, "Время (сек)", "time_sec", sc.time_sec, 0.5f, 300.0f);
}
}
else
{
// Постройки (7 типов)
std::vector<EdBuildingEntry>* bList = nullptr;
if (ws.active_category == EditorCategory::BLD_FOUNDATIONS) bList = &ws.foundations;
else if (ws.active_category == EditorCategory::BLD_FACTORIES) bList = &ws.factories;
else if (ws.active_category == EditorCategory::BLD_CONVEYORS) bList = &ws.conveyors;
else if (ws.active_category == EditorCategory::BLD_INSERTERS) bList = &ws.inserters;
else if (ws.active_category == EditorCategory::BLD_DRILLS) bList = &ws.drills;
else if (ws.active_category == EditorCategory::BLD_POWER_POLES) bList = &ws.power_poles;
else if (ws.active_category == EditorCategory::BLD_LABS) bList = &ws.labs;
if (bList && ws.selected_index >= 0 && ws.selected_index < (int)bList->size())
{
    auto& b = (*bList)[ws.selected_index];
int iid = (int)b.item_id;
if (DrawEdSectionHeader(x, curY, w, "ПАРАМЕТРЫ ПОСТРОЙКИ", ws.sec_base_open))
{
DrawEdIntSliderRow(ws, x, curY, w, "Type ID", "type_id", b.type_id, 1, 1000);
if (DrawEdIntSliderRow(ws, x, curY, w, "Item ID", "item_id", iid, 1, 65535)) { b.item_id = (unsigned)std::max(1, iid); needValidate = true; }
DrawEdStringRow(ws, x, curY, w, "Название", "name", b.name, 0);
DrawEdIntSliderRow(ws, x, curY, w, "Размер X", "size_x", b.size_x, 1, 16);
DrawEdIntSliderRow(ws, x, curY, w, "Размер Y", "size_y", b.size_y, 1, 16);
DrawEdIntSliderRow(ws, x, curY, w, "Размер Z", "size_z", b.size_z, 1, 16);
DrawEdIntSliderRow(ws, x, curY, w, "Макс. HP", "max_hp", b.max_hp, 10, 2000);
DrawEdFloatSliderRow(ws, x, curY, w, "Скорость работы", "speed", b.speed, 0.1f, 50.0f);
DrawEdFloatSliderRow(ws, x, curY, w, "Мощность (кВт)", "power_kw", b.power_kw, 0.0f, 2000.0f);
DrawEdAssetDropSlot(ws, x, curY, w, "Модель 3D", "model_path", b.model_path, 1, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Модель активн.", "model_active_path", b.model_active_path, 1, pendingDrops);
DrawEdAssetDropSlot(ws, x, curY, w, "Звук работы", "sound_work", b.sound_work, 3, pendingDrops);
}
}
}
if (needValidate) ValidateModWorkspace(ws);
EndScissorMode();
}
int RunModEditorLoop()
{
EnableCursor();
ed_edit.active_key.clear();
ModEditorWorkspace ws;
for (int i = 0; i < (int)EditorCategory::COUNT; i++) ws.folder_expanded[i] = false;
ws.folder_expanded[(int)EditorCategory::ITEMS] = true;
LoadWorkspaceFromActiveMod(ws);
while (!WindowShouldClose())
{
float dt = std::min(0.05f, GetFrameTime());
int sw = GetScreenWidth();
int sh = GetScreenHeight();
Vector2 mouse = GetMousePosition();
// Сбор файлов, перетащенных из Проводника Windows в этом кадре
std::vector<std::string> pendingDrops;
if (IsFileDropped())
{
FilePathList dropped = LoadDroppedFiles();
for (unsigned int i = 0; i < dropped.count; i++)
{
if (dropped.paths[i]) pendingDrops.push_back(dropped.paths[i]);
}
UnloadDroppedFiles(dropped);
}
// Переключение полноэкранного режима по F11 внутри редактора (чтобы удобно перетаскивать файлы из Проводника)
if (ed_edit.active_key.empty() && (IsKeyPressed(KEY_F11) || IsActionPressed(ACT_TOGGLE_FULLSCREEN)))
{
game_settings.fullscreen = !game_settings.fullscreen;
ApplyWindowModeSettings();
SaveSettings();
}

// Удаление выбранного объекта по клавише Delete и отмена (до 3 последних удалений) по Ctrl + Z
bool ctrlHeld = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
if (ed_edit.active_key.empty() && !ws.invalid_format_popup)
{
    if (IsKeyPressed(KEY_DELETE))
    {
        DeleteSelectedObjectInActiveCategory(ws);
    }
    else if (ctrlHeld && IsKeyPressed(KEY_Z))
    {
        UndoLastDeletedObject(ws);
    }
}

// Автосохранение каждые 60 секунд и мгновенное сохранение по Shift + S
ws.autosave_timer += dt;
ws.cache_prune_timer += dt;
bool shiftHeld = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
if (ws.autosave_timer >= 60.0f || (shiftHeld && IsKeyPressed(KEY_S)))
{
ws.autosave_timer = 0.0f;
SaveWorkspaceToActiveMod(ws);
PruneUnusedPreviewAssets(ws);
ReloadAllModConfigs();
ws.save_banner_timer = 2.5f;
ws.save_banner_text = "Сохранено в папку мода!";
}
if (ws.cache_prune_timer >= 30.0f)
{
ws.cache_prune_timer = 0.0f;
PruneUnusedPreviewAssets(ws);
}
if (ws.save_banner_timer > 0.0f) ws.save_banner_timer = std::max(0.0f, ws.save_banner_timer - dt);
ProcessEditorTextTyping();
float topBarH = 44.0f;
float bodyY = topBarH;
float bodyH = (float)sh - topBarH;
float splitX = std::clamp((float)sw * ws.left_pane_ratio, 260.0f, (float)sw - 340.0f);
float splitY = bodyY + std::clamp(bodyH * ws.top_left_ratio, 160.0f, bodyH - 180.0f);
// Перетаскивание сплиттеров мышью
Rectangle vSplitter = { splitX - 4.0f, bodyY, 8.0f, bodyH };
Rectangle hSplitter = { 0.0f, splitY - 4.0f, splitX, 8.0f };
if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) ws.dragging_splitter = 0;
if (ws.dragging_splitter == 0 && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
{
if (CheckCollisionPointRec(mouse, vSplitter)) ws.dragging_splitter = 1;
else if (CheckCollisionPointRec(mouse, hSplitter)) ws.dragging_splitter = 2;
}
if (ws.dragging_splitter == 1 && IsMouseButtonDown(MOUSE_BUTTON_LEFT))
{
ws.left_pane_ratio = std::clamp(mouse.x / (float)sw, 0.20f, 0.55f);
splitX = (float)sw * ws.left_pane_ratio;
}
else if (ws.dragging_splitter == 2 && IsMouseButtonDown(MOUSE_BUTTON_LEFT))
{
ws.top_left_ratio = std::clamp((mouse.y - bodyY) / bodyH, 0.22f, 0.72f);
splitY = bodyY + bodyH * ws.top_left_ratio;
}
Rectangle treeRect = { 4.0f, bodyY + 4.0f, splitX - 8.0f, splitY - bodyY - 8.0f };
Rectangle inspRect = { 4.0f, splitY + 4.0f, splitX - 8.0f, (float)sh - splitY - 8.0f };
Rectangle prevRect = { splitX + 4.0f, bodyY + 4.0f, (float)sw - splitX - 8.0f, bodyH - 8.0f };
// Бросок файла из Проводника прямо в окно 3D/2D превью
if (!pendingDrops.empty() && CheckCollisionPointRec(mouse, prevRect))
{
HandleExplorerFileDrop(ws, pendingDrops[0], "", 0);
}
BeginDrawing();
ClearBackground(Color{ 8, 11, 18, 255 });
// 1. ВЕРХНЯЯ ПАНЕЛЬ ИНСТРУМЕНТОВ РЕДАКТОРА
DrawRectangle(0, 0, sw, (int)topBarH, Color{ 16, 22, 34, 255 });
DrawLine(0, (int)topBarH, sw, (int)topBarH, SKYBLUE);
DrawTextRu(TextFormat("РЕДАКТОР МОДА: %s", active_mod_name.c_str()), 14, 12, 19, GOLD);
auto drawTopBtn = [&](Rectangle r, const char* lbl, Color col) -> bool {
bool hv = CheckCollisionPointRec(mouse, r);
DrawRectangleRec(r, hv ? Color{ 38, 54, 84, 255 } : Color{ 24, 32, 48, 255 });
DrawRectangleLinesEx(r, 1.5f, hv ? GOLD : col);
DrawTextRu(lbl, (int)r.x + 12, (int)r.y + 7, 16, hv ? GOLD : WHITE);
return hv && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
};
if (drawTopBtn({ (float)sw - 175.0f, 6.0f, 162.0f, 32.0f }, "В меню (Сохранить)", ORANGE))
{
SaveWorkspaceToActiveMod(ws);
ReloadAllModConfigs();
UnloadEditorPreviewCache(ws);
EndDrawing();
return 0;
}
if (drawTopBtn({ (float)sw - 345.0f, 6.0f, 160.0f, 32.0f }, "Сохранить (Shift+S)", GREEN))
{
SaveWorkspaceToActiveMod(ws);
PruneUnusedPreviewAssets(ws);
ReloadAllModConfigs();
ws.save_banner_timer = 2.5f;
ws.save_banner_text = "Сохранено!";
}
if (drawTopBtn({ (float)sw - 515.0f, 6.0f, 160.0f, 32.0f }, "+ Новый объект", SKYBLUE))
{
CreateNewObjectInActiveCategory(ws);
}
if (drawTopBtn({ (float)sw - 655.0f, 6.0f, 130.0f, 32.0f }, "Удалить", RED))
{
DeleteSelectedObjectInActiveCategory(ws);
}
if (ws.save_banner_timer > 0.0f)
{
DrawTextRu(ws.save_banner_text.c_str(), 360, 13, 17, GREEN);
}
// 2. ЛЕВОЕ ВЕРХНЕЕ ОКНО: ДЕРЕВО КАТЕГОРИЙ И ОБЪЕКТОВ (клики жёстко изолированы внутри treeRect!)
bool mouseInTree = CheckCollisionPointRec(mouse, treeRect) && (ws.dragging_splitter == 0) && !ws.invalid_format_popup;
DrawRectangleRec(treeRect, Color{ 12, 16, 26, 255 });
DrawRectangleLinesEx(treeRect, 1.5f, SKYBLUE);
if (mouseInTree)
{
float wh = GetMouseWheelMove();
if (wh != 0.0f) ws.tree_scroll = std::max(0, ws.tree_scroll - (int)(wh * 28.0f));
}
BeginScissorMode((int)treeRect.x + 2, (int)treeRect.y + 2, (int)treeRect.width - 4, (int)treeRect.height - 4);
float ty = treeRect.y + 8.0f - (float)ws.tree_scroll;
for (int c = 0; c < (int)EditorCategory::COUNT; c++)
{
EditorCategory cat = static_cast<EditorCategory>(c);
int cnt = GetCategoryEntriesCount(ws, cat);
bool isCurCat = (ws.active_category == cat);
Rectangle catRow = { treeRect.x + 6.0f, ty, treeRect.width - 12.0f, 26.0f };
ty += 28.0f;
bool hvCat = mouseInTree && CheckCollisionPointRec(mouse, catRow);
DrawRectangleRec(catRow, isCurCat ? Color{ 32, 48, 76, 240 } : (hvCat ? Color{ 22, 30, 46, 230 } : Color{ 16, 22, 34, 220 }));
DrawTextRu(TextFormat("%s %s (%d)", ws.folder_expanded[c] ? "v" : ">", GetCategoryDisplayName(cat), cnt),
(int)catRow.x + 6, (int)catRow.y + 5, 15, isCurCat ? GOLD : SKYBLUE);
if (hvCat && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
{
if (ws.active_category == cat) ws.folder_expanded[c] = !ws.folder_expanded[c];
else
{
ws.active_category = cat;
ws.folder_expanded[c] = true;
ws.selected_index = 0;
ws.inspector_scroll = 0;
ed_edit.active_key.clear();
}
}
if (ws.folder_expanded[c])
{
for (int idx = 0; idx < cnt; idx++)
{
Rectangle itemRow = { treeRect.x + 22.0f, ty, treeRect.width - 28.0f, 23.0f };
ty += 25.0f;
bool isSel = (ws.active_category == cat && ws.selected_index == idx);
bool hvItem = mouseInTree && CheckCollisionPointRec(mouse, itemRow);
if (isSel) DrawRectangleRec(itemRow, Color{ 44, 68, 104, 245 });
else if (hvItem) DrawRectangleRec(itemRow, Color{ 24, 34, 52, 220 });
std::string lbl = GetCategoryEntryLabel(ws, cat, idx);
DrawTextRu(lbl.c_str(), (int)itemRow.x + 6, (int)itemRow.y + 4, 14, isSel ? GOLD : WHITE);
if (hvItem && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
{
ws.active_category = cat;
ws.selected_index = idx;
ws.inspector_scroll = 0;
ed_edit.active_key.clear();
}
}
}
}
EndScissorMode();

// Гарантируем валидный индекс выбранного объекта перед отрисовкой инспектора
{
int activeCnt = GetCategoryEntriesCount(ws, ws.active_category);
if (activeCnt > 0) ws.selected_index = std::clamp(ws.selected_index, 0, activeCnt - 1);
else ws.selected_index = 0;
}

// 3. ЛЕВОЕ НИЖНЕЕ ОКНО: ИНСПЕКТОР ПАРАМЕТРОВ
DrawInspectorContent(ws, inspRect, pendingDrops);
// 4. ПРАВОЕ БОЛЬШОЕ ОКНО: 3D / 2D / TECHTREE ПРЕВЬЮ
UpdateAndDrawEditorPreview(ws, prevRect, !pendingDrops.empty());
// Отрисовка линий сплиттеров
DrawRectangleRec(vSplitter, (ws.dragging_splitter == 1 || CheckCollisionPointRec(mouse, vSplitter)) ? GOLD : DARKGRAY);
DrawRectangleRec(hSplitter, (ws.dragging_splitter == 2 || CheckCollisionPointRec(mouse, hSplitter)) ? GOLD : DARKGRAY);

// 5. КЛИКАБЕЛЬНАЯ ПЛАШКА ОШИБОК В НИЖНЕМ ПРАВОМ УГЛУ ЭКРАНА
if (!ws.errors.empty())
{
    const EditorValidationError& firstErr = ws.errors[0];
    float errW = std::min(560.0f, prevRect.width - 24.0f);
    float errH = 44.0f;
    Rectangle errRect = { (float)sw - errW - 14.0f, (float)sh - errH - 14.0f, errW, errH };
    bool hvErr = CheckCollisionPointRec(mouse, errRect);

    DrawRectangleRec(errRect, hvErr ? Color{ 140, 26, 32, 250 } : Color{ 105, 18, 24, 240 });
    DrawRectangleLinesEx(errRect, 2.0f, hvErr ? GOLD : RED);
    DrawTextRu(TextFormat("[ОШИБКИ: %d] %s (клик — перейти)", (int)ws.errors.size(), firstErr.message.c_str()),
               (int)errRect.x + 12, (int)errRect.y + 13, 15, WHITE);

    if (hvErr && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
    {
        ws.active_category = firstErr.category;
        ws.folder_expanded[(int)firstErr.category] = true;
        ws.selected_index = std::max(0, firstErr.entry_index);
        ws.highlight_field_key = firstErr.field_key;
        ws.inspector_scroll = 0;
        ed_edit.active_key.clear();
    }
}

// 6. ВСПЛЫВАЮЩЕЕ ОКНО «НЕПОДХОДЯЩИЙ ФОРМАТ» (закрывается по любому клику)
if (ws.invalid_format_popup)
{
    DrawRectangle(0, 0, sw, sh, Fade(BLACK, 0.72f));
    float pw = 460.0f, ph = 180.0f;
    float px = ((float)sw - pw) * 0.5f, py = ((float)sh - ph) * 0.5f;
    DrawRectangleRec({ px, py, pw, ph }, Color{ 32, 18, 22, 252 });
    DrawRectangleLinesEx({ px, py, pw, ph }, 2.0f, RED);

    DrawTextRu("НЕПОДХОДЯЩИЙ ФОРМАТ ФАЙЛА", (int)px + 24, (int)py + 24, 21, RED);
    DrawTextRu(TextFormat("Расширение %s не поддерживается для этого слота.", ws.invalid_format_ext.c_str()),
               (int)px + 24, (int)py + 66, 16, WHITE);
    DrawTextRu("Нажмите любую кнопку мыши, чтобы закрыть", (int)px + 24, (int)py + 124, 15, LIGHTGRAY);

    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) || IsKeyPressed(KEY_ESCAPE))
    {
        ws.invalid_format_popup = false;
    }
}

        EndDrawing();
    }

    SaveWorkspaceToActiveMod(ws);
    ReloadAllModConfigs();
    UnloadEditorPreviewCache(ws);
    return 3;
}
