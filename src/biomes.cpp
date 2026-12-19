#include <mutex>
#include "structurs.hpp"


std::vector<BiomeType> biome_types;
int current_biome_idx = -1;

static int prev_biome_idx = -1;
static float skybox_blend = 1.0f; // 0.0 -> 1.0 за 10 секунд
static Model skySphereModel = { 0 };

// Состояние потокового менеджера фоновой музыки биомов
static Music active_biome_music = { 0 };
static bool has_active_music = false;
static int playing_music_biome_idx = -1;
static int last_played_track_slot = -1;
static bool music_biome_fading_out = false;
static float music_biome_fade_timer = 0.0f;
static constexpr float BIOME_SWITCH_FADE_SEC = 8.0f;
static constexpr float NORMAL_FADE_IN_SEC = 8.0f;
static constexpr float RESUME_FADE_IN_SEC = 4.0f;
static constexpr float FADE_OUT_EDGE_SEC = 8.0f;
static float active_track_elapsed_sec = 0.0f;
static float active_track_fade_in_sec = NORMAL_FADE_IN_SEC;
static float music_delay_timer = 0.0f;

struct BiomeMusicResumeState
{
    int saved_track_slot = -1;
    float saved_track_time = 0.0f;
};
static std::vector<BiomeMusicResumeState> biome_music_resume_states;

extern float Perlin3D(float x, float y, float z, int seed);
extern std::vector< Material > meteorMaterials;
extern std::vector< Material > farMeteorMaterials;
struct AsyncImagePayload
{
    int biome_idx = -1;
    Image sky_img = { 0 };
    struct OreImgPair { size_t ore_idx; Image img3d; Image img2d; };
    std::vector<OreImgPair> ore_imgs;
};

static std::mutex async_img_mutex;
static std::vector<AsyncImagePayload> ready_async_images;

void LoadBiomesData()
{
    UnloadBiomeMusic();
    biome_types.clear();
    biome_music_resume_states.clear();
    current_biome_idx = -1;
    prev_biome_idx = -1;
    skybox_blend = 1.0f;

    std::ifstream file = OpenModConfig("biomes.txt");
    if (!file.is_open()) return;

    std::string line;
    while (std::getline(file, line))
    {
        size_t f = line.find_first_not_of(" \t\r\n");
        if (f == std::string::npos) continue;
        if (line[f] == '#' || line.compare(f, 2, "//") == 0) continue;

        std::istringstream iss(line);
        BiomeType bt;
        size_t mCount = 0;
        if (!(iss >> bt.noise_min >> bt.noise_max >> bt.skybox_path >> mCount)) continue;
        bt.id = (unsigned)biome_types.size() + 1;

        if (mCount > 10) mCount = 10;
        for (size_t i = 0; i < mCount; i++)
        {
            unsigned oIdx = 0;
            int cMin = 0, cMax = 1000;
            if (iss >> oIdx >> cMin >> cMax)
            {
                bt.meteors.push_back({ (uint16_t)oIdx, cMin, cMax });
            }
        }

        // Читаем до 3 музыкальных треков биома (если в старых конфигах их нет — остаётся "none")
        for (int t = 0; t < 3; t++)
        {
            std::string mPath;
            if (iss >> mPath && !mPath.empty())
            {
                bt.music_paths[t] = mPath;
            }
            else
            {
                bt.music_paths[t] = "none";
            }
        }

        biome_types.push_back(bt);
    }
    file.close();
    biome_music_resume_states.assign(biome_types.size(), BiomeMusicResumeState{});
}

void UnloadBiomeMusic()
{
    if (has_active_music)
    {
        if (IsAudioDeviceReady())
        {
            StopMusicStream(active_biome_music);
            UnloadMusicStream(active_biome_music);
        }
        active_biome_music = { 0 };
        has_active_music = false;
    }
    playing_music_biome_idx = -1;
    last_played_track_slot = -1;
    music_biome_fading_out = false;
    music_biome_fade_timer = 0.0f;
    active_track_elapsed_sec = 0.0f;
    active_track_fade_in_sec = NORMAL_FADE_IN_SEC;
    music_delay_timer = 0.0f;
    for (auto& st : biome_music_resume_states)
    {
        st.saved_track_slot = -1;
        st.saved_track_time = 0.0f;
    }
}

