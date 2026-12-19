#include "structurs.hpp"
#include "equipment.hpp"
#include "mod_editor.hpp"

// Возвращает: 0 = продолжаем в меню, 1 = новая игра, 2 = продолжить/загрузить, 3 = выход
static std::filesystem::path selected_save_to_load;
static bool settings_wait_mouse_release = false;


std::filesystem::path GetSelectedSaveToLoad()
{
    return selected_save_to_load;
}

static bool DrawMenuButton(Rectangle rect, const char* label, bool enabled = true)
{
    Vector2 mouse = GetMousePosition();
    bool hovered = enabled && CheckCollisionPointRec(mouse, rect);

    Color fillCol = enabled ? Color{ 38, 48, 68, 235 } : Color{ 25, 28, 35, 180 };
    Color borderCol = enabled ? SKYBLUE : DARKGRAY;
    Color textCol = enabled ? ui_theme.btn_text_normal : ui_theme.btn_text_disabled;

    if (hovered)
    {
        fillCol = Color{ 16, 20, 30, 250 };
        borderCol = GOLD;
        textCol = ui_theme.btn_text_hover;
    }

    Texture2D btnTex = { 0 };
    if (!enabled) btnTex = ui_theme.tex_btn_disabled;
    else if (hovered) btnTex = ui_theme.tex_btn_hover;
    else btnTex = ui_theme.tex_btn_normal;

    if (btnTex.id != 0)
    {
        DrawTexturePro(btnTex, { 0, 0, (float)btnTex.width, (float)btnTex.height }, rect, { 0, 0 }, 0.0f, WHITE);
    }
    else
    {
        DrawRectangleRec(rect, fillCol);
        DrawRectangleLinesEx(rect, hovered ? 2.5f : 1.5f, borderCol);
    }

    int fontSize = 20;
    Vector2 txtSize = (gameFont.texture.id != 0)
        ? MeasureTextEx(gameFont, label, (float)fontSize, 1.0f)
        : Vector2{ (float)MeasureText(label, fontSize), (float)fontSize };

    int tx = (int)(rect.x + (rect.width - txtSize.x) * 0.5f);
    int ty = (int)(rect.y + (rect.height - txtSize.y) * 0.5f);

    DrawTextRu(label, tx, ty, fontSize, textCol);

    return hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

int RunMainMenuLoop(bool hasActiveSession)
{
    EnableCursor();
    selected_save_to_load.clear();

    // 0 = главное меню, 1 = список сохранений (Продолжить), 2 = выбор сборки (Моды)
    int subScreen = 0;
    bool settingsOpen = false;
    std::vector<SaveFileInfo> savesList;
    std::vector<std::string> modsList;
    int mismatchConfirmIdx = -1;
    bool newModModalOpen = false;
    std::string newModNameBuf;

    while (!WindowShouldClose())
    {
        int screenW = GetScreenWidth();
        int screenH = GetScreenHeight();

        if (!settingsOpen && IsKeyPressed(KEY_ESCAPE) && subScreen != 0)
        {
            if (newModModalOpen) { newModModalOpen = false; newModNameBuf.clear(); }
            else if (mismatchConfirmIdx != -1) mismatchConfirmIdx = -1;
            else subScreen = 0;
        }


        BeginDrawing();
            ClearBackground(Color{ 8, 10, 16, 255 });

            if (ui_theme.tex_menu_bg.id != 0)
            {
                DrawTexturePro(ui_theme.tex_menu_bg,
                               { 0, 0, (float)ui_theme.tex_menu_bg.width, (float)ui_theme.tex_menu_bg.height },
                               { 0.0f, 0.0f, (float)screenW, (float)screenH },
                               { 0, 0 }, 0.0f, WHITE);
            }

            // Индикатор текущей активной сборки в углу
            DrawTextRu(TextFormat("Активная сборка: %s", active_mod_name.c_str()), 20, 18, 18, SKYBLUE);

            if (subScreen == 0)
            {
                float btnW = 320.0f;
                float btnH = 52.0f;
                float gap = 16.0f;
                float startX = (screenW - btnW) * 0.5f;
                float startY = screenH * 0.36f;

                if (ui_theme.tex_menu_title.id != 0)
                {
                    float maxLogoW = std::min((float)screenW * 0.65f, 640.0f);
                    float maxLogoH = std::max(60.0f, startY - 36.0f);
                    float scale = std::min(maxLogoW / (float)ui_theme.tex_menu_title.width,
                                           maxLogoH / (float)ui_theme.tex_menu_title.height);
                    float drawW = (float)ui_theme.tex_menu_title.width * scale;
                    float drawH = (float)ui_theme.tex_menu_title.height * scale;
                    DrawTexturePro(ui_theme.tex_menu_title,
                                   { 0, 0, (float)ui_theme.tex_menu_title.width, (float)ui_theme.tex_menu_title.height },
                                   { ((float)screenW - drawW) * 0.5f, startY - drawH - 22.0f, drawW, drawH },
                                   { 0, 0 }, 0.0f, WHITE);
                }
                else
                {
                    const char* title = ui_theme.menu_title_text.c_str();
                    int titleSize = 44;
                    Vector2 tSz = (gameFont.texture.id != 0)
                        ? MeasureTextEx(gameFont, title, (float)titleSize, 1.0f)
                        : Vector2{ (float)MeasureText(title, titleSize), (float)titleSize };
                    DrawTextRu(title, (int)((screenW - tSz.x) * 0.5f), (int)(startY - 110.0f), titleSize, GOLD);
                }

                if (DrawMenuButton({ startX, startY + 0 * (btnH + gap), btnW, btnH }, "Начать новую игру", !settingsOpen))
                {
                    EndDrawing();
                    return 1;
                }


                if (DrawMenuButton({ startX, startY + 1 * (btnH + gap), btnW, btnH }, "Продолжить", !settingsOpen))
                {
                    savesList = GetSaveFilesList();
                    mismatchConfirmIdx = -1;
                    subScreen = 1;
                }

                if (DrawMenuButton({ startX, startY + 2 * (btnH + gap), btnW, btnH }, "Настройки", !settingsOpen))
                {
                    settingsOpen = true;
                    settings_wait_mouse_release = true;
                }


                if (DrawMenuButton({ startX, startY + 3 * (btnH + gap), btnW, btnH }, "Моды", !settingsOpen && !hasActiveSession))
                {
                    modsList = GetAvailableMods();
                    subScreen = 2;
                }
                if (hasActiveSession)
                {
                    DrawTextRu("Смена модов недоступна во время активной сессии", (int)(startX + btnW + 15.0f), (int)(startY + 3 * (btnH + gap) + 16.0f), 16, ORANGE);
                }

                if (DrawMenuButton({ startX, startY + 4 * (btnH + gap), btnW, btnH }, "Выход", !settingsOpen))
                {
                    EndDrawing();
                    return 3;
                }
            }
            else if (subScreen == 1)
            {
                // ЭКРАН ВЫБОРА СОХРАНЕНИЯ (по дате)
                float panelW = 680.0f;
                float panelH = 520.0f;
                float px = (screenW - panelW) * 0.5f;
                float py = (screenH - panelH) * 0.5f;

                DrawRectangleRec({ px, py, panelW, panelH }, Color{ 16, 20, 30, 245 });
                DrawRectangleLinesEx({ px, py, panelW, panelH }, 2.0f, SKYBLUE);
                DrawTextRu("СОХРАНЕНИЯ (отсортированы по дате)", (int)px + 20, (int)py + 18, 22, GOLD);

                float curY = py + 60.0f;

                if (hasActiveSession)
                {
                    if (DrawMenuButton({ px + 20, curY, panelW - 40, 44 }, "Вернуться в текущую сессию", true))
                    {
                        selected_save_to_load.clear();
                        EndDrawing();
                        return 2;
                    }
                    curY += 54.0f;
                }

                if (savesList.empty())
                {
                    DrawTextRu("Сохранений пока нет.", (int)px + 24, (int)curY + 20, 18, GRAY);
                }
                else
                {
                    int maxShow = 6;
                    for (int i = 0; i < (int)savesList.size() && i < maxShow; i++)
                    {
                        const SaveFileInfo& sf = savesList[i];
                        Rectangle rowRect = { px + 20, curY + i * 54.0f, panelW - 40, 46.0f };
                        std::string btnLabel = TextFormat("%s  |  %s  |  Сборка: %s", sf.filename.c_str(), sf.date_str.c_str(), sf.mod_name.c_str());

                        if (DrawMenuButton(rowRect, btnLabel.c_str(), mismatchConfirmIdx == -1))
                        {
                            if (sf.mod_mismatch)
                            {
                                mismatchConfirmIdx = i;
                            }
                            else
                            {
                                selected_save_to_load = sf.filepath;
                                EndDrawing();
                                return 2;
                            }
                        }

                        // Жёлтый восклицательный знак при несовпадении сборок
                        if (sf.mod_mismatch)
                        {
                            DrawTextRu("!", (int)(rowRect.x + rowRect.width - 26), (int)(rowRect.y + 8), 28, YELLOW);
                        }
                    }
                }

                if (DrawMenuButton({ px + 20, py + panelH - 58, 180, 42 }, "Назад", mismatchConfirmIdx == -1))
                {
                    subScreen = 0;
                }

                // Модальное предупреждение о другой сборке
                if (mismatchConfirmIdx >= 0 && mismatchConfirmIdx < (int)savesList.size())
                {
                    DrawRectangle(0, 0, screenW, screenH, Fade(BLACK, 0.72f));
                    float mw = 540.0f, mh = 230.0f;
                    float mx = (screenW - mw) * 0.5f, my = (screenH - mh) * 0.5f;

                    DrawRectangleRec({ mx, my, mw, mh }, Color{ 28, 24, 16, 250 });
                    DrawRectangleLinesEx({ mx, my, mw, mh }, 2.5f, YELLOW);

                    DrawTextRu("! ВНИМАНИЕ: ДРУГАЯ СБОРКА !", (int)mx + 22, (int)my + 20, 22, YELLOW);
                    DrawTextRu(TextFormat("Сейв создан на сборке: %s", savesList[mismatchConfirmIdx].mod_name.c_str()), (int)mx + 22, (int)my + 60, 17, WHITE);
                    DrawTextRu("Могут быть ошибки и несостыковки, будьте аккуратнее.", (int)mx + 22, (int)my + 88, 17, LIGHTGRAY);

                    if (DrawMenuButton({ mx + 22, my + mh - 62, 230, 44 }, "Загрузить всё равно", true))
                    {
                        selected_save_to_load = savesList[mismatchConfirmIdx].filepath;
                        EndDrawing();
                        return 2;
                    }
                    if (DrawMenuButton({ mx + mw - 212, my + mh - 62, 190, 44 }, "Отмена", true))
                    {
                        mismatchConfirmIdx = -1;
                    }
                }
            }
            else if (subScreen == 2)
            {
                // ЭКРАН ВЫБОРА СБОРКИ (из папки mods/)
                float panelW = 620.0f;
                float panelH = 520.0f;
                float px = (screenW - panelW) * 0.5f;
                float py = (screenH - panelH) * 0.5f;

                DrawRectangleRec({ px, py, panelW, panelH }, Color{ 16, 20, 30, 245 });
                DrawRectangleLinesEx({ px, py, panelW, panelH }, 2.0f, SKYBLUE);
                DrawTextRu("ВЫБОР СБОРКИ (папка mods)", (int)px + 20, (int)py + 22, 22, GOLD);

                // Кнопка входа в визуальный редактор активной сборки в шапке справа
                if (DrawMenuButton({ px + panelW - 185.0f, py + 14.0f, 165.0f, 38.0f }, "Редактор", !newModModalOpen && !settingsOpen))
                {
                    EndDrawing();
                    return 4;
                }

                for (int i = 0; i < (int)modsList.size() && i < 6; i++)
                {
                    bool isCur = (modsList[i] == active_mod_name);
                    std::string label = isCur ? TextFormat("[АКТИВНА] %s", modsList[i].c_str()) : modsList[i];
                    Rectangle r = { px + 20, py + 66 + i * 54.0f, panelW - 40, 46.0f };

                    if (DrawMenuButton(r, label.c_str(), !newModModalOpen && !settingsOpen))
                    {
                        SelectMod(modsList[i]);
                        ReloadAllModConfigs();
                        subScreen = 0;
                    }
                }

                if (DrawMenuButton({ px + 20, py + panelH - 58, 170, 42 }, "Назад", !newModModalOpen && !settingsOpen))
                {
                    subScreen = 0;
                }

                if (DrawMenuButton({ px + panelW - 240.0f, py + panelH - 58.0f, 220.0f, 42.0f }, "+ Новая сборка", !newModModalOpen && !settingsOpen))
                {
                    newModModalOpen = true;
                    newModNameBuf.clear();
                }

                // Модальное окно ввода имени новой сборки
                if (newModModalOpen)
                {
                    DrawRectangle(0, 0, screenW, screenH, Fade(BLACK, 0.74f));
                    float mw = 520.0f, mh = 220.0f;
                    float mx = (screenW - mw) * 0.5f, my = (screenH - mh) * 0.5f;

                    DrawRectangleRec({ mx, my, mw, mh }, Color{ 20, 26, 38, 252 });
                    DrawRectangleLinesEx({ mx, my, mw, mh }, 2.0f, GOLD);

                    DrawTextRu("СОЗДАНИЕ НОВОЙ СБОРКИ", (int)mx + 22, (int)my + 18, 22, GOLD);
                    DrawTextRu("Введите название папки мода (буквы, цифры, пробел, _):", (int)mx + 22, (int)my + 52, 16, LIGHTGRAY);

                    int cp = GetCharPressed();
                    while (cp > 0)
                    {
                        bool okChar = (cp >= '0' && cp <= '9') ||
                                      (cp >= 'A' && cp <= 'Z') ||
                                      (cp >= 'a' && cp <= 'z') ||
                                      (cp == ' ' || cp == '_') ||
                                      (cp >= 0x0410 && cp <= 0x044F) ||
                                      (cp == 0x0401 || cp == 0x0451);
                        if (okChar && newModNameBuf.size() < 48)
                        {
                            if (cp < 0x80)
                            {
                                newModNameBuf.push_back((char)cp);
                            }
                            else
                            {
                                int utfLen = 0;
                                const char* u8 = CodepointToUTF8(cp, &utfLen);
                                if (u8 && utfLen > 0) newModNameBuf.append(u8, (size_t)utfLen);
                            }
                        }
                        cp = GetCharPressed();
                    }
                    if (IsKeyPressed(KEY_BACKSPACE) && !newModNameBuf.empty())
                    {
                        while (!newModNameBuf.empty() && ((unsigned char)newModNameBuf.back() & 0xC0) == 0x80)
                            newModNameBuf.pop_back();
                        if (!newModNameBuf.empty()) newModNameBuf.pop_back();
                    }

                    Rectangle inputBox = { mx + 22, my + 82, mw - 44, 40 };
                    DrawRectangleRec(inputBox, Color{ 12, 16, 24, 255 });
                    DrawRectangleLinesEx(inputBox, 2.0f, SKYBLUE);
                    std::string shownName = newModNameBuf + "_";
                    DrawTextRu(shownName.c_str(), (int)inputBox.x + 10, (int)inputBox.y + 9, 19, WHITE);

                    bool canCreate = !newModNameBuf.empty();
                    if ((DrawMenuButton({ mx + 22, my + mh - 58, 230, 42 }, "Создать и открыть", canCreate) ||
                         (canCreate && (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)))))
                    {
                        if (CreateNewModTemplate(newModNameBuf))
                        {
                            SelectMod(newModNameBuf);
                            ReloadAllModConfigs();
                            newModModalOpen = false;
                            EndDrawing();
                            return 4;
                        }
                    }
                    if (DrawMenuButton({ mx + mw - 192, my + mh - 58, 170, 42 }, "Отмена", true))
                    {
                        newModModalOpen = false;
                        newModNameBuf.clear();
                    }
                }
            }

            if (settingsOpen)
            {
                DrawSettingsOverlay(settingsOpen);
            }

        EndDrawing();
    }


    return 3;
}

