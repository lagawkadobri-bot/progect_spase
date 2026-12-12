#include "structurs.hpp"

drop::drop(Vector3 xyz_import, slot slot_import)
{
    xyz = xyz_import;
    slote.id = slot_import.id;
    slote.predmet = slot_import.predmet;
    model = &dropModel; 
}

void drop::draw(const Camera3D& camera)
{
    float radius = 0.6f;

    Vector3 camForward = Vector3Normalize(Vector3Subtract(camera.target, camera.position));
    Vector3 toDrop = Vector3Subtract(xyz, camera.position);
    float dist = Vector3Length(toDrop);

    if (dist > 400.0f) return;

    // Отсечение за спиной и за краями экрана, если дроп не вплотную к камере
    if (dist > 2.0f)
    {
        float dot = Vector3DotProduct(camForward, toDrop);
        if (dot < -radius) return;

        Vector2 screenPos = GetWorldToScreen(xyz, camera);
        float margin = 50.0f;

        if (screenPos.x + margin < 0.0f || screenPos.x - margin > (float)GetScreenWidth() ||
            screenPos.y + margin < 0.0f || screenPos.y - margin > (float)GetScreenHeight())
        {
            return;
        }
    }

    // Проверяем, есть ли текстура для этого ID в папке assets/drop/
    bool hasTex = (slote.id < drop_textures.size() && drop_textures[slote.id].id != 0);

    if (hasTex)
    {
        // Рисуем 3D-спрайт (Billboard), который всегда повёрнут к игроку
        DrawBillboard(camera, drop_textures[slote.id], xyz, 1.0f, WHITE);
    }
    else if (model != nullptr)
    {
        // Запасная 3D-модель, если картинки для этого ID пока нет
        DrawModel(*model, xyz, 1.0f, GREEN);
    }
}

slot drop::up()
{
    return slote;
}

bool TryPickupDropToHotbar(drop& d)
{
    if (d.slote.id == 0 || d.slote.predmet == 0) return true;
    if (AddItemPreferHotbar((unsigned)d.slote.id, (unsigned)d.slote.predmet))
    {
        PlayDropPickupSound();
        d.slote = { 0, 0 };
        return true;
    }
    return false;
}