void UnloadAllBiomesAndOres()
{
    UnloadBiomeMusic();
    if (skySphereModel.meshCount > 0)
    {
        UnloadModel(skySphereModel);
        skySphereModel = { 0 };
    }
    for (size_t i = 0; i < biome_types.size(); i++)
    {
        if (biome_types[i].skybox_tex.id != 0)
        {
            UnloadTexture(biome_types[i].skybox_tex);
            biome_types[i].skybox_tex = { 0 };
        }
        biome_types[i].is_loaded = false;
        biome_types[i].is_loading = false;
    }
    UnloadOresData();
    for (size_t i = 0; i < ore_types.size(); i++)
    {
        ore_types[i].tex3d = { 0 };
        ore_types[i].tex2d = { 0 };
        ore_types[i].tex_loaded = false;
        ore_types[i].tex_loading = false;
    }
}

// Вычисление индекса биома по координатам мира (шаг биомов ~4 км = 4000.0f)
int GetBiomeAtWorldPos(const Vector3& pos)
{
    if (biome_types.empty()) return -1;
    // Частота 0.00025f даёт период шума ровно 4000 метров (4 км)
    float n = Perlin3D(pos.x * 0.00025f, pos.y * 0.00025f, pos.z * 0.00025f, world_seed + 7777);
    for (int i = 0; i < (int)biome_types.size(); i++)
    {
        if (n >= biome_types[i].noise_min && n <= biome_types[i].noise_max)
        {
            return i;
        }
    }
    return 0;
}

// Асинхронная подгрузка скайбокса и текстур метеоритов биома в фоновом потоке
void RequestBiomeAssetsAsync(int biomeIdx)
{
    if (biomeIdx < 0 || biomeIdx >= (int)biome_types.size()) return;
    BiomeType& bt = biome_types[biomeIdx];
    if (bt.is_loaded || bt.is_loading) return;

    bt.is_loading = true;
    std::string skyPath = (!bt.skybox_path.empty() && bt.skybox_path != "none")
        ? ResolveModAssetPath(bt.skybox_path)
        : "none";

    // Собираем список типов метеоров этого биома, чьи текстуры ещё не загружены
    std::vector<std::pair<size_t, std::string>> oresToLoad;
    for (const auto& rule : bt.meteors)
    {
        size_t oIdx = rule.ore_idx;
        if (oIdx < ore_types.size() && !ore_types[oIdx].tex_loaded && !ore_types[oIdx].tex_loading)
        {
            ore_types[oIdx].tex_loading = true;
            std::string resolvedOrePath = (!ore_types[oIdx].texture_path.empty() && ore_types[oIdx].texture_path != "none")
                ? ResolveModAssetPath(ore_types[oIdx].texture_path)
                : "";
            oresToLoad.push_back({ oIdx, resolvedOrePath });
        }
    }

    std::thread([biomeIdx, skyPath, oresToLoad]() {
        AsyncImagePayload payload;
        payload.biome_idx = biomeIdx;

        if (!skyPath.empty() && skyPath != "none" && FileExistsUtf8(skyPath))
        {
            payload.sky_img = LoadImage(skyPath.c_str());
        }

        for (const auto& item : oresToLoad)
        {
            AsyncImagePayload::OreImgPair op{ item.first, { 0 }, { 0 } };
            if (!item.second.empty() && FileExistsUtf8(item.second))
            {
                op.img3d = LoadImage(item.second.c_str());
                std::filesystem::path p = std::filesystem::u8path(item.second);
                std::filesystem::path minPath = p.parent_path() / std::filesystem::u8path("min" + p.filename().u8string());
                std::string minPathUtf8 = minPath.u8string();
                if (FileExistsUtf8(minPathUtf8))
                {
                    op.img2d = LoadImage(minPathUtf8.c_str());
                }
            }
            payload.ore_imgs.push_back(op);
        }

        std::lock_guard<std::mutex> lock(async_img_mutex);
        ready_async_images.push_back(std::move(payload));
    }).detach();
}