// Стоп-меню паузы: 0 = ждём, 1 = Продолжить, 2 = Выход в меню, 3 = Выход из игры, 4 = Сохранить игру
static bool pause_settings_open = false;

void ResetPauseOverlayState()
{
    pause_settings_open = false;
}

int DrawPauseMenuOverlay()
{
    if (pause_settings_open)
    {
        DrawSettingsOverlay(pause_settings_open);
        return 0;
    }

    int screenW = GetScreenWidth();
    int screenH = GetScreenHeight();

    DrawRectangle(0, 0, screenW, screenH, Fade(BLACK, 0.68f));

    float panelW = 380.0f;
float panelH = 420.0f;
float panelX = (screenW - panelW) * 0.5f;
float panelY = (screenH - panelH) * 0.5f;
DrawRectangleRec({ panelX, panelY, panelW, panelH }, Color{ 14, 18, 26, 240 });
DrawRectangleLinesEx({ panelX, panelY, panelW, panelH }, 2.0f, SKYBLUE);
const char* pauseTitle = "ПАУЗА";
int titleSize = 30;
Vector2 tSz = (gameFont.texture.id != 0)
? MeasureTextEx(gameFont, pauseTitle, (float)titleSize, 1.0f)
: Vector2{ (float)MeasureText(pauseTitle, titleSize), (float)titleSize };
DrawTextRu(pauseTitle, (int)(panelX + (panelW - tSz.x) * 0.5f), (int)(panelY + 20.0f), titleSize, GOLD);
float btnW = 300.0f;
float btnH = 46.0f;
float gap = 14.0f;
float bx = panelX + (panelW - btnW) * 0.5f;
float by = panelY + 74.0f;
if (DrawMenuButton({ bx, by + 0 * (btnH + gap), btnW, btnH }, "Продолжить", true)) return 1;
if (DrawMenuButton({ bx, by + 1 * (btnH + gap), btnW, btnH }, "Сохранить игру", true)) return 4;
    if (DrawMenuButton({ bx, by + 2 * (btnH + gap), btnW, btnH }, "Настройки", true))
    {
        pause_settings_open = true;
        settings_wait_mouse_release = true;
    }


if (DrawMenuButton({ bx, by + 3 * (btnH + gap), btnW, btnH }, "Выход в меню", true)) return 2;
if (DrawMenuButton({ bx, by + 4 * (btnH + gap), btnW, btnH }, "Выход", true)) return 3;
return 0;
}

