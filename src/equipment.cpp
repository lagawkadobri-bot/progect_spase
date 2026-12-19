#include "equipment.hpp"
#include "structurs.hpp"
#include <sstream>
#include <cmath>
#include <algorithm>

GameRulesConfig gamerules;
UiThemeConfig ui_theme;
std::vector<HandAbilityDef> hand_defs;
std::vector<PassiveModuleDef> module_defs;
PlayerEquipmentSystem player_equipment;

static std::unordered_map<std::string, AnimatedGlbModel> cached_glb_models;
static std::unordered_map<std::string, Sound> cached_equip_sounds;

static std::string TrimStr(const std::string& s)
{
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

static std::string ResolveEquipModelPath(const std::string& rawPath)
{
    std::string p = ResolveModAssetPath(rawPath);
    if (!p.empty()) return p;
    return ResolveModAssetPath(std::string("models/") + rawPath);
}

static std::string ResolveEquipSoundPath(const std::string& rawPath)
{
    std::string p = ResolveModAssetPath(rawPath);
    if (!p.empty()) return p;
    return ResolveModAssetPath(std::string("sounds/") + rawPath);
}

static void SafeUnloadTexture(Texture2D& tex)
{
    if (tex.id != 0)
    {
        UnloadTexture(tex);
        tex = { 0 };
    }
}

static Texture2D LoadThemeTextureSafe(const std::string& relPath)
{
    std::string resolved = ResolveModAssetPath(relPath);
    if (resolved.empty()) return Texture2D{ 0 };
    return LoadTextureUtf8Safe(resolved);
}

void UnloadEquipmentResources()
{
    SafeUnloadTexture(ui_theme.tex_menu_title);
    SafeUnloadTexture(ui_theme.tex_menu_bg);
    SafeUnloadTexture(ui_theme.tex_btn_normal);
    SafeUnloadTexture(ui_theme.tex_btn_hover);
    SafeUnloadTexture(ui_theme.tex_btn_disabled);
    SafeUnloadTexture(ui_theme.tex_inv_bg);
    SafeUnloadTexture(ui_theme.tex_hotbar_bg);
    SafeUnloadTexture(ui_theme.tex_equip_panel_bg);
    SafeUnloadTexture(ui_theme.tex_equip_tab_btn);
    SafeUnloadTexture(ui_theme.tex_equip_core_ring);
    SafeUnloadTexture(ui_theme.tex_equip_module_slot);
    SafeUnloadTexture(ui_theme.tex_equip_hand_slot);
    SafeUnloadTexture(ui_theme.tex_equip_bind_slot);
    SafeUnloadTexture(ui_theme.tex_equip_ammo_panel_bg);
    SafeUnloadTexture(ui_theme.tex_equip_ammo_slot);

    for (auto& kv : cached_glb_models)
    {
        if (kv.second.anims != nullptr && kv.second.anim_count > 0)
        {
            UnloadModelAnimations(kv.second.anims, kv.second.anim_count);
            kv.second.anims = nullptr;
            kv.second.anim_count = 0;
        }
        if (kv.second.loaded && kv.second.model.meshCount > 0)
        {
            UnloadModel(kv.second.model);
        }
    }
    cached_glb_models.clear();

    for (auto& kv : cached_equip_sounds)
    {
        if (kv.second.frameCount > 0)
        {
            UnloadSound(kv.second);
        }
    }
    cached_equip_sounds.clear();
}

AnimatedGlbModel* GetOrLoadAnimatedGlb(const std::string& rawPath)
{
    if (rawPath.empty() || rawPath == "none" || rawPath == "NONE") return nullptr;
    auto it = cached_glb_models.find(rawPath);
    if (it != cached_glb_models.end())
    {
        return it->second.loaded ? &it->second : nullptr;
    }

    AnimatedGlbModel entry;
    std::string resolved = ResolveEquipModelPath(rawPath);
    if (!resolved.empty())
    {
        entry.model = LoadModel(resolved.c_str());
        if (entry.model.meshCount > 0)
        {
            entry.loaded = true;
            int animCnt = 0;
            entry.anims = LoadModelAnimations(resolved.c_str(), &animCnt);
            entry.anim_count = animCnt;
        }
    }

    auto inserted = cached_glb_models.emplace(rawPath, entry).first;
    return inserted->second.loaded ? &inserted->second : nullptr;
}

void UpdateAndDrawAnimatedGlb(AnimatedGlbModel* mdl, float& animTimeAccum, float animSpeed, Matrix transform, Color tint)
{
    if (mdl == nullptr || !mdl->loaded || mdl->model.meshCount <= 0) return;

    if (mdl->anims != nullptr && mdl->anim_count > 0 && mdl->anims[0].keyframeCount > 0)
    {
        animTimeAccum += GetFrameTime() * animSpeed * 30.0f;
        int frame = (int)animTimeAccum % mdl->anims[0].keyframeCount;
        if (frame < 0) frame = 0;
        UpdateModelAnimation(mdl->model, mdl->anims[0], frame);
    }

    Matrix prevTransform = mdl->model.transform;
    mdl->model.transform = transform;
    DrawModel(mdl->model, { 0.0f, 0.0f, 0.0f }, 1.0f, tint);
    mdl->model.transform = prevTransform;
}

void PlayEquipmentConfigSound(const std::string& rawPath)
{
    if (rawPath.empty() || rawPath == "none" || rawPath == "NONE") return;
    if (!IsAudioDeviceReady()) return;

    auto it = cached_equip_sounds.find(rawPath);
    if (it == cached_equip_sounds.end())
    {
        std::string resolved = ResolveEquipSoundPath(rawPath);
        Sound s = resolved.empty() ? Sound{ 0 } : LoadSound(resolved.c_str());
        it = cached_equip_sounds.emplace(rawPath, s).first;
    }

    if (it->second.frameCount > 0)
    {
        PlaySound(it->second);
    }
}

static void DrawPlayerFallback3D(Vector3 pos, Vector3 forward, Vector3 right, Vector3 up, float scale, Color bodyTint)
{
    float bodyRadius = 0.72f * scale;
    float bodyLen = 1.45f * scale;

    Vector3 pBack = Vector3Subtract(pos, Vector3Scale(forward, bodyLen * 0.45f));
    Vector3 pFront = Vector3Add(pos, Vector3Scale(forward, bodyLen * 0.45f));

    // Основной корпус (капсула + проволочный каркас)
    DrawCapsule(pBack, pFront, bodyRadius, 12, 8, Fade(bodyTint, 0.88f));
    DrawCapsuleWires(pBack, pFront, bodyRadius * 1.02f, 12, 8, WHITE);

    // Золотой конус носа впереди по view_dir
    Vector3 noseBase = Vector3Add(pos, Vector3Scale(forward, bodyLen * 0.75f));
    Vector3 noseTip = Vector3Add(pos, Vector3Scale(forward, bodyLen * 1.45f));
    DrawCylinderEx(noseBase, noseTip, bodyRadius * 0.62f, 0.02f, 12, GOLD);
    DrawCylinderWiresEx(noseBase, noseTip, bodyRadius * 0.64f, 0.02f, 12, ORANGE);

    // Боковые стабилизаторы / крылья по оси right
    float wingSpan = 1.65f * scale;
    float wingThick = 0.14f * scale;
    Vector3 leftWingTip = Vector3Subtract(pos, Vector3Scale(right, wingSpan));
    Vector3 rightWingTip = Vector3Add(pos, Vector3Scale(right, wingSpan));
    DrawCylinderEx(leftWingTip, rightWingTip, wingThick, wingThick, 8, SKYBLUE);
    DrawCylinderWiresEx(leftWingTip, rightWingTip, wingThick * 1.05f, wingThick * 1.05f, 8, WHITE);

    // Верхний киль для визуального контроля крена (roll)
    Vector3 finBase = Vector3Add(pos, Vector3Scale(up, bodyRadius * 0.7f));
    Vector3 finTip = Vector3Add(pos, Vector3Scale(up, bodyRadius * 1.55f));
    DrawCylinderEx(finBase, finTip, 0.16f * scale, 0.03f * scale, 6, GOLD);
}

void DrawPlayerEquipment3D(Vector3 playerPos, Vector3 viewDir, Vector3 camUp, Vector3 velocity, Vector3 camPos,
                           CameraViewMode viewMode, bool isHurt, float scaleMult, float& playerAnimTimeAccum)
{
    Vector3 forward = (Vector3LengthSqr(viewDir) > 0.0001f) ? Vector3Normalize(viewDir) : Vector3{ 0.0f, 0.0f, 1.0f };
    Vector3 upRef = (Vector3LengthSqr(camUp) > 0.0001f) ? Vector3Normalize(camUp) : Vector3{ 0.0f, 1.0f, 0.0f };
    Vector3 right = Vector3Normalize(Vector3CrossProduct(forward, upRef));
    if (Vector3LengthSqr(right) <= 0.0001f) right = { 1.0f, 0.0f, 0.0f };
    Vector3 up = Vector3Normalize(Vector3CrossProduct(right, forward));

    float safeScale = std::max(0.25f, scaleMult);

    // 1. Модель / 3D-заглушка персонажа во всех режимах вида от 3-го лица
    if (viewMode != CameraViewMode::FIRST_PERSON)
    {
        std::string chosenModel = gamerules.model_idle;
        Color stateColor = SKYBLUE;

        float speed = Vector3Length(velocity);
        if (isHurt)
        {
            stateColor = RED;
            if (gamerules.model_hurt != "none") chosenModel = gamerules.model_hurt;
        }
        else if (speed > 0.45f)
        {
            Vector3 moveDir = Vector3Scale(velocity, 1.0f / speed);
            float fDot = Vector3DotProduct(moveDir, forward);
            float rDot = Vector3DotProduct(moveDir, right);
            bool isSprint = IsActionDown(ACT_SPRINT) && speed > gamerules.base_speed * 1.05f;

            if (isSprint)
            {
                stateColor = ORANGE;
                if (gamerules.model_move_sprint != "none") chosenModel = gamerules.model_move_sprint;
            }
            else
            {
                stateColor = Color{ 130, 225, 255, 255 };
                if (fDot > 0.45f && rDot > 0.45f && gamerules.model_move_fr != "none") chosenModel = gamerules.model_move_fr;
                else if (fDot > 0.45f && rDot < -0.45f && gamerules.model_move_fl != "none") chosenModel = gamerules.model_move_fl;
                else if (fDot < -0.45f && rDot > 0.45f && gamerules.model_move_br != "none") chosenModel = gamerules.model_move_br;
                else if (fDot < -0.45f && rDot < -0.45f && gamerules.model_move_bl != "none") chosenModel = gamerules.model_move_bl;
                else if (fDot >= 0.45f && gamerules.model_move_fwd != "none") chosenModel = gamerules.model_move_fwd;
                else if (fDot <= -0.45f && gamerules.model_move_back != "none") chosenModel = gamerules.model_move_back;
                else if (rDot >= 0.45f && gamerules.model_move_right != "none") chosenModel = gamerules.model_move_right;
                else if (rDot <= -0.45f && gamerules.model_move_left != "none") chosenModel = gamerules.model_move_left;
            }
        }

        AnimatedGlbModel* charMdl = GetOrLoadAnimatedGlb(chosenModel);
        if (charMdl == nullptr && chosenModel != gamerules.model_idle)
        {
            charMdl = GetOrLoadAnimatedGlb(gamerules.model_idle);
        }

        if (charMdl != nullptr)
        {
            Matrix scaleMat = MatrixScale(safeScale, safeScale, safeScale);
            Matrix rotMat = MatrixInvert(MatrixLookAt({ 0.0f, 0.0f, 0.0f }, Vector3Negate(forward), up));
            Matrix transMat = MatrixTranslate(playerPos.x, playerPos.y, playerPos.z);
            Matrix worldMat = MatrixMultiply(MatrixMultiply(scaleMat, rotMat), transMat);
            UpdateAndDrawAnimatedGlb(charMdl, playerAnimTimeAccum, 1.0f, worldMat, WHITE);
        }
        else
        {
            DrawPlayerFallback3D(playerPos, forward, right, up, safeScale, stateColor);
        }
    }

    // 2. Отрисовка экипированных 3D-моделей рук со смещением согласно углу слота на круге и face_fx перед камерой
    std::vector<size_t> hDefs;
    for (size_t h = 0; h < player_equipment.hand_slots.size(); h++)
    {
        EquippedHandSlot& hs = player_equipment.hand_slots[h];
        if (hs.item.id == 0 || hs.item.predmet == 0) continue;
        if (player_equipment.FindHandDefIndices((unsigned)hs.item.id, hDefs) == 0) continue;

        const HandAbilityDef& def = hand_defs[hDefs[0]];
        float angleRad = PI;
        if (player_equipment.hand_slot_count == 2) angleRad = (h == 0) ? PI : 0.0f;
        else if (player_equipment.hand_slot_count >= 3) angleRad = -PI * 0.5f + (2.0f * PI * (float)h) / (float)player_equipment.hand_slot_count;

        Vector3 handScreenOffset = Vector3Add(
            Vector3Scale(right, std::cos(angleRad) * 0.48f * safeScale),
            Vector3Scale(up, (-std::sin(angleRad) * 0.34f - 0.14f) * safeScale)
        );
        Vector3 handWorldPos = Vector3Add(Vector3Add(playerPos, Vector3Scale(forward, 0.65f * safeScale)), handScreenOffset);

        const std::string& handModelPath = (hs.fire_anim_timer > 0.0f && def.model_fire != "none") ? def.model_fire : def.model_idle;
        AnimatedGlbModel* handMdl = GetOrLoadAnimatedGlb(handModelPath);
        if (handMdl != nullptr)
        {
            Matrix scaleMat = MatrixScale(safeScale, safeScale, safeScale);
            Matrix rotMat = MatrixInvert(MatrixLookAt({ 0.0f, 0.0f, 0.0f }, Vector3Negate(forward), up));
            Matrix transMat = MatrixTranslate(handWorldPos.x, handWorldPos.y, handWorldPos.z);
            UpdateAndDrawAnimatedGlb(handMdl, hs.model_anim_time, 1.2f, MatrixMultiply(MatrixMultiply(scaleMat, rotMat), transMat), WHITE);
        }

        if (hs.face_fx_timer > 0.0f && def.model_face_fx != "none")
        {
            AnimatedGlbModel* fxMdl = GetOrLoadAnimatedGlb(def.model_face_fx);
            if (fxMdl != nullptr)
            {
                Vector3 fxPos = Vector3Add(camPos, Vector3Scale(forward, 0.52f));
                Matrix rotMat = MatrixInvert(MatrixLookAt({ 0.0f, 0.0f, 0.0f }, Vector3Negate(forward), up));
                Matrix transMat = MatrixTranslate(fxPos.x, fxPos.y, fxPos.z);
                float fxTime = 0.0f;
                UpdateAndDrawAnimatedGlb(fxMdl, fxTime, 1.5f, MatrixMultiply(rotMat, transMat), WHITE);
            }
        }
    }
}

void ApplyGameRulesLocksToSettings()
{
    if (gamerules.lock_chunk_render_radius >= 1)
    {
        game_settings.chunk_render_radius = gamerules.lock_chunk_render_radius;
        game_settings.max_render_dist = (float)game_settings.chunk_render_radius * CHUNK_SIZE_METERS;
    }
    if (gamerules.lock_map_render_radius >= 1)
    {
        game_settings.map_render_radius = gamerules.lock_map_render_radius;
    }
    if (gamerules.lock_lod_3d_dist >= 10.0f)
    {
        game_settings.lod_3d_dist = gamerules.lock_lod_3d_dist;
    }
    if (gamerules.lock_lod_2d_dist >= 10.0f)
    {
        game_settings.lod_2d_dist = std::max(game_settings.lod_3d_dist, gamerules.lock_lod_2d_dist);
    }
    if (gamerules.lock_mob_sim_dist >= 50.0f)
    {
        game_settings.mob_simulation_dist = gamerules.lock_mob_sim_dist;
    }
    if (gamerules.lock_enemy_render_dist >= 50.0f)
    {
        game_settings.enemy_render_dist = gamerules.lock_enemy_render_dist;
    }
    if (gamerules.lock_logistics_dist >= 0.0f)
    {
        game_settings.logistics_detail_dist = gamerules.lock_logistics_dist;
    }
    if (gamerules.lock_target_fps >= 0)
    {
        game_settings.target_fps = gamerules.lock_target_fps;
        if (IsWindowReady()) SetTargetFPS(game_settings.target_fps);
    }
    if (gamerules.lock_fullscreen == 0 || gamerules.lock_fullscreen == 1)
    {
        bool targetFs = (gamerules.lock_fullscreen == 1);
        if (game_settings.fullscreen != targetFs)
        {
            game_settings.fullscreen = targetFs;
            ApplyWindowModeSettings();
        }
    }
    if (gamerules.lock_master_volume >= 0.0f)
    {
        game_settings.master_volume = std::clamp(gamerules.lock_master_volume, 0.0f, 1.0f);
        if (IsAudioDeviceReady()) SetMasterVolume(game_settings.master_volume);
    }
    if (gamerules.lock_music_volume >= 0.0f)
    {
        game_settings.music_volume = std::clamp(gamerules.lock_music_volume, 0.0f, 1.0f);
    }
}

bool IsSettingLockedByRules(const char* settingKey)
{
    if (!settingKey) return false;
    std::string k(settingKey);
    if (k == "lod_3d_dist") return gamerules.lock_lod_3d_dist >= 0.0f;
    if (k == "lod_2d_dist") return gamerules.lock_lod_2d_dist >= 0.0f;
    if (k == "chunk_render_radius") return gamerules.lock_chunk_render_radius >= 0;
    if (k == "map_render_radius") return gamerules.lock_map_render_radius >= 0;
    if (k == "mob_simulation_dist") return gamerules.lock_mob_sim_dist >= 0.0f;
    if (k == "enemy_render_dist") return gamerules.lock_enemy_render_dist >= 0.0f;
    if (k == "logistics_detail_dist") return gamerules.lock_logistics_dist >= 0.0f;
    if (k == "target_fps") return gamerules.lock_target_fps >= 0;
    if (k == "fullscreen") return gamerules.lock_fullscreen >= 0;
    if (k == "master_volume") return gamerules.lock_master_volume >= 0.0f;
    if (k == "music_volume") return gamerules.lock_music_volume >= 0.0f;
    return false;
}

void LoadGameRulesConfig()
{
    gamerules = GameRulesConfig{};
    std::ifstream file = OpenModConfig("gamerules.txt");
    if (!file.is_open())
    {
        ApplyGameRulesLocksToSettings();
        return;
    }

    std::string line;
    while (std::getline(file, line))
    {
        std::string t = TrimStr(line);
        if (t.empty() || t[0] == '#' || t.compare(0, 2, "//") == 0) continue;

        size_t eqPos = t.find('=');
        if (eqPos == std::string::npos) continue;

        std::string key = TrimStr(t.substr(0, eqPos));
        std::string val = TrimStr(t.substr(eqPos + 1));
        if (key.empty() || val.empty()) continue;

        std::istringstream vss(val);
        if (key == "start_hp") vss >> gamerules.start_hp;
        else if (key == "start_energy") vss >> gamerules.start_energy;
        else if (key == "max_energy") vss >> gamerules.max_energy;
        else if (key == "max_heat") vss >> gamerules.max_heat;
        else if (key == "heat_cool_interval") vss >> gamerules.heat_cool_interval;
        else if (key == "damage_mult") vss >> gamerules.damage_mult;
        else if (key == "craft_speed_mult") vss >> gamerules.craft_speed_mult;
        else if (key == "base_speed") vss >> gamerules.base_speed;
        else if (key == "sprint_speed") vss >> gamerules.sprint_speed;
        else if (key == "energy_regen_tick") vss >> gamerules.energy_regen_tick;
        else if (key == "energy_cost_move") vss >> gamerules.energy_cost_move;
        else if (key == "energy_cost_sprint") vss >> gamerules.energy_cost_sprint;
        else if (key == "energy_cost_scan") vss >> gamerules.energy_cost_scan;
        else if (key == "start_core_slots") vss >> gamerules.start_core_slots;
        else if (key == "start_hand_slots") vss >> gamerules.start_hand_slots;
        else if (key == "allow_map") { int v = 1; vss >> v; gamerules.allow_map = (v != 0); }
        else if (key == "allow_tech_tree") { int v = 1; vss >> v; gamerules.allow_tech_tree = (v != 0); }
        else if (key == "allow_inventory") { int v = 1; vss >> v; gamerules.allow_inventory = (v != 0); }
        else if (key == "allow_modules_ui") { int v = 1; vss >> v; gamerules.allow_modules_ui = (v != 0); }
        else if (key == "default_view_mode")
        {
            int vm = 0;
            vss >> vm;
            gamerules.default_view_mode = static_cast<CameraViewMode>(std::clamp(vm, 0, 3));
        }
        else if (key == "allowed_view_modes")
        {
            for (int i = 0; i < 4; i++) gamerules.allowed_view_modes[i] = false;
            int m = -1;
            bool anySet = false;
            while (vss >> m)
            {
if (m >= 0 && m <= 3)
{
gamerules.allowed_view_modes[m] = true;
anySet = true;
}
}
if (!anySet) gamerules.allowed_view_modes[0] = true;
}
else if (key == "lock_chunk_render_radius") vss >> gamerules.lock_chunk_render_radius;
else if (key == "lock_map_render_radius") vss >> gamerules.lock_map_render_radius;
else if (key == "lock_lod_3d_dist") vss >> gamerules.lock_lod_3d_dist;
else if (key == "lock_lod_2d_dist") vss >> gamerules.lock_lod_2d_dist;
else if (key == "lock_mob_sim_dist") vss >> gamerules.lock_mob_sim_dist;
else if (key == "lock_enemy_render_dist") vss >> gamerules.lock_enemy_render_dist;
else if (key == "lock_logistics_dist") vss >> gamerules.lock_logistics_dist;
else if (key == "lock_target_fps") vss >> gamerules.lock_target_fps;
else if (key == "lock_fullscreen") vss >> gamerules.lock_fullscreen;
else if (key == "lock_master_volume") vss >> gamerules.lock_master_volume;
else if (key == "lock_music_volume") vss >> gamerules.lock_music_volume;
else if (key == "model_idle") gamerules.model_idle = val;
else if (key == "model_hurt") gamerules.model_hurt = val;
else if (key == "model_move_fwd") gamerules.model_move_fwd = val;
else if (key == "model_move_back") gamerules.model_move_back = val;
else if (key == "model_move_left") gamerules.model_move_left = val;
else if (key == "model_move_right") gamerules.model_move_right = val;
else if (key == "model_move_fl") gamerules.model_move_fl = val;
else if (key == "model_move_fr") gamerules.model_move_fr = val;
else if (key == "model_move_bl") gamerules.model_move_bl = val;
else if (key == "model_move_br") gamerules.model_move_br = val;
else if (key == "model_move_sprint") gamerules.model_move_sprint = val;
else if (key == "hurt_sounds")
{
std::string s;
while (vss >> s && gamerules.hurt_sounds.size() < 3) gamerules.hurt_sounds.push_back(s);
}
else if (key == "hit_soft_sounds")
{
std::string s;
while (vss >> s && gamerules.hit_soft_sounds.size() < 3) gamerules.hit_soft_sounds.push_back(s);
}
else if (key == "hit_hard_sounds")
{
std::string s;
while (vss >> s && gamerules.hit_hard_sounds.size() < 3) gamerules.hit_hard_sounds.push_back(s);
}
}
file.close();
gamerules.start_hp = std::max(1, gamerules.start_hp);
gamerules.max_energy = std::max(10, gamerules.max_energy);
gamerules.start_energy = std::clamp(gamerules.start_energy, 0, gamerules.max_energy);
gamerules.max_heat = std::max(1, gamerules.max_heat);
gamerules.start_core_slots = std::max(1, gamerules.start_core_slots);
gamerules.start_hand_slots = std::max(1, gamerules.start_hand_slots);
int defIdx = static_cast<int>(gamerules.default_view_mode);
if (!gamerules.allowed_view_modes[defIdx])
{
    for (int i = 0; i < 4; i++)
    {
        if (gamerules.allowed_view_modes[i])
        {
            gamerules.default_view_mode = static_cast<CameraViewMode>(i);
            break;
        }
    }
}
ApplyGameRulesLocksToSettings();
}
void LoadHandsConfig()
{
hand_defs.clear();
std::ifstream file = OpenModConfig("hands.txt");
if (!file.is_open()) return;
HandAbilityDef cur;
bool inSection = false;
std::string line;
while (std::getline(file, line))
{
std::string t = TrimStr(line);
if (t.empty() || t[0] == '#' || t.compare(0, 2, "//") == 0) continue;
if (t == "[HAND]")
{
if (inSection && cur.item_id != 0)
{
hand_defs.push_back(cur);
}
cur = HandAbilityDef{};
inSection = true;
continue;
}
if (!inSection) continue;
size_t eqPos = t.find('=');
if (eqPos == std::string::npos) continue;
std::string key = TrimStr(t.substr(0, eqPos));
std::string val = TrimStr(t.substr(eqPos + 1));
std::istringstream vss(val);
if (key == "item_id") vss >> cur.item_id;
else if (key == "mob_attack_ref") vss >> cur.mob_id >> cur.mob_attack_slot;
else if (key == "is_mining_tool") { int v = 0; vss >> v; cur.is_mining_tool = (v != 0); }
else if (key == "cooldown_ticks") vss >> cur.cooldown_ticks;
else if (key == "heat_gain") vss >> cur.heat_gain;
else if (key == "heat_interval_ticks") vss >> cur.heat_interval_ticks;
else if (key == "heat_penalty_ticks") vss >> cur.heat_penalty_ticks;
else if (key == "energy_cost") vss >> cur.energy_cost;
else if (key == "energy_interval_ticks") vss >> cur.energy_interval_ticks;
else if (key == "overheat_effect") vss >> cur.overheat_effect.delta_hp >> cur.overheat_effect.delta_energy >> cur.overheat_effect.delta_heat;
else if (key == "ammo_item_id") vss >> cur.ammo_item_id;
else if (key == "ammo_consume_sec") vss >> cur.ammo_consume_sec;
else if (key == "durability_shots") vss >> cur.durability_shots;
else if (key == "durability_loss") vss >> cur.durability_loss;
else if (key == "model_idle") cur.model_idle = val;
else if (key == "model_fire") cur.model_fire = val;
else if (key == "model_face_fx") cur.model_face_fx = val;
else if (key == "sounds")
{
std::string s;
while (vss >> s && cur.sounds.size() < 3) cur.sounds.push_back(s);
}
}
if (inSection && cur.item_id != 0)
{
hand_defs.push_back(cur);
}
file.close();
}
void LoadModulesConfig()
{
module_defs.clear();
std::ifstream file = OpenModConfig("modules.txt");
if (!file.is_open()) return;
PassiveModuleDef cur;
bool inSection = false;
std::string line;
while (std::getline(file, line))
{
std::string t = TrimStr(line);
if (t.empty() || t[0] == '#' || t.compare(0, 2, "//") == 0) continue;
if (t == "[MODULE]")
{
if (inSection && cur.item_id != 0)
{
module_defs.push_back(cur);
}
cur = PassiveModuleDef{};
inSection = true;
continue;
}
if (!inSection) continue;
size_t eqPos = t.find('=');
if (eqPos == std::string::npos) continue;
std::string key = TrimStr(t.substr(0, eqPos));
std::string val = TrimStr(t.substr(eqPos + 1));
std::istringstream vss(val);
        if (key == "item_id") vss >> cur.item_id;
        else if (key == "cooldown_sec") vss >> cur.cooldown_sec;
        else if (key == "ammo_item_id") vss >> cur.ammo_item_id;
        else if (key == "ammo_consume_sec") vss >> cur.ammo_consume_sec;
        else if (key == "durability_uses") vss >> cur.durability_uses;
        else if (key == "durability_loss") vss >> cur.durability_loss;
        else if (key == "bonus_core_slots") vss >> cur.bonus_core_slots;
        else if (key == "bonus_hand_slots") vss >> cur.bonus_hand_slots;
        else if (key == "player_scale_mult") vss >> cur.player_scale_mult;
        else if (key == "max_equipped") vss >> cur.max_equipped;
        else if (key == "trigger")
        {
            std::string opStr;
            vss >> cur.trigger.case_id >> opStr >> cur.trigger.val1 >> cur.trigger.val2;
            cur.trigger.op = (!opStr.empty() && opStr[0] == '<') ? '<' : '>';
        }
        else if (key == "action")
        {
            vss >> cur.action.action_id >> cur.action.param1 >> cur.action.param2 >> cur.action.duration_sec;
        }
    }

    if (inSection && cur.item_id != 0)
    {
        module_defs.push_back(cur);
    }
    file.close();
}

static Color ParseThemeColor(std::istringstream& iss, Color fallback)
{
    int r = fallback.r, g = fallback.g, b = fallback.b, a = fallback.a;
    if (iss >> r >> g >> b)
    {
        if (!(iss >> a)) a = 255;
        return Color{
            (unsigned char)std::clamp(r, 0, 255),
            (unsigned char)std::clamp(g, 0, 255),
            (unsigned char)std::clamp(b, 0, 255),
            (unsigned char)std::clamp(a, 0, 255)
        };
    }
    return fallback;
}

void LoadUiThemeConfig()
{
    ui_theme = UiThemeConfig{};
    std::ifstream file = OpenModConfig("ui_theme.txt");
    if (file.is_open())
    {
        std::string line;
        while (std::getline(file, line))
        {
            std::string t = TrimStr(line);
            if (t.empty() || t[0] == '#' || t.compare(0, 2, "//") == 0) continue;

            size_t eqPos = t.find('=');
            if (eqPos == std::string::npos) continue;

            std::string key = TrimStr(t.substr(0, eqPos));
            std::string val = TrimStr(t.substr(eqPos + 1));
            if (key.empty() || val.empty()) continue;

            std::istringstream vss(val);
            if (key == "menu_title_text") ui_theme.menu_title_text = val;
            else if (key == "menu_title_image") ui_theme.menu_title_image = val;
            else if (key == "menu_bg_image") ui_theme.menu_bg_image = val;
            else if (key == "button_tex_normal") ui_theme.button_tex_normal = val;
            else if (key == "button_tex_hover") ui_theme.button_tex_hover = val;
            else if (key == "button_tex_disabled") ui_theme.button_tex_disabled = val;
            else if (key == "btn_text_normal") ui_theme.btn_text_normal = ParseThemeColor(vss, WHITE);
            else if (key == "btn_text_hover") ui_theme.btn_text_hover = ParseThemeColor(vss, GOLD);
            else if (key == "btn_text_disabled") ui_theme.btn_text_disabled = ParseThemeColor(vss, GRAY);
            else if (key == "inv_bg_tex") ui_theme.inv_bg_tex = val;
            else if (key == "hotbar_bg_tex") ui_theme.hotbar_bg_tex = val;
            else if (key == "equip_panel_bg") ui_theme.equip_panel_bg = val;
            else if (key == "equip_tab_btn_tex") ui_theme.equip_tab_btn_tex = val;
            else if (key == "equip_core_ring_tex") ui_theme.equip_core_ring_tex = val;
            else if (key == "equip_module_slot_tex") ui_theme.equip_module_slot_tex = val;
            else if (key == "equip_hand_slot_tex") ui_theme.equip_hand_slot_tex = val;
            else if (key == "equip_bind_slot_tex") ui_theme.equip_bind_slot_tex = val;
            else if (key == "equip_ammo_panel_bg") ui_theme.equip_ammo_panel_bg = val;
            else if (key == "equip_ammo_slot_tex") ui_theme.equip_ammo_slot_tex = val;
        }
        file.close();
    }

    if (IsWindowReady())
    {
        ui_theme.tex_menu_title = LoadThemeTextureSafe(ui_theme.menu_title_image);
        ui_theme.tex_menu_bg = LoadThemeTextureSafe(ui_theme.menu_bg_image);
        ui_theme.tex_btn_normal = LoadThemeTextureSafe(ui_theme.button_tex_normal);
        ui_theme.tex_btn_hover = LoadThemeTextureSafe(ui_theme.button_tex_hover);
        ui_theme.tex_btn_disabled = LoadThemeTextureSafe(ui_theme.button_tex_disabled);

        ui_theme.tex_inv_bg = LoadThemeTextureSafe(ui_theme.inv_bg_tex);
        ui_theme.tex_hotbar_bg = LoadThemeTextureSafe(ui_theme.hotbar_bg_tex);
        ui_theme.tex_equip_panel_bg = LoadThemeTextureSafe(ui_theme.equip_panel_bg);
        ui_theme.tex_equip_tab_btn = LoadThemeTextureSafe(ui_theme.equip_tab_btn_tex);
        ui_theme.tex_equip_core_ring = LoadThemeTextureSafe(ui_theme.equip_core_ring_tex);
        ui_theme.tex_equip_module_slot = LoadThemeTextureSafe(ui_theme.equip_module_slot_tex);
        ui_theme.tex_equip_hand_slot = LoadThemeTextureSafe(ui_theme.equip_hand_slot_tex);
        ui_theme.tex_equip_bind_slot = LoadThemeTextureSafe(ui_theme.equip_bind_slot_tex);
        ui_theme.tex_equip_ammo_panel_bg = LoadThemeTextureSafe(ui_theme.equip_ammo_panel_bg);
        ui_theme.tex_equip_ammo_slot = LoadThemeTextureSafe(ui_theme.equip_ammo_slot_tex);
    }
}

void ReloadEquipmentConfigs()
{
    UnloadEquipmentResources();
    LoadGameRulesConfig();
    LoadHandsConfig();
    LoadModulesConfig();
    LoadUiThemeConfig();
}
void PlayerEquipmentSystem::InitFromGameRules()
{
    base_core_slot_count = std::max(1, gamerules.start_core_slots);
    base_hand_slot_count = std::max(1, gamerules.start_hand_slots);
    ResizeSlots(base_core_slot_count, base_hand_slot_count, nullptr);
    active_buffs.clear();
    RecalculateConstantModules(nullptr);
}

void PlayerEquipmentSystem::ResizeSlots(int newCoreCount, int newHandCount, std::vector<slot>* outOverflow)
{
    int clampedCore = std::max(1, newCoreCount);
    int clampedHand = std::max(1, newHandCount);

    if (outOverflow != nullptr)
    {
        for (size_t i = (size_t)clampedCore; i < core_slots.size(); i++)
        {
            if (core_slots[i].item.id != 0 && core_slots[i].item.predmet > 0)
            {
                outOverflow->push_back(core_slots[i].item);
                core_slots[i].item = { 0, 0 };
            }
        }
        for (size_t h = (size_t)clampedHand; h < hand_slots.size(); h++)
        {
            if (hand_slots[h].item.id != 0 && hand_slots[h].item.predmet > 0)
            {
                outOverflow->push_back(hand_slots[h].item);
                hand_slots[h].item = { 0, 0 };
            }
        }
    }

    core_slot_count = clampedCore;
    hand_slot_count = clampedHand;

    core_slots.resize((size_t)core_slot_count);
    size_t prevHandSize = hand_slots.size();
    hand_slots.resize((size_t)hand_slot_count);

    // Дефолтные бинды для первых 2 рук (ЛКМ и ПКМ), если слот пустой
    if (prevHandSize == 0 && hand_slot_count >= 1 && hand_slots[0].bind.code < 0)
    {
        hand_slots[0].bind = { MOUSE_BUTTON_LEFT, true };
    }
    if (prevHandSize <= 1 && hand_slot_count >= 2 && hand_slots[1].bind.code < 0)
    {
        hand_slots[1].bind = { MOUSE_BUTTON_RIGHT, true };
    }
}
bool PlayerEquipmentSystem::IsCoreItemValid(unsigned itemId) const
{
if (itemId == 0) return false;
for (size_t i = 0; i < module_defs.size(); i++)
{
if (module_defs[i].item_id == itemId) return true;
}
return false;
}
bool PlayerEquipmentSystem::IsHandItemValid(unsigned itemId) const
{
    if (itemId == 0) return false;
    for (size_t i = 0; i < hand_defs.size(); i++)
    {
        if (hand_defs[i].item_id == itemId) return true;
    }
    return false;
}

int PlayerEquipmentSystem::CountEquippedModuleId(unsigned itemId) const
{
    if (itemId == 0) return 0;
    int cnt = 0;
    for (size_t i = 0; i < core_slots.size(); i++)
    {
        if ((unsigned)core_slots[i].item.id == itemId && core_slots[i].item.predmet > 0)
        {
            cnt++;
        }
    }
    return cnt;
}

bool PlayerEquipmentSystem::CanEquipModuleItem(unsigned itemId, unsigned replacingItemId) const
{
    if (!IsCoreItemValid(itemId)) return false;

    int limit = 0;
    for (size_t i = 0; i < module_defs.size(); i++)
    {
        if (module_defs[i].item_id == itemId && module_defs[i].max_equipped > 0)
        {
            if (limit == 0 || module_defs[i].max_equipped < limit)
            {
                limit = module_defs[i].max_equipped;
            }
        }
    }
    if (limit <= 0) return true;

    int curEquipped = CountEquippedModuleId(itemId);
    if (replacingItemId == itemId && curEquipped > 0) curEquipped--;
    return curEquipped < limit;
}
int PlayerEquipmentSystem::FindHandDefIndices(unsigned itemId, std::vector<size_t>& outIndices) const
{
outIndices.clear();
if (itemId == 0) return 0;
for (size_t i = 0; i < hand_defs.size(); i++)
{
if (hand_defs[i].item_id == itemId) outIndices.push_back(i);
}
return (int)outIndices.size();
}
int PlayerEquipmentSystem::FindModuleDefIndices(unsigned itemId, std::vector<size_t>& outIndices) const
{
outIndices.clear();
if (itemId == 0) return 0;
for (size_t i = 0; i < module_defs.size(); i++)
{
if (module_defs[i].item_id == itemId) outIndices.push_back(i);
}
return (int)outIndices.size();
}
void PlayerEquipmentSystem::SyncAmmoSlotsWithEquipment(std::vector<slot>& overflowDrops)
{
    std::vector<unsigned> neededAmmoIds;
auto pushUniqueAmmo = [&](unsigned ammoId) {
if (ammoId == 0) return;
if (std::find(neededAmmoIds.begin(), neededAmmoIds.end(), ammoId) == neededAmmoIds.end())
{
neededAmmoIds.push_back(ammoId);
}
};
for (size_t i = 0; i < hand_slots.size(); i++)
{
if (hand_slots[i].item.id == 0 || hand_slots[i].item.predmet == 0) continue;
for (size_t d = 0; d < hand_defs.size(); d++)
{
if (hand_defs[d].item_id == (unsigned)hand_slots[i].item.id)
{
pushUniqueAmmo(hand_defs[d].ammo_item_id);
}
}
}
for (size_t i = 0; i < core_slots.size(); i++)
{
if (core_slots[i].item.id == 0 || core_slots[i].item.predmet == 0) continue;
for (size_t d = 0; d < module_defs.size(); d++)
{
if (module_defs[d].item_id == (unsigned)core_slots[i].item.id)
{
pushUniqueAmmo(module_defs[d].ammo_item_id);
}
}
}
// Возвращаем предметы из слотов боеприпасов, которые больше не требуются
for (size_t i = 0; i < ammo_slots.size(); i++)
{
if (ammo_slots[i].stored.id != 0 && ammo_slots[i].stored.predmet > 0)
{
bool stillNeeded = (std::find(neededAmmoIds.begin(), neededAmmoIds.end(), ammo_slots[i].required_item_id) != neededAmmoIds.end());
if (!stillNeeded)
{
overflowDrops.push_back(ammo_slots[i].stored);
ammo_slots[i].stored = { 0, 0 };
}
}
}
    std::vector<AmmoReserveSlot> nextAmmoSlots;
    nextAmmoSlots.reserve(neededAmmoIds.size());
for (unsigned reqId : neededAmmoIds)
{
AmmoReserveSlot entry;
entry.required_item_id = reqId;
for (size_t oldIdx = 0; oldIdx < ammo_slots.size(); oldIdx++)
{
if (ammo_slots[oldIdx].required_item_id == reqId && ammo_slots[oldIdx].stored.predmet > 0)
{
entry.stored = ammo_slots[oldIdx].stored;
ammo_slots[oldIdx].stored = { 0, 0 };
break;
}
}
nextAmmoSlots.push_back(entry);
}
ammo_slots = std::move(nextAmmoSlots);
}
bool PlayerEquipmentSystem::ConsumeAmmo(unsigned ammoItemId, unsigned count)
{
if (ammoItemId == 0 || count == 0) return true;
for (size_t i = 0; i < ammo_slots.size(); i++)
{
if (ammo_slots[i].required_item_id == ammoItemId &&
(unsigned)ammo_slots[i].stored.id == ammoItemId &&
(unsigned)ammo_slots[i].stored.predmet >= count)
{
ammo_slots[i].stored.predmet -= (uint16_t)count;
if (ammo_slots[i].stored.predmet == 0) ammo_slots[i].stored.id = 0;
return true;
}
}
return false;
}
void PlayerEquipmentSystem::RecalculateConstantModules(std::vector<slot>* outOverflow)
{
    // Повторяем до стабилизации: если снятие крайнего модуля убрало слот с другим модулем-расширителем, пересчитаем ещё раз
    for (int pass = 0; pass < 4; pass++)
    {
        bonus_max_hp = 0;
        bonus_max_energy = 0;
        bonus_speed_mult = 0.0f;
        bonus_damage_mult = 0.0f;
        bonus_craft_speed_mult = 0.0f;
        bonus_player_scale_mult = 0.0f;

        int extraCoreSlots = 0;
        int extraHandSlots = 0;

        // 1. Постоянные модули и пассивные модификаторы слотов/масштаба
        for (size_t i = 0; i < core_slots.size(); i++)
        {
            EquippedCoreSlot& cs = core_slots[i];
            if (cs.item.id == 0 || cs.item.predmet == 0)
            {
                cs.constant_applied = false;
                continue;
            }

            for (size_t d = 0; d < module_defs.size(); d++)
            {
                const PassiveModuleDef& def = module_defs[d];
                if (def.item_id != (unsigned)cs.item.id) continue;

                extraCoreSlots += def.bonus_core_slots;
                extraHandSlots += def.bonus_hand_slots;
                bonus_player_scale_mult += def.player_scale_mult;

                if (def.trigger.case_id != 0) continue;

                if (def.ammo_item_id != 0 && def.ammo_consume_sec <= 0.0f)
                {
                    bool hasAmmo = false;
                    for (const auto& am : ammo_slots)
                    {
                        if (am.required_item_id == def.ammo_item_id && am.stored.predmet > 0) { hasAmmo = true; break; }
                    }
                    if (!hasAmmo) continue;
                }

                switch (def.action.action_id)
                {
                    case 5: bonus_max_hp += (int)std::round(def.action.param1); break;
                    case 6: bonus_max_energy += (int)std::round(def.action.param1); break;
                    case 7: bonus_speed_mult += def.action.param1; break;
                    case 8: bonus_damage_mult += def.action.param1; break;
                    case 9: bonus_craft_speed_mult += def.action.param1; break;
                    default: break;
                }
                cs.constant_applied = true;
            }
        }

        // 2. Активные временные баффы (duration_sec > 0)
        for (size_t b = 0; b < active_buffs.size(); b++)
        {
            const ActiveTimedBuff& bf = active_buffs[b];
            switch (bf.action_id)
            {
                case 5: bonus_max_hp += (int)std::round(bf.value); break;
                case 6: bonus_max_energy += (int)std::round(bf.value); break;
                case 7: bonus_speed_mult += bf.value; break;
                case 8: bonus_damage_mult += bf.value; break;
                case 9: bonus_craft_speed_mult += bf.value; break;
                default: break;
            }
        }

        int targetCoreCount = std::max(1, base_core_slot_count + extraCoreSlots);
        int targetHandCount = std::max(1, base_hand_slot_count + extraHandSlots);
        if (targetCoreCount != core_slot_count || targetHandCount != hand_slot_count)
        {
            ResizeSlots(targetCoreCount, targetHandCount, outOverflow);
        }
        else
        {
            break;
        }
    }
}
void PlayerEquipmentSystem::UpdateTimedBuffs(float dt)
{
bool changed = false;
for (int i = (int)active_buffs.size() - 1; i >= 0; i--)
{
active_buffs[i].remaining_sec -= dt;
if (active_buffs[i].remaining_sec <= 0.0f)
{
active_buffs.erase(active_buffs.begin() + i);
changed = true;
}
}
for (size_t i = 0; i < core_slots.size(); i++)
{
if (core_slots[i].cooldown_timer > 0.0f)
{
core_slots[i].cooldown_timer = std::max(0.0f, core_slots[i].cooldown_timer - dt);
}
}
if (changed)
{
RecalculateConstantModules();
}
}
static bool EvalCompareOp(float actual, char op, float target)
{
return (op == '<') ? (actual < target) : (actual > target);
}
void PlayerEquipmentSystem::NotifyEvent(EquipTriggerEvent ev,
    int& hp, int maxHp,
    int& energy, int maxEnergy,
    int& heat, int maxHeat,
    int damageTaken,
    const Vector3& playerPos,
    const Vector3& lookDir,
    const std::vector<MobInstance>& activeMobs,
    bool hasCraftQueue,
    unsigned activeCraftItemId,
    std::vector<EquipmentActionOutput>& outActions)
{
if (core_slots.empty() || module_defs.empty()) return;
int requiredCaseId = -1;
switch (ev)
{
case EquipTriggerEvent::ON_CORE_CHANGED:      RecalculateConstantModules(); return;
case EquipTriggerEvent::ON_HP_CHANGED:        requiredCaseId = 1; break;
case EquipTriggerEvent::ON_ENERGY_CHANGED:    requiredCaseId = 2; break;
case EquipTriggerEvent::ON_HEAT_CHANGED:      requiredCaseId = 3; break;
case EquipTriggerEvent::ON_DAMAGE_TAKEN:      requiredCaseId = 4; break;
case EquipTriggerEvent::ON_ENEMY_NEARBY_TICK: requiredCaseId = 5; break;
case EquipTriggerEvent::ON_KILL_MOB:
case EquipTriggerEvent::ON_DESTROY_OBJECT:    requiredCaseId = 6; break;
case EquipTriggerEvent::ON_CRAFT_QUEUE_TICK:  requiredCaseId = 7; break;
}
for (size_t s = 0; s < core_slots.size(); s++)
{
EquippedCoreSlot& cs = core_slots[s];
if (cs.item.id == 0 || cs.item.predmet == 0) continue;
if (cs.cooldown_timer > 0.0f) continue;
for (size_t d = 0; d < module_defs.size(); d++)
{
const PassiveModuleDef& def = module_defs[d];
if (def.item_id != (unsigned)cs.item.id) continue;
if (def.trigger.case_id != requiredCaseId) continue;
bool triggered = false;
switch (requiredCaseId)
{
case 1:
{
float pct = (maxHp > 0) ? ((float)hp * 100.0f / (float)maxHp) : 0.0f;
triggered = EvalCompareOp(pct, def.trigger.op, def.trigger.val1);
break;
}
case 2:
{
float pct = (maxEnergy > 0) ? ((float)energy * 100.0f / (float)maxEnergy) : 0.0f;
triggered = EvalCompareOp(pct, def.trigger.op, def.trigger.val1);
break;
}
case 3:
{
float pct = (maxHeat > 0) ? ((float)heat * 100.0f / (float)maxHeat) : 0.0f;
triggered = EvalCompareOp(pct, def.trigger.op, def.trigger.val1);
break;
}
case 4:
{
triggered = EvalCompareOp((float)damageTaken, def.trigger.op, def.trigger.val1);
break;
}
case 5:
{
int targetMobId = (int)std::round(def.trigger.val1);
float radiusSq = def.trigger.val2 * def.trigger.val2;
for (size_t m = 0; m < activeMobs.size(); m++)
{
if (activeMobs[m].hp <= 0) continue;
if (targetMobId != 0 && activeMobs[m].type_id != targetMobId) continue;
if (Vector3DistanceSqr(playerPos, activeMobs[m].pos) <= radiusSq)
{
triggered = true;
break;
}
}
break;
}
case 6:
{
int mode = (int)std::round(def.trigger.val1);
if (mode == 1 && ev == EquipTriggerEvent::ON_KILL_MOB) triggered = true;
else if (mode == 2 && ev == EquipTriggerEvent::ON_DESTROY_OBJECT) triggered = true;
break;
}
case 7:
{
if (hasCraftQueue)
{
unsigned reqCraftId = (unsigned)std::max(0.0f, def.trigger.val1);
if (reqCraftId == 0 || reqCraftId == activeCraftItemId) triggered = true;
}
break;
}
default: break;
}
if (!triggered) continue;
// Расход боеприпаса, если требуется
if (def.ammo_item_id != 0)
{
if (!ConsumeAmmo(def.ammo_item_id, 1)) continue;
}
// Применяем действие модуля
switch (def.action.action_id)
{
case 1:
{
EquipmentActionOutput actOut;
actOut.fired_mob_attack = true;
actOut.mob_id = (int)std::round(def.action.param1);
actOut.attack_slot = std::clamp((int)std::round(def.action.param2), 1, 3);
actOut.origin = playerPos;
actOut.direction = lookDir;
outActions.push_back(actOut);
break;
}
case 2:
hp = std::clamp(hp + (int)std::round(def.action.param1), 0, maxHp);
break;
case 3:
energy = std::clamp(energy + (int)std::round(def.action.param1), 0, maxEnergy);
break;
case 4:
heat = std::max(0, heat + (int)std::round(def.action.param1));
break;
case 5:
case 6:
case 7:
case 8:
case 9:
{
if (def.action.duration_sec > 0.0f)
{
ActiveTimedBuff buff;
buff.action_id = def.action.action_id;
buff.value = def.action.param1;
buff.remaining_sec = def.action.duration_sec;
active_buffs.push_back(buff);
RecalculateConstantModules();
}
break;
}
default: break;
}
cs.cooldown_timer = std::max(0.0f, def.cooldown_sec);
if (def.durability_uses > 0)
{
cs.uses_accum++;
if (cs.uses_accum >= def.durability_uses)
{
cs.uses_accum = 0;
int loss = std::max(1, def.durability_loss);
if ((int)cs.item.predmet <= loss) cs.item = { 0, 0 };
else cs.item.predmet -= (uint16_t)loss;
std::vector<slot> durOverflow;
RecalculateConstantModules(&durOverflow);
SyncAmmoSlotsWithEquipment(durOverflow);
for (const slot& ov : durOverflow)
{
if (ov.id != 0 && ov.predmet > 0) droped.push_back(drop(playerPos, ov));
}
}
}
break;
}
}
}
void PlayerEquipmentSystem::UpdatePanelAnimation(float dt)
{
float target = panel_open ? 1.0f : 0.0f;
float speed = 1.0f / 0.25f; // строго 0.25 сек на полное открытие/закрытие
if (panel_anim_t < target)
{
panel_anim_t = std::min(target, panel_anim_t + dt * speed);
}
else if (panel_anim_t > target)
{
panel_anim_t = std::max(target, panel_anim_t - dt * speed);
}
}
static const char* FormatEquipBindShort(const KeyBindSlot& b)
{
if (b.code < 0) return "[ --- ]";
if (b.is_mouse)
{
switch (b.code)
{
case MOUSE_BUTTON_LEFT:     return "ЛКМ";
case MOUSE_BUTTON_RIGHT:    return "ПКМ";
case MOUSE_BUTTON_MIDDLE:   return "СКМ";
case MOUSE_BUTTON_SIDE:     return "Мышь 4";
case MOUSE_BUTTON_EXTRA:    return "Мышь 5";
case MOUSE_WHEEL_UP_CODE:   return "Скролл+";
case MOUSE_WHEEL_DOWN_CODE: return "Скролл-";
default: return TextFormat("M#%d", b.code);
}
}
if (b.code == KEY_SPACE) return "Пробел";
if (b.code == KEY_LEFT_SHIFT) return "L-Shift";
if (b.code == KEY_LEFT_CONTROL) return "L-Ctrl";
if (b.code == KEY_LEFT_ALT) return "L-Alt";
if (b.code >= 32 && b.code <= 126) return TextFormat("%c", (char)b.code);
return TextFormat("K#%d", b.code);
}
static void DrawEquipSlotBox(Rectangle r, const slot& s, unsigned ghostItemId, const char* tag, Color borderCol, float uiScale, Texture2D slotBgTex = { 0 })
{
    Vector2 mouse = GetMousePosition();
    bool hover = CheckCollisionPointRec(mouse, r);

    if (slotBgTex.id != 0)
    {
        DrawTexturePro(slotBgTex, { 0, 0, (float)slotBgTex.width, (float)slotBgTex.height }, r, { 0, 0 }, 0.0f, hover ? Color{ 255, 245, 210, 255 } : WHITE);
        if (hover) DrawRectangleLinesEx(r, 2.0f, GOLD);
    }
    else
    {
        DrawRectangleRec(r, hover ? Color{ 34, 48, 72, 240 } : Color{ 18, 24, 36, 235 });
        DrawRectangleLinesEx(r, hover ? 2.2f : 1.5f, hover ? GOLD : borderCol);
    }
unsigned drawId = (s.predmet > 0 && s.id != 0) ? (unsigned)s.id : ghostItemId;
float alpha = (s.predmet > 0 && s.id != 0) ? 1.0f : 0.32f;
if (drawId != 0)
{
if (hover && s.predmet > 0) hovered_tooltip_item_id = drawId;
if (drawId < item_textures.size() && item_textures[drawId].id != 0)
{
Texture2D tex = item_textures[drawId];
DrawTexturePro(tex, { 0, 0, (float)tex.width, (float)tex.height },
{ r.x + 3.0f * uiScale, r.y + 3.0f * uiScale, r.width - 6.0f * uiScale, r.height - 6.0f * uiScale },
{ 0, 0 }, 0.0f, Fade(WHITE, alpha));
}
else
{
DrawTextRu(TextFormat("#%u", drawId), (int)(r.x + 6 * uiScale), (int)(r.y + 10 * uiScale),
std::max(10, (int)(16 * uiScale)), Fade(WHITE, alpha));
}
}
if (s.predmet > 0 && s.id != 0)
{
int cntFont = std::max(9, (int)(14 * uiScale));
DrawTextRu(TextFormat("x%u", (unsigned)s.predmet), (int)(r.x + 4 * uiScale), (int)(r.y + r.height - cntFont - 2), cntFont, LIGHTGRAY);
}
else if (tag != nullptr && tag[0] != '\0')
{
int tagFont = std::max(8, (int)(11 * uiScale));
DrawTextRu(tag, (int)(r.x + 4 * uiScale), (int)(r.y + 4 * uiScale), tagFont, GRAY);
}
}
void PlayerEquipmentSystem::DrawEquipmentPanel(float tabTopY, slot& draggedItem, bool& isDragging, int& dragSourceIdx,
    std::array<slot, 40>& backpack, Vector3 dropPos)
{
    if (panel_anim_t <= 0.01f)
    {
        rebinding_hand_idx = -1;
        return;
    }

    float uiScale = std::min((float)GetScreenWidth() / 1920.0f, (float)GetScreenHeight() / 1080.0f);
    if (uiScale < 0.45f) uiScale = 0.45f;

    int sw = GetScreenWidth();
    float panelW = std::min((float)sw - 40.0f, 920.0f * uiScale);
    float panelX = ((float)sw - panelW) * 0.5f;

    float panelTop = 16.0f;
    float panelBottom = std::max(panelTop + 140.0f, tabTopY - 8.0f);
    float fullPanelH = panelBottom - panelTop;
    float panelY = Lerp(panelTop - fullPanelH - 20.0f, panelTop, panel_anim_t);
    float panelH = fullPanelH;

    Rectangle bgRect = { panelX, panelY, panelW, panelH };
    if (ui_theme.tex_equip_panel_bg.id != 0)
    {
        DrawTexturePro(ui_theme.tex_equip_panel_bg,
                       { 0, 0, (float)ui_theme.tex_equip_panel_bg.width, (float)ui_theme.tex_equip_panel_bg.height },
                       bgRect, { 0, 0 }, 0.0f, WHITE);
    }
    else
    {
        DrawRectangleRec(bgRect, Color{ 12, 16, 26, 245 });
        DrawRectangleLinesEx(bgRect, 2.0f, SKYBLUE);
    }
    DrawTextRu("ЯДРО МОДУЛЕЙ И КОЛЬЦО РУК", (int)(panelX + 20.0f * uiScale), (int)(panelY + 12.0f * uiScale),
               std::max(13, (int)(20.0f * uiScale)), GOLD);
// Перехват нажатия при переназначении клавиши руки
if (rebinding_hand_idx >= 0 && rebinding_hand_idx < (int)hand_slots.size())
{
if (rebind_just_started)
{
rebind_just_started = false;
}
else
{
bool captured = false;
int key = GetKeyPressed();
if (key != 0)
{
if (key == KEY_ESCAPE) hand_slots[rebinding_hand_idx].bind = { -1, false };
else hand_slots[rebinding_hand_idx].bind = { key, false };
captured = true;
}
if (!captured)
{
for (int mb = 0; mb <= 6; mb++)
{
if (IsMouseButtonPressed(mb))
{
hand_slots[rebinding_hand_idx].bind = { mb, true };
captured = true;
break;
}
}
}
if (!captured)
{
float wh = GetMouseWheelMove();
if (wh > 0.0f) { hand_slots[rebinding_hand_idx].bind = { MOUSE_WHEEL_UP_CODE, true }; captured = true; }
else if (wh < 0.0f) { hand_slots[rebinding_hand_idx].bind = { MOUSE_WHEEL_DOWN_CODE, true }; captured = true; }
}
if (captured) rebinding_hand_idx = -1;
}
}
Vector2 mouse = GetMousePosition();
float slotSz = std::max(34.0f, 52.0f * uiScale);
float slotGap = 8.0f * uiScale;
float step = slotSz + slotGap;
// Центр схемы (немного левее, чтобы справа поместились слоты боеприпасов)
Vector2 center = { panelX + panelW * 0.42f, panelY + panelH * 0.52f };
// 1. Рассчитываем позиции слотов ядра модулей и динамический радиус круга R_core
std::vector<Vector2> coreCenters((size_t)core_slot_count);
float maxDistFromCenter = slotSz * 0.5f;
if (core_slot_count == 1)
{
coreCenters[0] = center;
maxDistFromCenter = slotSz * 0.65f;
}
else if (core_slot_count == 2)
{
    coreCenters[0] = { center.x - step * 0.5f, center.y };
    coreCenters[1] = { center.x + step * 0.5f, center.y };
}
else if (core_slot_count == 3)
{
    // Пирамидка 1 + 2
    coreCenters[0] = { center.x, center.y - step * 0.5f };
    coreCenters[1] = { center.x - step * 0.5f, center.y + step * 0.5f };
    coreCenters[2] = { center.x + step * 0.5f, center.y + step * 0.5f };
}
else
{
// Симметричная плотная сетка по строкам внутри круга
int cols = (int)std::ceil(std::sqrt((double)core_slot_count));
int rows = (int)std::ceil((double)core_slot_count / (double)cols);
int idx = 0;
for (int r = 0; r < rows && idx < core_slot_count; r++)
{
int itemsInRow = std::min(cols, core_slot_count - idx);
float rowY = center.y + ((float)r - (float)(rows - 1) * 0.5f) * step;
for (int c = 0; c < itemsInRow; c++)
{
float colX = center.x + ((float)c - (float)(itemsInRow - 1) * 0.5f) * step;
coreCenters[idx++] = { colX, rowY };
}
}
}
for (int i = 0; i < core_slot_count; i++)
{
float dx = std::fabs(coreCenters[i].x - center.x) + slotSz * 0.5f;
float dy = std::fabs(coreCenters[i].y - center.y) + slotSz * 0.5f;
float cornerDist = std::sqrt(dx * dx + dy * dy);
if (cornerDist > maxDistFromCenter) maxDistFromCenter = cornerDist;
}
float rCore = maxDistFromCenter + 12.0f * uiScale;
float rHands = rCore * 1.5f + slotSz * 0.42f;
// Ограничиваем радиус, чтобы кольцо рук и кнопки биндов не вылезали за границы панели
float maxAllowedR = (panelH * 0.48f) - slotSz - 26.0f * uiScale;
if (rHands > maxAllowedR && maxAllowedR > 36.0f)
{
    float scaleDown = maxAllowedR / rHands;
    rCore *= scaleDown;
    rHands = maxAllowedR;
}
    // Рисуем орбиту рук и круг ядра модулей
    DrawCircleLines((int)center.x, (int)center.y, rHands, Fade(GOLD, 0.35f));
    if (ui_theme.tex_equip_core_ring.id != 0)
    {
        Rectangle coreRect = { center.x - rCore, center.y - rCore, rCore * 2.0f, rCore * 2.0f };
        DrawTexturePro(ui_theme.tex_equip_core_ring,
                       { 0, 0, (float)ui_theme.tex_equip_core_ring.width, (float)ui_theme.tex_equip_core_ring.height },
                       coreRect, { 0, 0 }, 0.0f, WHITE);
    }
    else
    {
        DrawCircleV(center, rCore, Color{ 20, 30, 48, 220 });
        DrawCircleLines((int)center.x, (int)center.y, rCore, SKYBLUE);
    }

    std::vector<slot> overflowDrops;
    bool equipChanged = false;

    // 2. Отрисовка и взаимодействие со слотами ЯДРА МОДУЛЕЙ
    for (int i = 0; i < core_slot_count; i++)
    {
        Rectangle r = { coreCenters[i].x - slotSz * 0.5f, coreCenters[i].y - slotSz * 0.5f, slotSz, slotSz };
        DrawEquipSlotBox(r, core_slots[i].item, 0, "МОД", SKYBLUE, uiScale, ui_theme.tex_equip_module_slot);

        if (rebinding_hand_idx == -1 && CheckCollisionPointRec(mouse, r))
        {
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !isDragging && core_slots[i].item.predmet > 0)
            {
                isDragging = true;
                dragSourceIdx = -100 - i;
                draggedItem = core_slots[i].item;
                core_slots[i].item = { 0, 0 };
                equipChanged = true;
            }
            else if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT) && isDragging && draggedItem.predmet > 0)
            {
                unsigned replacingId = (core_slots[i].item.predmet > 0) ? (unsigned)core_slots[i].item.id : 0u;
                if (CanEquipModuleItem((unsigned)draggedItem.id, replacingId))
                {
                    if (core_slots[i].item.predmet == 0)
                    {
                        core_slots[i].item = draggedItem;
                        draggedItem = { 0, 0 };
                        isDragging = false;
                        dragSourceIdx = -1;
                        equipChanged = true;
                    }
                    else if (core_slots[i].item.id == draggedItem.id)
                    {
                        unsigned maxSt = GetItemMaxStack((unsigned)draggedItem.id);
                        unsigned total = (unsigned)core_slots[i].item.predmet + (unsigned)draggedItem.predmet;
                        if (total <= maxSt)
                        {
                            core_slots[i].item.predmet = (uint16_t)total;
                            draggedItem = { 0, 0 };
                            isDragging = false;
                            dragSourceIdx = -1;
                        }
                        else
                        {
                            core_slots[i].item.predmet = (uint16_t)maxSt;
                            draggedItem.predmet = (uint16_t)(total - maxSt);
                        }
                        equipChanged = true;
                    }
                    else
                    {
                        std::swap(core_slots[i].item, draggedItem);
                        equipChanged = true;
                    }
                }
            }
        }
    }