void UpdateBiomeStreamingAndSkybox(const Vector3& playerPos)
{
    // 1. Забираем готовые картинки из фонового потока и заливаем в видеокарту
    {
        std::lock_guard<std::mutex> lock(async_img_mutex);
        for (auto& p : ready_async_images)
        {
            if (p.biome_idx >= 0 && p.biome_idx < (int)biome_types.size())
            {
                BiomeType& bt = biome_types[p.biome_idx];
                if (p.sky_img.data != nullptr)
                {
                    bt.skybox_tex = LoadTextureFromImage(p.sky_img);
                    SetTextureFilter(bt.skybox_tex, TEXTURE_FILTER_BILINEAR);
                    UnloadImage(p.sky_img);
                }
                bt.is_loaded = true;
                bt.is_loading = false;
            }

            for (auto& op : p.ore_imgs)
            {
                if (op.ore_idx < ore_types.size())
                {
                    OreType& ot = ore_types[op.ore_idx];
                    if (op.img3d.data != nullptr)
                    {
                        ot.tex3d = LoadTextureFromImage(op.img3d);
                        UnloadImage(op.img3d);
                        if (ot.tex3d.id != 0)
                        {
                            GenTextureMipmaps(&ot.tex3d);
                            SetTextureFilter(ot.tex3d, TEXTURE_FILTER_TRILINEAR);
                        }

                        if (op.img2d.data != nullptr)
                        {
                            ot.tex2d = LoadTextureFromImage(op.img2d);
                            UnloadImage(op.img2d);
                            if (ot.tex2d.id != 0)
                            {
                                GenTextureMipmaps(&ot.tex2d);
                                SetTextureFilter(ot.tex2d, TEXTURE_FILTER_TRILINEAR);
                            }
                        }
                        else
                        {
                            ot.tex2d = ot.tex3d;
                        }

                        if (op.ore_idx < meteorMaterials.size())
                            meteorMaterials[op.ore_idx].maps[MATERIAL_MAP_DIFFUSE].texture = ot.tex3d;
                        if (op.ore_idx < farMeteorMaterials.size())
                            farMeteorMaterials[op.ore_idx].maps[MATERIAL_MAP_DIFFUSE].texture = ot.tex2d;
                    }


                    ot.tex_loaded = true;
                    ot.tex_loading = false;
                }
            }
        }
        ready_async_images.clear();
    }

    // 2. Определяем текущий биом и предзагружаем соседние (на дистанции 1.5 км по осям)
    int newBiome = GetBiomeAtWorldPos(playerPos);
    if (newBiome != -1)
    {
        RequestBiomeAssetsAsync(newBiome);

        if (current_biome_idx == -1)
        {
            current_biome_idx = newBiome;
            prev_biome_idx = -1;
            skybox_blend = 1.0f;
        }
        else if (newBiome != current_biome_idx)
        {
            prev_biome_idx = current_biome_idx;
            current_biome_idx = newBiome;
            skybox_blend = 0.0f; // Запускаем плавный переход за 10 секунд
        }
    }

    // Предзагрузка биомов в зоне прогрузки (max_render_dist) и выгрузка далёких скайбоксов (раз в 0.5 сек или при смещении > 200 м)
    static float neighborBiomeCheckTimer = 0.0f;
    static Vector3 lastNeighborCheckPos = { 999999.0f, 999999.0f, 999999.0f };
    neighborBiomeCheckTimer += GetFrameTime();

    if (neighborBiomeCheckTimer >= 0.5f || Vector3DistanceSqr(playerPos, lastNeighborCheckPos) > (200.0f * 200.0f))
    {
        neighborBiomeCheckTimer = 0.0f;
        lastNeighborCheckPos = playerPos;

        std::vector<bool> biomeInRenderZone(biome_types.size(), false);
        std::vector<bool> biomeNearSkybox(biome_types.size(), false);

        if (current_biome_idx >= 0 && current_biome_idx < (int)biome_types.size())
        {
            biomeInRenderZone[(size_t)current_biome_idx] = true;
            biomeNearSkybox[(size_t)current_biome_idx] = true;
        }
        if (prev_biome_idx >= 0 && prev_biome_idx < (int)biome_types.size())
        {
            biomeInRenderZone[(size_t)prev_biome_idx] = true;
            biomeNearSkybox[(size_t)prev_biome_idx] = true;
        }

        // 1. Ближние соседи (1500 м) для плавной подгрузки скайбокса
        const float skyProbe = 1500.0f;
        static const Vector3 skyOffsets[6] = {
            { skyProbe, 0, 0 }, { -skyProbe, 0, 0 }, { 0, skyProbe, 0 }, { 0, -skyProbe, 0 }, { 0, 0, skyProbe }, { 0, 0, -skyProbe }
        };
        for (int i = 0; i < 6; i++)
        {
            int nearB = GetBiomeAtWorldPos(Vector3Add(playerPos, skyOffsets[i]));
            if (nearB >= 0 && nearB < (int)biome_types.size())
            {
                biomeNearSkybox[(size_t)nearB] = true;
                biomeInRenderZone[(size_t)nearB] = true;
                RequestBiomeAssetsAsync(nearB);
            }
        }

        // 2. Полная 3D-сетка вокруг игрока в радиусе max_render_dist (шаг 2500 м) для загрузки текстур метеоров всех видимых биомов
        const float step = 2500.0f;
        float maxDist = std::max(step, game_settings.max_render_dist);
        float maxDistBound = maxDist + step;
        float maxDistBoundSq = maxDistBound * maxDistBound;

        for (float dx = -maxDist; dx <= maxDist + 1.0f; dx += step)
        {
            for (float dy = -maxDist; dy <= maxDist + 1.0f; dy += step)
            {
                for (float dz = -maxDist; dz <= maxDist + 1.0f; dz += step)
                {
                    if (dx * dx + dy * dy + dz * dz > maxDistBoundSq) continue;
                    int bIdx = GetBiomeAtWorldPos({ playerPos.x + dx, playerPos.y + dy, playerPos.z + dz });
                    if (bIdx >= 0 && bIdx < (int)biome_types.size() && !biomeInRenderZone[(size_t)bIdx])
                    {
                        biomeInRenderZone[(size_t)bIdx] = true;
                        RequestBiomeAssetsAsync(bIdx);
                    }
                }
            }
        }

        // Выгружаем только текстуры скайбоксов далёких биомов (текстуры метеоров остаются в памяти)
        for (int i = 0; i < (int)biome_types.size(); i++)
        {
            if (biomeNearSkybox[(size_t)i]) continue;

            if (biome_types[i].is_loaded && !biome_types[i].is_loading)
            {
                if (biome_types[i].skybox_tex.id != 0)
                {
                    UnloadTexture(biome_types[i].skybox_tex);
                    biome_types[i].skybox_tex = { 0 };
                }
                biome_types[i].is_loaded = false;
            }
        }
    }

    // 3. Плавная смена альфа-канала за 10 секунд
    if (skybox_blend < 1.0f)
    {
        skybox_blend += GetFrameTime() * 0.1f; // 0.1 в сек = 10 секунд до 1.0
        if (skybox_blend >= 1.0f)
        {
            skybox_blend = 1.0f;
            prev_biome_idx = -1;
        }
    }
}