GameSettings game_settings;

void ApplyWindowModeSettings()
{
    if (!IsWindowReady()) return;

    SetTargetFPS(std::max(0, game_settings.target_fps));

    if (game_settings.fullscreen)
    {
        if (IsWindowState(FLAG_FULLSCREEN_MODE))
        {
            ClearWindowState(FLAG_FULLSCREEN_MODE);
        }
        ClearWindowState(FLAG_WINDOW_RESIZABLE);

        int mon = GetCurrentMonitor();
        int mw = GetMonitorWidth(mon);
        int mh = GetMonitorHeight(mon);

        if (!IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE))
        {
            SetWindowState(FLAG_BORDERLESS_WINDOWED_MODE);
        }
        if (mw > 0 && mh > 0)
        {
            SetWindowSize(mw, mh);
        }
        SetWindowPosition(0, 0);
    }
    else
    {
        if (IsWindowState(FLAG_FULLSCREEN_MODE))
        {
            ClearWindowState(FLAG_FULLSCREEN_MODE);
        }
        if (IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE))
        {
            ClearWindowState(FLAG_BORDERLESS_WINDOWED_MODE);
        }
        if (IsWindowState(FLAG_WINDOW_UNDECORATED))
        {
            ClearWindowState(FLAG_WINDOW_UNDECORATED);
        }

        SetWindowState(FLAG_WINDOW_RESIZABLE);

        int mon = GetCurrentMonitor();
        int mw = GetMonitorWidth(mon);
        int mh = GetMonitorHeight(mon);

        int winW = (mw > 1280) ? 1280 : ((mw > 800) ? mw - 160 : 1024);
        int winH = (mh > 720) ? 720 : ((mh > 600) ? mh - 140 : 600);

        SetWindowSize(winW, winH);
        if (mw > winW && mh > winH)
        {
            SetWindowPosition((mw - winW) / 2, (mh - winH) / 2);
        }
    }
}

void ResetDefaultSettings()
{
    game_settings.lod_3d_dist = 2500.0f;
    game_settings.lod_2d_dist = 5000.0f;
    game_settings.max_render_dist = 5000.0f;
    game_settings.chunk_render_radius = 2;
    game_settings.map_render_radius = 3;
    game_settings.target_fps = 240;
    game_settings.mob_simulation_dist = 1200.0f;
    game_settings.enemy_render_dist = 800.0f;
    game_settings.logistics_detail_dist = 45.0f;
    game_settings.master_volume = 1.0f;
    game_settings.music_volume = 0.7f;
    game_settings.music_delay_min = 10.0f;
    game_settings.music_delay_max = 45.0f;
    game_settings.invert_x = false;
    game_settings.invert_y = false;
    game_settings.fullscreen = true;


    for (int i = 0; i < ACT_COUNT; i++)
    {
        game_settings.binds[i][0] = { -1, false };
        game_settings.binds[i][1] = { -1, false };
    }

    game_settings.binds[ACT_MOVE_FWD][0]       = { KEY_W, false };
    game_settings.binds[ACT_MOVE_BACK][0]      = { KEY_S, false };
    game_settings.binds[ACT_MOVE_LEFT][0]      = { KEY_A, false };
    game_settings.binds[ACT_MOVE_RIGHT][0]     = { KEY_D, false };
    game_settings.binds[ACT_SPRINT][0]         = { KEY_LEFT_SHIFT, false };
    game_settings.binds[ACT_SPRINT][1]         = { KEY_RIGHT_SHIFT, false };
    game_settings.binds[ACT_MINE][0]           = { MOUSE_BUTTON_LEFT, true };
    game_settings.binds[ACT_SHOOT][0]          = { MOUSE_BUTTON_RIGHT, true };
    game_settings.binds[ACT_SCAN][0]           = { MOUSE_BUTTON_SIDE, true };
    game_settings.binds[ACT_SCAN][1]           = { KEY_V, false };
    game_settings.binds[ACT_BUILD][0]          = { KEY_F, false };
    game_settings.binds[ACT_BUILD][1]          = { MOUSE_BUTTON_EXTRA, true };
    game_settings.binds[ACT_INTERACT][0]       = { KEY_E, false };
    game_settings.binds[ACT_DROP_TRANSFER][0]  = { KEY_Q, false };
    game_settings.binds[ACT_DISMANTLE][0]      = { KEY_X, false };
    game_settings.binds[ACT_ROTATE_DIR][0]     = { KEY_R, false };
    game_settings.binds[ACT_ROTATE_ROLL][0]    = { KEY_T, false };
    game_settings.binds[ACT_INVENTORY][0]      = { KEY_TAB, false };
    game_settings.binds[ACT_TECH_TREE][0]      = { KEY_K, false };
    game_settings.binds[ACT_SPACE_MAP][0]      = { KEY_M, false };
    game_settings.binds[ACT_HOTBAR_PREV][0]    = { MOUSE_WHEEL_UP_CODE, true };
    game_settings.binds[ACT_HOTBAR_NEXT][0]    = { MOUSE_WHEEL_DOWN_CODE, true };
    game_settings.binds[ACT_ALIGN_HORIZON][0]   = { KEY_C, false };
    game_settings.binds[ACT_MAP_UP][0]          = { KEY_SPACE, false };
    game_settings.binds[ACT_MAP_DOWN][0]        = { KEY_LEFT_CONTROL, false };
    game_settings.binds[ACT_TOGGLE_FULLSCREEN][0] = { KEY_F11, false };
    game_settings.binds[ACT_CYCLE_VIEW_MODE][0]   = { KEY_F5, false };
    game_settings.binds[ACT_CAMERA_ORBIT][0]      = { KEY_LEFT_ALT, false };
}

void SaveSettings()
{
    std::ofstream out("settings.txt");
    if (!out.is_open()) return;

    game_settings.lod_3d_dist = std::max(10.0f, game_settings.lod_3d_dist);
    game_settings.lod_2d_dist = std::max(game_settings.lod_3d_dist, game_settings.lod_2d_dist);
    game_settings.chunk_render_radius = std::max(1, game_settings.chunk_render_radius);
    game_settings.max_render_dist = (float)game_settings.chunk_render_radius * CHUNK_SIZE_METERS;
    game_settings.map_render_radius = std::max(1, game_settings.map_render_radius);
    game_settings.target_fps = std::max(0, game_settings.target_fps);
    game_settings.mob_simulation_dist = std::max(50.0f, game_settings.mob_simulation_dist);
    game_settings.enemy_render_dist = std::max(50.0f, game_settings.enemy_render_dist);
    game_settings.logistics_detail_dist = std::max(0.0f, game_settings.logistics_detail_dist);

    float mMin = std::max(0.0f, game_settings.music_delay_min);
    float mMax = std::max(mMin, game_settings.music_delay_max);
    game_settings.music_delay_min = mMin;
    game_settings.music_delay_max = mMax;

    game_settings.master_volume = std::max(0.0f, game_settings.master_volume);
    game_settings.music_volume = std::max(0.0f, game_settings.music_volume);

    out << game_settings.lod_3d_dist << " " << game_settings.lod_2d_dist << " "
        << game_settings.max_render_dist << " " << game_settings.chunk_render_radius << "\n";
    out << (game_settings.invert_x ? 1 : 0) << " " << (game_settings.invert_y ? 1 : 0) << " "
        << (game_settings.fullscreen ? 1 : 0) << " " << game_settings.map_render_radius << " "
        << game_settings.mob_simulation_dist << " " << game_settings.enemy_render_dist << " "
        << mMin << " " << mMax << " "
        << game_settings.master_volume << " " << game_settings.music_volume << " "
        << game_settings.logistics_detail_dist << " " << game_settings.target_fps << "\n";

    for (int i = 0; i < ACT_COUNT; i++)
    {
        out << game_settings.binds[i][0].code << " " << (game_settings.binds[i][0].is_mouse ? 1 : 0) << " "
            << game_settings.binds[i][1].code << " " << (game_settings.binds[i][1].is_mouse ? 1 : 0) << "\n";
    }
    out.close();
}

