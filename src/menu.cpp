#include "structurs.hpp"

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
    Color textCol = enabled ? WHITE : GRAY;

    if (hovered)
    {
        fillCol = Color{ 16, 20, 30, 250 };
        borderCol = GOLD;
        textCol = GOLD;
    }

    DrawRectangleRec(rect, fillCol);
    DrawRectangleLinesEx(rect, hovered ? 2.5f : 1.5f, borderCol);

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

    while (!WindowShouldClose())
    {
        int screenW = GetScreenWidth();
        int screenH = GetScreenHeight();

        if (!settingsOpen && IsKeyPressed(KEY_ESCAPE) && subScreen != 0)
        {
            if (mismatchConfirmIdx != -1) mismatchConfirmIdx = -1;
            else subScreen = 0;
        }


        BeginDrawing();
            ClearBackground(Color{ 8, 10, 16, 255 });

            // Индикатор текущей активной сборки в углу
            DrawTextRu(TextFormat("Активная сборка: %s", active_mod_name.c_str()), 20, 18, 18, SKYBLUE);

            if (subScreen == 0)
            {
                float btnW = 320.0f;
                float btnH = 52.0f;
                float gap = 16.0f;
                float startX = (screenW - btnW) * 0.5f;
                float startY = screenH * 0.36f;

                const char* title = "TEST SPACE";
                int titleSize = 44;
                Vector2 tSz = (gameFont.texture.id != 0)
                    ? MeasureTextEx(gameFont, title, (float)titleSize, 1.0f)
                    : Vector2{ (float)MeasureText(title, titleSize), (float)titleSize };
                DrawTextRu(title, (int)((screenW - tSz.x) * 0.5f), (int)(startY - 110.0f), titleSize, GOLD);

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
                float panelW = 540.0f;
                float panelH = 480.0f;
                float px = (screenW - panelW) * 0.5f;
                float py = (screenH - panelH) * 0.5f;

                DrawRectangleRec({ px, py, panelW, panelH }, Color{ 16, 20, 30, 245 });
                DrawRectangleLinesEx({ px, py, panelW, panelH }, 2.0f, SKYBLUE);
                DrawTextRu("ВЫБОР СБОРКИ (папка mods)", (int)px + 20, (int)py + 18, 22, GOLD);

                for (int i = 0; i < (int)modsList.size() && i < 6; i++)
                {
                    bool isCur = (modsList[i] == active_mod_name);
                    std::string label = isCur ? TextFormat("[АКТИВНА] %s", modsList[i].c_str()) : modsList[i];
                    Rectangle r = { px + 20, py + 64 + i * 54.0f, panelW - 40, 46.0f };

                    if (DrawMenuButton(r, label.c_str(), true))
                    {
                        SelectMod(modsList[i]);
                        ReloadAllModConfigs();
                        subScreen = 0;
                    }
                }

                if (DrawMenuButton({ px + 20, py + panelH - 58, 180, 42 }, "Назад", true))
                {
                    subScreen = 0;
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
    game_settings.binds[ACT_ALIGN_HORIZON][0]  = { KEY_C, false };
    game_settings.binds[ACT_MAP_UP][0]         = { KEY_SPACE, false };
    game_settings.binds[ACT_MAP_DOWN][0]       = { KEY_LEFT_CONTROL, false };
}

void SaveSettings()
{
    std::ofstream out("settings.txt");
    if (!out.is_open()) return;

    float mMin = std::clamp(game_settings.music_delay_min, 0.0f, 300.0f);
    float mMax = std::clamp(game_settings.music_delay_max, mMin, 300.0f);
    game_settings.music_delay_min = mMin;
    game_settings.music_delay_max = mMax;

    game_settings.master_volume = std::clamp(game_settings.master_volume, 0.0f, 1.0f);
    game_settings.music_volume = std::clamp(game_settings.music_volume, 0.0f, 1.0f);
    game_settings.logistics_detail_dist = std::clamp(game_settings.logistics_detail_dist, 10.0f, 200.0f);

    out << game_settings.lod_3d_dist << " " << game_settings.lod_2d_dist << " "
        << game_settings.max_render_dist << " " << game_settings.chunk_render_radius << "\n";
    out << (game_settings.invert_x ? 1 : 0) << " " << (game_settings.invert_y ? 1 : 0) << " "
        << (game_settings.fullscreen ? 1 : 0) << " " << game_settings.map_render_radius << " "
        << game_settings.mob_simulation_dist << " " << game_settings.enemy_render_dist << " "
        << mMin << " " << mMax << " "
        << game_settings.master_volume << " " << game_settings.music_volume << " "
        << game_settings.logistics_detail_dist << "\n";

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
        ApplyWindowModeSettings();
        return;
    }

    int invX = 0, invY = 0;
    if (!(in >> game_settings.lod_3d_dist >> game_settings.lod_2d_dist >> game_settings.max_render_dist >> game_settings.chunk_render_radius >> invX >> invY))
    {
        ApplyWindowModeSettings();
        return;
    }

    game_settings.lod_3d_dist = std::clamp(game_settings.lod_3d_dist, 100.0f, 10000.0f);
    game_settings.lod_2d_dist = std::clamp(game_settings.lod_2d_dist, 100.0f, 10000.0f);
    game_settings.max_render_dist = std::clamp(game_settings.max_render_dist, 100.0f, 10000.0f);
    game_settings.chunk_render_radius = std::clamp(game_settings.chunk_render_radius, 1, 15);
    game_settings.invert_x = (invX != 0);
    game_settings.invert_y = (invY != 0);

    // Обратная совместимость со старыми версиями settings.txt (где в этой строке было от 2 до 10 чисел)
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
    if (lineIss >> fsFlag)
    {
        game_settings.fullscreen = (fsFlag != 0);
        if (lineIss >> mapRad)
        {
            game_settings.map_render_radius = std::clamp(mapRad, 1, 25);
            if (lineIss >> mobSimDist)
            {
                game_settings.mob_simulation_dist = std::clamp(mobSimDist, 200.0f, 4000.0f);
                if (lineIss >> enemyRendDist)
                {
                    game_settings.enemy_render_dist = std::clamp(enemyRendDist, 150.0f, 4000.0f);
                    if (lineIss >> musMin)
                    {
                        musMin = std::clamp(musMin, 0.0f, 300.0f);
                        game_settings.music_delay_min = musMin;
                        if (lineIss >> musMax)
                        {
                            game_settings.music_delay_max = std::clamp(musMax, musMin, 300.0f);
                            if (lineIss >> mastVol)
                            {
                                game_settings.master_volume = std::clamp(mastVol, 0.0f, 1.0f);
                                if (lineIss >> musVol)
                                {
                                    game_settings.music_volume = std::clamp(musVol, 0.0f, 1.0f);
                                    if (lineIss >> logDist)
                                    {
                                        game_settings.logistics_detail_dist = std::clamp(logDist, 10.0f, 200.0f);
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
    if (IsAudioDeviceReady())
    {
        SetMasterVolume(game_settings.master_volume);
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


static void DrawSettingsCheckbox(Rectangle boxRect, const char* label, bool& flag)
{
    Vector2 mouse = GetMousePosition();
    bool hover = CheckCollisionPointRec(mouse, boxRect);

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

static void DrawSettingsRangeSlider(Rectangle barRect, const char* label, float& minValRef, float& maxValRef, float rangeMin, float rangeMax, float step, bool blockInput)
{
    static int draggingHandle = 0; // 0 = нет, 1 = левый (min), 2 = правый (max)

    if (blockInput || !IsMouseButtonDown(MOUSE_BUTTON_LEFT))
    {
        draggingHandle = 0;
    }

    minValRef = std::clamp(minValRef, rangeMin, rangeMax);
    maxValRef = std::clamp(maxValRef, minValRef, rangeMax);

    Vector2 mouse = GetMousePosition();
    DrawTextRu(TextFormat("%s: %.0f - %.0f сек", label, minValRef, maxValRef), (int)barRect.x, (int)barRect.y - 24, 18, WHITE);

    DrawRectangleRec(barRect, Color{ 22, 26, 36, 255 });
    DrawRectangleLinesEx(barRect, 1.5f, SKYBLUE);

    float span = rangeMax - rangeMin;
    float ratioMin = (span > 0.0f) ? std::clamp((minValRef - rangeMin) / span, 0.0f, 1.0f) : 0.0f;
    float ratioMax = (span > 0.0f) ? std::clamp((maxValRef - rangeMin) / span, 0.0f, 1.0f) : 1.0f;

    float knobMinX = barRect.x + barRect.width * ratioMin;
    float knobMaxX = barRect.x + barRect.width * ratioMax;

    // Подсветка активного отрезка между левым и правым ползунками
    int activeX = (int)knobMinX;
    int activeW = std::max(2, (int)(knobMaxX - knobMinX));
    DrawRectangle(activeX, (int)barRect.y, activeW, (int)barRect.height, Fade(SKYBLUE, 0.55f));

    Rectangle hitArea = { barRect.x - 12, barRect.y - 10, barRect.width + 24, barRect.height + 20 };
    if (!blockInput && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, hitArea))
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

    if (!blockInput && draggingHandle != 0 && IsMouseButtonDown(MOUSE_BUTTON_LEFT))
    {
        float newRatio = std::clamp((mouse.x - barRect.x) / barRect.width, 0.0f, 1.0f);
        float raw = rangeMin + newRatio * span;
        float snapped = std::clamp(std::round(raw / step) * step, rangeMin, rangeMax);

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

    // Левый (min) и правый (max) бегунки
    Color minCol = (draggingHandle == 1) ? WHITE : GOLD;
    Color maxCol = (draggingHandle == 2) ? WHITE : ORANGE;

    DrawRectangle((int)(knobMinX - 6), (int)(barRect.y - 5), 12, (int)(barRect.height + 10), minCol);
    DrawRectangleLines((int)(knobMinX - 6), (int)(barRect.y - 5), 12, (int)(barRect.height + 10), BLACK);

    DrawRectangle((int)(knobMaxX - 6), (int)(barRect.y - 5), 12, (int)(barRect.height + 10), maxCol);
    DrawRectangleLines((int)(knobMaxX - 6), (int)(barRect.y - 5), 12, (int)(barRect.height + 10), BLACK);
}

void DrawSettingsOverlay(bool& isOpen)

{
    if (!isOpen)
    {
        settings_wait_mouse_release = false;
        return;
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


    float pw = 760.0f;
    float ph = 580.0f;
    float px = (screenW - pw) * 0.5f;
    float py = (screenH - ph) * 0.5f;

    DrawRectangleRec({ px, py, pw, ph }, Color{ 14, 18, 28, 250 });
    DrawRectangleLinesEx({ px, py, pw, ph }, 2.0f, SKYBLUE);

    // 1. Ожидание нажатия клавиши / кнопки мыши / скролла при переназначении (даже ESC!)
        // 1. Ожидание нажатия клавиши / кнопки мыши / скролла при переназначении (даже ESC!)
    if (bindAct != -1 && bindSlot != -1)
    {
        if (justStartedBind)
        {
            // Пропускаем тот самый кадр, в котором кликнули ЛКМ по слоту
            justStartedBind = false;
        }
        else
        {
            bool captured = false;

            int key = GetKeyPressed();
            if (key != 0)
            {
                game_settings.binds[bindAct][bindSlot] = { key, false };
                captured = true;
            }

            if (!captured)
            {
                for (int mb = 0; mb <= 6; mb++)
                {
                    if (IsMouseButtonPressed(mb))
                    {
                        game_settings.binds[bindAct][bindSlot] = { mb, true };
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
                    game_settings.binds[bindAct][bindSlot] = { MOUSE_WHEEL_UP_CODE, true };
                    captured = true;
                }
                else if (wh < 0.0f)
                {
                    game_settings.binds[bindAct][bindSlot] = { MOUSE_WHEEL_DOWN_CODE, true };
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
        SaveSettings();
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
            activeTab = t;
        }
    }

    float contentY = py + 78.0f;

    // 3. Содержимое вкладок
    if (activeTab == 0)
    {
        // ВКЛАДКА "ГРАФИКА"
        float prevLod3d = game_settings.lod_3d_dist;
        DrawSettingsSlider({ px + 35, contentY + 20, pw - 70, 12 }, "Дальность 3D-моделей", game_settings.lod_3d_dist, 100.0f, 10000.0f, 100.0f);
        if (blockMouseActions) game_settings.lod_3d_dist = prevLod3d;
        if (game_settings.lod_2d_dist < game_settings.lod_3d_dist) game_settings.lod_2d_dist = game_settings.lod_3d_dist;

        float prevLod2d = game_settings.lod_2d_dist;
        DrawSettingsSlider({ px + 35, contentY + 72, pw - 70, 12 }, "Порог 2D-моделей", game_settings.lod_2d_dist, 100.0f, 10000.0f, 100.0f);
        if (blockMouseActions) game_settings.lod_2d_dist = prevLod2d;

        // Ползунок дальности прорисовки в чанках (1 .. 15)
        Rectangle chBar = { px + 35, contentY + 124, pw - 70, 12 };
        int crVal = game_settings.chunk_render_radius;
        int gridSide = (crVal == 1) ? 1 : ((crVal - 1) * 2 + 1);
        const char* chDesc = (crVal == 1)
            ? "Дальность прорисовки (чанков): 1 (только текущий + соседний вблизи)"
            : TextFormat("Дальность прорисовки (чанков): %d (куб %dx%dx%d)", crVal, gridSide, gridSide, gridSide);

        DrawTextRu(chDesc, (int)chBar.x, (int)chBar.y - 21, 17, WHITE);
        DrawRectangleRec(chBar, Color{ 22, 26, 36, 255 });
        DrawRectangleLinesEx(chBar, 1.5f, SKYBLUE);

        float chRatio = std::clamp((float)(crVal - 1) / 14.0f, 0.0f, 1.0f);
        DrawRectangle((int)chBar.x, (int)chBar.y, (int)(chBar.width * chRatio), (int)chBar.height, Fade(SKYBLUE, 0.45f));
        float chKnobX = chBar.x + chBar.width * chRatio;
        DrawRectangle((int)(chKnobX - 6), (int)(chBar.y - 4), 12, (int)(chBar.height + 8), GOLD);

        Rectangle chHit = { chBar.x - 8, chBar.y - 8, chBar.width + 16, chBar.height + 16 };
        if (!blockMouseActions && CheckCollisionPointRec(mouse, chHit) && IsMouseButtonDown(MOUSE_BUTTON_LEFT))
        {
            float nr = std::clamp((mouse.x - chBar.x) / chBar.width, 0.0f, 1.0f);
            game_settings.chunk_render_radius = 1 + (int)std::round(nr * 14.0f);
            game_settings.max_render_dist = (float)game_settings.chunk_render_radius * CHUNK_SIZE_METERS;
        }

        // Ползунок радиуса прорисовки чанков 3D-карты (1 .. 25)
        Rectangle mapBar = { px + 35, contentY + 176, pw - 70, 12 };
        int mrVal = std::clamp(game_settings.map_render_radius, 1, 25);
        game_settings.map_render_radius = mrVal;
        int mapGridSide = (mrVal - 1) * 2 + 1;
        const char* mapDesc = TextFormat("Дальность прорисовки карты (чанков): %d (куб %dx%dx%d)", mrVal, mapGridSide, mapGridSide, mapGridSide);

        DrawTextRu(mapDesc, (int)mapBar.x, (int)mapBar.y - 21, 17, WHITE);
        DrawRectangleRec(mapBar, Color{ 22, 26, 36, 255 });
        DrawRectangleLinesEx(mapBar, 1.5f, SKYBLUE);

        float mapRatio = std::clamp((float)(mrVal - 1) / 24.0f, 0.0f, 1.0f);
        DrawRectangle((int)mapBar.x, (int)mapBar.y, (int)(mapBar.width * mapRatio), (int)mapBar.height, Fade(SKYBLUE, 0.45f));
        float mapKnobX = mapBar.x + mapBar.width * mapRatio;
        DrawRectangle((int)(mapKnobX - 6), (int)(mapBar.y - 4), 12, (int)(mapBar.height + 8), GOLD);

        Rectangle mapHit = { mapBar.x - 8, mapBar.y - 8, mapBar.width + 16, mapBar.height + 16 };
        if (!blockMouseActions && CheckCollisionPointRec(mouse, mapHit) && IsMouseButtonDown(MOUSE_BUTTON_LEFT))
        {
            float nr = std::clamp((mouse.x - mapBar.x) / mapBar.width, 0.0f, 1.0f);
            game_settings.map_render_radius = 1 + (int)std::round(nr * 24.0f);
        }

        // Ползунок дистанции симуляции мобов (200 .. 4000 м)
        float prevMobSim = game_settings.mob_simulation_dist;
        DrawSettingsSlider({ px + 35, contentY + 228, pw - 70, 12 }, "Дистанция симуляции мобов", game_settings.mob_simulation_dist, 200.0f, 4000.0f, 50.0f);
        if (blockMouseActions) game_settings.mob_simulation_dist = prevMobSim;

        // Ползунок дистанции отрисовки мобов (150 .. 4000 м)
        float prevEnemyRend = game_settings.enemy_render_dist;
        DrawSettingsSlider({ px + 35, contentY + 280, pw - 70, 12 }, "Дистанция отрисовки мобов", game_settings.enemy_render_dist, 150.0f, 4000.0f, 50.0f);
        if (blockMouseActions) game_settings.enemy_render_dist = prevEnemyRend;

        // Ползунок детализации конвейеров и манипуляторов (10 .. 200 м)
        float prevLogDist = game_settings.logistics_detail_dist;
        DrawSettingsSlider({ px + 35, contentY + 332, pw - 70, 12 }, "Детализация конвейеров и манипуляторов", game_settings.logistics_detail_dist, 10.0f, 200.0f, 5.0f);
        if (blockMouseActions) game_settings.logistics_detail_dist = prevLogDist;

        bool prevFullscreen = game_settings.fullscreen;
        DrawSettingsCheckbox({ px + 35, contentY + 372, 26, 26 }, "Полноэкранный режим", game_settings.fullscreen);
        if (blockMouseActions)
        {
            game_settings.fullscreen = prevFullscreen;
        }
        else if (prevFullscreen != game_settings.fullscreen)
        {
            ApplyWindowModeSettings();
            SaveSettings();
        }
    }

    else if (activeTab == 1)

    {
        // ВКЛАДКА "УПРАВЛЕНИЕ"
        DrawSettingsCheckbox({ px + 30, contentY, 28, 28 }, "Инверсия мыши по X", game_settings.invert_x);
        DrawSettingsCheckbox({ px + 360, contentY, 28, 28 }, "Инверсия мыши по Y", game_settings.invert_y);

        DrawTextRu("ЛКМ по слоту — назначить (клавиша/мышь/скролл) | ПКМ — очистить", (int)px + 30, (int)contentY + 38, 15, LIGHTGRAY);

        static const char* actionNames[ACT_COUNT] = {
            "Полёт вперёд", "Полёт назад", "Полёт влево", "Полёт вправо", "Ускорение (Спринт)",
            "Добыча лазером", "Стрельба", "Сканирование", "Строительство",
            "Взаимодействие / Взять лут", "Положить / Выбросить предмет", "Снос постройки",
            "Поворот направления", "Крен постройки", "Инвентарь", "Древо технологий",
            "3D-карта космоса", "Хотбар: предыдущий", "Хотбар: следующий", "Горизонт планеты",
            "Карта: вверх", "Карта: вниз"
        };


        int visibleRows = 9;
        int maxScroll = ACT_COUNT - visibleRows;
        if (bindAct == -1 && mouse.y > contentY + 60 && mouse.y < py + ph - 70)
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

                const char* txt = isWaiting ? "Нажмите..." : GetBindLabel(game_settings.binds[actIdx][s]);
                DrawTextRu(txt, (int)slotRect.x + 10, (int)slotRect.y + 7, 15, isWaiting ? GOLD : WHITE);

                if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
                {
                    bindAct = actIdx;
                    bindSlot = s;
                    justStartedBind = true;
                }
                else if (hover && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))
                {
                    game_settings.binds[actIdx][s] = { -1, false };
                }
            }
        }
    }
    else
    {
        // ВКЛАДКА "ИГРА" (Звук и игровой процесс)
        DrawTextRu("АУДИО И АТМОСФЕРА", (int)px + 35, (int)contentY + 10, 20, GOLD);

        // Общая громкость (0% .. 100%)
        float masterPct = std::round(game_settings.master_volume * 100.0f);
        float prevMasterPct = masterPct;
        DrawSettingsSlider({ px + 35, contentY + 68, pw - 70, 16 }, "Общая громкость (%)", masterPct, 0.0f, 100.0f, 5.0f);
        if (blockMouseActions) masterPct = prevMasterPct;
        game_settings.master_volume = std::clamp(masterPct / 100.0f, 0.0f, 1.0f);
        if (IsAudioDeviceReady())
        {
            SetMasterVolume(game_settings.master_volume);
        }

        // Громкость фоновой музыки (0% .. 100%)
        float musicPct = std::round(game_settings.music_volume * 100.0f);
        float prevMusicPct = musicPct;
        DrawSettingsSlider({ px + 35, contentY + 132, pw - 70, 16 }, "Громкость музыки (%)", musicPct, 0.0f, 100.0f, 5.0f);
        if (blockMouseActions) musicPct = prevMusicPct;
        game_settings.music_volume = std::clamp(musicPct / 100.0f, 0.0f, 1.0f);

        // Пауза между треками биома (0 .. 300 сек)
        DrawSettingsRangeSlider(
            { px + 35, contentY + 198, pw - 70, 18 },
            "Пауза между музыкой",
            game_settings.music_delay_min,
            game_settings.music_delay_max,
            0.0f,
            300.0f,
            5.0f,
            blockMouseActions || (bindAct != -1)
        );
    }

    // 4. Нижние кнопки: Сброс и Готово
    if (DrawMenuButton({ px + 25, py + ph - 58, 220, 42 }, "По умолчанию", !blockMouseActions && bindAct == -1))
    {
        ResetDefaultSettings();
        ApplyWindowModeSettings();
    }

    if (DrawMenuButton({ px + pw - 205, py + ph - 58, 180, 42 }, "Готово", !blockMouseActions && bindAct == -1))
    {
        SaveSettings();
        isOpen = false;
    }
}