// Отрисовка сферического скайбокса на максимальный радиус прорисовки
void DrawBiomeSkybox(const Camera3D& cam)
{
    if (skySphereModel.meshCount == 0)
    {
        Mesh sphere = GenMeshSphere(1.0f, 16, 16);
        skySphereModel = LoadModelFromMesh(sphere);
    }

    // Радиус чуть меньше максимальной прорисовки (и с запасом для дальних планов)
    float skyRadius = std::max(500.0f, game_settings.max_render_dist * 0.95f);

    rlDisableDepthMask();  // Скайбокс не перекрывает буфер глубины
    rlDisableBackfaceCulling(); // Рисуем внутреннюю сторону сферы

    bool isTransitioning = (skybox_blend < 1.0f && prev_biome_idx >= 0 && prev_biome_idx < (int)biome_types.size());

    // 1. Старый биом рисуется ТОЛЬКО во время плавного перехода (skybox_blend < 1.0f)
    if (isTransitioning)
    {
        Texture2D oldTex = biome_types[prev_biome_idx].skybox_tex;
        if (oldTex.id != 0)
        {
            skySphereModel.materials[0].maps[MATERIAL_MAP_DIFFUSE].texture = oldTex;
            unsigned char alpha = (unsigned char)((1.0f - skybox_blend) * 255.0f);
            DrawModel(skySphereModel, cam.position, skyRadius, Color{ 255, 255, 255, alpha });
        }
    }

    // 2. Текущий биом (при skybox_blend >= 1.0f рисуется строго одна эта сфера)
    if (current_biome_idx >= 0 && current_biome_idx < (int)biome_types.size())
    {
        Texture2D curTex = biome_types[current_biome_idx].skybox_tex;
        if (curTex.id != 0)
        {
            skySphereModel.materials[0].maps[MATERIAL_MAP_DIFFUSE].texture = curTex;
            unsigned char alpha = isTransitioning ? (unsigned char)(skybox_blend * 255.0f) : 255;
            DrawModel(skySphereModel, cam.position, skyRadius, Color{ 255, 255, 255, alpha });
        }
    }

    rlEnableBackfaceCulling();
    rlEnableDepthMask();
}