void LoadSettings()
{
    ResetDefaultSettings();
    std::ifstream in("settings.txt");
    if (!in.is_open())
    {
        game_settings.max_render_dist = (float)game_settings.chunk_render_radius * CHUNK_SIZE_METERS;
        ApplyWindowModeSettings();
        return;
    }

    int invX = 0, invY = 0;
    if (!(in >> game_settings.lod_3d_dist >> game_settings.lod_2d_dist >> game_settings.max_render_dist >> game_settings.chunk_render_radius >> invX >> invY))
    {
        game_settings.max_render_dist = (float)game_settings.chunk_render_radius * CHUNK_SIZE_METERS;
        ApplyWindowModeSettings();
        return;
    }

    game_settings.lod_3d_dist = std::max(10.0f, game_settings.lod_3d_dist);
    game_settings.lod_2d_dist = std::max(game_settings.lod_3d_dist, game_settings.lod_2d_dist);
    game_settings.chunk_render_radius = std::max(1, game_settings.chunk_render_radius);
    game_settings.max_render_dist = (float)game_settings.chunk_render_radius * CHUNK_SIZE_METERS;
    game_settings.invert_x = (invX != 0);
    game_settings.invert_y = (invY != 0);

    // Обратная совместимость со старыми версиями settings.txt (где в этой строке было от 2 до 12 чисел)
    std::string restOfLine;
    std::getline(in, restOfLine);
    std::istringstream lineIss(restOfLine);
    int fsFlag = 1;
    int mapRad = 3;
    float mobSimDist = 1200.0f;
    float enemyRendDist = 800.0f;
    float musMin = 10.0f;
    float musMax = 45.0f;
    float mastVol = 1.0f;
    float musVol = 0.7f;
    float logDist = 45.0f;
    int savedFps = 240;
    if (lineIss >> fsFlag)
    {
        game_settings.fullscreen = (fsFlag != 0);
        if (lineIss >> mapRad)
        {
            game_settings.map_render_radius = std::max(1, mapRad);
            if (lineIss >> mobSimDist)
            {
                game_settings.mob_simulation_dist = std::max(50.0f, mobSimDist);
                if (lineIss >> enemyRendDist)
                {
                    game_settings.enemy_render_dist = std::max(50.0f, enemyRendDist);
                    if (lineIss >> musMin)
                    {
                        musMin = std::max(0.0f, musMin);
                        game_settings.music_delay_min = musMin;
                        if (lineIss >> musMax)
                        {
                            game_settings.music_delay_max = std::max(musMin, musMax);
                            if (lineIss >> mastVol)
                            {
                                game_settings.master_volume = std::max(0.0f, mastVol);
                                if (lineIss >> musVol)
                                {
                                    game_settings.music_volume = std::max(0.0f, musVol);
                                    if (lineIss >> logDist)
                                    {
                                        game_settings.logistics_detail_dist = std::max(0.0f, logDist);
                                        if (lineIss >> savedFps)
                                        {
                                            game_settings.target_fps = std::max(0, savedFps);
                                        }
                                    }
                                }
                            }
                        }
                        else if (game_settings.music_delay_max < musMin)
                        {
                            game_settings.music_delay_max = musMin;
                        }
                    }
                }
            }
        }
    }

    for (int i = 0; i < ACT_COUNT; i++)
    {
        int c0 = 0, m0 = 0, c1 = 0, m1 = 0;
        if (in >> c0 >> m0 >> c1 >> m1)
        {
            game_settings.binds[i][0] = { c0, m0 != 0 };
            game_settings.binds[i][1] = { c1, m1 != 0 };
        }
    }
    in.close();
    ApplyGameRulesLocksToSettings();
    if (IsAudioDeviceReady())
    {
        SetMasterVolume(std::clamp(game_settings.master_volume, 0.0f, 1.0f));
    }
    ApplyWindowModeSettings();
}

static bool CheckBindSlot(const KeyBindSlot& b, bool pressedMode)
{
    if (b.code < 0) return false;
    if (b.is_mouse)
    {
        if (b.code == MOUSE_WHEEL_UP_CODE) return GetMouseWheelMove() > 0.0f;
        if (b.code == MOUSE_WHEEL_DOWN_CODE) return GetMouseWheelMove() < 0.0f;
        return pressedMode ? IsMouseButtonPressed(b.code) : IsMouseButtonDown(b.code);
    }
    return pressedMode ? IsKeyPressed(b.code) : IsKeyDown(b.code);
}

bool IsActionDown(GameAction act)
{
    if (act < 0 || act >= ACT_COUNT) return false;
    return CheckBindSlot(game_settings.binds[act][0], false) || CheckBindSlot(game_settings.binds[act][1], false);
}

bool IsActionPressed(GameAction act)
{
    if (act < 0 || act >= ACT_COUNT) return false;
    return CheckBindSlot(game_settings.binds[act][0], true) || CheckBindSlot(game_settings.binds[act][1], true);
}

static const char* GetBindLabel(const KeyBindSlot& b)
{
    if (b.code < 0) return "[ Пусто ]";
    if (b.is_mouse)
    {
        switch (b.code)
        {
            case MOUSE_BUTTON_LEFT:     return "ЛКМ";
            case MOUSE_BUTTON_RIGHT:    return "ПКМ";
            case MOUSE_BUTTON_MIDDLE:   return "СКМ";
            case MOUSE_BUTTON_SIDE:     return "Мышь 4";
            case MOUSE_BUTTON_EXTRA:    return "Мышь 5";
            case MOUSE_WHEEL_UP_CODE:   return "Скролл Вверх";
            case MOUSE_WHEEL_DOWN_CODE: return "Скролл Вниз";
            default: return TextFormat("Мышь #%d", b.code);
        }
    }
    switch (b.code)
    {
        case KEY_SPACE:         return "Пробел";
        case KEY_ESCAPE:        return "ESC";
        case KEY_ENTER:         return "Enter";
        case KEY_TAB:           return "TAB";
        case KEY_BACKSPACE:     return "Backspace";
        case KEY_LEFT_SHIFT:    return "L-Shift";
        case KEY_RIGHT_SHIFT:   return "R-Shift";
        case KEY_LEFT_CONTROL:  return "L-Ctrl";
        case KEY_RIGHT_CONTROL: return "R-Ctrl";
        case KEY_LEFT_ALT:      return "L-Alt";
        case KEY_RIGHT_ALT:     return "R-Alt";
        case KEY_UP:            return "Стрелка Вверх";
        case KEY_DOWN:          return "Стрелка Вниз";
        case KEY_LEFT:          return "Стрелка Влево";
        case KEY_RIGHT:         return "Стрелка Вправо";
        default:
            if (b.code >= KEY_F1 && b.code <= KEY_F12) return TextFormat("F%d", (b.code - KEY_F1) + 1);
            if (b.code >= 32 && b.code <= 126) return TextFormat("%c", (char)b.code);
            return TextFormat("Key #%d", b.code);
    }
}

static void DrawSettingsSlider(Rectangle barRect, const char* label, float& value, float minVal, float maxVal, float step = 100.0f)
{
    Vector2 mouse = GetMousePosition();
    DrawTextRu(TextFormat("%s: %.0f м", label, value), (int)barRect.x, (int)barRect.y - 22, 18, WHITE);

    DrawRectangleRec(barRect, Color{ 22, 26, 36, 255 });
    DrawRectangleLinesEx(barRect, 1.5f, SKYBLUE);

    float ratio = (value - minVal) / (maxVal - minVal);
    ratio = std::clamp(ratio, 0.0f, 1.0f);

    DrawRectangle((int)barRect.x, (int)barRect.y, (int)(barRect.width * ratio), (int)barRect.height, Fade(SKYBLUE, 0.45f));

    float knobX = barRect.x + barRect.width * ratio;
    DrawRectangle((int)(knobX - 6), (int)(barRect.y - 4), 12, (int)(barRect.height + 8), GOLD);

    Rectangle hitArea = { barRect.x - 8, barRect.y - 8, barRect.width + 16, barRect.height + 16 };
    if (CheckCollisionPointRec(mouse, hitArea) && IsMouseButtonDown(MOUSE_BUTTON_LEFT))
    {
        float newRatio = (mouse.x - barRect.x) / barRect.width;
        newRatio = std::clamp(newRatio, 0.0f, 1.0f);
        float raw = minVal + newRatio * (maxVal - minVal);
        value = std::clamp(std::round(raw / step) * step, minVal, maxVal);
    }
}

