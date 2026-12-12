#include "structurs.hpp"
#include <sstream>

std::vector<OreType> ore_types;

// Чтение типов руд и правил дропа из ores.txt
void LoadOresData()
{
    UnloadOresData();
    ore_types.clear();

    std::ifstream file = OpenModConfig("ores.txt");
    if (!file.is_open()) return;

    std::string line;
    while (std::getline(file, line))
    {
        if (line.empty() || line.front() == '#' || line.rfind("//", 0) == 0)
        {
            continue;
        }

        std::istringstream iss(line);
        OreType ot;
        size_t dropCount = 0;

        if (!(iss >> ot.spawn_min >> ot.spawn_max >> dropCount))
        {
            continue;
        }

        ot.drops.resize(dropCount);
        // 1. Читаем ID предметов, которые могут выпасть
        for (size_t i = 0; i < dropCount; i++)
        {
            iss >> ot.drops[i].item_id;
        }
        // 2. Читаем диапазоны шансов (1..100) для каждого предмета
        for (size_t i = 0; i < dropCount; i++)
        {
            iss >> ot.drops[i].min_chance >> ot.drops[i].max_chance;
        }

        // 3. Читаем множитель ХП, множитель радиуса, время скана, очки скана и путь к картинке
        if (!(iss >> ot.hp_mult >> ot.radius_mult))
        {
            continue;
        }

        std::string nextTok;
        if (!(iss >> nextTok)) continue;

        // Проверяем, указаны ли scan_time и scan_points или сразу идёт путь к текстуре
        std::string restTok;
        if (iss >> restTok)
        {
            try
            {
                ot.scan_time = std::stof(nextTok);
                if (ot.scan_time < 0.1f) ot.scan_time = 0.1f;
                ot.scan_points = (unsigned)std::stoul(restTok);
                if (!(iss >> ot.texture_path)) continue;
            }
            catch (...)
            {
                ot.texture_path = nextTok;
            }
        }
        else
        {
            ot.texture_path = nextTok;
        }

        // Текстуры не грузим сразу — их подтянет стриминг при входе в биом
        ot.tex3d = { 0 };
        ot.tex2d = { 0 };
        ot.tex_loaded = false;
        ot.tex_loading = false;

        ore_types.push_back(ot);
    }

    file.close();
}

void UnloadOresData()
{
    for (size_t i = 0; i < ore_types.size(); i++)
    {
        if (ore_types[i].tex2d.id != 0 && ore_types[i].tex2d.id != ore_types[i].tex3d.id)
        {
            UnloadTexture(ore_types[i].tex2d);
        }
        if (ore_types[i].tex3d.id != 0)
        {
            UnloadTexture(ore_types[i].tex3d);
        }
    }
}

// Поиск подходящего типа астероида по выпавшему числу (1..100000). Возвращает -1, если пусто
int FindOreTypeByRoll(int roll)
{
    for (int i = 0; i < (int)ore_types.size(); i++)
    {
        if (roll >= ore_types[i].spawn_min && roll <= ore_types[i].spawn_max)
        {
            return i;
        }
    }
    return -1;
}

// Конструктор метеора: считает итоговые ХП и радиус по множителям из ссылки на OreType
meteor::meteor(int gx, int gy, int gz, unsigned base_diam, uint16_t ore_type_index)
    : model(&meteor3d), spawn_grid{ gx, gy, gz }, ore_idx(ore_type_index)
{
    const OreType& info = get_ore_info();
    hp = base_diam * info.hp_mult;
    radius = base_diam * info.radius_mult;
}

const OreType& meteor::get_ore_info() const
{
    static OreType fallback;
    if (ore_idx < ore_types.size()) return ore_types[ore_idx];
    return fallback;
}

