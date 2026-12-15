#pragma once
#include "raylib.h"
#include "raymath.h"
#include <vector>
#include <queue>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <functional>
#include <atomic>
#include <unordered_map>
#include <cstdint>
#include <cmath>
#include <algorithm>

// =========================================================================
// 1. ДИНАМИЧЕСКИЙ ПУЛ ПОТОКОВ (JobSystem)
// =========================================================================
class JobSystem
{
public:
    JobSystem() = default;
    ~JobSystem() { Shutdown(); }

    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    // Автоматически определяет число потоков CPU (оставляя 1 для главного потока рендера)
    void Init();
    void Shutdown();

    size_t GetWorkerCount() const { return workers.size(); }
    bool IsInitialized() const { return initialized; }

    // Постановка одиночной задачи в очередь (fn принимает workerId: 0 .. workerCount-1)
    void Enqueue(std::function<void(size_t workerId)> fn);

    // Ожидание завершения всех поставленных задач в текущем батче
    void Wait();

    // Параллельный цикл по диапазону [0, count) с автоматическим разбиением на чанки и ожиданием
    void ParallelFor(size_t count, const std::function<void(size_t index, size_t workerId)>& fn, size_t minGrainSize = 32);

private:
    std::vector<std::thread> workers;
    std::queue<std::function<void(size_t)>> tasks;
    std::mutex queueMutex;
    std::condition_variable wakeCv;
    std::condition_variable doneCv;
    std::atomic<size_t> activeTasks{ 0 };
    bool stopFlag = false;
    bool initialized = false;
};

// =========================================================================
// 2. ПОТОКОВЫЕ БУФЕРЫ ПАМЯТИ (ThreadScratchPool<T>)
// =========================================================================
// Переиспользуемые по workerId буферы: исключают блокировки и гонки malloc/new при сборке событий/матриц
template <typename T>
class ThreadScratchPool
{
public:
    void ResizeWorkers(size_t workerCount)
    {
        size_t totalSlots = std::max<size_t>(1, workerCount + 1); // +1 на случай вызова из главного потока
        if (buffers.size() != totalSlots)
        {
            buffers.resize(totalSlots);
        }
    }

    std::vector<T>& Get(size_t workerId)
    {
        if (workerId >= buffers.size())
        {
            buffers.resize(workerId + 1);
        }
        return buffers[workerId];
    }

    void ClearAllKeepCapacity()
    {
        for (auto& buf : buffers)
        {
            buf.clear();
        }
    }

    // Последовательный сбор всех накопленных элементов в главном потоке
    template <typename Fn>
    void ForEachCollected(Fn&& callback)
    {
        for (auto& buf : buffers)
        {
            for (auto& item : buf)
            {
                callback(item);
            }
        }
    }

    size_t GetSlotCount() const { return buffers.size(); }

private:
    std::vector<std::vector<T>> buffers;
};

// =========================================================================
// 3. ОТСЕКАТЕЛЬ ВИДИМОСТИ (Frustum Culling) И GPU-БАТЧЕР ИНСТАНСИНГА
// =========================================================================
bool IsSphereInFrustum(const Camera3D& cam, Vector3 center, float radius);

class InstancedModelBatcher
{
public:
    void Init(Shader instancingShader, int locCamPos, int locCamDir);
    void Shutdown();

    // Очищает накопители матриц перед новым кадром (сохраняя выделенную память)
    void BeginFrame();

    // Добавляет экземпляр модели в батч с проверкой попадания сферы в пирамиду видимости
    void Submit(Model* model, const Matrix& transform, Vector3 worldCenter, float boundingRadius, const Camera3D& cam);

    // Добавляет уже отсечённую матрицу напрямую (например, собранную в ParallelFor)
    void SubmitPreCulled(Model* model, const Matrix& transform);

    // Сливает матрицы из потокового буфера в батчер в конце параллельного шага
    void MergeScratch(ThreadScratchPool<std::pair<Model*, Matrix>>& scratch);

    // Отрисовывает все накопленные батчи через DrawMeshInstanced внутри BeginMode3D
    void Flush(const Camera3D& cam);

    size_t GetLastFrameDrawnInstances() const { return lastDrawnInstances; }
    size_t GetLastFrameDrawCalls() const { return lastDrawCalls; }

private:
    struct BatchEntry
    {
        Model* model = nullptr;
        std::vector<Matrix> transforms;
        std::vector<Material> instancedMaterials;
        bool materialsReady = false;
    };

    std::unordered_map<Model*, BatchEntry> batches;
    Shader shader = { 0 };
    int locCamPos = -1;
    int locCamDir = -1;
    bool hasCustomShader = false;

    size_t lastDrawnInstances = 0;
    size_t lastDrawCalls = 0;
};

// Глобальные экземпляры ядра движка
extern JobSystem g_jobSystem;
extern InstancedModelBatcher g_instancedBatcher;