struct NumericInputState
{
    int active_id = -1;
    std::string text;
    bool allow_decimal = false;
    float min_allowed = 0.0f;
    float* target_float = nullptr;
    int* target_int = nullptr;
    bool just_activated = false;
};

static NumericInputState num_input_state;

static void CommitNumericInput()
{
    if (num_input_state.active_id == -1) return;

    if (!num_input_state.text.empty() && num_input_state.text != ".")
    {
        try
        {
            if (num_input_state.target_float != nullptr)
            {
                float val = std::stof(num_input_state.text);
                if (!std::isnan(val) && !std::isinf(val))
                {
                    *num_input_state.target_float = std::max(num_input_state.min_allowed, val);
                }
            }
            else if (num_input_state.target_int != nullptr)
            {
                long long val = std::stoll(num_input_state.text);
                int minI = (int)std::round(num_input_state.min_allowed);
                int clampedI = (val > 1000000000LL) ? 1000000000 : (int)std::max((long long)minI, val);
                *num_input_state.target_int = clampedI;
            }
        }
        catch (...) {}
    }

    num_input_state.active_id = -1;
    num_input_state.text.clear();
    num_input_state.target_float = nullptr;
    num_input_state.target_int = nullptr;
    num_input_state.just_activated = false;
}

static void CancelNumericInput()
{
    num_input_state.active_id = -1;
    num_input_state.text.clear();
    num_input_state.target_float = nullptr;
    num_input_state.target_int = nullptr;
    num_input_state.just_activated = false;
}

static void ProcessActiveNumericInputKeyboard()
{
    if (num_input_state.active_id == -1) return;

    if (num_input_state.just_activated)
    {
        num_input_state.just_activated = false;
    }
    else if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))
    {
        // Клик вне текущего активного поля подтверждает ввод (если кликнули по другому полю — оно само перехватит фокус ниже)
        CommitNumericInput();
        return;
    }

    int ch = GetCharPressed();
    while (ch > 0)
    {
        if (ch >= '0' && ch <= '9')
        {
            if (num_input_state.text.size() < 12)
            {
                num_input_state.text.push_back((char)ch);
            }
        }
        else if (ch == '.' && num_input_state.allow_decimal)
        {
            if (num_input_state.text.find('.') == std::string::npos && num_input_state.text.size() < 11)
            {
                if (num_input_state.text.empty()) num_input_state.text = "0.";
                else num_input_state.text.push_back('.');
            }
        }
        ch = GetCharPressed();
    }

    if (IsKeyPressed(KEY_BACKSPACE) && !num_input_state.text.empty())
    {
        num_input_state.text.pop_back();
    }

    if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER))
    {
        CommitNumericInput();
    }
}

static bool DrawClickableNumberBox(int fieldId, Rectangle boxRect, const char* displayText, const std::string& rawInitStr,
                                   bool allowDecimal, float minAllowed, float* outFloat, int* outInt, bool blockInput)
{
    Vector2 mouse = GetMousePosition();
    bool isEditing = (num_input_state.active_id == fieldId);
    bool hover = !blockInput && CheckCollisionPointRec(mouse, boxRect);

    if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !isEditing)
    {
        CommitNumericInput();
        num_input_state.active_id = fieldId;
        num_input_state.text = rawInitStr;
        num_input_state.allow_decimal = allowDecimal;
        num_input_state.min_allowed = minAllowed;
        num_input_state.target_float = outFloat;
        num_input_state.target_int = outInt;
        num_input_state.just_activated = true;
        isEditing = true;
    }

    Color bg = isEditing ? Color{ 38, 52, 78, 255 } : (hover ? Color{ 28, 38, 58, 255 } : Color{ 18, 22, 32, 245 });
    Color brd = isEditing ? GOLD : (hover ? SKYBLUE : DARKGRAY);

    DrawRectangleRec(boxRect, bg);
    DrawRectangleLinesEx(boxRect, isEditing ? 2.0f : 1.2f, brd);

    std::string shown = isEditing ? (num_input_state.text + "_") : std::string(displayText);
    DrawTextRu(shown.c_str(), (int)boxRect.x + 8, (int)boxRect.y + 4, 16, isEditing ? GOLD : WHITE);

    return isEditing;
}

static void DrawSettingsSliderWithInput(int fieldId, Rectangle rowBarRect, const char* label, const char* unitSuffix,
                                        float& value, float sliderMin, float sliderMax, float step,
                                        float minAllowed, bool allowDecimal, bool blockInput)
{
    Vector2 mouse = GetMousePosition();
    float inputW = 128.0f;
    Rectangle barRect = { rowBarRect.x, rowBarRect.y, rowBarRect.width - inputW - 14.0f, rowBarRect.height };
    Rectangle numRect = { barRect.x + barRect.width + 14.0f, rowBarRect.y - 8.0f, inputW, 26.0f };

    DrawTextRu(label, (int)barRect.x, (int)barRect.y - 21, 17, WHITE);

    DrawRectangleRec(barRect, Color{ 22, 26, 36, 255 });
    DrawRectangleLinesEx(barRect, 1.5f, SKYBLUE);

    float span = sliderMax - sliderMin;
    float ratio = (span > 0.0f) ? std::clamp((value - sliderMin) / span, 0.0f, 1.0f) : 0.0f;
    DrawRectangle((int)barRect.x, (int)barRect.y, (int)(barRect.width * ratio), (int)barRect.height, Fade(SKYBLUE, 0.45f));

    float knobX = barRect.x + barRect.width * ratio;
    DrawRectangle((int)(knobX - 6), (int)(barRect.y - 4), 12, (int)(barRect.height + 8), GOLD);

    Rectangle hitArea = { barRect.x - 8, barRect.y - 8, barRect.width + 16, barRect.height + 16 };
    if (!blockInput && num_input_state.active_id != fieldId && CheckCollisionPointRec(mouse, hitArea) && IsMouseButtonDown(MOUSE_BUTTON_LEFT))
    {
        float newRatio = std::clamp((mouse.x - barRect.x) / barRect.width, 0.0f, 1.0f);
        float raw = sliderMin + newRatio * span;
        value = std::max(minAllowed, std::round(raw / step) * step);
    }

    char dispBuf[64];
    char rawBuf[64];
    if (allowDecimal && std::fabs(value - std::round(value)) > 0.01f)

    {
        std::snprintf(dispBuf, sizeof(dispBuf), "%.1f%s", value, unitSuffix);
        std::snprintf(rawBuf, sizeof(rawBuf), "%.1f", value);
    }
    else
    {
        std::snprintf(dispBuf, sizeof(dispBuf), "%.0f%s", value, unitSuffix);
        std::snprintf(rawBuf, sizeof(rawBuf), "%.0f", value);
    }

    DrawClickableNumberBox(fieldId, numRect, dispBuf, rawBuf, allowDecimal, minAllowed, &value, nullptr, blockInput);
}