static float RollMusicDelaySeconds()
{
    float dMin = std::max(0.0f, game_settings.music_delay_min);
    float dMax = std::max(dMin, game_settings.music_delay_max);
    if (dMax <= 0.001f) return 0.0f;
    int r = GetRandomValue(0, 10000);
    return dMin + (dMax - dMin) * ((float)r / 10000.0f);
}

static bool TryStartRandomBiomeTrack(int biomeIdx)
{
    if (!IsAudioDeviceReady()) return false;
    if (biomeIdx < 0 || biomeIdx >= (int)biome_types.size()) return false;

    if (biome_music_resume_states.size() != biome_types.size())
    {
        biome_music_resume_states.resize(biome_types.size());
    }

    const BiomeType& bt = biome_types[biomeIdx];
    std::vector<int> validSlots;
    std::array<std::string, 3> resolvedMusicPaths;
    validSlots.reserve(3);

    for (int i = 0; i < 3; i++)
    {
        if (!bt.music_paths[i].empty() && bt.music_paths[i] != "none")
        {
            resolvedMusicPaths[i] = ResolveModAssetPath(bt.music_paths[i]);
            if (!resolvedMusicPaths[i].empty() && FileExistsUtf8(resolvedMusicPaths[i]))
            {
                validSlots.push_back(i);
            }
        }
    }

    if (validSlots.empty()) return false;

    BiomeMusicResumeState& resumeSt = biome_music_resume_states[(size_t)biomeIdx];
    int chosenSlot = -1;
    float seekTime = 0.0f;

    // Если есть сохранённый прерванный трек для этого биома — со 100% вероятностью возвращаемся на него
    if (resumeSt.saved_track_slot >= 0 && resumeSt.saved_track_slot < 3 && resumeSt.saved_track_time > 0.5f &&
        std::find(validSlots.begin(), validSlots.end(), resumeSt.saved_track_slot) != validSlots.end())
    {
        chosenSlot = resumeSt.saved_track_slot;
        seekTime = resumeSt.saved_track_time;
    }
    else
    {
        // Иначе выбираем случайный трек, исключая повтор только что сыгравшего
        if (validSlots.size() > 1 && last_played_track_slot != -1)
        {
            validSlots.erase(std::remove(validSlots.begin(), validSlots.end(), last_played_track_slot), validSlots.end());
        }
        chosenSlot = validSlots[GetRandomValue(0, (int)validSlots.size() - 1)];
    }

    // Сбрасываем сохранённый таймкод при запуске трека
    resumeSt.saved_track_slot = -1;
    resumeSt.saved_track_time = 0.0f;

    Music stream = LoadMusicStream(resolvedMusicPaths[chosenSlot].c_str());
    if (stream.stream.buffer == nullptr) return false;

    // Гарантируем, что никакой другой поток не играет параллельно
    if (has_active_music)
    {
        StopMusicStream(active_biome_music);
        UnloadMusicStream(active_biome_music);
        active_biome_music = { 0 };
        has_active_music = false;
    }

    stream.looping = false;
    SetMusicVolume(stream, 0.0f); // Стартуем строго с 0.0 для плавного Fade-In
    PlayMusicStream(stream);
    if (seekTime > 0.5f)
    {
        SeekMusicStream(stream, seekTime);
        active_track_fade_in_sec = RESUME_FADE_IN_SEC; // 4.0 сек при возврате по таймкоду
    }
    else
    {
        active_track_fade_in_sec = NORMAL_FADE_IN_SEC; // 8.0 сек при старте с начала
    }

    active_biome_music = stream;
    has_active_music = true;
    active_track_elapsed_sec = 0.0f;
    playing_music_biome_idx = biomeIdx;
    last_played_track_slot = chosenSlot;
    music_biome_fading_out = false;
    music_biome_fade_timer = 0.0f;
    return true;
}

