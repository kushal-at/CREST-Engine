#include "matrix/core/clock.hpp"
#include "matrix/ecs/ecs.hpp"
#include "matrix/jobs/job_system.hpp"

#include <cstdio>

namespace {

struct Pos2D {
    float x = 0.0f;
    float y = 0.0f;
};

struct Vel2D {
    float vx = 1.0f;
    float vy = -0.5f;
};

void runEcsBenchmark(std::size_t entityCount, int iterations, Matrix::Jobs::JobSystem* jobs) {
    Matrix::ECS::World world;
    Matrix::Clock createClk;
    for (std::size_t i = 0; i < entityCount; ++i) {
        auto e = world.createEntity();
        world.add<Pos2D>(e, Pos2D{static_cast<float>(i & 255u), static_cast<float>(i >> 8u)});
        world.add<Vel2D>(e, Vel2D{1.5f, -0.75f});
    }
    const double createMs = createClk.elapsedSeconds() * 1000.0;

    Matrix::ECS::World batchWorld;
    Matrix::Clock batchClk;
    batchWorld.spawnBatch<Pos2D, Vel2D>(entityCount, [](std::size_t i, Matrix::ECS::EntityId, Pos2D& p, Vel2D& v) {
        p = Pos2D{static_cast<float>(i & 255u), static_cast<float>(i >> 8u)};
        v = Vel2D{1.5f, -0.75f};
    });
    const double spawnBatchMs = batchClk.elapsedSeconds() * 1000.0;

    // Warmup
    world.each<Pos2D, Vel2D>([](Matrix::ECS::EntityId, Pos2D& p, const Vel2D& v) {
        p.x += v.vx * 0.016f;
        p.y += v.vy * 0.016f;
    });

    Matrix::Clock iterClk;
    for (int it = 0; it < iterations; ++it) {
        world.each<Pos2D, Vel2D>([](Matrix::ECS::EntityId, Pos2D& p, const Vel2D& v) {
            p.x += v.vx * 0.016f;
            p.y += v.vy * 0.016f;
        });
    }
    const double singleThreadMs = (iterClk.elapsedSeconds() * 1000.0) / static_cast<double>(iterations);

    double parallelMs = 0.0;
    if (jobs != nullptr) {
        Matrix::Clock parClk;
        for (int it = 0; it < iterations; ++it) {
            world.parallelEach<Pos2D, Vel2D>(*jobs, [](Matrix::ECS::EntityId, Pos2D& p, const Vel2D& v) {
                p.x += v.vx * 0.016f;
                p.y += v.vy * 0.016f;
            });
        }
        parallelMs = (parClk.elapsedSeconds() * 1000.0) / static_cast<double>(iterations);
    }

    std::printf("ECS entities=%7zu | createSeq=%7.3fms | spawnBatch=%7.3fms | each_1T=%6.3fms | parallelEach(%uW)=%6.3fms\n",
                entityCount,
                createMs,
                spawnBatchMs,
                singleThreadMs,
                jobs ? jobs->workerCount() : 0u,
                parallelMs);
}

} // namespace

int main() {
    Matrix::Jobs::JobSystem jobs;
    jobs.initialize();
    std::printf("Matrix Engine Phase 3 ECS Benchmark (workers=%u)\n", jobs.workerCount());
    runEcsBenchmark(10000, 100, &jobs);
    runEcsBenchmark(100000, 50, &jobs);
    runEcsBenchmark(1000000, 10, &jobs);
    jobs.shutdown();
    return 0;
}