// 3. Отрисовка и взаимодействие с КОЛЬЦОМ АКТИВНЫХ РУК
for (int h = 0; h < hand_slot_count; h++)
{
float angleRad = PI; // 1 рука -> строго слева (180 градусов)
if (hand_slot_count == 2)
{
angleRad = (h == 0) ? PI : 0.0f; // 2 руки -> зеркально слева и справа
}
else if (hand_slot_count >= 3)
{
// Равномерно по окружности, начиная сверху (-90 градусов)
angleRad = -PI * 0.5f + (2.0f * PI * (float)h) / (float)hand_slot_count;
}
Vector2 hPos = {
center.x + std::cos(angleRad) * rHands,
center.y + std::sin(angleRad) * rHands
};
        DrawLineEx(center, hPos, 1.5f, Fade(GOLD, 0.25f));

        Rectangle hr = { hPos.x - slotSz * 0.5f, hPos.y - slotSz * 0.5f, slotSz, slotSz };
        DrawEquipSlotBox(hr, hand_slots[h].item, 0, TextFormat("РУКА %d", h + 1), GOLD, uiScale, ui_theme.tex_equip_hand_slot);

        // Кнопка назначения клавиши под слотом руки
        float bindW = std::max(58.0f, 74.0f * uiScale);
        float bindH = std::max(18.0f, 22.0f * uiScale);
        Rectangle bindRect = { hPos.x - bindW * 0.5f, hr.y + hr.height + 3.0f * uiScale, bindW, bindH };
        bool isWaitingBind = (rebinding_hand_idx == h);
        bool hoverBind = (rebinding_hand_idx == -1) && CheckCollisionPointRec(mouse, bindRect);

        if (ui_theme.tex_equip_bind_slot.id != 0)
        {
            DrawTexturePro(ui_theme.tex_equip_bind_slot,
                           { 0, 0, (float)ui_theme.tex_equip_bind_slot.width, (float)ui_theme.tex_equip_bind_slot.height },
                           bindRect, { 0, 0 }, 0.0f, isWaitingBind ? GOLD : (hoverBind ? SKYBLUE : WHITE));
        }
        else
        {
            DrawRectangleRec(bindRect, isWaitingBind ? Fade(GOLD, 0.35f) : (hoverBind ? Color{ 28, 42, 66, 245 } : Color{ 16, 20, 30, 235 }));
            DrawRectangleLinesEx(bindRect, 1.2f, isWaitingBind ? GOLD : (hoverBind ? SKYBLUE : GRAY));
        }
const char* bLabel = isWaitingBind ? "Нажмите..." : FormatEquipBindShort(hand_slots[h].bind);
DrawTextRu(bLabel, (int)(bindRect.x + 5 * uiScale), (int)(bindRect.y + 3 * uiScale),
std::max(9, (int)(13 * uiScale)), isWaitingBind ? GOLD : WHITE);
if (hoverBind && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
{
rebinding_hand_idx = h;
rebind_just_started = true;
}
else if (hoverBind && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))
{
hand_slots[h].bind = { -1, false };
}
// Drag & Drop предмета руки
if (rebinding_hand_idx == -1 && CheckCollisionPointRec(mouse, hr))
{
if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !isDragging && hand_slots[h].item.predmet > 0)
{
isDragging = true;
dragSourceIdx = -200 - h;
draggedItem = hand_slots[h].item;
hand_slots[h].item = { 0, 0 };
equipChanged = true;
}
else if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT) && isDragging && draggedItem.predmet > 0)
{
if (IsHandItemValid((unsigned)draggedItem.id))
{
if (hand_slots[h].item.predmet == 0)
{
hand_slots[h].item = draggedItem;
draggedItem = { 0, 0 };
isDragging = false;
dragSourceIdx = -1;
equipChanged = true;
}
else if (hand_slots[h].item.id == draggedItem.id)
{
unsigned maxSt = GetItemMaxStack((unsigned)draggedItem.id);
unsigned total = (unsigned)hand_slots[h].item.predmet + (unsigned)draggedItem.predmet;
if (total <= maxSt)
{
hand_slots[h].item.predmet = (uint16_t)total;
draggedItem = { 0, 0 };
isDragging = false;
dragSourceIdx = -1;
}
else
{
hand_slots[h].item.predmet = (uint16_t)maxSt;
draggedItem.predmet = (uint16_t)(total - maxSt);
}
equipChanged = true;
}
else
{
std::swap(hand_slots[h].item, draggedItem);
equipChanged = true;
}
}
}
}
}
    if (equipChanged)
    {
        RecalculateConstantModules(&overflowDrops);
        SyncAmmoSlotsWithEquipment(overflowDrops);
    }

    // 4. Сбоку справа: СЛОТЫ БОЕПРИПАСОВ / РАСХОДНИКОВ для вставленных рук и модулей
    float ammoColX = panelX + panelW - 155.0f * uiScale;
    float ammoStartY = panelY + 56.0f * uiScale;
    if (ui_theme.tex_equip_ammo_panel_bg.id != 0)
    {
        Rectangle ammoBg = { ammoColX - 24.0f * uiScale, ammoStartY - 30.0f * uiScale, 150.0f * uiScale, panelH - 44.0f * uiScale };
        DrawTexturePro(ui_theme.tex_equip_ammo_panel_bg,
                       { 0, 0, (float)ui_theme.tex_equip_ammo_panel_bg.width, (float)ui_theme.tex_equip_ammo_panel_bg.height },
                       ammoBg, { 0, 0 }, 0.0f, WHITE);
    }
    DrawTextRu("БОЕПРИПАСЫ", (int)(ammoColX - 18 * uiScale), (int)(ammoStartY - 24 * uiScale),
               std::max(11, (int)(16 * uiScale)), ORANGE);

    if (ammo_slots.empty())
    {
        DrawTextRu("Не требуются", (int)(ammoColX - 18 * uiScale), (int)(ammoStartY + 8 * uiScale),
                   std::max(10, (int)(14 * uiScale)), GRAY);
    }
    else
    {
        for (size_t a = 0; a < ammo_slots.size(); a++)
        {
            float ay = ammoStartY + (float)a * (slotSz + 10.0f * uiScale);
            if (ay + slotSz > panelY + panelH - 12.0f) break;

            Rectangle ar = { ammoColX, ay, slotSz, slotSz };
            DrawEquipSlotBox(ar, ammo_slots[a].stored, ammo_slots[a].required_item_id, "", ORANGE, uiScale, ui_theme.tex_equip_ammo_slot);
if (rebinding_hand_idx == -1 && CheckCollisionPointRec(mouse, ar))
{
if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !isDragging && ammo_slots[a].stored.predmet > 0)
{
isDragging = true;
dragSourceIdx = -300 - (int)a;
draggedItem = ammo_slots[a].stored;
ammo_slots[a].stored = { 0, 0 };
}
else if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT) && isDragging && draggedItem.predmet > 0)
{
if ((unsigned)draggedItem.id == ammo_slots[a].required_item_id)
{
unsigned maxSt = GetItemMaxStack((unsigned)draggedItem.id);
if (ammo_slots[a].stored.predmet == 0)
{
ammo_slots[a].stored = draggedItem;
draggedItem = { 0, 0 };
isDragging = false;
dragSourceIdx = -1;
}
else
{
unsigned total = (unsigned)ammo_slots[a].stored.predmet + (unsigned)draggedItem.predmet;
if (total <= maxSt)
{
ammo_slots[a].stored.predmet = (uint16_t)total;
draggedItem = { 0, 0 };
isDragging = false;
dragSourceIdx = -1;
}
else
{
ammo_slots[a].stored.predmet = (uint16_t)maxSt;
draggedItem.predmet = (uint16_t)(total - maxSt);
}
}
}
}
}
}
}
// Возврат предмета в исходный слот экипировки, если его отпустили мимо всех слотов в пределах панели
if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT) && isDragging && draggedItem.predmet > 0 && dragSourceIdx <= -100)
{
    if (CheckCollisionPointRec(mouse, bgRect))
    {
        if (dragSourceIdx <= -300)
        {
            int aIdx = -300 - dragSourceIdx;
            if (aIdx >= 0 && aIdx < (int)ammo_slots.size() && ammo_slots[aIdx].stored.predmet == 0)
            {
                ammo_slots[aIdx].stored = draggedItem;
                draggedItem = { 0, 0 };
                isDragging = false;
                dragSourceIdx = -1;
            }
        }
        else if (dragSourceIdx <= -200)
        {
            int hIdx = -200 - dragSourceIdx;
            if (hIdx >= 0 && hIdx < (int)hand_slots.size() && hand_slots[hIdx].item.predmet == 0)
            {
                hand_slots[hIdx].item = draggedItem;
                draggedItem = { 0, 0 };
                isDragging = false;
                dragSourceIdx = -1;
                SyncAmmoSlotsWithEquipment(overflowDrops);
                RecalculateConstantModules();
            }
        }
        else if (dragSourceIdx <= -100)
        {
            int cIdx = -100 - dragSourceIdx;
            if (cIdx >= 0 && cIdx < (int)core_slots.size() && core_slots[cIdx].item.predmet == 0)
            {
                core_slots[cIdx].item = draggedItem;
                draggedItem = { 0, 0 };
                isDragging = false;
                dragSourceIdx = -1;
                SyncAmmoSlotsWithEquipment(overflowDrops);
                RecalculateConstantModules();
            }
        }
    }
}

// Возврат снятых боеприпасов в рюкзак или выброс в мир
for (size_t k = 0; k < overflowDrops.size(); k++)
{
slot rem = overflowDrops[k];
unsigned maxSt = GetItemMaxStack((unsigned)rem.id);
for (size_t b = 0; b < backpack.size() && rem.predmet > 0; b++)
{
if (backpack[b].id == rem.id && backpack[b].predmet < maxSt)
{
unsigned space = maxSt - backpack[b].predmet;
unsigned mv = std::min((unsigned)rem.predmet, space);
backpack[b].predmet += (uint16_t)mv;
rem.predmet -= (uint16_t)mv;
}
}
for (size_t b = 0; b < backpack.size() && rem.predmet > 0; b++)
{
if (backpack[b].predmet == 0)
{
unsigned mv = std::min((unsigned)rem.predmet, maxSt);
backpack[b] = slot(rem.id, (uint16_t)mv);
rem.predmet -= (uint16_t)mv;
}
}
if (rem.predmet > 0)
{
droped.push_back(drop(dropPos, rem));
}
}
}