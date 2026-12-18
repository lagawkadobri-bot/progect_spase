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
static constexpr float BIOME_SWITCH_FADE_SEC = 1.5f;
static float music_delay_timer = 0.0f;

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
    music_delay_timer = 0.0f;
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

        if (!skyPath.empty() && skyPath != "none" && std::filesystem::exists(skyPath))
        {
            payload.sky_img = LoadImage(skyPath.c_str());
        }

        for (const auto& item : oresToLoad)
        {
            AsyncImagePayload::OreImgPair op{ item.first, { 0 }, { 0 } };
            if (!item.second.empty() && std::filesystem::exists(item.second))
            {
                op.img3d = LoadImage(item.second.c_str());
                std::filesystem::path p(item.second);
                std::filesystem::path minPath = p.parent_path() / ("min" + p.filename().string());
                if (std::filesystem::exists(minPath))
                {
                    op.img2d = LoadImage(minPath.string().c_str());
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

    // Предзагрузка соседних биомов и выгрузка далёких скайбоксов (не чаще раза в 0.5 сек или при смещении > 200 м)
    static float neighborBiomeCheckTimer = 0.0f;
    static Vector3 lastNeighborCheckPos = { 999999.0f, 999999.0f, 999999.0f };
    neighborBiomeCheckTimer += GetFrameTime();

    if (neighborBiomeCheckTimer >= 0.5f || Vector3DistanceSqr(playerPos, lastNeighborCheckPos) > (200.0f * 200.0f))
    {
        neighborBiomeCheckTimer = 0.0f;
        lastNeighborCheckPos = playerPos;

        const float probe = 1500.0f;
        static const Vector3 offsets[6] = {
            { probe, 0, 0 }, { -probe, 0, 0 }, { 0, probe, 0 }, { 0, -probe, 0 }, { 0, 0, probe }, { 0, 0, -probe }
        };

        std::array<int, 6> nearBiomes = { -1, -1, -1, -1, -1, -1 };
        for (int i = 0; i < 6; i++)
        {
            int nearB = GetBiomeAtWorldPos(Vector3Add(playerPos, offsets[i]));
            nearBiomes[i] = nearB;
            if (nearB != -1) RequestBiomeAssetsAsync(nearB);
        }

        // Выгружаем текстуры скайбоксов всех биомов, которые не являются текущим, предыдущим (в переходе) или соседними
        for (int i = 0; i < (int)biome_types.size(); i++)
        {
            if (i == current_biome_idx || i == prev_biome_idx) continue;

            bool isNeighbor = false;
            for (int k = 0; k < 6; k++)
            {
                if (nearBiomes[k] == i)
                {
                    isNeighbor = true;
                    break;
                }
            }
            if (isNeighbor) continue;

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

    const BiomeType& bt = biome_types[biomeIdx];
    std::vector<int> validSlots;
    std::array<std::string, 3> resolvedMusicPaths;
    validSlots.reserve(3);

    for (int i = 0; i < 3; i++)
    {
        if (!bt.music_paths[i].empty() && bt.music_paths[i] != "none")
        {
            resolvedMusicPaths[i] = ResolveModAssetPath(bt.music_paths[i]);
            if (!resolvedMusicPaths[i].empty() && FileExists(resolvedMusicPaths[i].c_str()))
            {
                validSlots.push_back(i);
            }
        }
    }

    if (validSlots.empty()) return false;

    // Если доступно > 1 трека, исключаем повтор только что сыгравшего
    if (validSlots.size() > 1 && last_played_track_slot != -1)
    {
        validSlots.erase(std::remove(validSlots.begin(), validSlots.end(), last_played_track_slot), validSlots.end());
    }

    int chosenSlot = validSlots[GetRandomValue(0, (int)validSlots.size() - 1)];
    Music stream = LoadMusicStream(resolvedMusicPaths[chosenSlot].c_str());
    if (stream.stream.buffer == nullptr) return false;

    stream.looping = false;
    SetMusicVolume(stream, 0.0f); // Стартуем с 0.0 для плавного 10-секундного Fade-In
    PlayMusicStream(stream);

    active_biome_music = stream;
    has_active_music = true;
    playing_music_biome_idx = biomeIdx;
    last_played_track_slot = chosenSlot;
    music_biome_fading_out = false;
    music_biome_fade_timer = 0.0f;
    return true;
}

void UpdateBiomeMusic(float dt, bool isInGameplay)
{
    if (!IsAudioDeviceReady()) return;

    // Если игрок вышел в главное меню — плавно останавливаем и выгружаем трек
    if (!isInGameplay)
    {
        if (has_active_music) UnloadBiomeMusic();
        return;
    }

    float baseVol = Clamp(game_settings.music_volume, 0.0f, 1.0f);

    // 1. Проверяем смену биома
    if (has_active_music && current_biome_idx != playing_music_biome_idx && !music_biome_fading_out)
    {
        music_biome_fading_out = true;
        music_biome_fade_timer = 0.0f;
    }

    // 2. Обновляем активный музыкальный поток
    if (has_active_music)
    {
        UpdateMusicStream(active_biome_music);

        float totalLen = GetMusicTimeLength(active_biome_music);
        float playedLen = GetMusicTimePlayed(active_biome_music);

        // Плавное затухание в начале (первые 10 сек) и конце (последние 10 сек) трека
        constexpr float FADE_EDGE_SEC = 10.0f;
        float fadeWindow = (totalLen > 0.0f) ? std::min(FADE_EDGE_SEC, totalLen * 0.5f) : FADE_EDGE_SEC;

        float edgeMult = 1.0f;
        if (fadeWindow > 0.001f)
        {
            if (playedLen < fadeWindow)
            {
                edgeMult = Clamp(playedLen / fadeWindow, 0.0f, 1.0f);
            }
            else if (totalLen > 0.0f && (totalLen - playedLen) < fadeWindow)
            {
                edgeMult = Clamp((totalLen - playedLen) / fadeWindow, 0.0f, 1.0f);
            }
        }

        // Дополнительное затухание при переходе в другой биом
        float switchMult = 1.0f;
        if (music_biome_fading_out)
        {
            music_biome_fade_timer += dt;
            switchMult = Clamp(1.0f - (music_biome_fade_timer / BIOME_SWITCH_FADE_SEC), 0.0f, 1.0f);
        }

        SetMusicVolume(active_biome_music, baseVol * edgeMult * switchMult);

        bool finishedNaturally = (totalLen > 0.1f && playedLen >= totalLen - 0.05f) || !IsMusicStreamPlaying(active_biome_music);
        bool finishedSwitchFade = music_biome_fading_out && (music_biome_fade_timer >= BIOME_SWITCH_FADE_SEC);

        if (finishedNaturally || finishedSwitchFade)
        {
            StopMusicStream(active_biome_music);
            UnloadMusicStream(active_biome_music);
            active_biome_music = { 0 };
            has_active_music = false;

            if (finishedSwitchFade)
            {
                music_biome_fading_out = false;
                music_biome_fade_timer = 0.0f;
                playing_music_biome_idx = -1;
                last_played_track_slot = -1;
                music_delay_timer = 1.0f; // Короткая пауза 1 сек перед стартом музыки нового биома
            }
            else
            {
                music_delay_timer = RollMusicDelaySeconds();
            }
        }
        return;
    }

    // 3. Ожидание паузы между треками и запуск следующего трека текущего биома
    if (current_biome_idx < 0 || current_biome_idx >= (int)biome_types.size()) return;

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