static void DrawSettingsIntSliderWithInput(int fieldId, Rectangle rowBarRect, const char* label, const char* extraDesc, const char* zeroSpecialLabel,
                                           int& value, int sliderMin, int sliderMax, int step, int minAllowed, bool blockInput)
{
    Vector2 mouse = GetMousePosition();
    float inputW = 128.0f;
    Rectangle barRect = { rowBarRect.x, rowBarRect.y, rowBarRect.width - inputW - 14.0f, rowBarRect.height };
    Rectangle numRect = { barRect.x + barRect.width + 14.0f, rowBarRect.y - 8.0f, inputW, 26.0f };

    if (extraDesc && extraDesc[0] != '\0')
    {
        DrawTextRu(TextFormat("%s %s", label, extraDesc), (int)barRect.x, (int)barRect.y - 21, 17, WHITE);
    }
    else
    {
        DrawTextRu(label, (int)barRect.x, (int)barRect.y - 21, 17, WHITE);
    }

    DrawRectangleRec(barRect, Color{ 22, 26, 36, 255 });
    DrawRectangleLinesEx(barRect, 1.5f, SKYBLUE);

    float span = (float)(sliderMax - sliderMin);
    float ratio = (span > 0.0f) ? std::clamp((float)(value - sliderMin) / span, 0.0f, 1.0f) : 0.0f;
    DrawRectangle((int)barRect.x, (int)barRect.y, (int)(barRect.width * ratio), (int)barRect.height, Fade(SKYBLUE, 0.45f));

    float knobX = barRect.x + barRect.width * ratio;
    DrawRectangle((int)(knobX - 6), (int)(barRect.y - 4), 12, (int)(barRect.height + 8), GOLD);

    Rectangle hitArea = { barRect.x - 8, barRect.y - 8, barRect.width + 16, barRect.height + 16 };
    if (!blockInput && num_input_state.active_id != fieldId && CheckCollisionPointRec(mouse, hitArea) && IsMouseButtonDown(MOUSE_BUTTON_LEFT))
    {
        float newRatio = std::clamp((mouse.x - barRect.x) / barRect.width, 0.0f, 1.0f);
        float raw = (float)sliderMin + newRatio * span;
        int snapped = (int)std::round(raw / (float)step) * step;
        value = std::max(minAllowed, snapped);
    }

    char dispBuf[64];
    char rawBuf[64];
    if (value == 0 && zeroSpecialLabel != nullptr && zeroSpecialLabel[0] != '\0')
    {
        std::snprintf(dispBuf, sizeof(dispBuf), "%s", zeroSpecialLabel);
    }
    else
    {
        std::snprintf(dispBuf, sizeof(dispBuf), "%d", value);
    }
    std::snprintf(rawBuf, sizeof(rawBuf), "%d", value);

    DrawClickableNumberBox(fieldId, numRect, dispBuf, rawBuf, false, (float)minAllowed, nullptr, &value, blockInput);
}

static void DrawSettingsCheckbox(Rectangle boxRect, const char* label, bool& flag, bool blockInput = false)
{
    Vector2 mouse = GetMousePosition();
    bool hover = !blockInput && CheckCollisionPointRec(mouse, boxRect);

    DrawRectangleRec(boxRect, flag ? Fade(GREEN, 0.35f) : Color{ 22, 26, 36, 255 });
    DrawRectangleLinesEx(boxRect, 1.5f, hover ? GOLD : (flag ? GREEN : SKYBLUE));

    if (flag)
    {
        DrawTextRu("V", (int)boxRect.x + 7, (int)boxRect.y + 3, 20, GREEN);
    }
    DrawTextRu(label, (int)(boxRect.x + boxRect.width + 12), (int)boxRect.y + 4, 18, WHITE);

    if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
    {
        flag = !flag;
    }
}

static void DrawSettingsRangeSlider(int minFieldId, int maxFieldId, Rectangle rowBarRect, const char* label,
                                    float& minValRef, float& maxValRef, float rangeMin, float rangeMax, float step, bool blockInput)
{
    static int draggingHandle = 0; // 0 = нет, 1 = левый (min), 2 = правый (max)
if (blockInput || !IsMouseButtonDown(MOUSE_BUTTON_LEFT))
{
draggingHandle = 0;
}
minValRef = std::max(rangeMin, minValRef);
if (maxValRef < minValRef) maxValRef = minValRef;
float boxW = 92.0f;
float gap = 8.0f;
float rightControlsW = boxW * 2.0f + gap + 18.0f;
Rectangle barRect = { rowBarRect.x, rowBarRect.y, rowBarRect.width - rightControlsW, rowBarRect.height };
Rectangle minBoxRect = { barRect.x + barRect.width + 12.0f, rowBarRect.y - 7.0f, boxW, 26.0f };
Rectangle maxBoxRect = { minBoxRect.x + boxW + gap, rowBarRect.y - 7.0f, boxW, 26.0f };
Vector2 mouse = GetMousePosition();
DrawTextRu(TextFormat("%s (сек):", label), (int)barRect.x, (int)barRect.y - 23, 18, WHITE);
DrawRectangleRec(barRect, Color{ 22, 26, 36, 255 });
DrawRectangleLinesEx(barRect, 1.5f, SKYBLUE);
float span = rangeMax - rangeMin;
float ratioMin = (span > 0.0f) ? std::clamp((minValRef - rangeMin) / span, 0.0f, 1.0f) : 0.0f;
float ratioMax = (span > 0.0f) ? std::clamp((maxValRef - rangeMin) / span, 0.0f, 1.0f) : 1.0f;
float knobMinX = barRect.x + barRect.width * ratioMin;
float knobMaxX = barRect.x + barRect.width * ratioMax;
int activeX = (int)knobMinX;
int activeW = std::max(2, (int)(knobMaxX - knobMinX));
DrawRectangle(activeX, (int)barRect.y, activeW, (int)barRect.height, Fade(SKYBLUE, 0.55f));
bool editingEither = (num_input_state.active_id == minFieldId || num_input_state.active_id == maxFieldId);
Rectangle hitArea = { barRect.x - 12, barRect.y - 10, barRect.width + 24, barRect.height + 20 };
if (!blockInput && !editingEither && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, hitArea))
{
float distToMin = std::fabs(mouse.x - knobMinX);
float distToMax = std::fabs(mouse.x - knobMaxX);
if (std::fabs(distToMin - distToMax) < 1.0f)
{
draggingHandle = (mouse.x <= knobMinX) ? 1 : 2;
}
else
{
draggingHandle = (distToMin < distToMax) ? 1 : 2;
}
}
if (!blockInput && !editingEither && draggingHandle != 0 && IsMouseButtonDown(MOUSE_BUTTON_LEFT))
{
float newRatio = std::clamp((mouse.x - barRect.x) / barRect.width, 0.0f, 1.0f);
float raw = rangeMin + newRatio * span;
float snapped = std::max(rangeMin, std::round(raw / step) * step);
if (draggingHandle == 1)
{
minValRef = std::min(snapped, maxValRef);
}
else if (draggingHandle == 2)
{
maxValRef = std::max(snapped, minValRef);
}
ratioMin = (span > 0.0f) ? std::clamp((minValRef - rangeMin) / span, 0.0f, 1.0f) : 0.0f;
ratioMax = (span > 0.0f) ? std::clamp((maxValRef - rangeMin) / span, 0.0f, 1.0f) : 1.0f;
knobMinX = barRect.x + barRect.width * ratioMin;
knobMaxX = barRect.x + barRect.width * ratioMax;
}
Color minCol = (draggingHandle == 1) ? WHITE : GOLD;
Color maxCol = (draggingHandle == 2) ? WHITE : ORANGE;
DrawRectangle((int)(knobMinX - 6), (int)(barRect.y - 5), 12, (int)(barRect.height + 10), minCol);
DrawRectangleLines((int)(knobMinX - 6), (int)(barRect.y - 5), 12, (int)(barRect.height + 10), BLACK);
    DrawRectangle((int)(knobMaxX - 6), (int)(barRect.y - 5), 12, (int)(barRect.height + 10), maxCol);
    DrawRectangleLines((int)(knobMaxX - 6), (int)(barRect.y - 5), 12, (int)(barRect.height + 10), BLACK);

    char minDisp[64], minRaw[64], maxDisp[64], maxRaw[64];
    std::snprintf(minDisp, sizeof(minDisp), "%.0f с", minValRef);

