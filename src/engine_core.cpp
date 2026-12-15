#include "engine_core.hpp"
#include <cmath>

JobSystem g_jobSystem;
InstancedModelBatcher g_instancedBatcher;

// =========================================================================
// 1. РЕАЛИЗАЦИЯ JobSystem
// =========================================================================
void JobSystem::Init()
{
    if (initialized) return;

    unsigned hwThreads = std::thread::hardware_concurrency();
    size_t workerCount = (hwThreads > 1) ? (size_t)(hwThreads - 1) : 1;

    stopFlag = false;
    activeTasks.store(0, std::memory_order_relaxed);
    workers.reserve(workerCount);

    for (size_t id = 0; id < workerCount; id++)
    {
        workers.emplace_back([this, id]() {
            while (true)
            {
                std::function<void(size_t)> job;
                {
                    std::unique_lock<std::mutex> lock(queueMutex);
                    wakeCv.wait(lock, [this]() { return stopFlag || !tasks.empty(); });
                    if (stopFlag && tasks.empty()) return;

                    job = std::move(tasks.front());
                    tasks.pop();
                }

                job(id);

                if (activeTasks.fetch_sub(1, std::memory_order_acq_rel) == 1)
                {
                    std::lock_guard<std::mutex> lock(queueMutex);
                    doneCv.notify_all();
                }
            }
        });
    }

    initialized = true;
}

void JobSystem::Shutdown()
{
    if (!initialized) return;

    {
        std::lock_guard<std::mutex> lock(queueMutex);
        stopFlag = true;
    }
    wakeCv.notify_all();

    for (auto& w : workers)
    {
        if (w.joinable()) w.join();
    }
    workers.clear();
    while (!tasks.empty()) tasks.pop();
    activeTasks.store(0, std::memory_order_relaxed);
    initialized = false;
}

void JobSystem::Enqueue(std::function<void(size_t workerId)> fn)
{
    if (!fn) return;

    if (!initialized || workers.empty())
    {
        fn(0);
        return;
    }

    activeTasks.fetch_add(1, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(queueMutex);
        tasks.push(std::move(fn));
    }
    wakeCv.notify_one();
}

void JobSystem::Wait()
{
    if (!initialized || workers.empty()) return;

    std::unique_lock<std::mutex> lock(queueMutex);
    doneCv.wait(lock, [this]() {
        return activeTasks.load(std::memory_order_acquire) == 0 && tasks.empty();
    });
}

void JobSystem::ParallelFor(size_t count, const std::function<void(size_t index, size_t workerId)>& fn, size_t minGrainSize)
{
    if (count == 0 || !fn) return;

    if (!initialized || workers.empty() || count <= minGrainSize)
    {
        for (size_t i = 0; i < count; i++) fn(i, 0);
        return;
    }

    size_t numChunks = std::min(workers.size() + 1, (count + minGrainSize - 1) / minGrainSize);
    size_t chunkSize = (count + numChunks - 1) / numChunks;

    for (size_t c = 0; c < numChunks; c++)
    {
        size_t start = c * chunkSize;
        if (start >= count) break;
        size_t end = std::min(count, start + chunkSize);

        Enqueue([start, end, &fn](size_t workerId) {
            for (size_t i = start; i < end; i++)
            {
                fn(i, workerId);
            }
        });
    }

    Wait();
}