// Добыча руды: бросок кубика 1..100; при пересечении диапазонов выпадает несколько предметов
// Добыча руды: бросок кубика 1..100; при пересечении диапазонов выпадает до 3 разных предметов
out_3slot meteor::mine(unsigned dmg)
{
    out_3slot result = { slot(0, 0), slot(0, 0), slot(0, 0) };
    if (hp == 0 || dmg == 0) return result;

    unsigned actualHits = (hp >= dmg) ? dmg : hp;
    hp -= actualHits;

    uint8_t dropAmount = (actualHits > 255) ? 255 : (uint8_t)actualHits;

    const OreType& info = get_ore_info();
    if (info.drops.empty()) return result;

    int roll = GetRandomValue(1, 100);

    auto addDropSlot = [&](slot& s, unsigned id) {
        if (s.id == 0)
        {
            s = slot(id, dropAmount);
            return true;
        }
        if (s.id == id)
        {
            unsigned sum = (unsigned)s.predmet + (unsigned)dropAmount;
            s.predmet = (uint8_t)(sum > 255 ? 255 : sum);
            return true;
        }
        return false;
    };

    for (size_t i = 0; i < info.drops.size(); i++)
    {
        const OreDropRule& rule = info.drops[i];
        if (rule.item_id != 0 && roll >= rule.min_chance && roll <= rule.max_chance)
        {
            if (addDropSlot(result.i1, rule.item_id)) continue;
            if (addDropSlot(result.i2, rule.item_id)) continue;
            addDropSlot(result.i3, rule.item_id);
        }
    }

    return result;
}

// --- ПУЛ 3D-ЧАСТИЦ ИСКР ПРИ ПОПАДАНИИ ЛАЗЕРА ПО МЕТЕОРИТУ ---
static std::vector<MeteorSparkParticle> meteor_sparks;
static constexpr size_t MAX_METEOR_SPARKS = 512;

void ClearMeteorSparks()
{
    meteor_sparks.clear();
}

void SpawnMeteorSparks(Vector3 hitPos, Vector3 normal, Color baseColor, int count)
{
    if (count <= 0) return;

    Vector3 n = normal;
    float nLenSq = Vector3LengthSqr(n);
    if (nLenSq < 1e-6f) n = { 0.0f, 1.0f, 0.0f };
    else n = Vector3Scale(n, 1.0f / std::sqrt(nLenSq));

    for (int i = 0; i < count; i++)
    {
        if (meteor_sparks.size() >= MAX_METEOR_SPARKS)
        {
            meteor_sparks.erase(meteor_sparks.begin());
        }

        // Случайное единичное направление во все стороны с перевесом от поверхности удара (по нормали)
        Vector3 randDir = {
            (float)GetRandomValue(-1000, 1000) * 0.001f,
            (float)GetRandomValue(-1000, 1000) * 0.001f,
            (float)GetRandomValue(-1000, 1000) * 0.001f
        };
        float rLenSq = Vector3LengthSqr(randDir);
        if (rLenSq < 1e-6f) randDir = n;
        else randDir = Vector3Scale(randDir, 1.0f / std::sqrt(rLenSq));

        // Отражаем внутрь полусферы нормали, чтобы искры не улетали внутрь метеорита
        if (Vector3DotProduct(randDir, n) < 0.0f)
        {
            randDir = Vector3Negate(randDir);
        }

        Vector3 dir = Vector3Normalize(Vector3Add(Vector3Scale(randDir, 0.75f), Vector3Scale(n, 0.35f)));
        float speed = (float)GetRandomValue(60, 220) * 0.1f; // 6.0 .. 22.0 м/с

        MeteorSparkParticle sp;
        sp.pos = Vector3Add(hitPos, Vector3Scale(n, 0.08f));
        sp.vel = Vector3Scale(dir, speed);
        sp.max_life = (float)GetRandomValue(18, 42) * 0.01f; // 0.18 .. 0.42 сек
        sp.life = sp.max_life;
        sp.size = (float)GetRandomValue(10, 24) * 0.01f;

        int shade = GetRandomValue(0, 2);
        if (shade == 0) sp.color = YELLOW;
        else if (shade == 1) sp.color = GOLD;
        else sp.color = baseColor;

        meteor_sparks.push_back(sp);
    }
}