std::snprintf(minRaw, sizeof(minRaw), "%.0f", minValRef);
std::snprintf(maxDisp, sizeof(maxDisp), "%.0f с", maxValRef);
std::snprintf(maxRaw, sizeof(maxRaw), "%.0f", maxValRef);DrawClickableNumberBox(minFieldId, minBoxRect, minDisp, minRaw, true, rangeMin, &minValRef, nullptr, blockInput);
DrawClickableNumberBox(maxFieldId, maxBoxRect, maxDisp, maxRaw, true, minValRef, &maxValRef, nullptr, blockInput);
}
void DrawSettingsOverlay(bool& isOpen)
{
static bool was_open = false;
static GameSettings draft_settings;
if (!isOpen)
{
settings_wait_mouse_release = false;
was_open = false;
CancelNumericInput();
return;
}
if (!was_open)
{
draft_settings = game_settings;
CancelNumericInput();
was_open = true;
}
if (settings_wait_mouse_release)
{
if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT))
{
settings_wait_mouse_release = false;
}
}
bool blockMouseActions = settings_wait_mouse_release;
static int activeTab = 0; // 0 = Графика, 1 = Управление, 2 = Игра
static int bindAct = -1;
static int bindSlot = -1;
static bool justStartedBind = false;
static int controlsScroll = 0;
int screenW = GetScreenWidth();
int screenH = GetScreenHeight();
Vector2 mouse = GetMousePosition();
DrawRectangle(0, 0, screenW, screenH, Fade(BLACK, 0.82f));
float pw = 780.0f;
float ph = 640.0f;
float px = (screenW - pw) * 0.5f;
float py = (screenH - ph) * 0.5f;
DrawRectangleRec({ px, py, pw, ph }, Color{ 14, 18, 28, 250 });
DrawRectangleLinesEx({ px, py, pw, ph }, 2.0f, SKYBLUE);
// Обработка ввода с клавиатуры, если активно числовое поле
if (num_input_state.active_id != -1)
{
if (IsKeyPressed(KEY_ESCAPE))
{
CancelNumericInput();
return;
}
ProcessActiveNumericInputKeyboard();
}
// 1. Ожидание нажатия клавиши / кнопки мыши / скролла при переназначении (даже ESC!)
if (bindAct != -1 && bindSlot != -1)
{
if (justStartedBind)
{
justStartedBind = false;
}
else
{
bool captured = false;
int key = GetKeyPressed();
if (key != 0)
{
draft_settings.binds[bindAct][bindSlot] = { key, false };
captured = true;
}
if (!captured)
{
for (int mb = 0; mb <= 6; mb++)
{
if (IsMouseButtonPressed(mb))
{
draft_settings.binds[bindAct][bindSlot] = { mb, true };
captured = true;
break;
}
}
}
if (!captured)
{
float wh = GetMouseWheelMove();
if (wh > 0.0f)
{
draft_settings.binds[bindAct][bindSlot] = { MOUSE_WHEEL_UP_CODE, true };
captured = true;
}
else if (wh < 0.0f)
{
draft_settings.binds[bindAct][bindSlot] = { MOUSE_WHEEL_DOWN_CODE, true };
captured = true;
}
}
if (captured)
{
bindAct = -1;
bindSlot = -1;
}
}
}
else if (IsKeyPressed(KEY_ESCAPE))
{
// Выход по ESC сбрасывает несохранённый черновик без применения
was_open = false;
CancelNumericInput();
isOpen = false;
return;
}
// 2. Верхняя полоса вкладок: Графика | Управление | Игра
static const char* tabNames[3] = { "Графика", "Управление", "Игра" };
float tabW = (pw - 40.0f) / 3.0f;
for (int t = 0; t < 3; t++)
{
Rectangle tRect = { px + 20.0f + t * tabW, py + 16.0f, tabW - 6.0f, 42.0f };
bool isCur = (activeTab == t);
bool hover = !blockMouseActions && (bindAct == -1) && CheckCollisionPointRec(mouse, tRect);
DrawRectangleRec(tRect, isCur ? Color{ 32, 52, 82, 255 } : (hover ? Color{ 18, 22, 32, 255 } : Color{ 22, 28, 40, 255 }));
DrawRectangleLinesEx(tRect, isCur ? 2.5f : 1.5f, isCur ? GOLD : (hover ? SKYBLUE : DARKGRAY));
DrawTextRu(tabNames[t], (int)(tRect.x + 24), (int)(tRect.y + 10), 20, isCur ? GOLD : WHITE);
if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
{
CommitNumericInput();
activeTab = t;
}
}
float contentY = py + 76.0f;
bool uiBlocked = blockMouseActions || (bindAct != -1);
// 3. Содержимое вкладок (всё меняет только draft_settings!)
if (activeTab == 0)
{
// ВКЛАДКА "ГРАФИКА"
bool lockLod3d = IsSettingLockedByRules("lod_3d_dist");
if (lockLod3d) draft_settings.lod_3d_dist = gamerules.lock_lod_3d_dist;
DrawSettingsSliderWithInput(1, { px + 35, contentY + 20, pw - 70, 12 },
lockLod3d ? "Дальность 3D-моделей [LOCKED]" : "Дальность 3D-моделей", " м",
draft_settings.lod_3d_dist, 100.0f, 10000.0f, 100.0f, 10.0f, false, uiBlocked || lockLod3d);

bool lockLod2d = IsSettingLockedByRules("lod_2d_dist");
if (lockLod2d) draft_settings.lod_2d_dist = std::max(draft_settings.lod_3d_dist, gamerules.lock_lod_2d_dist);
if (num_input_state.active_id != 2 && draft_settings.lod_2d_dist < draft_settings.lod_3d_dist)
{
draft_settings.lod_2d_dist = draft_settings.lod_3d_dist;
}
DrawSettingsSliderWithInput(2, { px + 35, contentY + 70, pw - 70, 12 },
lockLod2d ? "Порог 2D-моделей [LOCKED]" : "Порог 2D-моделей", " м",
draft_settings.lod_2d_dist, 100.0f, 10000.0f, 100.0f, 10.0f, false, uiBlocked || lockLod2d);

bool lockChunk = IsSettingLockedByRules("chunk_render_radius");
if (lockChunk) draft_settings.chunk_render_radius = std::max(1, gamerules.lock_chunk_render_radius);
int crVal = std::max(1, draft_settings.chunk_render_radius);
int gridSide = (crVal == 1) ? 1 : ((crVal - 1) * 2 + 1);
const char* chExtra = (crVal == 1)
? "(текущий + соседний)"
: TextFormat("(куб %dx%dx%d)", gridSide, gridSide, gridSide);
DrawSettingsIntSliderWithInput(3, { px + 35, contentY + 120, pw - 70, 12 },
lockChunk ? "Дальность прорисовки (чанков) [LOCKED]:" : "Дальность прорисовки (чанков):", chExtra, nullptr,
draft_settings.chunk_render_radius, 1, 15, 1, 1, uiBlocked || lockChunk);
draft_settings.chunk_render_radius = std::max(1, draft_settings.chunk_render_radius);
draft_settings.max_render_dist = (float)draft_settings.chunk_render_radius * CHUNK_SIZE_METERS;

bool lockMapRad = IsSettingLockedByRules("map_render_radius");
if (lockMapRad) draft_settings.map_render_radius = std::max(1, gamerules.lock_map_render_radius);
int mrVal = std::max(1, draft_settings.map_render_radius);
int mapGridSide = (mrVal - 1) * 2 + 1;
const char* mapExtra = TextFormat("(куб %dx%dx%d)", mapGridSide, mapGridSide, mapGridSide);
DrawSettingsIntSliderWithInput(4, { px + 35, contentY + 170, pw - 70, 12 },
lockMapRad ? "Дальность карты (чанков) [LOCKED]:" : "Дальность карты (чанков):", mapExtra, nullptr,
draft_settings.map_render_radius, 1, 25, 1, 1, uiBlocked || lockMapRad);
draft_settings.map_render_radius = std::max(1, draft_settings.map_render_radius);

bool lockMobSim = IsSettingLockedByRules("mob_simulation_dist");
if (lockMobSim) draft_settings.mob_simulation_dist = gamerules.lock_mob_sim_dist;
DrawSettingsSliderWithInput(5, { px + 35, contentY + 220, pw - 70, 12 },
lockMobSim ? "Дистанция симуляции мобов [LOCKED]" : "Дистанция симуляции мобов", " м",
draft_settings.mob_simulation_dist, 200.0f, 4000.0f, 50.0f, 50.0f, false, uiBlocked || lockMobSim);
bool lockEnemyRend = IsSettingLockedByRules("enemy_render_dist");
if (lockEnemyRend) draft_settings.enemy_render_dist = gamerules.lock_enemy_render_dist;
DrawSettingsSliderWithInput(6, { px + 35, contentY + 270, pw - 70, 12 },
lockEnemyRend ? "Дистанция отрисовки мобов [LOCKED]" : "Дистанция отрисовки мобов", " м",
draft_settings.enemy_render_dist, 150.0f, 4000.0f, 50.0f, 50.0f, false, uiBlocked || lockEnemyRend);
bool lockLogDist = IsSettingLockedByRules("logistics_detail_dist");
if (lockLogDist) draft_settings.logistics_detail_dist = gamerules.lock_logistics_dist;
DrawSettingsSliderWithInput(7, { px + 35, contentY + 320, pw - 70, 12 },
lockLogDist ? "Детализация конвейеров и манипуляторов [LOCKED]" : "Детализация конвейеров и манипуляторов", " м",
draft_settings.logistics_detail_dist, 10.0f, 200.0f, 5.0f, 0.0f, false, uiBlocked || lockLogDist);
bool lockFps = IsSettingLockedByRules("target_fps");
if (lockFps) draft_settings.target_fps = gamerules.lock_target_fps;
DrawSettingsIntSliderWithInput(8, { px + 35, contentY + 370, pw - 70, 12 },
lockFps ? "Лимит FPS (0 = без лимита) [LOCKED]:" : "Лимит FPS (0 = без лимита):", nullptr, "Без лимита",
draft_settings.target_fps, 0, 500, 10, 0, uiBlocked || lockFps);
draft_settings.target_fps = std::max(0, draft_settings.target_fps);
bool lockFs = IsSettingLockedByRules("fullscreen");
if (lockFs) draft_settings.fullscreen = (gamerules.lock_fullscreen == 1);
DrawSettingsCheckbox({ px + 35, contentY + 408, 26, 26 },
lockFs ? "Полноэкранный режим [LOCKED]" : "Полноэкранный режим", draft_settings.fullscreen, uiBlocked || lockFs);
}
else if (activeTab == 1)
{
// ВКЛАДКА "УПРАВЛЕНИЕ"
DrawSettingsCheckbox({ px + 30, contentY, 28, 28 }, "Инверсия мыши по X", draft_settings.invert_x, uiBlocked);
DrawSettingsCheckbox({ px + 360, contentY, 28, 28 }, "Инверсия мыши по Y", draft_settings.invert_y, uiBlocked);
DrawTextRu("ЛКМ по слоту — назначить (клавиша/мышь/скролл) | ПКМ — очистить", (int)px + 30, (int)contentY + 38, 15, LIGHTGRAY);
static const char* actionNames[ACT_COUNT] = {
"Полёт вперёд", "Полёт назад", "Полёт влево", "Полёт вправо", "Ускорение (Спринт)",
"Добыча лазером", "Стрельба", "Сканирование", "Строительство",
"Взаимодействие / Взять лут", "Положить / Выбросить предмет", "Снос постройки",
"Поворот направления", "Крен постройки", "Инвентарь", "Древо технологий",
"3D-карта космоса", "Хотбар: предыдущий", "Хотбар: следующий", "Горизонт планеты",
"Карта: вверх", "Карта: вниз", "Полноэкранный режим", "Смена режима камеры",
"Свободный обзор 3-го лица"
};
int visibleRows = 9;
int maxScroll = ACT_COUNT - visibleRows;
if (bindAct == -1 && mouse.y > contentY + 60 && mouse.y < py + ph - 110)
{
float wh = GetMouseWheelMove();
if (wh != 0.0f)
{
controlsScroll -= (int)wh;
controlsScroll = (int)Clamp((float)controlsScroll, 0.0f, (float)maxScroll);
}
}
for (int r = 0; r < visibleRows; r++)
{
int actIdx = controlsScroll + r;
if (actIdx >= ACT_COUNT) break;
float ry = contentY + 66.0f + r * 42.0f;
DrawRectangle((int)px + 25, (int)ry, (int)pw - 50, 36, Fade(DARKGRAY, 0.25f));
DrawTextRu(actionNames[actIdx], (int)px + 35, (int)ry + 8, 17, WHITE);
for (int s = 0; s < 2; s++)
{
Rectangle slotRect = { px + pw - 360.0f + s * 165.0f, ry + 2.0f, 155.0f, 32.0f };
bool isWaiting = (bindAct == actIdx && bindSlot == s);
bool hover = (bindAct == -1) && CheckCollisionPointRec(mouse, slotRect);
Color bg = isWaiting ? Fade(GOLD, 0.35f) : (hover ? Color{ 16, 20, 30, 255 } : Color{ 28, 36, 52, 240 });
Color brd = isWaiting ? GOLD : (hover ? SKYBLUE : GRAY);
DrawRectangleRec(slotRect, bg);
DrawRectangleLinesEx(slotRect, 1.5f, brd);
const char* txt = isWaiting ? "Нажмите..." : GetBindLabel(draft_settings.binds[actIdx][s]);
DrawTextRu(txt, (int)slotRect.x + 10, (int)slotRect.y + 7, 15, isWaiting ? GOLD : WHITE);
if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
{
bindAct = actIdx;
bindSlot = s;
justStartedBind = true;
}
else if (hover && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))
{
draft_settings.binds[actIdx][s] = { -1, false };
}
}
}
}
else
{
// ВКЛАДКА "ИГРА" (Звук и игровой процесс)
DrawTextRu("АУДИО И АТМОСФЕРА", (int)px + 35, (int)contentY + 10, 20, GOLD);
bool lockMaster = IsSettingLockedByRules("master_volume");
if (lockMaster) draft_settings.master_volume = std::clamp(gamerules.lock_master_volume, 0.0f, 1.0f);
float masterPct = std::round(draft_settings.master_volume * 100.0f);
DrawSettingsSliderWithInput(10, { px + 35, contentY + 68, pw - 70, 16 },
lockMaster ? "Общая громкость [LOCKED]" : "Общая громкость", "%",
masterPct, 0.0f, 100.0f, 5.0f, 0.0f, false, uiBlocked || lockMaster);
draft_settings.master_volume = std::max(0.0f, masterPct / 100.0f);

bool lockMusic = IsSettingLockedByRules("music_volume");
if (lockMusic) draft_settings.music_volume = std::clamp(gamerules.lock_music_volume, 0.0f, 1.0f);
float musicPct = std::round(draft_settings.music_volume * 100.0f);
DrawSettingsSliderWithInput(11, { px + 35, contentY + 132, pw - 70, 16 },
lockMusic ? "Громкость музыки [LOCKED]" : "Громкость музыки", "%",
musicPct, 0.0f, 100.0f, 5.0f, 0.0f, false, uiBlocked || lockMusic);
draft_settings.music_volume = std::max(0.0f, musicPct / 100.0f);
DrawSettingsRangeSlider(
12,
13,
{ px + 35, contentY + 198, pw - 70, 18 },
"Пауза между музыкой",
draft_settings.music_delay_min,
draft_settings.music_delay_max,
0.0f,
300.0f,
5.0f,
uiBlocked
);
}
// 4. Предупреждение об экстремально высоких значениях в черновике
bool hasExtremeValues = (draft_settings.chunk_render_radius > 10) ||
(draft_settings.map_render_radius > 15) ||
(draft_settings.lod_3d_dist > 8000.0f) ||
(draft_settings.lod_2d_dist > 15000.0f) ||
(draft_settings.mob_simulation_dist > 3000.0f) ||
(draft_settings.enemy_render_dist > 3000.0f);
if (hasExtremeValues)
{
Rectangle warnRect = { px + 25, py + ph - 104, pw - 50, 36 };
DrawRectangleRec(warnRect, Color{ 95, 22, 24, 235 });
DrawRectangleLinesEx(warnRect, 1.5f, GOLD);
DrawTextRu("ВНИМАНИЕ: Слишком высокие значения могут привести к нехватке памяти, 1 FPS или вылету игры!",
(int)warnRect.x + 12, (int)warnRect.y + 9, 15, YELLOW);
}
// 5. Нижние кнопки: По умолчанию | Отмена | Применить
if (DrawMenuButton({ px + 25, py + ph - 56, 210, 40 }, "По умолчанию", !uiBlocked))
{
CancelNumericInput();
GameSettings prevSaved = game_settings;
ResetDefaultSettings();
draft_settings = game_settings;
game_settings = prevSaved;
}
if (DrawMenuButton({ px + pw - 395, py + ph - 56, 175, 40 }, "Отмена", !uiBlocked))
{
CancelNumericInput();
was_open = false;
isOpen = false;
return;
}
if (DrawMenuButton({ px + pw - 205, py + ph - 56, 180, 40 }, "Применить", !uiBlocked))
{
CommitNumericInput();
if (draft_settings.lod_2d_dist < draft_settings.lod_3d_dist)
{
draft_settings.lod_2d_dist = draft_settings.lod_3d_dist;
}
if (draft_settings.music_delay_max < draft_settings.music_delay_min)
{
draft_settings.music_delay_max = draft_settings.music_delay_min;
}
draft_settings.max_render_dist = (float)std::max(1, draft_settings.chunk_render_radius) * CHUNK_SIZE_METERS;
bool prevFullscreen = game_settings.fullscreen;
game_settings = draft_settings;
ApplyGameRulesLocksToSettings();
if (IsAudioDeviceReady())
{
SetMasterVolume(std::clamp(game_settings.master_volume, 0.0f, 1.0f));
}
SetTargetFPS(std::max(0, game_settings.target_fps));
if (prevFullscreen != game_settings.fullscreen)
{
ApplyWindowModeSettings();
}
SaveSettings();
was_open = false;
isOpen = false;
return;
}
}