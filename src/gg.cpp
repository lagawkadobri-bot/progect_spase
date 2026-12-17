#include "structurs.hpp"
#include "planets.hpp"
#include "mobs.hpp"
#include "world_env.hpp"
#include "equipment.hpp"

extern MobManager mob_manager;
std::vector<laser_shot> shots;

static bool IsEquipBindActive(const KeyBindSlot& b, bool pressedMode)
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

struct PlayerAudioBank
{
    bool initialized = false;
    Sound hurt[3] = { {0}, {0}, {0} };
    Sound hit_soft[3] = { {0}, {0}, {0} };
    Sound hit_hard[3] = { {0}, {0}, {0} };
    Sound shoot[3] = { {0}, {0}, {0} };
    Sound pickup[3] = { {0}, {0}, {0} };
    Sound drop_snd[3] = { {0}, {0}, {0} };
    Sound mining_loop = { 0 };
    Sound overheat_hiss = { 0 };
};

static PlayerAudioBank player_audio;

static Sound TryLoadSoundSafe(const char* filename)
{
    if (!IsAudioDeviceReady()) return Sound{ 0 };

    std::vector<std::string> candidates;
    if (!active_mod_dir.empty())
    {
        candidates.push_back((active_mod_dir / "sounds" / filename).u8string());
    }
    candidates.push_back(std::string("sounds/") + filename);
    candidates.push_back(std::string("../sounds/") + filename);
    candidates.push_back(std::string("../../sounds/") + filename);
    candidates.push_back(std::string("assets/sounds/") + filename);
    candidates.push_back(std::string("../assets/sounds/") + filename);

    for (const std::string& path : candidates)
    {
        if (FileExists(path.c_str()))
        {
            Sound s = LoadSound(path.c_str());
            if (s.frameCount > 0) return s;
        }
    }
    return Sound{ 0 };
}

static void EnsurePlayerAudioLoaded()
{
    if (player_audio.initialized) return;
    if (!IsAudioDeviceReady()) return;

    player_audio.initialized = true;

    player_audio.hurt[0] = TryLoadSoundSafe("hurt_1.wav");
    player_audio.hurt[1] = TryLoadSoundSafe("hurt_2.wav");
    player_audio.hurt[2] = TryLoadSoundSafe("hurt_3.wav");

    player_audio.hit_soft[0] = TryLoadSoundSafe("hit_soft_1.wav");
    player_audio.hit_soft[1] = TryLoadSoundSafe("hit_soft_2.wav");
    player_audio.hit_soft[2] = TryLoadSoundSafe("hit_soft_3.wav");

    player_audio.hit_hard[0] = TryLoadSoundSafe("hit_hard_1.wav");
    player_audio.hit_hard[1] = TryLoadSoundSafe("hit_hard_2.wav");
    player_audio.hit_hard[2] = TryLoadSoundSafe("hit_hard_3.wav");

    player_audio.shoot[0] = TryLoadSoundSafe("shoot_1.wav");
    player_audio.shoot[1] = TryLoadSoundSafe("shoot_2.wav");
    player_audio.shoot[2] = TryLoadSoundSafe("shoot_3.wav");

    player_audio.pickup[0] = TryLoadSoundSafe("pickup_1.wav");
    player_audio.pickup[1] = TryLoadSoundSafe("pickup_2.wav");
    player_audio.pickup[2] = TryLoadSoundSafe("pickup_3.wav");

    player_audio.drop_snd[0] = TryLoadSoundSafe("drop_1.wav");
    player_audio.drop_snd[1] = TryLoadSoundSafe("drop_2.wav");
    player_audio.drop_snd[2] = TryLoadSoundSafe("drop_3.wav");

    player_audio.mining_loop = TryLoadSoundSafe("mining_loop.wav");
    player_audio.overheat_hiss = TryLoadSoundSafe("overheat_hiss.wav");
}

void PlayDropPickupSound()
{
    EnsurePlayerAudioLoaded();
    int validIndices[3];
    int validCount = 0;
    for (int i = 0; i < 3; i++)
    {
        if (player_audio.pickup[i].frameCount > 0) validIndices[validCount++] = i;
    }
    if (validCount > 0)
    {
        PlaySound(player_audio.pickup[validIndices[GetRandomValue(0, validCount - 1)]]);
    }
}

void PlayDropThrowSound()
{
    EnsurePlayerAudioLoaded();
    int validIndices[3];
    int validCount = 0;
    for (int i = 0; i < 3; i++)
    {
        if (player_audio.drop_snd[i].frameCount > 0) validIndices[validCount++] = i;
    }
    if (validCount > 0)
    {
        PlaySound(player_audio.drop_snd[validIndices[GetRandomValue(0, validCount - 1)]]);
    }
}


static void PlayRandomSoundFrom3(Sound (&arr)[3])
{
    EnsurePlayerAudioLoaded();
    int validIndices[3];
    int validCount = 0;
    for (int i = 0; i < 3; i++)
    {
        if (arr[i].frameCount > 0)
        {
            validIndices[validCount++] = i;
        }
    }
    if (validCount > 0)
    {
        int pick = validIndices[GetRandomValue(0, validCount - 1)];
        PlaySound(arr[pick]);
    }
}

// Вспомогательная функция: поворачивает и растягивает 3D-модель (laser.glb) между двумя точками
static void DrawLaserModelBeam(Model model, Vector3 start, Vector3 end, float thickness, Color tint)
{
    Vector3 diff = Vector3Subtract(end, start);
    float length = Vector3Length(diff);
    if (length <= 0.01f) return;

    Vector3 dir = Vector3Scale(diff, 1.0f / length);
    Vector3 midPoint = Vector3Lerp(start, end, 0.5f);

    Vector3 modelAxis = { 0.0f, 1.0f, 0.0f }; 
    Vector3 scale = { thickness, length, thickness };

    BoundingBox box = GetModelBoundingBox(model);
    Vector3 meshCenter = Vector3Lerp(box.min, box.max, 0.5f);

    Matrix matCenter = MatrixTranslate(-meshCenter.x, -meshCenter.y, -meshCenter.z);
    Quaternion q = QuaternionFromVector3ToVector3(modelAxis, dir);
    Matrix matRot = QuaternionToMatrix(q);
    Matrix matScale = MatrixScale(scale.x, scale.y, scale.z);
    Matrix matTrans = MatrixTranslate(midPoint.x, midPoint.y, midPoint.z);

    model.transform = MatrixMultiply(MatrixMultiply(MatrixMultiply(matCenter, matScale), matRot), matTrans);

    DrawModel(model, { 0.0f, 0.0f, 0.0f }, 1.0f, tint);
}

void gg::reset_physics()
{
    data.speed_enertion = { 0.0f, 0.0f, 0.0f };
    data.roll_velocity = 0.0f;
    data.psi = 0.0f;
    data.energy_timer = 0.0f;
    data.heat_idle_timer = 0.0f;
    data.shoot_wait_ticks = 0;
    data.mine_wait_ticks = 0.0f;
    data.mining_heat_ticks = 0;
    data.scan_timer = 0.0f;
    data.is_scanning = false;
    data.camera.fovy = 90.0f;
    data.mouse_position = GetMousePosition();
    damage_vignette_alpha = 0.0f;
    last_tracked_hp = data.hp;
    visor_cracks.clear();
    soft_hit_sound_cooldown = 0.0f;
    overheat_damage_triggered = false;
    if (is_mining_sound_active && player_audio.mining_loop.frameCount > 0)
    {
        StopSound(player_audio.mining_loop);
    }
    if (player_audio.overheat_hiss.frameCount > 0 && IsSoundPlaying(player_audio.overheat_hiss))
    {
        StopSound(player_audio.overheat_hiss);
    }
    is_mining_sound_active = false;
    shots.clear();
}

void gg::UpdateDamageAndCracks(int prevHp)
{
    const int maxHp = (max_hp > 0) ? max_hp : 200;
    int curHp = std::clamp(data.hp, 0, maxHp);

    if (curHp < prevHp)
    {
        damage_vignette_alpha = 1.0f;
        hurt_anim_timer = 0.45f;
        if (!gamerules.hurt_sounds.empty())
        {
            int idx = GetRandomValue(0, (int)gamerules.hurt_sounds.size() - 1);
            PlayEquipmentConfigSound(gamerules.hurt_sounds[idx]);
        }
        else
        {
            PlayRandomSoundFrom3(player_audio.hurt);
        }

        int dmgTaken = prevHp - curHp;
        std::vector<EquipmentActionOutput> modActions;
        int effMaxHp = maxHp + player_equipment.bonus_max_hp;
        int effMaxEn = data.max_energy + player_equipment.bonus_max_energy;
        player_equipment.NotifyEvent(EquipTriggerEvent::ON_DAMAGE_TAKEN,
            data.hp, effMaxHp, data.energy, effMaxEn, data.weapon_heat, gamerules.max_heat,
            dmgTaken, data.xyz, data.view_dir, mob_manager.GetActiveMobs(),
            !potok_cr.empty(), potok_cr.empty() ? 0u : (unsigned)potok_cr.front().out1.id, modActions);
        for (const auto& act : modActions)
        {
            if (act.fired_mob_attack)
            {
                mob_manager.SpawnPlayerConfiguredAttack(act.mob_id, act.attack_slot, act.origin, act.direction, gamerules.damage_mult + player_equipment.bonus_damage_mult);
            }
        }
    }

    if (curHp != prevHp)
    {
        std::vector<EquipmentActionOutput> hpActions;
        int effMaxHp = maxHp + player_equipment.bonus_max_hp;
        int effMaxEn = data.max_energy + player_equipment.bonus_max_energy;
        player_equipment.NotifyEvent(EquipTriggerEvent::ON_HP_CHANGED,
            data.hp, effMaxHp, data.energy, effMaxEn, data.weapon_heat, gamerules.max_heat,
            0, data.xyz, data.view_dir, mob_manager.GetActiveMobs(),
            !potok_cr.empty(), potok_cr.empty() ? 0u : (unsigned)potok_cr.front().out1.id, hpActions);
        for (const auto& act : hpActions)
        {
            if (act.fired_mob_attack)
            {
                mob_manager.SpawnPlayerConfiguredAttack(act.mob_id, act.attack_slot, act.origin, act.direction, gamerules.damage_mult + player_equipment.bonus_damage_mult);
            }
        }
    }

    // Пороги каждые 15% потерянного HP от max_hp: 85%, 70%, 55%, 40%, 25%, 10%
    static const int pctThresholds[6] = { 85, 70, 55, 40, 25, 10 };

    // Удаляем сколы, порог которых восстановлен лечением
    for (int i = (int)visor_cracks.size() - 1; i >= 0; i--)
    {
        if (curHp > visor_cracks[i].threshold_hp)
        {
            visor_cracks.erase(visor_cracks.begin() + i);
        }
    }

    // Добавляем новые сколы при пересечении порогов вниз
    for (int t = 0; t < 6; t++)
    {
        int thr = (maxHp * pctThresholds[t]) / 100;
        if (curHp <= thr)
        {
            bool exists = false;
            for (const auto& c : visor_cracks)
            {
                if (c.threshold_hp == thr) { exists = true; break; }
            }
            if (!exists)
            {
                VisorCrack vc;
                vc.threshold_hp = thr;
                vc.variant = GetRandomValue(0, 2);

                // Генерируем точку с отступом от самого центра прицела (0.36..0.64)
                for (int attempt = 0; attempt < 16; attempt++)
                {
                    float nx = (float)GetRandomValue(80, 920) / 1000.0f;
                    float ny = (float)GetRandomValue(80, 920) / 1000.0f;
                    float dx = nx - 0.5f;
                    float dy = ny - 0.5f;
                    if ((dx * dx + dy * dy) > (0.16f * 0.16f))
                    {
                        vc.norm_x = nx;
                        vc.norm_y = ny;
                        break;
                    }
                }
                vc.rotation = (float)GetRandomValue(0, 359);
                vc.scale = (float)GetRandomValue(85, 130) / 100.0f;
                visor_cracks.push_back(vc);
            }
        }
    }

    last_tracked_hp = curHp;
}

void gg::ApplyRulesDefaults()
{
    max_hp = gamerules.start_hp;
    data.hp = gamerules.start_hp;
    data.max_energy = gamerules.max_energy;
    data.energy = gamerules.start_energy;
    view_mode = gamerules.default_view_mode;
    orbit_yaw = 0.0f;
    orbit_pitch = 0.25f;
    orbit_distance = 6.5f;
    player_equipment.InitFromGameRules();
}

void gg::CycleViewMode()
{
    int cur = static_cast<int>(view_mode);
    for (int step = 1; step <= 4; step++)
    {
        int next = (cur + step) % 4;
        if (gamerules.allowed_view_modes[next])
        {
            view_mode = static_cast<CameraViewMode>(next);
            break;
        }
    }
}