void UpdateBiomeMusic(float dt, bool isInGameplay)
{
    if (!IsAudioDeviceReady()) return;

    // Если игрок вышел в главное меню — останавливаем и выгружаем трек
    if (!isInGameplay)
    {
        if (has_active_music) UnloadBiomeMusic();
        return;
    }

    if (biome_music_resume_states.size() != biome_types.size())
    {
        biome_music_resume_states.resize(biome_types.size());
    }

    float baseVol = Clamp(game_settings.music_volume, 0.0f, 1.0f);

    // 1. Пока играет текущий поток (включая фазу его затухания), новая музыка не рассматривается (100% без наложений)
    if (has_active_music)
    {
        if (current_biome_idx != playing_music_biome_idx && !music_biome_fading_out)
        {
            music_biome_fading_out = true;
            music_biome_fade_timer = 0.0f;
        }

        UpdateMusicStream(active_biome_music);
        active_track_elapsed_sec += dt;

        float totalLen = GetMusicTimeLength(active_biome_music);
        float playedLen = GetMusicTimePlayed(active_biome_music);

        // Плавное появление (4 сек при возврате с таймкода или 8 сек с начала) и плавное затухание в конце (8 сек)
        float fadeInMult = (active_track_fade_in_sec > 0.001f)
            ? Clamp(active_track_elapsed_sec / active_track_fade_in_sec, 0.0f, 1.0f)
            : 1.0f;

        float fadeOutMult = 1.0f;
        if (totalLen > 0.0f)
        {
            float outWindow = std::min(FADE_OUT_EDGE_SEC, totalLen * 0.5f);
            if (outWindow > 0.001f && (totalLen - playedLen) < outWindow)
            {
                fadeOutMult = Clamp((totalLen - playedLen) / outWindow, 0.0f, 1.0f);
            }
        }

        // Плавное 8-секундное затухание при уходе из биома трека
        float switchMult = 1.0f;
        if (music_biome_fading_out)
        {
            music_biome_fade_timer += dt;
            switchMult = Clamp(1.0f - (music_biome_fade_timer / BIOME_SWITCH_FADE_SEC), 0.0f, 1.0f);
        }

        SetMusicVolume(active_biome_music, baseVol * fadeInMult * fadeOutMult * switchMult);

        bool finishedNaturally = (totalLen > 0.1f && playedLen >= totalLen - 0.05f) || !IsMusicStreamPlaying(active_biome_music);
        bool finishedSwitchFade = music_biome_fading_out && (music_biome_fade_timer >= BIOME_SWITCH_FADE_SEC);

        if (finishedNaturally || finishedSwitchFade)
        {
            int prevPlayingBiome = playing_music_biome_idx;

            // Если трек прервался из-за смены биома (не доиграв до конца) — сохраняем слот и таймкод
            if (finishedSwitchFade && !finishedNaturally && prevPlayingBiome >= 0 && prevPlayingBiome < (int)biome_music_resume_states.size())
            {
                biome_music_resume_states[(size_t)prevPlayingBiome].saved_track_slot = last_played_track_slot;
                biome_music_resume_states[(size_t)prevPlayingBiome].saved_track_time = playedLen;
            }
            else if (prevPlayingBiome >= 0 && prevPlayingBiome < (int)biome_music_resume_states.size())
            {
                biome_music_resume_states[(size_t)prevPlayingBiome].saved_track_slot = -1;
                biome_music_resume_states[(size_t)prevPlayingBiome].saved_track_time = 0.0f;
            }

            // Полностью останавливаем и выгружаем буфер старого трека ДО запуска отсчёта паузы новой музыки
            StopMusicStream(active_biome_music);
            UnloadMusicStream(active_biome_music);
            active_biome_music = { 0 };
            has_active_music = false;
            active_track_elapsed_sec = 0.0f;

            if (finishedSwitchFade)
            {
                music_biome_fading_out = false;
                music_biome_fade_timer = 0.0f;
                playing_music_biome_idx = -1;
                last_played_track_slot = -1;
                music_delay_timer = BIOME_SWITCH_FADE_SEC; // 8.0 сек тишины/опустошения буфера после полного затухания
            }
            else
            {
                music_delay_timer = RollMusicDelaySeconds();
            }
        }
        return;
    }

    // 2. Сюда попадаем ТОЛЬКО когда активный поток полностью затух и выгружен (никто не играет)
    if (current_biome_idx < 0 || current_biome_idx >= (int)biome_types.size()) return;

    // Если игрок вернулся в биом с сохранённым прерванным треком — сокращаем паузу до 5 сек
    const BiomeMusicResumeState& curResume = biome_music_resume_states[(size_t)current_biome_idx];
    if (curResume.saved_track_slot >= 0 && curResume.saved_track_time > 0.5f && music_delay_timer > 5.0f)
    {
        music_delay_timer = 5.0f;
    }

    if (music_delay_timer > 0.0f)
    {
        music_delay_timer -= dt;
        if (music_delay_timer > 0.0f) return;
        music_delay_timer = 0.0f;
    }

    if (!TryStartRandomBiomeTrack(current_biome_idx))
    {
        // Если у биома нет доступных треков, не спамим проверку каждый кадр
        music_delay_timer = 2.0f;
    }
}