void UpdateMeteorSparks(float dt)
{
    if (meteor_sparks.empty() || dt <= 0.0f) return;

    float damping = std::max(0.0f, 1.0f - dt * 2.5f);
    for (size_t i = 0; i < meteor_sparks.size(); )
    {
        MeteorSparkParticle& sp = meteor_sparks[i];
        sp.life -= dt;
        if (sp.life <= 0.0f)
        {
            meteor_sparks[i] = meteor_sparks.back();
            meteor_sparks.pop_back();
            continue;
        }

        sp.pos = Vector3Add(sp.pos, Vector3Scale(sp.vel, dt));
        sp.vel = Vector3Scale(sp.vel, damping);
        ++i;
    }
}

void DrawMeteorSparks()
{
    if (meteor_sparks.empty()) return;

    for (const auto& sp : meteor_sparks)
    {
        float ratio = Clamp(sp.life / sp.max_life, 0.0f, 1.0f);
        unsigned char alpha = (unsigned char)(ratio * 255.0f);
        Color c = { sp.color.r, sp.color.g, sp.color.b, alpha };
        Color core = { 255, 255, 220, alpha };

        Vector3 tail = Vector3Subtract(sp.pos, Vector3Scale(sp.vel, 0.035f));
        DrawLine3D(tail, sp.pos, c);
        DrawSphere(sp.pos, sp.size * ratio, core);
    }
}

void SyncShardMeteors(int shardIdx)
{
    if (shardIdx < 0 || shardIdx >= NUM_SHARDS) return;
    shards[shardIdx].meteors.clear();
    for (const auto& cPair : shards[shardIdx].chunks)
    {
        const auto& list = cPair.second.meteors;
        shards[shardIdx].meteors.insert(shards[shardIdx].meteors.end(), list.begin(), list.end());
    }
    shards[shardIdx].dirty = true;
}

bool DamageOrDestroyMeteor(GridPos meteorGridPos, unsigned dmg, out_3slot* outLoot, bool* outDestroyed)
{
    if (outLoot) *outLoot = { slot(0, 0), slot(0, 0), slot(0, 0) };
    if (outDestroyed) *outDestroyed = false;

    GridPos chunkCoord = WorldToChunkCoord(meteorGridPos.toWorld());
    int sIdx = GetShardIndexForChunk(chunkCoord);

    auto cIt = shards[sIdx].chunks.find(chunkCoord);
    if (cIt == shards[sIdx].chunks.end()) return false;

    auto& list = cIt->second.meteors;
    for (size_t i = 0; i < list.size(); i++)
    {
        if (list[i].spawn_grid == meteorGridPos)
        {
            if (dmg > 0)
            {
                out_3slot loot = list[i].mine(dmg);
                if (outLoot) *outLoot = loot;
            }

            auto prevModIt = modified_meteors.find(meteorGridPos);
            if (prevModIt != modified_meteors.end() && prevModIt->second.scanned)
            {
                list[i].scanned = true;
            }

            unsigned newHp = list[i].hp;
            bool isScanned = list[i].scanned;
            uint32_t rad = list[i].radius;
            uint16_t oIdx = list[i].ore_idx;

            update_known_meteor_hp(meteorGridPos, newHp, isScanned, rad, oIdx);

            if (newHp == 0)
            {
                if (outDestroyed) *outDestroyed = true;
                list[i] = list.back();
                list.pop_back();
            }

            SyncShardMeteors(sIdx);
            return true;
        }
    }
    return false;
}

bool MarkMeteorScanned(GridPos meteorGridPos)
{
    GridPos chunkCoord = WorldToChunkCoord(meteorGridPos.toWorld());
    int sIdx = GetShardIndexForChunk(chunkCoord);

    auto cIt = shards[sIdx].chunks.find(chunkCoord);
    if (cIt == shards[sIdx].chunks.end()) return false;

    for (auto& m : cIt->second.meteors)
    {
        if (m.spawn_grid == meteorGridPos)
        {
            if (!m.scanned)
            {
                m.scanned = true;
                update_known_meteor_hp(meteorGridPos, m.hp, true, m.radius, m.ore_idx);
                SyncShardMeteors(sIdx);
            }
            return true;
        }
    }
    return false;
}