void gg::UpdateCameraViewTransform()
{
    Vector3 fwd = (Vector3LengthSqr(data.view_dir) > 0.0001f) ? Vector3Normalize(data.view_dir) : Vector3{ 0.0f, 0.0f, 1.0f };
    Vector3 up = (Vector3LengthSqr(data.camera.up) > 0.0001f) ? Vector3Normalize(data.camera.up) : Vector3{ 0.0f, 1.0f, 0.0f };
    Vector3 right = Vector3Normalize(Vector3CrossProduct(fwd, up));
    up = Vector3Normalize(Vector3CrossProduct(right, fwd));

    if (view_mode == CameraViewMode::FIRST_PERSON)
    {
        data.camera.position = data.xyz;
        data.camera.target = Vector3Add(data.xyz, fwd);
    }
    else if (view_mode == CameraViewMode::THIRD_PERSON_BACK)
    {
        Vector3 backOffset = Vector3Add(Vector3Scale(fwd, -5.5f), Vector3Scale(up, 1.8f));
        data.camera.position = Vector3Add(data.xyz, backOffset);
        data.camera.target = Vector3Add(data.xyz, Vector3Scale(fwd, 12.0f));
    }
    else if (view_mode == CameraViewMode::TOP_DOWN)
    {
        Vector3 topOffset = Vector3Add(Vector3Scale(up, 16.0f), Vector3Scale(fwd, -2.5f));
        data.camera.position = Vector3Add(data.xyz, topOffset);
        data.camera.target = Vector3Add(data.xyz, Vector3Scale(fwd, 2.0f));
    }
    else // FREE_ORBIT_3RD
    {
        Quaternion qYaw = QuaternionFromAxisAngle(up, orbit_yaw);
        Vector3 rotatedFwd = Vector3RotateByQuaternion(fwd, qYaw);
        Vector3 rotatedRight = Vector3Normalize(Vector3CrossProduct(rotatedFwd, up));
        Quaternion qPitch = QuaternionFromAxisAngle(rotatedRight, -orbit_pitch);
        Vector3 orbitDir = Vector3Normalize(Vector3RotateByQuaternion(rotatedFwd, qPitch));

        data.camera.position = Vector3Subtract(data.xyz, Vector3Scale(orbitDir, orbit_distance));
        data.camera.target = data.xyz;
    }
}

gg::gg(float x, float y, float z)
{
    max_hp = gamerules.start_hp;
    cannon_damage = 7;
    data.hp = max_hp;
    reset_physics();

    data.camera.position = { x, y, z };
    data.camera.target = { x, y, z + 1.0f }; 
    data.camera.up = { 0.0f, 1.0f, 0.0f };   
    data.camera.fovy = 90.0f;                 
    data.camera.projection = CAMERA_PERSPECTIVE;

    data.view_dir = { 0.0f, 0.0f, 1.0f };
    data.xyz = { x, y, z };
    ApplyRulesDefaults();
}

void gg::apply_mob_events(const MobUpdateResult& mobRes)
{
    const int playerMaxHp = (max_hp > 0) ? max_hp : 200;
    int prevHp = data.hp;

    for (const MobDamagePlayerEvent& ev : mobRes.player_damage_events)
    {
        if (ev.damage > 0)
        {
            data.hp -= ev.damage;
            if (data.hp < 0) data.hp = 0;
        }
        else if (ev.damage < 0)
        {
            data.hp -= ev.damage; // вычитание отрицательного числа увеличивает HP
            if (data.hp > playerMaxHp) data.hp = playerMaxHp;
        }
    }

    if (data.hp != prevHp || data.hp != last_tracked_hp)
    {
        UpdateDamageAndCracks(prevHp);
    }
}


// Активация экипированных в слоты рук способностей из hands.txt
void gg::shoot()
{
    float dt = GetFrameTime();
    bool anyMenuOpen = data.open || data.move_mod || has_opened_block || has_opened_inserter || has_opened_drill || has_opened_lab || has_opened_tech_tree || has_opened_map;
    bool anyHandTriggered = false;

    Vector3 forward = (Vector3LengthSqr(data.view_dir) > 0.0001f) ? Vector3Normalize(data.view_dir) : Vector3{ 0.0f, 0.0f, 1.0f };
    Vector3 up = (Vector3LengthSqr(data.camera.up) > 0.0001f) ? Vector3Normalize(data.camera.up) : Vector3{ 0.0f, 1.0f, 0.0f };
    Vector3 right = Vector3Normalize(Vector3CrossProduct(forward, up));
    up = Vector3Normalize(Vector3CrossProduct(right, forward));

    int effMaxHp = max_hp + player_equipment.bonus_max_hp;
    int effMaxEn = data.max_energy + player_equipment.bonus_max_energy;
    float totalDmgMult = gamerules.damage_mult + player_equipment.bonus_damage_mult;

    std::vector<size_t> matchedDefs;
    for (size_t h = 0; h < player_equipment.hand_slots.size(); h++)
    {
        EquippedHandSlot& hs = player_equipment.hand_slots[h];
        if (hs.fire_anim_timer > 0.0f) hs.fire_anim_timer = std::max(0.0f, hs.fire_anim_timer - dt);
        if (hs.face_fx_timer > 0.0f) hs.face_fx_timer = std::max(0.0f, hs.face_fx_timer - dt);

        if (hs.item.id == 0 || hs.item.predmet == 0) continue;
        if (anyMenuOpen) continue;
        if (!IsEquipBindActive(hs.bind, false)) continue;

        anyHandTriggered = true;
        if (hs.cooldown_timer > 0) continue;

        if (player_equipment.FindHandDefIndices((unsigned)hs.item.id, matchedDefs) == 0) continue;

        // Угол руки на кольце экипировки (совпадает с раскладкой в DrawEquipmentPanel)
        float angleRad = PI;
        if (player_equipment.hand_slot_count == 2) angleRad = (h == 0) ? PI : 0.0f;
        else if (player_equipment.hand_slot_count >= 3) angleRad = -PI * 0.5f + (2.0f * PI * (float)h) / (float)player_equipment.hand_slot_count;

        Vector3 handOffset = Vector3Add(
            Vector3Scale(right, std::cos(angleRad) * 0.48f),
            Vector3Scale(up, -std::sin(angleRad) * 0.34f - 0.14f)
        );
        Vector3 muzzlePos = Vector3Add(Vector3Add(data.xyz, Vector3Scale(forward, 0.55f)), handOffset);
        Vector3 aimTarget = Vector3Add(data.xyz, Vector3Scale(forward, 120.0f));
        Vector3 shotDir = Vector3Normalize(Vector3Subtract(aimTarget, muzzlePos));

        int maxCdApplied = 1;
        bool firedAnyDef = false;

        for (size_t defIdx : matchedDefs)
        {
            const HandAbilityDef& def = hand_defs[defIdx];
            if (def.is_mining_tool) continue; // Инструменты добычи обрабатываются в gg::mine()

            if (data.energy_locked || data.energy < def.energy_cost) continue;

            // Проверка и расход боеприпасов
            if (def.ammo_item_id != 0)
            {
                if (def.ammo_consume_sec <= 0.0f)
                {
                    if (!player_equipment.ConsumeAmmo(def.ammo_item_id, 1)) continue;
                }
                else
                {
                    hs.ammo_sec_accum += dt;
                    if (hs.ammo_sec_accum >= def.ammo_consume_sec)
                    {
                        if (!player_equipment.ConsumeAmmo(def.ammo_item_id, 1)) continue;
                        hs.ammo_sec_accum -= def.ammo_consume_sec;
                    }
                }
            }

            // Расход энергии с учётом energy_interval_ticks
            hs.energy_tick_accum++;
            if (hs.energy_tick_accum >= std::max(1, def.energy_interval_ticks))
            {
                hs.energy_tick_accum = 0;
                data.energy = std::max(0, data.energy - def.energy_cost);
                if (data.energy <= 10) data.energy_locked = true;
                if (data.energy < 5) data.low_speed_mode = true;
            }

            // Нагрев с учётом heat_interval_ticks и порога max_heat
            hs.heat_tick_accum++;
            if (hs.heat_tick_accum >= std::max(1, def.heat_interval_ticks))
            {
                hs.heat_tick_accum = 0;
                int prevHeat = data.weapon_heat;
                data.weapon_heat = std::min(gamerules.max_heat, data.weapon_heat + def.heat_gain);
                if (data.weapon_heat >= gamerules.max_heat && prevHeat < gamerules.max_heat)
                {
                    int prevHp = data.hp;
                    data.hp = std::clamp(data.hp + def.overheat_effect.delta_hp, 0, effMaxHp);
                    data.energy = std::clamp(data.energy + def.overheat_effect.delta_energy, 0, effMaxEn);
                    data.weapon_heat = std::clamp(data.weapon_heat + def.overheat_effect.delta_heat, 0, gamerules.max_heat);
                    if (data.hp != prevHp) UpdateDamageAndCracks(prevHp);
                }
            }

            // Спавн атаки моба от лица игрока
            if (def.mob_id >= 0)
            {
                mob_manager.SpawnPlayerConfiguredAttack(def.mob_id, def.mob_attack_slot, muzzlePos, shotDir, totalDmgMult);
            }

            if (!def.sounds.empty())
            {
                int sIdx = GetRandomValue(0, (int)def.sounds.size() - 1);
                PlayEquipmentConfigSound(def.sounds[sIdx]);
            }

            int cd = std::max(1, def.cooldown_ticks) + ((data.weapon_heat >= gamerules.max_heat) ? def.heat_penalty_ticks : 0);
            if (cd > maxCdApplied) maxCdApplied = cd;
            firedAnyDef = true;

            // Прочность предмета руки
            if (def.durability_shots > 0)
            {
                hs.shots_accum++;
                if (hs.shots_accum >= def.durability_shots)
                {
                    hs.shots_accum = 0;
                    int loss = std::max(1, def.durability_loss);
                    if ((int)hs.item.predmet <= loss) { hs.item = { 0, 0 }; break; }
                    else hs.item.predmet -= (uint16_t)loss;
                }
            }
        }

        if (firedAnyDef)
        {
            hs.cooldown_timer = maxCdApplied;
            hs.fire_anim_timer = 0.18f;
            hs.face_fx_timer = 0.22f;
            data.heat_idle_timer = 0.0f;
        }
    }

    if (!anyHandTriggered && !IsEquippedMiningToolActive())
    {
        data.heat_idle_timer += dt;
    }

    for (int i = (int)shots.size() - 1; i >= 0; i--)
    {
        float step = shots[i].speed * dt;
        shots[i].pos = Vector3Add(shots[i].pos, Vector3Scale(shots[i].dir, step));
        shots[i].dist_traveled += step;
    }

    if (!shots.empty())
    {
        MobUpdateResult mobRes;
        int weaponDamage = (cannon_damage > 0) ? cannon_damage : 7;
        mob_manager.ProcessPlayerLaserShots(shots, weaponDamage, mobRes);
        apply_mob_events(mobRes);
    }

    GridPos shotBaseChunk = WorldToChunkCoord(data.xyz);

    for (int i = (int)shots.size() - 1; i >= 0; i--)
    {
        Vector3 sPos = shots[i].pos;
        bool hitMeteor = false;

        for (int dxCh = -1; dxCh <= 1 && !hitMeteor; dxCh++)
        {
            for (int dyCh = -1; dyCh <= 1 && !hitMeteor; dyCh++)
            {
                for (int dzCh = -1; dzCh <= 1 && !hitMeteor; dzCh++)
                {
                    GridPos checkChunk = { shotBaseChunk.x + dxCh, shotBaseChunk.y + dyCh, shotBaseChunk.z + dzCh };
                    int sIdx = GetShardIndexForChunk(checkChunk);

                    auto chunkIt = shards[sIdx].chunks.find(checkChunk);
                    if (chunkIt == shards[sIdx].chunks.end()) continue;

                    const auto& mList = chunkIt->second.meteors;
                    for (size_t m = 0; m < mList.size(); m++)
                    {
                        const meteor& met = mList[m];
                        if (met.radius == 0 || met.hp == 0) continue;

                        float r = (float)met.radius * (float)radius_m;
                        Vector3 mPos = met.spawn_grid.toWorld();

                        // 1. Сверхбыстрое отсечение по осям (AABB) без квадратных корней
                        float dx = sPos.x - mPos.x;
                        if (std::fabs(dx) > r) continue;

                        float dy = sPos.y - mPos.y;
                        if (std::fabs(dy) > r) continue;

                        float dz = sPos.z - mPos.z;
                        if (std::fabs(dz) > r) continue;

                        // 2. Проверка попадания через квадрат расстояния (без sqrtf)
                        if ((dx * dx + dy * dy + dz * dz) <= (r * r))
                        {
                            hitMeteor = true;
                            break;
                        }
                    }
                }
            }
        }

        if (shots[i].dist_traveled >= 100.0f || hitMeteor)
        {
            shots[i] = shots.back();
            shots.pop_back();
        }
    }
}

