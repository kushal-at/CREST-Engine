#pragma once

#include "matrix/core/result.hpp"
#include "matrix/scene/scene.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace Matrix::Scripting {

/// Sandboxed imperative script VM with instruction-budget enforcement.
/// Supported statements: `let <var> = <expr>`, `set <var> = <expr>`,
/// `move_entity <name> <dx> <dy>`, `log <var_or_text>`, `repeat <n> { ... }`.
class ScriptVM {
public:
    std::uint32_t maxInstructionsPerRun = 10000;

    Result<void> loadScript(std::string source);
    Result<void> execute(Scene& scene, float dt,
                         const std::function<void(const std::string&)>& onLog = nullptr);

    void setVar(const std::string& name, double val) { vars_[name] = val; }
    [[nodiscard]] double getVar(const std::string& name) const noexcept;

private:
    std::vector<std::string> lines_;
    std::unordered_map<std::string, double> vars_;
};

enum class VisualNodeKind : std::uint8_t {
    OnUpdate = 0,
    AddFloat,
    MoveEntity,
    BranchGreater,
    DebugPrint
};

struct VisualNode {
    std::uint32_t id = 0;
    VisualNodeKind kind = VisualNodeKind::OnUpdate;
    std::string targetName;
    float constA = 0.0f;
    float constB = 0.0f;
    std::int32_t nextExec = -1;
    std::int32_t altExec = -1;
    bool breakpoint = false;
};

/// Visual Scripting node-graph validator and runtime executor.
class VisualGraph {
public:
    std::uint32_t schemaVersion = 1;
    std::vector<VisualNode> nodes;

    [[nodiscard]] Result<void> validate() const;
    Result<void> executeFromEvent(VisualNodeKind eventKind,
                                  Scene& scene,
                                  float dt,
                                  const std::function<void(std::uint32_t nodeId)>& onBreakpoint = nullptr,
                                  const std::function<void(const std::string&)>& onPrint = nullptr);
};

} // namespace Matrix::Scripting