// =========================================================================
// 2. БЫСТРЫЙ FRUSTUM CULLING СФЕРЫ
// =========================================================================
bool IsSphereInFrustum(const Camera3D& cam, Vector3 center, float radius)
{
    Vector3 toCenter = Vector3Subtract(center, cam.position);

    Vector3 fwd = Vector3Subtract(cam.target, cam.position);
    float fwdLenSq = Vector3LengthSqr(fwd);
    if (fwdLenSq < 1e-8f) return true;
    fwd = Vector3Scale(fwd, 1.0f / std::sqrt(fwdLenSq));

    // 1. Проверка по глубине (отсечение за спиной камеры)
    float zDist = Vector3DotProduct(toCenter, fwd);
    if (zDist < -radius) return false;

    Vector3 right = Vector3Normalize(Vector3CrossProduct(fwd, cam.up));
    Vector3 up = Vector3CrossProduct(right, fwd);

    int sw = GetScreenWidth();
    int sh = GetScreenHeight();
    float aspect = (sh > 0) ? ((float)sw / (float)sh) : (16.0f / 9.0f);

    float halfFovRad = (cam.fovy * 0.5f) * DEG2RAD;
    float tanHalfY = std::tan(halfFovRad);
    float tanHalfX = tanHalfY * aspect;

    // 2. Вертикальное отсечение (верхняя и нижняя плоскости пирамиды)
    float yDist = std::fabs(Vector3DotProduct(toCenter, up));
    float sphereFactorY = radius / std::cos(halfFovRad);
    if (yDist > zDist * tanHalfY + sphereFactorY) return false;

    // 3. Горизонтальное отсечение (левая и правая плоскости пирамиды)
    float xDist = std::fabs(Vector3DotProduct(toCenter, right));
    float halfFovX = std::atan(tanHalfX);
    float sphereFactorX = radius / std::cos(halfFovX);
    if (xDist > zDist * tanHalfX + sphereFactorX) return false;

    return true;
}

// =========================================================================
// 3. РЕАЛИЗАЦИЯ InstancedModelBatcher
// =========================================================================
void InstancedModelBatcher::Init(Shader instancingShader, int locPos, int locDir)
{
    shader = instancingShader;
    locCamPos = locPos;
    locCamDir = locDir;
    hasCustomShader = (shader.id != 0);
    batches.clear();
}

void InstancedModelBatcher::Shutdown()
{
    batches.clear();
    shader = { 0 };
    hasCustomShader = false;
}

void InstancedModelBatcher::BeginFrame()
{
    for (auto& kv : batches)
    {
        kv.second.transforms.clear();
    }
}

void InstancedModelBatcher::Submit(Model* model, const Matrix& transform, Vector3 worldCenter, float boundingRadius, const Camera3D& cam)
{
    if (!model || model->meshCount <= 0) return;
    if (!IsSphereInFrustum(cam, worldCenter, boundingRadius)) return;

    SubmitPreCulled(model, transform);
}

void InstancedModelBatcher::SubmitPreCulled(Model* model, const Matrix& transform)
{
    if (!model || model->meshCount <= 0) return;

    BatchEntry& entry = batches[model];
    if (!entry.materialsReady)
    {
        entry.model = model;
        entry.instancedMaterials.resize((size_t)model->materialCount);
        for (int i = 0; i < model->materialCount; i++)
        {
            entry.instancedMaterials[i] = model->materials[i];
            if (hasCustomShader)
            {
                entry.instancedMaterials[i].shader = shader;
            }
        }
        entry.materialsReady = true;
    }

    entry.transforms.push_back(transform);
}

void InstancedModelBatcher::MergeScratch(ThreadScratchPool<std::pair<Model*, Matrix>>& scratch)
{
    scratch.ForEachCollected([this](const std::pair<Model*, Matrix>& item) {
        SubmitPreCulled(item.first, item.second);
    });
}

void InstancedModelBatcher::Flush(const Camera3D& cam)
{
    lastDrawnInstances = 0;
    lastDrawCalls = 0;

    if (hasCustomShader)
    {
        Vector3 camDir = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
        if (locCamPos >= 0) SetShaderValue(shader, locCamPos, &cam.position, SHADER_UNIFORM_VEC3);
        if (locCamDir >= 0) SetShaderValue(shader, locCamDir, &camDir, SHADER_UNIFORM_VEC3);
    }

    for (auto& kv : batches)
    {
        BatchEntry& entry = kv.second;
        if (entry.transforms.empty() || !entry.model) continue;

        int instCount = (int)entry.transforms.size();
        for (int m = 0; m < entry.model->meshCount; m++)
        {
            int matIdx = entry.model->meshMaterial[m];
            Material mat = (matIdx >= 0 && matIdx < (int)entry.instancedMaterials.size())
                ? entry.instancedMaterials[matIdx]
                : LoadMaterialDefault();

            DrawMeshInstanced(entry.model->meshes[m], mat, entry.transforms.data(), instCount);
            lastDrawCalls++;
        }
        lastDrawnInstances += (size_t)instCount;
    }
}