void gg::move() 
{
    float frameDt = GetFrameTime();
    if (std::isnan(frameDt) || std::isinf(frameDt) || frameDt < 0.0f) frameDt = 0.0f;
    float safeFrameDt = std::min(frameDt, 0.05f);

    if (hurt_anim_timer > 0.0f) hurt_anim_timer = std::max(0.0f, hurt_anim_timer - safeFrameDt);
    player_equipment.UpdateTimedBuffs(safeFrameDt);

    // Периодическая проверка триггера #5 (враг в радиусе) раз в 0.25 сек
    enemy_check_timer += safeFrameDt;
    if (enemy_check_timer >= 0.25f)
    {
        enemy_check_timer = 0.0f;
        std::vector<EquipmentActionOutput> radarActions;
        int effMaxHp = max_hp + player_equipment.bonus_max_hp;
        int effMaxEn = data.max_energy + player_equipment.bonus_max_energy;
        player_equipment.NotifyEvent(EquipTriggerEvent::ON_ENEMY_NEARBY_TICK,
            data.hp, effMaxHp, data.energy, effMaxEn, data.weapon_heat, gamerules.max_heat,
            0, data.xyz, data.view_dir, mob_manager.GetActiveMobs(),
            !potok_cr.empty(), potok_cr.empty() ? 0u : (unsigned)potok_cr.front().out1.id, radarActions);
        for (const auto& act : radarActions)
        {
            if (act.fired_mob_attack)
            {
                mob_manager.SpawnPlayerConfiguredAttack(act.mob_id, act.attack_slot, act.origin, act.direction, gamerules.damage_mult + player_equipment.bonus_damage_mult);
            }
        }
    }

    // Мгновенное переключение полноэкранного режима по F11 (если не залочено в gamerules.txt)
    if (IsActionPressed(ACT_TOGGLE_FULLSCREEN) && !IsSettingLockedByRules("fullscreen"))
    {
        game_settings.fullscreen = !game_settings.fullscreen;
        ApplyWindowModeSettings();
        SaveSettings();
    }

    // Переключение режима камеры по кругу среди разрешённых (F5)
    if (IsActionPressed(ACT_CYCLE_VIEW_MODE))
    {
        CycleViewMode();
    }

    if (soft_hit_sound_cooldown > 0.0f)
    {
        soft_hit_sound_cooldown = std::max(0.0f, soft_hit_sound_cooldown - safeFrameDt);
    }
    if (damage_vignette_alpha > 0.0f)
    {
        damage_vignette_alpha = std::max(0.0f, damage_vignette_alpha - (safeFrameDt / 0.65f));
    }
    if (data.hp != last_tracked_hp)
    {
        UpdateDamageAndCracks(last_tracked_hp);
    }

    if (data.move_mod == false)
    {
        float safeDt = safeFrameDt;

        // Защита от NaN / Inf в позиции и скорости до расчётов
        if (std::isnan(data.xyz.x) || std::isnan(data.xyz.y) || std::isnan(data.xyz.z) ||
            std::isinf(data.xyz.x) || std::isinf(data.xyz.y) || std::isinf(data.xyz.z))
        {
            data.xyz = { 0.0f, 2.0f, 0.0f };
            data.speed_enertion = { 0.0f, 0.0f, 0.0f };
        }
        if (std::isnan(data.speed_enertion.x) || std::isnan(data.speed_enertion.y) || std::isnan(data.speed_enertion.z) ||
            std::isinf(data.speed_enertion.x) || std::isinf(data.speed_enertion.y) || std::isinf(data.speed_enertion.z))
        {
            data.speed_enertion = { 0.0f, 0.0f, 0.0f };
        }

        // 1. ПОВОРОТ КАМЕРЫ МЫШЬЮ
        Vector2 current_mouse = GetMousePosition();
        float deltaX = current_mouse.x - data.mouse_position.x;
        float deltaY = current_mouse.y - data.mouse_position.y;
        data.mouse_position = current_mouse; 

        // Отсекаем аномальный скачок курсора на первом кадре после спавна/разблокировки
        if (std::fabs(deltaX) > 300.0f || std::fabs(deltaY) > 300.0f)
        {
            deltaX = 0.0f;
            deltaY = 0.0f;
        }

        float sensitivity = 0.003f;
        float invSignX = game_settings.invert_x ? -1.0f : 1.0f;
        float invSignY = game_settings.invert_y ? -1.0f : 1.0f;

        Vector3 forward = (Vector3LengthSqr(data.view_dir) > 0.0001f) ? Vector3Normalize(data.view_dir) : Vector3{ 0.0f, 0.0f, 1.0f };
        Vector3 camUp = (Vector3LengthSqr(data.camera.up) > 0.0001f) ? Vector3Normalize(data.camera.up) : Vector3{ 0.0f, 1.0f, 0.0f };
        Vector3 crossRight = Vector3CrossProduct(forward, camUp);
        Vector3 right = (Vector3LengthSqr(crossRight) > 0.0001f) ? Vector3Normalize(crossRight) : Vector3{ 1.0f, 0.0f, 0.0f };
        Vector3 up = Vector3Normalize(Vector3CrossProduct(right, forward));

        if (view_mode == CameraViewMode::FREE_ORBIT_3RD && IsActionDown(ACT_CAMERA_ORBIT))
        {
            orbit_yaw -= deltaX * sensitivity * invSignX;
            orbit_pitch = std::clamp(orbit_pitch + deltaY * sensitivity * invSignY, -1.35f, 1.35f);
            float wheel = GetMouseWheelMove();
            if (wheel != 0.0f)
            {
                orbit_distance = std::clamp(orbit_distance - wheel * 0.85f, 2.2f, 28.0f);
            }
            deltaX = 0.0f;
            deltaY = 0.0f;
        }
        else
        {
            if (view_mode == CameraViewMode::FREE_ORBIT_3RD)
            {
                float wheel = GetMouseWheelMove();
                if (wheel != 0.0f)
                {
                    orbit_distance = std::clamp(orbit_distance - wheel * 0.85f, 2.2f, 28.0f);
                }
            }
            Quaternion q_yaw = QuaternionFromAxisAngle(up, -deltaX * sensitivity * invSignX);
            Quaternion q_pitch = QuaternionFromAxisAngle(right, -deltaY * sensitivity * invSignY);
            Quaternion q_mouse = QuaternionMultiply(q_yaw, q_pitch);
            data.view_dir = Vector3Normalize(Vector3RotateByQuaternion(forward, q_mouse));
        }

        float mouse_roll_force = 0.005f; 
        data.roll_velocity -= deltaX * mouse_roll_force / 10.0f;
        data.roll_velocity += (0.0f - data.psi) * 0.05f; 
        data.roll_velocity *= 0.85f; 
        data.roll_velocity = Clamp(data.roll_velocity, -0.25f, 0.25f);
        data.psi += data.roll_velocity;

        Quaternion q_roll = QuaternionFromAxisAngle(data.view_dir, data.roll_velocity);
        data.camera.up = Vector3Normalize(Vector3RotateByQuaternion(up, q_roll));

        // 2. ИНЕРЦИОННОЕ УСКОРЕНИЕ И ТОРМОЖЕНИЕ
        Vector3 wishDir = { 0.0f, 0.0f, 0.0f };
        if (IsActionDown(ACT_MOVE_FWD))   wishDir = Vector3Add(wishDir, data.view_dir);
        if (IsActionDown(ACT_MOVE_BACK))  wishDir = Vector3Subtract(wishDir, data.view_dir);
        if (IsActionDown(ACT_MOVE_LEFT))  wishDir = Vector3Subtract(wishDir, right);
        if (IsActionDown(ACT_MOVE_RIGHT)) wishDir = Vector3Add(wishDir, right);

        bool isMoving = (Vector3LengthSqr(wishDir) > 0.001f);
        bool wantsSprint = IsActionDown(ACT_SPRINT);
        bool isSprinting = isMoving && wantsSprint && !data.energy_locked;

        float dtScale = safeDt * 60.0f;
        if (dtScale > 2.0f) dtScale = 2.0f;

        bool inPlanetOrbit = (GetPlanetAtWorldPos(data.xyz) != -1);
        float orbitSpeedDiv = inPlanetOrbit ? 2.0f : 1.0f;

        float speedBonus = std::max(0.2f, 1.0f + player_equipment.bonus_speed_mult);
        if (isMoving)
        {
            wishDir = Vector3Normalize(wishDir);

            float accel = ((isSprinting ? 0.45f : 0.2f) * speedBonus) / orbitSpeedDiv;
            float maxTargetSpeed = ((isSprinting ? gamerules.sprint_speed : gamerules.base_speed) * speedBonus) / orbitSpeedDiv;
            if (data.low_speed_mode) maxTargetSpeed = (gamerules.base_speed * 0.5f) / orbitSpeedDiv;

            data.speed_enertion = Vector3Add(data.speed_enertion, Vector3Scale(wishDir, accel * dtScale));

            float curSpeed = Vector3Length(data.speed_enertion);
            if (curSpeed > maxTargetSpeed && curSpeed > 0.0001f)
            {
                float drop = 0.25f * dtScale;
                float newSpeed = curSpeed - drop;
                if (newSpeed < maxTargetSpeed) newSpeed = maxTargetSpeed;
                data.speed_enertion = Vector3Scale(data.speed_enertion, newSpeed / curSpeed);
            }
        }
        else
        {
            float curSpeed = Vector3Length(data.speed_enertion);
            if (curSpeed > 0.001f)
            {
                float decel = (curSpeed > 2.0f) ? 0.5f : 0.3f;
                float newSpeed = curSpeed - (decel * dtScale);
                if (newSpeed <= 0.0f)
                {
                    data.speed_enertion = { 0.0f, 0.0f, 0.0f };
                }
                else
                {
                    data.speed_enertion = Vector3Scale(data.speed_enertion, newSpeed / curSpeed);
                }
            }
        }

        // Жесткий потолок скорости до применения перемещения
        const float maxAllowedSpeed = 18.0f / orbitSpeedDiv;
        float speedBeforeMove = Vector3Length(data.speed_enertion);
        if (std::isnan(speedBeforeMove) || std::isinf(speedBeforeMove))
        {
            data.speed_enertion = { 0.0f, 0.0f, 0.0f };
        }
        else if (speedBeforeMove > maxAllowedSpeed)
        {
            data.speed_enertion = Vector3Scale(data.speed_enertion, maxAllowedSpeed / speedBeforeMove);
        }

        Vector3 nextPos = Vector3Add(data.xyz, Vector3Scale(data.speed_enertion, dtScale));
        if (std::isnan(nextPos.x) || std::isnan(nextPos.y) || std::isnan(nextPos.z) ||
            std::isinf(nextPos.x) || std::isinf(nextPos.y) || std::isinf(nextPos.z))
        {
            data.speed_enertion = { 0.0f, 0.0f, 0.0f };
        }
        else
        {
            data.xyz = nextPos;
        }

        // 3. ОПТИМИЗИРОВАННАЯ ПРОВЕРКА СТОЛКНОВЕНИЙ В ОКРЕСТНОСТИ 3x3x3 ЧАНКОВ ВОКРУГ ИГРОКА
        const float playerRadius = 1.5f;
        bool hardHitOccurred = false;
        bool softHitOccurred = false;

        GridPos playerBaseChunk = WorldToChunkCoord(data.xyz);
        for (int dxCh = -1; dxCh <= 1; dxCh++)
        {
            for (int dyCh = -1; dyCh <= 1; dyCh++)
            {
                for (int dzCh = -1; dzCh <= 1; dzCh++)
                {
                    GridPos checkChunk = { playerBaseChunk.x + dxCh, playerBaseChunk.y + dyCh, playerBaseChunk.z + dzCh };
                    int sIdx = GetShardIndexForChunk(checkChunk);

                    auto chunkIt = shards[sIdx].chunks.find(checkChunk);
                    if (chunkIt == shards[sIdx].chunks.end()) continue;

                    const auto& mList = chunkIt->second.meteors;
                    for (size_t i = 0; i < mList.size(); i++)
                    {
                        const meteor& met = mList[i];
                        if (met.radius == 0 || met.hp == 0) continue;

                        Vector3 mPos = met.spawn_grid.toWorld();
                        float hitRadius = ((float)met.radius * radius_m) + playerRadius;

                        float dx = data.xyz.x - mPos.x;
                        if (std::fabs(dx) >= hitRadius) continue;

                        float dy = data.xyz.y - mPos.y;
                        if (std::fabs(dy) >= hitRadius) continue;

                        float dz = data.xyz.z - mPos.z;
                        if (std::fabs(dz) >= hitRadius) continue;

                        float distSq = dx * dx + dy * dy + dz * dz;
                        if (distSq < (hitRadius * hitRadius))
                        {
                            float dist = std::sqrt(distSq);
                            Vector3 pushNormal = (dist > 0.0001f)
                                ? Vector3{ dx / dist, dy / dist, dz / dist }
                                : Vector3{ 0.0f, 1.0f, 0.0f };

                            float penetration = hitRadius - dist;
                            if (penetration < 0.0f) penetration = 0.0f;

                            data.xyz = Vector3Add(mPos, Vector3Scale(pushNormal, hitRadius + 0.05f));

                            float impactSpeed = Vector3Length(data.speed_enertion);
                            if (impactSpeed >= 1.5f)
                            {
                                float meteorWorldRad = (float)met.radius * radius_m;
                                Vector3 hitPoint = Vector3Add(mPos, Vector3Scale(pushNormal, meteorWorldRad));

                                Texture2D meteorTex = { 0 };
                                const OreType& oreInfo = met.get_ore_info();
                                if (oreInfo.tex3d.id != 0)
                                {
                                    meteorTex = oreInfo.tex3d;
                                }
                                else if (met.ore_idx < meteor_textures.size() && meteor_textures[met.ore_idx].id != 0)
                                {
                                    meteorTex = meteor_textures[met.ore_idx];
                                }

                                SpawnImpactDebris(hitPoint, pushNormal, meteorTex, WHITE, impactSpeed);
                            }

                            if (impactSpeed > 8.5f)
                            {
                                int damage = (int)((impactSpeed - 8.5f) * 5.0f);
                                if (damage < 1) damage = 1;
                                data.hp = (data.hp > damage) ? (data.hp - damage) : 0;
                                hardHitOccurred = true;
                            }
                            else if (impactSpeed > 0.35f)
                            {
                                softHitOccurred = true;
                            }

                            float bounceForce = 0.8f + (penetration * 0.6f) + (impactSpeed * 0.4f);
                            if (bounceForce > 8.0f) bounceForce = 8.0f;
                            data.speed_enertion = Vector3Scale(pushNormal, bounceForce);
                        }
                    }
                }
            }
        }

        // 4. ЕДИНАЯ ПРОВЕРКА СТОЛКНОВЕНИЙ КОРАБЛЯ СО ВСЕМИ ПОСТРОЙКАМИ ПЛАТФОРМ
        Vector3 posBeforeBlocks = data.xyz;
        float speedBeforeBlocks = Vector3Length(data.speed_enertion);
        int hpBeforeBlocks = data.hp;
        int currentHp = data.hp;
        resolve_blocks_collision(data.xyz, data.speed_enertion, currentHp, playerRadius);
        data.hp = (int)Clamp((float)currentHp, 0.0f, (float)max_hp);


        if (data.hp < hpBeforeBlocks)
        {
            hardHitOccurred = true;
        }
        else if (Vector3DistanceSqr(posBeforeBlocks, data.xyz) > 0.0004f && speedBeforeBlocks > 0.35f)
        {
            softHitOccurred = true;
        }

        if (hardHitOccurred)
        {
            PlayRandomSoundFrom3(player_audio.hit_hard);
        }
        else if (softHitOccurred && soft_hit_sound_cooldown <= 0.0f)
        {
            PlayRandomSoundFrom3(player_audio.hit_soft);
            soft_hit_sound_cooldown = 0.25f;
        }

        if (data.hp != last_tracked_hp)
        {
            UpdateDamageAndCracks(last_tracked_hp);
        }

        // Финальная страховка после коллизий с постройками и гравитацией
        float finalSpeed = Vector3Length(data.speed_enertion);
        if (std::isnan(finalSpeed) || std::isinf(finalSpeed) ||
            std::isnan(data.xyz.x) || std::isnan(data.xyz.y) || std::isnan(data.xyz.z) ||
            std::isinf(data.xyz.x) || std::isinf(data.xyz.y) || std::isinf(data.xyz.z))
        {
            data.speed_enertion = { 0.0f, 0.0f, 0.0f };
            finalSpeed = 0.0f;
        }
        else if (finalSpeed > maxAllowedSpeed)
        {
            data.speed_enertion = Vector3Scale(data.speed_enertion, maxAllowedSpeed / finalSpeed);
            finalSpeed = maxAllowedSpeed;
        }

        // 5. ДИНАМИЧЕСКИЙ FOV КАМЕРЫ (+20° НА МАКС. СКОРОСТИ) И ОБНОВЛЕНИЕ КАМЕРЫ ПО РЕЖИМУ
        const float baseFov = 90.0f;
        float maxVisualSpeed = (gamerules.sprint_speed * speedBonus) / orbitSpeedDiv;
        float speedRatio = (maxVisualSpeed > 0.01f) ? Clamp(finalSpeed / maxVisualSpeed, 0.0f, 1.0f) : 0.0f;
        float targetFov = baseFov + 20.0f * speedRatio;
        data.camera.fovy = Lerp(data.camera.fovy, targetFov, Clamp(safeDt * 8.0f, 0.0f, 1.0f));

        UpdateCameraViewTransform();
    }
}
bool gg::IsEquippedMiningToolActive() const
{
    std::vector<size_t> mDefs;
    for (size_t h = 0; h < player_equipment.hand_slots.size(); h++)
    {
        const EquippedHandSlot& hs = player_equipment.hand_slots[h];
        if (hs.item.id == 0 || hs.item.predmet == 0) continue;
        if (player_equipment.FindHandDefIndices((unsigned)hs.item.id, mDefs) > 0)
        {
            for (size_t idx : mDefs)
            {
                if (hand_defs[idx].is_mining_tool && IsEquipBindActive(hs.bind, false))
                {
                    return true;
                }
            }
        }
    }
    return false;
}

// Добыча метеоров строго в чанке игрока с синхронизацией плоского списка шарда при изменении
void gg::mine()
{
    bool anyMenuOpen = data.open || data.move_mod || has_opened_block || has_opened_inserter || has_opened_drill || has_opened_lab || has_opened_tech_tree || has_opened_map;
    bool miningActive = !anyMenuOpen && IsEquippedMiningToolActive() && !data.energy_locked && data.energy > 0;

    EnsurePlayerAudioLoaded();
    if (miningActive)
    {
        if (player_audio.mining_loop.frameCount > 0 && !IsSoundPlaying(player_audio.mining_loop))
        {
            PlaySound(player_audio.mining_loop);
        }
        is_mining_sound_active = true;
    }
    else if (is_mining_sound_active)
    {
        if (player_audio.mining_loop.frameCount > 0 && IsSoundPlaying(player_audio.mining_loop))
        {
            StopSound(player_audio.mining_loop);
        }
        is_mining_sound_active = false;
    }

    if (TryMinePlanetBlock(data.camera, data, inv)) return;

    if (miningActive && data.mine_wait_ticks <= 0.0f)
    {
        data.mine_wait_ticks = 1.0f + (data.weapon_heat * 0.2f);

        Ray ray;
        ray.position = data.camera.position;
        ray.direction = Vector3Normalize(Vector3Subtract(data.camera.target, data.camera.position));

        GridPos baseChunk = WorldToChunkCoord(data.xyz);

        int bestShardIdx = -1;
        GridPos bestChunkCoord = { 0, 0, 0 };
        size_t bestMeteorIdx = 0;
        float closestDist = 100.0f;
        RayCollision bestHit = { 0 };
        bool foundHit = false;

        for (int dx = -1; dx <= 1; dx++)
        {
            for (int dy = -1; dy <= 1; dy++)
            {
                for (int dz = -1; dz <= 1; dz++)
                {
                    GridPos checkChunk = { baseChunk.x + dx, baseChunk.y + dy, baseChunk.z + dz };
                    int shardIdx = GetShardIndexForChunk(checkChunk);

                    auto chunkIt = shards[shardIdx].chunks.find(checkChunk);
                    if (chunkIt == shards[shardIdx].chunks.end()) continue;

                    const auto& chunkMeteors = chunkIt->second.meteors;
                    for (size_t i = 0; i < chunkMeteors.size(); i++)
                    {
                        const meteor& m = chunkMeteors[i];
                        if (m.hp == 0 || m.radius == 0) continue;

                        Vector3 mPos = m.spawn_grid.toWorld();
                        float mRad = (float)m.radius * radius_m;
                        RayCollision hit = GetRayCollisionSphere(ray, mPos, mRad);
                        if (hit.hit && hit.distance <= closestDist)
                        {
                            Vector3 to_target = Vector3Subtract(hit.point, data.camera.position);
                            float direction_check = Vector3DotProduct(ray.direction, to_target);
                            if (direction_check > 0.0f)
                            {
                                closestDist = hit.distance;
                                bestShardIdx = shardIdx;
                                bestChunkCoord = checkChunk;
                                bestMeteorIdx = i;
                                bestHit = hit;
                                foundHit = true;
                            }
                        }
                    }
                }
            }
        }

        if (foundHit && bestShardIdx != -1)
        {
            auto chunkIt = shards[bestShardIdx].chunks.find(bestChunkCoord);
            if (chunkIt != shards[bestShardIdx].chunks.end() && bestMeteorIdx < chunkIt->second.meteors.size())
            {
                auto& chunkMeteors = chunkIt->second.meteors;
                meteor& m = chunkMeteors[bestMeteorIdx];

                Texture2D meteorTex = { 0 };
                const OreType& oreInfo = m.get_ore_info();
                if (oreInfo.tex3d.id != 0) meteorTex = oreInfo.tex3d;
                else if (m.ore_idx < meteor_textures.size() && meteor_textures[m.ore_idx].id != 0) meteorTex = meteor_textures[m.ore_idx];

                auto modIt = modified_meteors.find(m.spawn_grid);
                bool wasScanned = m.scanned || (modIt != modified_meteors.end() && modIt->second.scanned);

                SpawnImpactDebris(bestHit.point, bestHit.normal, meteorTex, WHITE, 6.0f);
                out_3slot loot = m.mine(data.dmg);
                if (wasScanned) m.scanned = true;

                std::array<slot, 3> drops = { loot.i1, loot.i2, loot.i3 };
                for (int d = 0; d < 3; d++)
                {
                    if (drops[d].id != 0 && drops[d].predmet > 0)
                    {
                        Vector3 safeDropPos = Vector3Add(data.xyz, Vector3Scale(data.view_dir, 4.0f));
                        safeDropPos.y -= 0.5f;
                        slot rem = inv.add(drops[d]);
                        if (rem.id != 0 && rem.predmet > 0) droped.push_back(drop(safeDropPos, rem));
                    }
                }

                update_known_meteor_hp(m.spawn_grid, m.hp, m.scanned, m.radius, m.ore_idx);

                if (m.hp == 0)
                {
                    chunkMeteors[bestMeteorIdx] = chunkMeteors.back();
                    chunkMeteors.pop_back();

                    std::vector<EquipmentActionOutput> destroyActions;
                    int effMaxHp = max_hp + player_equipment.bonus_max_hp;
                    int effMaxEn = data.max_energy + player_equipment.bonus_max_energy;
                    player_equipment.NotifyEvent(EquipTriggerEvent::ON_DESTROY_OBJECT,
                        data.hp, effMaxHp, data.energy, effMaxEn, data.weapon_heat, gamerules.max_heat,
                        0, data.xyz, data.view_dir, mob_manager.GetActiveMobs(),
                        !potok_cr.empty(), potok_cr.empty() ? 0u : (unsigned)potok_cr.front().out1.id, destroyActions);
                    for (const auto& act : destroyActions)
                    {
                        if (act.fired_mob_attack)
                        {
                            mob_manager.SpawnPlayerConfiguredAttack(act.mob_id, act.attack_slot, act.origin, act.direction, gamerules.damage_mult + player_equipment.bonus_damage_mult);
                        }
                    }
                }

                shards[bestShardIdx].dirty = true;
            }
        }
    }
}

// Поднятие дропа
bool gg::up_lut()
{
    if (!IsActionPressed(ACT_INTERACT)) return false;

    Ray ray;
    ray.position = data.camera.position;
    ray.direction = Vector3Normalize(Vector3Subtract(data.camera.target, data.camera.position));

    int bestIdx = -1;
    float closestDist = 40.0f;

    for (int i = 0; i < (int)droped.size(); i++)
    {
        RayCollision hit = GetRayCollisionSphere(ray, droped[i].xyz, 1.35f);
        if (hit.hit && hit.distance <= closestDist)
        {
            Vector3 toTarget = Vector3Subtract(hit.point, ray.position);
            if (Vector3DotProduct(ray.direction, toTarget) > 0.0f)
            {
                closestDist = hit.distance;
                bestIdx = i;
            }
        }
    }

    if (bestIdx == -1) return false;

    slot picked = droped[bestIdx].up();
    slot rem = inv.add_prefer_hotbar(picked);

    if (rem.predmet < picked.predmet)
    {
        PlayDropPickupSound();
    }

    if (rem.id != 0 && rem.predmet > 0)
    {
        droped[bestIdx].slote = rem;
    }
    else
    {
        droped[bestIdx] = droped.back();
        droped.pop_back();
    }

    return true; // Предмет под прицелом обработан — блокируем взаимодействие с постройками на фоне!
}

void gg::scan()
{
    bool scanHeld = IsActionDown(ACT_SCAN);

    if (!scanHeld || data.energy_locked || data.energy <= 0)
    {
        data.is_scanning = false;
        data.scan_timer = 0.0f;
        data.scan_target_grid = { 999999, 999999, 999999 };
        return;
    }

    data.is_scanning = true;

    const float maxScanBeamDist = 75.0f;
    Ray ray;
    ray.position = data.camera.position;
    ray.direction = Vector3Normalize(Vector3Subtract(data.camera.target, data.camera.position));

    int hitShard = -1;
    GridPos hitChunkCoord = { 0, 0, 0 };
    int hitIdx = -1;
    float closest = maxScanBeamDist;

    GridPos baseChunk = WorldToChunkCoord(data.xyz);
    for (int dxCh = -1; dxCh <= 1; dxCh++)
    {
        for (int dyCh = -1; dyCh <= 1; dyCh++)
        {
            for (int dzCh = -1; dzCh <= 1; dzCh++)
            {
                GridPos checkChunk = { baseChunk.x + dxCh, baseChunk.y + dyCh, baseChunk.z + dzCh };
                int sIdx = GetShardIndexForChunk(checkChunk);

                auto chunkIt = shards[sIdx].chunks.find(checkChunk);
                if (chunkIt == shards[sIdx].chunks.end()) continue;

                const auto& mList = chunkIt->second.meteors;
                for (int i = 0; i < (int)mList.size(); i++)
                {
                    const meteor& m = mList[i];
                    if (m.hp == 0 || m.radius == 0) continue;

                    Vector3 mPos = m.spawn_grid.toWorld();
                    float r = (float)m.radius * (float)radius_m;

                    RayCollision hit = GetRayCollisionSphere(ray, mPos, r);
                    if (hit.hit && hit.distance <= closest)
                    {
                        Vector3 toTarget = Vector3Subtract(hit.point, ray.position);
                        if (Vector3DotProduct(ray.direction, toTarget) > 0.0f)
                        {
                            closest = hit.distance;
                            hitShard = sIdx;
                            hitChunkCoord = checkChunk;
                            hitIdx = i;
                        }
                    }
                }
            }
        }
    }

    if (hitShard == -1 || hitIdx == -1)
    {
        data.scan_timer = 0.0f;
        data.scan_target_grid = { 999999, 999999, 999999 };
        return;
    }

    auto targetChunkIt = shards[hitShard].chunks.find(hitChunkCoord);
    if (targetChunkIt == shards[hitShard].chunks.end() || hitIdx >= (int)targetChunkIt->second.meteors.size())
    {
        data.scan_timer = 0.0f;
        data.scan_target_grid = { 999999, 999999, 999999 };
        return;
    }

    meteor& target = targetChunkIt->second.meteors[hitIdx];

    auto modIt = modified_meteors.find(target.spawn_grid);
    bool alreadyScanned = target.scanned || (modIt != modified_meteors.end() && modIt->second.scanned);
    if (alreadyScanned)
    {
        target.scanned = true;
        data.is_scanning = false;
        data.scan_timer = 1.0f;
        data.scan_target_grid = target.spawn_grid;
        return;
    }

    if (!(data.scan_target_grid == target.spawn_grid))
    {
        data.scan_target_grid = target.spawn_grid;
        data.scan_timer = 0.0f;
    }

    const OreType& oreInfo = target.get_ore_info();
    float duration = (oreInfo.scan_time > 0.1f) ? oreInfo.scan_time : 2.0f;

    data.scan_timer += GetFrameTime() / duration;

    if (data.scan_timer >= 1.0f)
    {
        data.scan_timer = 1.0f;
        target.scanned = true;
        update_known_meteor_hp(target.spawn_grid, target.hp, true, target.radius, target.ore_idx);

        unsigned pts = (oreInfo.scan_points > 0) ? oreInfo.scan_points : 1;
        scan_stats.scanned_meteors += pts;
        add_scan_to_active_tech(1, pts);
    }
}

extern Vector2 last_clicked_craft_btn_center;

// Открытие инвентаря и тик энергии/крафта
void gg::open_bacpac()
{
    Vector3 safeDropPos = Vector3Add(data.xyz, Vector3Scale(data.view_dir, 4.0f));
    safeDropPos.y -= 0.5f;

    auto giveCraftedResult = [&](out_2slot crafted) {
        if (crafted.i1.id != 0 && crafted.i1.predmet > 0)
        {
            slot ost1 = inv.add(crafted.i1);
            if (ost1.id != 0 && ost1.predmet > 0)
            {
                droped.push_back(drop(safeDropPos, ost1));
            }
        }
        if (crafted.i2.id != 0 && crafted.i2.predmet > 0)
        {
            slot ost2 = inv.add(crafted.i2);
            if (ost2.id != 0 && ost2.predmet > 0)
            {
                droped.push_back(drop(safeDropPos, ost2));
            }
        }
    };

    bool anyMenuOpen = data.open || data.move_mod || has_opened_block || has_opened_inserter || has_opened_drill || has_opened_lab || has_opened_tech_tree || has_opened_map;

    int effMaxHp = max_hp + player_equipment.bonus_max_hp;
    int effMaxEn = data.max_energy + player_equipment.bonus_max_energy;
    float effCraftSpeed = (float)data.sped_crawt * std::max(0.1f, gamerules.craft_speed_mult + player_equipment.bonus_craft_speed_mult);

    data.energy_timer += GetFrameTime();
    while (data.energy_timer >= 0.1f)
    {
        data.energy_timer -= 0.1f;
        int prevEnergy = data.energy;
        int prevHeat = data.weapon_heat;

        for (size_t h = 0; h < player_equipment.hand_slots.size(); h++)
        {
            if (player_equipment.hand_slots[h].cooldown_timer > 0)
            {
                player_equipment.hand_slots[h].cooldown_timer--;
            }
        }

        data.energy += gamerules.energy_regen_tick;

        if (!potok_cr.empty() && !data.energy_locked)
        {
            data.energy -= 1;
            unsigned curCraftOutId = (unsigned)potok_cr.front().out1.id;
            giveCraftedResult(tik_crawt(effCraftSpeed));

            std::vector<EquipmentActionOutput> craftActions;
            player_equipment.NotifyEvent(EquipTriggerEvent::ON_CRAFT_QUEUE_TICK,
                data.hp, effMaxHp, data.energy, effMaxEn, data.weapon_heat, gamerules.max_heat,
                0, data.xyz, data.view_dir, mob_manager.GetActiveMobs(),
                true, curCraftOutId, craftActions);
            for (const auto& act : craftActions)
            {
                if (act.fired_mob_attack)
                {
                    mob_manager.SpawnPlayerConfiguredAttack(act.mob_id, act.attack_slot, act.origin, act.direction, gamerules.damage_mult + player_equipment.bonus_damage_mult);
                }
            }
        }

        if (!anyMenuOpen)
        {
            bool isMoving = IsActionDown(ACT_MOVE_FWD) || IsActionDown(ACT_MOVE_BACK) || IsActionDown(ACT_MOVE_LEFT) || IsActionDown(ACT_MOVE_RIGHT);
            bool wantsSprint = IsActionDown(ACT_SPRINT);
            bool isSprinting = isMoving && wantsSprint && !data.energy_locked;

            if (isSprinting) data.energy -= gamerules.energy_cost_sprint;
            else if (isMoving) data.energy -= gamerules.energy_cost_move;

            if (data.is_scanning && !data.energy_locked && data.energy > 0)
            {
                data.energy -= gamerules.energy_cost_scan;
            }

            if (IsEquippedMiningToolActive() && !data.energy_locked && data.energy > 0)
            {
                data.energy -= 1;
                data.heat_idle_timer = 0.0f;

                data.mining_heat_ticks++;
                if (data.mining_heat_ticks >= 10)
                {
                    data.mining_heat_ticks = 0;
                    if (data.weapon_heat < gamerules.max_heat) data.weapon_heat++;
                }
            }
            else
            {
                data.mining_heat_ticks = 0;
            }
        }
        else
        {
            // При открытии меню сбрасываем накопление нагрева, но остужаем по стандартному таймеру (без эксплойта)
            data.mining_heat_ticks = 0;
            data.heat_idle_timer += 0.1f;
            if (data.heat_idle_timer >= 1.0f && data.weapon_heat > 0)
            {
                data.weapon_heat--;
            }
        }

        if (data.shoot_wait_ticks > 0) data.shoot_wait_ticks--;

        if (data.mine_wait_ticks > 0.0f)
        {
            data.mine_wait_ticks -= 1.0f;
            if (data.mine_wait_ticks < 0.0f) data.mine_wait_ticks = 0.0f;
        }

        float coolInterval = (gamerules.heat_cool_interval > 0.05f) ? gamerules.heat_cool_interval : 1.0f;
        if (data.heat_idle_timer >= coolInterval && data.weapon_heat > 0 && !anyMenuOpen)
        {
            data.weapon_heat--;
        }

        if (data.weapon_heat >= gamerules.max_heat)
        {
            if (!overheat_damage_triggered)
            {
                overheat_damage_triggered = true;
                int prevHp = data.hp;
                int dmg = std::max(1, (effMaxHp * 10) / 100);
                data.hp = (data.hp > dmg) ? (data.hp - dmg) : 0;
                UpdateDamageAndCracks(prevHp);
            }
        }
        else if (data.weapon_heat < gamerules.max_heat)
        {
            overheat_damage_triggered = false;
        }

        if (data.energy > effMaxEn) data.energy = effMaxEn;
        if (data.energy < 0) data.energy = 0;

        if (data.energy != prevEnergy)
        {
            std::vector<EquipmentActionOutput> enActions;
            player_equipment.NotifyEvent(EquipTriggerEvent::ON_ENERGY_CHANGED,
                data.hp, effMaxHp, data.energy, effMaxEn, data.weapon_heat, gamerules.max_heat,
                0, data.xyz, data.view_dir, mob_manager.GetActiveMobs(),
                !potok_cr.empty(), potok_cr.empty() ? 0u : (unsigned)potok_cr.front().out1.id, enActions);
            for (const auto& act : enActions)
            {
                if (act.fired_mob_attack)
                {
                    mob_manager.SpawnPlayerConfiguredAttack(act.mob_id, act.attack_slot, act.origin, act.direction, gamerules.damage_mult + player_equipment.bonus_damage_mult);
                }
            }
        }
        if (data.weapon_heat != prevHeat)
        {
            std::vector<EquipmentActionOutput> heatActions;
            player_equipment.NotifyEvent(EquipTriggerEvent::ON_HEAT_CHANGED,
                data.hp, effMaxHp, data.energy, effMaxEn, data.weapon_heat, gamerules.max_heat,
                0, data.xyz, data.view_dir, mob_manager.GetActiveMobs(),
                !potok_cr.empty(), potok_cr.empty() ? 0u : (unsigned)potok_cr.front().out1.id, heatActions);
            for (const auto& act : heatActions)
            {
                if (act.fired_mob_attack)
                {
                    mob_manager.SpawnPlayerConfiguredAttack(act.mob_id, act.attack_slot, act.origin, act.direction, gamerules.damage_mult + player_equipment.bonus_damage_mult);
                }
            }
        }

        if (data.energy <= 10) data.energy_locked = true;
        else if (data.energy > 50) data.energy_locked = false;

        if (data.energy < 5) data.low_speed_mode = true;
        else if (data.energy > 20) data.low_speed_mode = false;
    }

    // Зацикленный звук шипения перегрева с громкостью 0.0f .. 1.0f пропорционально weapon_heat / 15.0f
    EnsurePlayerAudioLoaded();
    if (player_audio.overheat_hiss.frameCount > 0)
    {
        if (data.weapon_heat > 0)
        {
            float heatRatio = std::clamp((float)data.weapon_heat / 15.0f, 0.0f, 1.0f);
            SetSoundVolume(player_audio.overheat_hiss, heatRatio);
            if (!IsSoundPlaying(player_audio.overheat_hiss))
            {
                PlaySound(player_audio.overheat_hiss);
            }
        }
        else if (IsSoundPlaying(player_audio.overheat_hiss))
        {
            StopSound(player_audio.overheat_hiss);
        }
    }

    if (data.open == true && !has_opened_block && !has_opened_inserter && !has_opened_drill && !has_opened_tech_tree)
    {
        Vector3 safeDropPos = Vector3Add(data.xyz, Vector3Scale(data.view_dir, 4.0f));
        safeDropPos.y -= 0.5f;
        int s = inv.update_drag_and_drop(safeDropPos);
        inv.draw(safeDropPos);

        int selected_craft = inv.draw_craft_list(cr);
        if (selected_craft != -1 && selected_craft < (int)cr.size())
        {
            bool isShiftHeld = IsActionDown(ACT_SPRINT);
            bool isMouseClick = IsActionDown(ACT_MINE) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);

            auto calcTotalIngredients = [&](int recId, unsigned craftCount) -> int {
                const crawt& rec = cr[recId];
                int perOne = 0;
                if (rec.in1.id != 0) perOne += (int)rec.in1.predmet;
                if (rec.in2.id != 0) perOne += (int)rec.in2.predmet;
                if (rec.in3.id != 0) perOne += (int)rec.in3.predmet;
                return perOne * (int)craftCount;
            };

            if (isShiftHeld && isMouseClick)
            {
                unsigned perCraft = (unsigned)cr[selected_craft].out1.predmet;
                if (perCraft == 0) perCraft = 1;

                unsigned maxCount = 100 / perCraft;
                if (maxCount < 1) maxCount = 1;

                for (unsigned c = maxCount; c >= 1; c--)
                {
                    if (crawter(selected_craft, c))
                    {
                        SpawnCraftSparks(last_clicked_craft_btn_center, calcTotalIngredients(selected_craft, c));
                        break;
                    }
                }
            }
            else if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
            {
                if (crawter(selected_craft, 1))
                {
                    SpawnCraftSparks(last_clicked_craft_btn_center, calcTotalIngredients(selected_craft, 1));
                }
            }
            else if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))
            {
                for (unsigned c = 5; c >= 1; c--)
                {
                    if (crawter(selected_craft, c))
                    {
                        SpawnCraftSparks(last_clicked_craft_btn_center, calcTotalIngredients(selected_craft, c));
                        break;
                    }
                }
            }
        }

        int cancel_idx = inv.draw_craft_queue(potok_cr, cr);
        if (cancel_idx != -1 && cancel_idx < (int)potok_cr.size())
        {
            unsigned rec_id = potok_cr[cancel_idx].recipe_id;
            int rem_count = potok_cr[cancel_idx].count;

            if (rec_id < cr.size() && rem_count > 0)
            {
                for (int k = 0; k < rem_count; k++)
                {
                    if (cr[rec_id].in1.id != 0 && cr[rec_id].in1.predmet > 0)
                    {
                        slot ost = inv.add(cr[rec_id].in1);
                        if (ost.id != 0 && ost.predmet > 0) droped.push_back(drop(data.camera.target, ost));
                    }
                    if (cr[rec_id].in2.id != 0 && cr[rec_id].in2.predmet > 0)
                    {
                        slot ost = inv.add(cr[rec_id].in2);
                        if (ost.id != 0 && ost.predmet > 0) droped.push_back(drop(data.camera.target, ost));
                    }
                    if (cr[rec_id].in3.id != 0 && cr[rec_id].in3.predmet > 0)
                    {
                        slot ost = inv.add(cr[rec_id].in3);
                        if (ost.id != 0 && ost.predmet > 0) droped.push_back(drop(data.camera.target, ost));
                    }
                }
            }

            potok_cr.erase(potok_cr.begin() + cancel_idx);
        }

        if (s == 1)
        {
            drop new_drop(data.camera.target, inv.dragged_item);
            droped.push_back(new_drop);
            inv.dragged_item = { 0, 0 };
            PlayDropThrowSound();
        }

        UpdateAndDrawCraftSparks();
    }
}

static Mesh stars_skybox_mesh = { 0 };
static Material stars_skybox_mat = { 0 };
static bool stars_skybox_initialized = false;

void UnloadPlayerVisuals()
{
    if (stars_skybox_initialized)
    {
        if (stars_skybox_mesh.vaoId != 0 || stars_skybox_mesh.vertices != nullptr)
        {
            UnloadMesh(stars_skybox_mesh);
            stars_skybox_mesh = { 0 };
        }
        if (stars_skybox_mat.shader.id != 0)
        {
            UnloadMaterial(stars_skybox_mat);
            stars_skybox_mat = { 0 };
        }
        stars_skybox_initialized = false;
    }
}

// Звёздное небо вокруг игрока (запечённый статический Mesh -> 1 Draw Call)
static void DrawStarsSkybox(const Vector3& camPos)
{
    if (!stars_skybox_initialized)
    {
        stars_skybox_initialized = true;
        const int starCount = 1200;
        const float skyDist = 2000.0f;

        stars_skybox_mesh.vertexCount = starCount * 6;
        stars_skybox_mesh.triangleCount = starCount * 2;
        stars_skybox_mesh.vertices = (float*)MemAlloc(stars_skybox_mesh.vertexCount * 3 * sizeof(float));
        stars_skybox_mesh.colors = (unsigned char*)MemAlloc(stars_skybox_mesh.vertexCount * 4 * sizeof(unsigned char));

        int vIdx = 0;
        int cIdx = 0;

        for (int i = 0; i < starCount; i++)
        {
            Vector3 d = {
                (float)GetRandomValue(-1000, 1000),
                (float)GetRandomValue(-1000, 1000),
                (float)GetRandomValue(-1000, 1000)
            };
            if (Vector3LengthSqr(d) < 0.0001f) d.z = 1.0f;
            d = Vector3Normalize(d);

            int tint = GetRandomValue(0, 10);
            Color c = WHITE;
            if (tint < 3) c = { 180, 210, 255, 255 };
            else if (tint > 7) c = { 255, 235, 190, 255 };
            c.a = (unsigned char)GetRandomValue(110, 255);

            float halfSz = ((GetRandomValue(1, 10) > 8) ? 3.5f : 2.0f) * 0.65f;
            Vector3 center = Vector3Scale(d, skyDist);

            Vector3 refUp = (std::fabs(d.y) < 0.95f) ? Vector3{ 0.0f, 1.0f, 0.0f } : Vector3{ 1.0f, 0.0f, 0.0f };
            Vector3 right = Vector3Normalize(Vector3CrossProduct(refUp, d));
            Vector3 up = Vector3CrossProduct(d, right);

            Vector3 rOff = Vector3Scale(right, halfSz);
            Vector3 uOff = Vector3Scale(up, halfSz);

            Vector3 p0 = Vector3Subtract(Vector3Subtract(center, rOff), uOff);
            Vector3 p1 = Vector3Subtract(Vector3Add(center, rOff), uOff);
            Vector3 p2 = Vector3Add(Vector3Add(center, rOff), uOff);
            Vector3 p3 = Vector3Add(Vector3Subtract(center, rOff), uOff);

            const Vector3 quadVerts[6] = { p0, p1, p2, p0, p2, p3 };
            for (int k = 0; k < 6; k++)
            {
                stars_skybox_mesh.vertices[vIdx++] = quadVerts[k].x;
                stars_skybox_mesh.vertices[vIdx++] = quadVerts[k].y;
                stars_skybox_mesh.vertices[vIdx++] = quadVerts[k].z;

                stars_skybox_mesh.colors[cIdx++] = c.r;
                stars_skybox_mesh.colors[cIdx++] = c.g;
                stars_skybox_mesh.colors[cIdx++] = c.b;
                stars_skybox_mesh.colors[cIdx++] = c.a;
            }
        }

        UploadMesh(&stars_skybox_mesh, false);
        stars_skybox_mat = LoadMaterialDefault();
    }

    if (stars_skybox_mesh.vaoId != 0)
    {
        rlDisableBackfaceCulling();
        DrawMesh(stars_skybox_mesh, stars_skybox_mat, MatrixTranslate(camPos.x, camPos.y, camPos.z));
        rlEnableBackfaceCulling();
    }
}

// Космическая пыль в кубе 3x3x3 м вокруг головы игрока: единый батч RL_LINES -> 1 Draw Call
void gg::DrawSpaceDust() const
{
    static std::vector<Vector3> worldDustPool;
    static bool initialized = false;

    const float halfBox = 1.5f; // Куб 3x3x3 м (-1.5 .. +1.5 вокруг головы)
    const float boxSize = 3.0f;

    auto randOffset = []() -> float {
        return (float)GetRandomValue(-1500, 1500) / 1000.0f;
    };

    if (!initialized)
    {
        worldDustPool.reserve(90);
        for (int i = 0; i < 90; i++)
        {
            worldDustPool.push_back({
                data.xyz.x + randOffset(),
                data.xyz.y + randOffset(),
                data.xyz.z + randOffset()
            });
        }
        initialized = true;
    }

    float speed = Vector3Length(data.speed_enertion);
    Vector3 streakDir = (speed > 0.05f)
        ? Vector3Scale(data.speed_enertion, 1.0f / speed)
        : Vector3Normalize(data.view_dir);
    float streakLen = 0.015f + std::min(speed * 0.03f, 0.45f);

    rlBegin(RL_LINES);
    for (size_t i = 0; i < worldDustPool.size(); i++)
    {
        Vector3& wp = worldDustPool[i];
        Vector3 rel = Vector3Subtract(wp, data.xyz);

        // Если игрок телепортировался или загрузил сейв далеко — переносим пылинку в новый куб
        if (std::fabs(rel.x) > 15.0f || std::fabs(rel.y) > 15.0f || std::fabs(rel.z) > 15.0f)
        {
            wp = { data.xyz.x + randOffset(), data.xyz.y + randOffset(), data.xyz.z + randOffset() };
            rel = Vector3Subtract(wp, data.xyz);
        }

        // При выходе за грань куба перебрасываем на противоположную сторону (вперёд по курсу) со случайным смещением
        if (rel.x < -halfBox)
        {
            wp.x = data.xyz.x + halfBox - std::fmod(-rel.x - halfBox, boxSize);
            wp.y = data.xyz.y + randOffset();
            wp.z = data.xyz.z + randOffset();
        }
        else if (rel.x > halfBox)
        {
            wp.x = data.xyz.x - halfBox + std::fmod(rel.x - halfBox, boxSize);
            wp.y = data.xyz.y + randOffset();
            wp.z = data.xyz.z + randOffset();
        }

        rel = Vector3Subtract(wp, data.xyz);
        if (rel.y < -halfBox)
        {
            wp.y = data.xyz.y + halfBox - std::fmod(-rel.y - halfBox, boxSize);
            wp.x = data.xyz.x + randOffset();
            wp.z = data.xyz.z + randOffset();
        }
        else if (rel.y > halfBox)
        {
            wp.y = data.xyz.y - halfBox + std::fmod(rel.y - halfBox, boxSize);
            wp.x = data.xyz.x + randOffset();
            wp.z = data.xyz.z + randOffset();
        }

        rel = Vector3Subtract(wp, data.xyz);
        if (rel.z < -halfBox)
        {
            wp.z = data.xyz.z + halfBox - std::fmod(-rel.z - halfBox, boxSize);
            wp.x = data.xyz.x + randOffset();
            wp.y = data.xyz.y + randOffset();
        }
        else if (rel.z > halfBox)
        {
            wp.z = data.xyz.z - halfBox + std::fmod(rel.z - halfBox, boxSize);
            wp.x = data.xyz.x + randOffset();
            wp.y = data.xyz.y + randOffset();
        }

        rel = Vector3Subtract(wp, data.xyz);
        float dist = Vector3Length(rel);
        if (dist < 0.25f) continue; // Не лезем прямо в объектив камеры

        float edgeFade = 1.0f - Clamp(dist / 2.3f, 0.0f, 1.0f);
        float alpha = (0.35f + std::min(speed * 0.05f, 0.55f)) * edgeFade;
        if (alpha <= 0.04f) continue;

        Vector3 worldEnd = Vector3Subtract(wp, Vector3Scale(streakDir, streakLen));
        Color col = Fade(SKYBLUE, alpha);

        rlColor4ub(col.r, col.g, col.b, col.a);
        rlVertex3f(wp.x, wp.y, wp.z);
        rlVertex3f(worldEnd.x, worldEnd.y, worldEnd.z);
    }
    rlEnd();
}

static std::vector<ImpactDebrisParticle> impact_debris_pool;

void SpawnImpactDebris(Vector3 hitPoint, Vector3 hitNormal, Texture2D tex, Color tint, float impactSpeed)
{
    if (impactSpeed < 1.5f) return;

    int count = std::clamp((int)(impactSpeed * 6.0f), 12, 95);
    float launchScale = std::clamp(impactSpeed * 1.15f, 4.0f, 38.0f);

    Vector3 nrm = (Vector3LengthSqr(hitNormal) > 0.0001f)
        ? Vector3Normalize(hitNormal)
        : Vector3{ 0.0f, 1.0f, 0.0f };

    // Базис вокруг нормали для формирования конуса разлёта
    Vector3 refUp = (std::fabs(nrm.y) < 0.95f) ? Vector3{ 0.0f, 1.0f, 0.0f } : Vector3{ 1.0f, 0.0f, 0.0f };
    Vector3 tangent = Vector3Normalize(Vector3CrossProduct(refUp, nrm));
    Vector3 bitangent = Vector3CrossProduct(nrm, tangent);

    // Вырезаем случайный квадратик 4x4 или 8x8 пикселей из текстуры
    int patchPx = (GetRandomValue(0, 1) == 0) ? 4 : 8;
    Rectangle uvRect = { 0.0f, 0.0f, 1.0f, 1.0f };
    if (tex.id != 0 && tex.width > 0 && tex.height > 0)
    {
        int wPx = std::min(patchPx, tex.width);
        int hPx = std::min(patchPx, tex.height);
        int maxStartX = std::max(0, tex.width - wPx);
        int maxStartY = std::max(0, tex.height - hPx);
        int sx = (maxStartX > 0) ? GetRandomValue(0, maxStartX) : 0;
        int sy = (maxStartY > 0) ? GetRandomValue(0, maxStartY) : 0;

        uvRect.x = (float)sx / (float)tex.width;
        uvRect.y = (float)sy / (float)tex.height;
        uvRect.width = (float)wPx / (float)tex.width;
        uvRect.height = (float)hPx / (float)tex.height;
    }

    if (impact_debris_pool.size() > 1200)
    {
        impact_debris_pool.erase(impact_debris_pool.begin(), impact_debris_pool.begin() + count);
    }

    for (int i = 0; i < count; i++)
    {
        // Направление в широком конусе вокруг hitNormal + случайный разброс во все стороны
        float phi = ((float)GetRandomValue(0, 3599) / 10.0f) * DEG2RAD;
        float coneSpread = (float)GetRandomValue(25, 130) / 100.0f;
        Vector3 coneDir = Vector3Add(
            nrm,
            Vector3Add(
                Vector3Scale(tangent, std::cos(phi) * coneSpread),
                Vector3Scale(bitangent, std::sin(phi) * coneSpread)
            )
        );

        Vector3 omniRand = {
            (float)GetRandomValue(-100, 100) / 100.0f,
            (float)GetRandomValue(-100, 100) / 100.0f,
            (float)GetRandomValue(-100, 100) / 100.0f
        };
        Vector3 dir = Vector3Add(coneDir, Vector3Scale(omniRand, 0.65f));
        if (Vector3LengthSqr(dir) > 0.0001f) dir = Vector3Normalize(dir);
        else dir = nrm;

        float speedJitter = (float)GetRandomValue(60, 155) / 100.0f;
        float maxL = (float)GetRandomValue(140, 240) / 100.0f;

        ImpactDebrisParticle p;
        p.pos = Vector3Add(hitPoint, Vector3Scale(nrm, 0.12f));
        p.vel = Vector3Scale(dir, launchScale * speedJitter);
        p.rot = (float)GetRandomValue(0, 359);
        p.rot_speed = (float)GetRandomValue(-620, 620);
        p.size = (float)GetRandomValue(10, 22) / 100.0f;
        p.uv_rect = uvRect;
        p.texture = tex;
        p.tint = tint;
        p.life = maxL;
        p.max_life = maxL;

        // Небольшой индивидуальный сдвиг UV внутри текстуры для разнообразия осколков
        if (tex.id != 0 && tex.width > patchPx && tex.height > patchPx)
        {
            int sx = GetRandomValue(0, tex.width - patchPx);
            int sy = GetRandomValue(0, tex.height - patchPx);
            p.uv_rect.x = (float)sx / (float)tex.width;
            p.uv_rect.y = (float)sy / (float)tex.height;
        }

        impact_debris_pool.push_back(p);
    }
}

void UpdateAndDrawImpactDebris(const Camera3D& camera)
{
    if (impact_debris_pool.empty()) return;

    float dt = GetFrameTime();
    if (dt > 0.05f) dt = 0.05f;
    if (dt < 0.0f) dt = 0.0f;

    Vector3 camDir = Vector3Normalize(Vector3Subtract(camera.target, camera.position));
    Vector3 camRight = Vector3Normalize(Vector3CrossProduct(camDir, camera.up));
    Vector3 camUp = Vector3CrossProduct(camRight, camDir);

    // Сортируем по texture.id, чтобы отрисовать все осколки с одинаковой текстурой за один батч RL_QUADS
    std::sort(impact_debris_pool.begin(), impact_debris_pool.end(),
              [](const ImpactDebrisParticle& a, const ImpactDebrisParticle& b) {
                  return a.texture.id < b.texture.id;
              });

    // 1. Батч-отрисовка текстурных осколков (1 rlSetTexture + RL_QUADS на каждую уникальную текстуру)
    rlDisableBackfaceCulling();
    size_t idx = 0;
    while (idx < impact_debris_pool.size() && impact_debris_pool[idx].texture.id == 0)
    {
        idx++;
    }

    while (idx < impact_debris_pool.size())
    {
        unsigned int curTexId = impact_debris_pool[idx].texture.id;
        rlSetTexture(curTexId);
        rlBegin(RL_QUADS);
        rlNormal3f(-camDir.x, -camDir.y, -camDir.z);

        while (idx < impact_debris_pool.size() && impact_debris_pool[idx].texture.id == curTexId)
        {
            const ImpactDebrisParticle& p = impact_debris_pool[idx];

            float lifeRatio = std::clamp(p.life / p.max_life, 0.0f, 1.0f);
            float alpha = (lifeRatio > 0.35f) ? 1.0f : (lifeRatio / 0.35f);
            Color col = Fade(p.tint, alpha);

            float rad = p.rot * DEG2RAD;
            float c = std::cos(rad);
            float s = std::sin(rad);
            float half = p.size * 0.5f;

            Vector3 rightRot = Vector3Add(Vector3Scale(camRight, c * half), Vector3Scale(camUp, s * half));
            Vector3 upRot    = Vector3Add(Vector3Scale(camRight, -s * half), Vector3Scale(camUp, c * half));

            Vector3 v0 = Vector3Subtract(Vector3Subtract(p.pos, rightRot), upRot);
            Vector3 v1 = Vector3Subtract(Vector3Add(p.pos, rightRot), upRot);
            Vector3 v2 = Vector3Add(Vector3Add(p.pos, rightRot), upRot);
            Vector3 v3 = Vector3Add(Vector3Subtract(p.pos, rightRot), upRot);

            float u0 = p.uv_rect.x;
            float vTex0 = p.uv_rect.y;
            float u1 = p.uv_rect.x + p.uv_rect.width;
            float vTex1 = p.uv_rect.y + p.uv_rect.height;

            rlColor4ub(col.r, col.g, col.b, col.a);
            rlTexCoord2f(u0, vTex1); rlVertex3f(v0.x, v0.y, v0.z);
            rlTexCoord2f(u1, vTex1); rlVertex3f(v1.x, v1.y, v1.z);
            rlTexCoord2f(u1, vTex0); rlVertex3f(v2.x, v2.y, v2.z);
            rlTexCoord2f(u0, vTex0); rlVertex3f(v3.x, v3.y, v3.z);

            idx++;
        }

        rlEnd();
        rlSetTexture(0);
    }
    rlEnableBackfaceCulling();

    // 2. Отрисовка осколков без текстуры (цветные кубики) и обновление физики
    for (int i = (int)impact_debris_pool.size() - 1; i >= 0; i--)
    {
        ImpactDebrisParticle& p = impact_debris_pool[i];

        if (p.texture.id == 0)
        {
            float lifeRatio = std::clamp(p.life / p.max_life, 0.0f, 1.0f);
            float alpha = (lifeRatio > 0.35f) ? 1.0f : (lifeRatio / 0.35f);
            DrawCube(p.pos, p.size, p.size, p.size, Fade(p.tint, alpha));
        }

        if (!is_game_paused)
        {
            p.life -= dt;
            if (p.life <= 0.0f)
            {
                impact_debris_pool[i] = impact_debris_pool.back();
                impact_debris_pool.pop_back();
                continue;
            }

            p.pos = Vector3Add(p.pos, Vector3Scale(p.vel, dt));
            p.vel = Vector3Scale(p.vel, std::max(0.0f, 1.0f - 0.75f * dt));
            p.rot += p.rot_speed * dt;
        }
    }
}


void gg::draw(const Model& laser_m, const Model& boom_m) const
{
    DrawSpaceDust();
    UpdateAndDrawImpactDebris(data.camera);

    Vector3 forward = (Vector3LengthSqr(data.view_dir) > 0.0001f) ? Vector3Normalize(data.view_dir) : Vector3{ 0.0f, 0.0f, 1.0f };
    Vector3 camUp = (Vector3LengthSqr(data.camera.up) > 0.0001f) ? Vector3Normalize(data.camera.up) : Vector3{ 0.0f, 1.0f, 0.0f };
    Vector3 right = Vector3Normalize(Vector3CrossProduct(forward, camUp));
    Vector3 up = Vector3Normalize(Vector3CrossProduct(right, forward));

    // 1. Отрисовка 3D-модели персонажа с анимацией из .glb (в режимах от 3-го лица)
    if (view_mode != CameraViewMode::FIRST_PERSON)
    {
        std::string chosenModel = gamerules.model_idle;
        float speed = Vector3Length(data.speed_enertion);
        if (hurt_anim_timer > 0.0f && gamerules.model_hurt != "none")
        {
            chosenModel = gamerules.model_hurt;
        }
        else if (speed > 0.45f)
        {
            Vector3 moveDir = Vector3Scale(data.speed_enertion, 1.0f / speed);
            float fDot = Vector3DotProduct(moveDir, forward);
            float rDot = Vector3DotProduct(moveDir, right);
            bool isSprint = IsActionDown(ACT_SPRINT) && speed > gamerules.base_speed * 1.1f;

            if (isSprint && gamerules.model_move_sprint != "none") chosenModel = gamerules.model_move_sprint;
            else if (fDot > 0.45f && rDot > 0.45f && gamerules.model_move_fr != "none") chosenModel = gamerules.model_move_fr;
            else if (fDot > 0.45f && rDot < -0.45f && gamerules.model_move_fl != "none") chosenModel = gamerules.model_move_fl;
            else if (fDot < -0.45f && rDot > 0.45f && gamerules.model_move_br != "none") chosenModel = gamerules.model_move_br;
            else if (fDot < -0.45f && rDot < -0.45f && gamerules.model_move_bl != "none") chosenModel = gamerules.model_move_bl;
            else if (fDot >= 0.45f && gamerules.model_move_fwd != "none") chosenModel = gamerules.model_move_fwd;
            else if (fDot <= -0.45f && gamerules.model_move_back != "none") chosenModel = gamerules.model_move_back;
            else if (rDot >= 0.45f && gamerules.model_move_right != "none") chosenModel = gamerules.model_move_right;
            else if (rDot <= -0.45f && gamerules.model_move_left != "none") chosenModel = gamerules.model_move_left;
        }

        AnimatedGlbModel* charMdl = GetOrLoadAnimatedGlb(chosenModel);
        if (charMdl != nullptr)
        {
            Matrix rotMat = MatrixLookAt({ 0.0f, 0.0f, 0.0f }, Vector3Negate(forward), up);
            rotMat = MatrixInvert(rotMat);
            Matrix transMat = MatrixTranslate(data.xyz.x, data.xyz.y, data.xyz.z);
            UpdateAndDrawAnimatedGlb(charMdl, player_model_anim_time, 1.0f, MatrixMultiply(rotMat, transMat), WHITE);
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
            Vector3Scale(right, std::cos(angleRad) * 0.48f),
            Vector3Scale(up, -std::sin(angleRad) * 0.34f - 0.14f)
        );
        Vector3 handWorldPos = Vector3Add(Vector3Add(data.xyz, Vector3Scale(forward, 0.65f)), handScreenOffset);

        const std::string& handModelPath = (hs.fire_anim_timer > 0.0f && def.model_fire != "none") ? def.model_fire : def.model_idle;
        AnimatedGlbModel* handMdl = GetOrLoadAnimatedGlb(handModelPath);
        if (handMdl != nullptr)
        {
            Matrix rotMat = MatrixInvert(MatrixLookAt({ 0.0f, 0.0f, 0.0f }, Vector3Negate(forward), up));
            Matrix transMat = MatrixTranslate(handWorldPos.x, handWorldPos.y, handWorldPos.z);
            UpdateAndDrawAnimatedGlb(handMdl, hs.model_anim_time, 1.2f, MatrixMultiply(rotMat, transMat), WHITE);
        }

        if (hs.face_fx_timer > 0.0f && def.model_face_fx != "none")
        {
            AnimatedGlbModel* fxMdl = GetOrLoadAnimatedGlb(def.model_face_fx);
            if (fxMdl != nullptr)
            {
                Vector3 fxPos = Vector3Add(data.camera.position, Vector3Scale(forward, 0.52f));
                Matrix rotMat = MatrixInvert(MatrixLookAt({ 0.0f, 0.0f, 0.0f }, Vector3Negate(forward), up));
                Matrix transMat = MatrixTranslate(fxPos.x, fxPos.y, fxPos.z);
                float fxTime = 0.0f;
                UpdateAndDrawAnimatedGlb(fxMdl, fxTime, 1.5f, MatrixMultiply(rotMat, transMat), WHITE);
            }
        }
    }

    Vector3 gunPos = Vector3Add(data.camera.position, Vector3Scale(forward, 0.6f));
    gunPos = Vector3Add(gunPos, Vector3Scale(right, -0.45f));
    gunPos = Vector3Add(gunPos, Vector3Scale(up, -0.15f));

    for (size_t i = 0; i < shots.size(); i++)
    {
        Vector3 tailPos = shots[i].pos;
        Vector3 headPos = Vector3Add(shots[i].pos, Vector3Scale(shots[i].dir, 3.5f));
        DrawLaserModelBeam(laser_m, tailPos, headPos, 0.25f, WHITE);
    }

    // Не рисуем луч добычи и сканер, если открыто любое меню
    if (data.open || has_opened_block || has_opened_inserter || has_opened_drill || has_opened_lab || has_opened_tech_tree || has_opened_map) return;

    float drawDt = GetFrameTime();
    if (drawDt > 0.05f) drawDt = 0.05f;
    if (drawDt < 0.0f) drawDt = 0.0f;
    if (mine_debris_cooldown > 0.0f)
    {
        mine_debris_cooldown = std::max(0.0f, mine_debris_cooldown - drawDt);
    }

    // Отрисовка луча ручного бура (добычи) при активности экипированного бурового инструмента
    if (IsEquippedMiningToolActive() && !data.energy_locked && data.energy > 0)
    {
        Ray mineRay = { data.camera.position, forward };
        float hitDist = 100.0f;
        bool hitAny = false;
        RayCollision bestCol = { 0 };
        Texture2D hitMeteorTex = { 0 };

        GridPos baseChunk = WorldToChunkCoord(data.xyz);
        for (int dx = -1; dx <= 1; dx++)
        {
            for (int dy = -1; dy <= 1; dy++)
            {
                for (int dz = -1; dz <= 1; dz++)
                {
                    GridPos checkChunk = { baseChunk.x + dx, baseChunk.y + dy, baseChunk.z + dz };
                    int shardIdx = GetShardIndexForChunk(checkChunk);

                    auto chunkIt = shards[shardIdx].chunks.find(checkChunk);
                    if (chunkIt == shards[shardIdx].chunks.end()) continue;

                    const auto& chunkMeteors = chunkIt->second.meteors;
                    for (size_t i = 0; i < chunkMeteors.size(); i++)
                    {
                        const meteor& m = chunkMeteors[i];
                        if (m.hp == 0 || m.radius == 0) continue;
                        Vector3 mPos = m.spawn_grid.toWorld();
                        RayCollision col = GetRayCollisionSphere(mineRay, mPos, (float)m.radius * radius_m);
                        if (col.hit && col.distance <= hitDist)
                        {
                            if (Vector3DotProduct(forward, Vector3Subtract(col.point, data.camera.position)) > 0.0f)
                            {
                                hitDist = col.distance;
                                hitAny = true;
                                bestCol = col;

                                const OreType& oreInfo = m.get_ore_info();
                                if (oreInfo.tex3d.id != 0) hitMeteorTex = oreInfo.tex3d;
                                else if (m.ore_idx < meteor_textures.size() && meteor_textures[m.ore_idx].id != 0) hitMeteorTex = meteor_textures[m.ore_idx];
                                else hitMeteorTex = { 0 };
                            }
                        }
                    }
                }
            }
        }

        Vector3 beamEnd = Vector3Add(data.camera.position, Vector3Scale(forward, hitDist));
        float pulse = 0.14f + 0.04f * std::sin((float)GetTime() * 35.0f);
        Color beamColor = hitAny ? ORANGE : SKYBLUE;

        DrawLaserModelBeam(laser_m, gunPos, beamEnd, pulse, beamColor);

        if (hitAny && mine_debris_cooldown <= 0.0f)
        {
            SpawnImpactDebris(bestCol.point, bestCol.normal, hitMeteorTex, WHITE, 6.0f);
            mine_debris_cooldown = 0.06f;
        }
    }

    // 3D-анимация сканирующей зелёной сетки (как в Subnautica)
    if (data.is_scanning && !data.energy_locked && data.energy > 0 && data.scan_target_grid.x != 999999)
    {
        Vector3 scanWorld = data.scan_target_grid.toWorld();
        GridPos scanChunk = WorldToChunkCoord(scanWorld);
        int scanShard = GetShardIndexForChunk(scanChunk);

        auto chunkIt = shards[scanShard].chunks.find(scanChunk);
        if (chunkIt != shards[scanShard].chunks.end())
        {
            const auto& mList = chunkIt->second.meteors;
            for (size_t i = 0; i < mList.size(); i++)
            {
                if (mList[i].spawn_grid == data.scan_target_grid && mList[i].hp > 0)
                {
                    Vector3 mPos = scanWorld;
                    float r = (float)mList[i].radius * (float)radius_m;

                    // 1. Внешний зелёный каркас всего объекта
                    if (meteor3d.meshCount > 0)
                    {
                        DrawModelWires(meteor3d, mPos, r * 1.02f, Fade(LIME, 0.35f));
                    }
                    else
                    {
                        DrawSphereWires(mPos, r * 1.02f, 12, 12, Fade(LIME, 0.35f));
                    }

                    // 2. Волна сканирования снизу вверх (-R .. +R), меняющая ширину по сечению объекта
                    float waveT = std::fmod((float)GetTime() * 1.35f, 1.0f);
                    float localY = -r + (2.0f * r * waveT);
                    float sliceRadius = std::sqrt(std::max(0.0f, (r * r) - (localY * localY))) * 1.04f;

                    Vector3 ringCenter = { mPos.x, mPos.y + localY, mPos.z };
                    int segs = 28;
                    for (int k = 0; k < segs; k++)
                    {
                        float a1 = (2.0f * PI * k) / segs;
                        float a2 = (2.0f * PI * (k + 1)) / segs;
                        Vector3 p1 = { ringCenter.x + std::cos(a1) * sliceRadius, ringCenter.y, ringCenter.z + std::sin(a1) * sliceRadius };
                        Vector3 p2 = { ringCenter.x + std::cos(a2) * sliceRadius, ringCenter.y, ringCenter.z + std::sin(a2) * sliceRadius };
                        DrawLine3D(p1, p2, GREEN);
                        DrawLine3D({ p1.x, p1.y - 0.15f, p1.z }, { p2.x, p2.y - 0.15f, p2.z }, Fade(LIME, 0.6f));
                    }

                    // Тонкий луч от сканера игрока к центру сканируемого объекта
                    DrawLine3D(gunPos, ringCenter, Fade(LIME, 0.55f));
                    break;
                }
            }
        }
    }
}

void gg::draw_scanner_hud() const
{
    if (data.open) return;

    const float maxScanDist = 1500.0f;

    Ray ray;
    ray.position = data.camera.position;
    ray.direction = Vector3Normalize(Vector3Subtract(data.camera.target, data.camera.position));

    int hitShard = -1;
    GridPos hitChunkCoord = { 0, 0, 0 };
    int hitIndex = -1;
    float closestDist = maxScanDist;

    GridPos baseChunk = WorldToChunkCoord(data.xyz);
    int chunkRange = std::max(1, (int)std::ceil(maxScanDist / CHUNK_SIZE_METERS));

    for (int dxCh = -chunkRange; dxCh <= chunkRange; dxCh++)
    {
        for (int dyCh = -chunkRange; dyCh <= chunkRange; dyCh++)
        {
            for (int dzCh = -chunkRange; dzCh <= chunkRange; dzCh++)
            {
                GridPos checkChunk = { baseChunk.x + dxCh, baseChunk.y + dyCh, baseChunk.z + dzCh };
                int sIdx = GetShardIndexForChunk(checkChunk);

                auto chunkIt = shards[sIdx].chunks.find(checkChunk);
                if (chunkIt == shards[sIdx].chunks.end()) continue;

                const auto& mList = chunkIt->second.meteors;
                for (int i = 0; i < (int)mList.size(); i++)
                {
                    const meteor& m = mList[i];
                    if (m.radius == 0 || m.hp == 0) continue;

                    Vector3 mWorldPos = m.spawn_grid.toWorld();
                    float r = (float)m.radius * (float)radius_m;
                    float maxCheck = maxScanDist + r;

                    // 1. Сверхбыстрое отсечение по осям (AABB)
                    float dx = mWorldPos.x - ray.position.x;
                    if (std::fabs(dx) > maxCheck) continue;

                    float dy = mWorldPos.y - ray.position.y;
                    if (std::fabs(dy) > maxCheck) continue;

                    float dz = mWorldPos.z - ray.position.z;
                    if (std::fabs(dz) > maxCheck) continue;

                    // 2. Отсечение по квадрату расстояния до поверхности сферы
                    float distSq = dx * dx + dy * dy + dz * dz;
                    if (distSq > maxCheck * maxCheck) continue;

                    // 3. Проверка направления взгляда
                    float dot = dx * ray.direction.x + dy * ray.direction.y + dz * ray.direction.z;
                    if (dot < -r) continue;

                    // 4. Точное пересечение луча
                    RayCollision hit = GetRayCollisionSphere(ray, mWorldPos, r);
                    if (hit.hit && hit.distance <= closestDist)
                    {
                        closestDist = hit.distance;
                        hitShard = sIdx;
                        hitChunkCoord = checkChunk;
                        hitIndex = i;
                    }
                }
            }
        }
    }

    if (hitShard == -1 || hitIndex == -1) return;

    auto targetChunkIt = shards[hitShard].chunks.find(hitChunkCoord);
    if (targetChunkIt == shards[hitShard].chunks.end() || hitIndex >= (int)targetChunkIt->second.meteors.size()) return;

    const meteor& targetMeteor = targetChunkIt->second.meteors[hitIndex];
    Vector3 centerWorld = targetMeteor.spawn_grid.toWorld();

    Vector3 toCenter = Vector3Subtract(centerWorld, data.camera.position);
    if (Vector3DotProduct(ray.direction, toCenter) <= 0.0f) return;

    Vector2 startPos = GetWorldToScreen(centerWorld, data.camera);

    float diagLen = 45.0f;
    float shelfLen = 145.0f;

    Vector2 kneePos = { startPos.x + diagLen, startPos.y - diagLen };
    Vector2 endPos = { kneePos.x + shelfLen, kneePos.y };

    bool inMiningRange = (closestDist <= 40.0f);
    Color lineCol = inMiningRange ? GREEN : SKYBLUE;

    DrawCircleLines((int)startPos.x, (int)startPos.y, 8.0f, lineCol);
    DrawCircleV(startPos, 3.0f, GOLD);
    DrawLineEx(startPos, kneePos, 2.0f, lineCol);
    DrawLineEx(kneePos, endPos, 2.0f, lineCol);

    const OreType& oreInfo = targetMeteor.get_ore_info();
    unsigned oreAmount = targetMeteor.hp;

    int iconSize = 28;
    int iconX = (int)kneePos.x + 6;
    int iconY = (int)kneePos.y - iconSize - 5;

    if (!oreInfo.drops.empty())
    {
        int curX = iconX;
        for (size_t d = 0; d < oreInfo.drops.size(); d++)
        {
            unsigned dropId = oreInfo.drops[d].item_id;
            if (dropId == 0) continue;

            bool hasTex = (dropId < item_textures.size() && item_textures[dropId].id != 0);
            if (hasTex)
            {
                Texture2D tex = item_textures[dropId];
                Rectangle src = { 0.0f, 0.0f, (float)tex.width, (float)tex.height };
                Rectangle dst = { (float)curX, (float)iconY, (float)iconSize, (float)iconSize };
                DrawTexturePro(tex, src, dst, { 0.0f, 0.0f }, 0.0f, WHITE);
            }
            else
            {
                DrawTextRu(TextFormat("#%u", dropId), curX, iconY + 6, 16, GOLD);
            }
            curX += iconSize + 4;
        }
        DrawTextRu(TextFormat("HP:%u", oreAmount), curX + 4, iconY + 6, 18, WHITE);
    }
    else
    {
        DrawTextRu(TextFormat("Empty | HP:%u", oreAmount), iconX, iconY + 6, 18, GRAY);
    }

    int infoY = (int)kneePos.y + 5;
    DrawTextRu(TextFormat("Dist: %.0fm | R: %um", closestDist, (unsigned)targetMeteor.radius), iconX, infoY, 14, inMiningRange ? GREEN : LIGHTGRAY);
}

void gg::draw_damage_hud() const
{
    int sw = GetScreenWidth();
    int sh = GetScreenHeight();

    // 1. Сколы / трещины визора (остаются до восстановления HP выше порога)
    for (size_t i = 0; i < visor_cracks.size(); i++)
    {
        const VisorCrack& vc = visor_cracks[i];
        Vector2 c = { vc.norm_x * (float)sw, vc.norm_y * (float)sh };
        float rBase = 55.0f * vc.scale;
        float rotRad = vc.rotation * DEG2RAD;

        Color mainCrackCol = Fade(Color{ 215, 240, 255, 255 }, 0.72f);
        Color shadowCrackCol = Fade(Color{ 20, 35, 50, 255 }, 0.55f);

        int rays = (vc.variant == 0) ? 7 : ((vc.variant == 1) ? 5 : 9);
        for (int r = 0; r < rays; r++)
        {
            float ang = rotRad + (2.0f * PI * (float)r / (float)rays) + ((r % 2 == 0) ? 0.14f : -0.11f);
            float len1 = rBase * (0.45f + 0.12f * (float)(r % 3));
            float len2 = rBase * (0.95f + 0.18f * (float)((r + 1) % 3));

            Vector2 p1 = { c.x + std::cos(ang) * len1, c.y + std::sin(ang) * len1 };
            Vector2 p2 = { c.x + std::cos(ang + 0.12f) * len2, c.y + std::sin(ang + 0.12f) * len2 };

            DrawLineEx({ c.x + 1.5f, c.y + 1.5f }, { p1.x + 1.5f, p1.y + 1.5f }, 2.2f, shadowCrackCol);
            DrawLineEx(c, p1, 1.8f, mainCrackCol);
            DrawLineEx(p1, p2, 1.3f, mainCrackCol);

            // Поперечная паутинка между соседними лучами
            float nextAng = rotRad + (2.0f * PI * (float)(r + 1) / (float)rays);
            Vector2 pNext = { c.x + std::cos(nextAng) * (len1 * 0.85f), c.y + std::sin(nextAng) * (len1 * 0.85f) };
            DrawLineEx(p1, pNext, 1.1f, Fade(mainCrackCol, 0.75f));

            if (vc.variant == 2 && (r % 2 == 0))
            {
                Vector2 pBranch = { p1.x + std::cos(ang - 0.55f) * (rBase * 0.4f), p1.y + std::sin(ang - 0.55f) * (rBase * 0.4f) };
                DrawLineEx(p1, pBranch, 1.1f, mainCrackCol);
            }
        }
    }

    // 2. Красная виньетка (каёмка) по периметру экрана при получении урона
    if (damage_vignette_alpha > 0.005f)
    {
        const int layers = 16;
        float maxBorder = std::min((float)sw, (float)sh) * 0.14f;
        float step = maxBorder / (float)layers;

        for (int l = 0; l < layers; l++)
        {
            float t = 1.0f - ((float)l / (float)layers);
            float inset = (float)l * step;
            float thick = step + 2.0f;
            float a = damage_vignette_alpha * 0.72f * t;

            Color edgeCol = Fade(Color{ 235, 18, 28, 255 }, a);

            // Верхняя, нижняя, левая и правая полосы каёмки
            DrawRectangle(0, (int)inset, sw, (int)thick, edgeCol);
            DrawRectangle(0, (int)(sh - inset - thick), sw, (int)thick, edgeCol);
            DrawRectangle((int)inset, (int)(inset + thick), (int)thick, (int)(sh - (inset + thick) * 2.0f), edgeCol);
            DrawRectangle((int)(sw - inset - thick), (int)(inset + thick), (int)thick, (int)(sh - (inset + thick) * 2.0f), edgeCol);
        }
    }
}

void gg::interact_conveyor()
{
    if (IsActionPressed(ACT_INTERACT))
    {
        GridTarget hitConv;
        float hitDist = 0.0f;
        if (raycast_conveyor(data.camera, 60.0f, hitConv, hitDist))
        {
            auto gIt = world_grids.find(hitConv.grid_id);
            if (gIt == world_grids.end()) return;
            BuildGrid& g = gIt->second;

            auto it = g.conveyors.find(hitConv.pos);
            if (it == g.conveyors.end()) return;

            conv_handle& h = it->second;
            if (h.type_id >= conv_types.size() || h.pool_idx >= g.conv_pool.size()) return;

            const conv_const_data& info = conv_types[h.type_id];
            conv_payload& p = g.conv_pool[h.pool_idx];
            slot& hand = inv.get_active_slot();

            // 1. Если в руках есть предмет — пробуем положить 1 шт. на конвейер
            if (hand.id != 0 && hand.predmet > 0)
            {
                if (insert_item_to_conveyor(g, hitConv.pos, (unsigned)hand.id, 1, false))
                {
                    hand.predmet -= 1;
                    if (hand.predmet == 0) hand.id = 0;
                    return;
                }
            }

            // 2. Иначе забираем предмет с конвейера в общий рюкзак через inv.add()
            auto tryTakeToBackpack = [&](uint32_t& itemSlot, uint32_t* countSlot) -> bool {
                if (itemSlot == 0) return false;

                // Пробуем добавить 1 единицу в инвентарь
                slot rem = inv.add(slot(itemSlot, 1));
                if (rem.predmet == 0)
                {
                    if (countSlot != nullptr)
                    {
                        *countSlot -= 1;
                        if (*countSlot == 0) itemSlot = 0;
                    }
                    else
                    {
                        itemSlot = 0;
                    }
                    return true;
                }
                return false;
            };

            if (info.use_stack_counts)
            {
                if (tryTakeToBackpack(p.s1, &p.s3)) return;
                if (tryTakeToBackpack(p.s2, &p.s4)) return;
            }
            else
            {
                if (tryTakeToBackpack(p.s1, nullptr)) return;
                if (tryTakeToBackpack(p.s3, nullptr)) return;
                if (tryTakeToBackpack(p.s2, nullptr)) return;
                if (tryTakeToBackpack(p.s4, nullptr)) return;
            }
        }
    }
}
