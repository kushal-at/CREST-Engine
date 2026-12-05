#include "matrix/scripting/scripting.hpp"

#include <cmath>
#include <cstdlib>
#include <sstream>

namespace Matrix::Scripting {

namespace {

std::string trim(const std::string& s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) {
        return {};
    }
    const auto b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

double evalAtom(const std::string& tok, const std::unordered_map<std::string, double>& vars) {
    if (auto it = vars.find(tok); it != vars.end()) {
        return it->second;
    }
    return std::strtod(tok.c_str(), nullptr);
}

} // namespace

Result<void> ScriptVM::loadScript(std::string source) {
    lines_.clear();
    std::istringstream is(source);
    std::string line;
    while (std::getline(is, line)) {
        std::string t = trim(line);
        if (!t.empty() && t[0] != '#') {
            lines_.push_back(std::move(t));
        }
    }
    return Result<void>::ok();
}

double ScriptVM::getVar(const std::string& name) const noexcept {
    const auto it = vars_.find(name);
    return (it != vars_.end()) ? it->second : 0.0;
}

Result<void> ScriptVM::execute(Scene& scene,
                               float dt,
                               const std::function<void(const std::string&)>& onLog) {
    vars_["dt"] = static_cast<double>(dt);
    std::uint32_t budget = 0;

    auto findMatchingBrace = [&](std::size_t openLineIdx) -> std::size_t {
        int depth = 1;
        for (std::size_t i = openLineIdx + 1; i < lines_.size(); ++i) {
            const std::string& t = lines_[i];
            if (t.find('{') != std::string::npos) {
                ++depth;
            }
            if (t == "}") {
                --depth;
                if (depth == 0) {
                    return i;
                }
            }
        }
        return lines_.size();
    };

    constexpr std::uint32_t kMaxNestingDepth = 32;
    auto execRange = [&](auto& self, std::size_t start, std::size_t end, std::uint32_t depth) -> Result<void> {
        if (depth > kMaxNestingDepth) {
            return Result<void>::err(ErrorCode::InvalidState,
                                     "ScriptVM maximum nesting depth exceeded");
        }
        for (std::size_t i = start; i < end; ++i) {
            if (++budget > maxInstructionsPerRun) {
                return Result<void>::err(ErrorCode::InvalidState,
                                         "ScriptVM sandbox instruction budget exceeded");
            }
            const auto& line = lines_[i];
            if (line == "}") {
                return Result<void>::err(ErrorCode::InvalidArgument, "Unexpected '}' in script");
            }
            std::istringstream ls(line);
            std::string op;
            ls >> op;
            if (op == "repeat") {
                std::string countTok, braceTok;
                ls >> countTok >> braceTok;
                if (braceTok != "{" && (i + 1 >= end || lines_[i + 1] != "{")) {
                    return Result<void>::err(ErrorCode::InvalidArgument, "Expected '{' after repeat count");
                }
                const std::size_t openIdx = (braceTok == "{") ? i : (i + 1);
                const std::size_t closeIdx = findMatchingBrace(openIdx);
                if (closeIdx >= end) {
                    return Result<void>::err(ErrorCode::InvalidArgument, "Unclosed repeat block");
                }
                const double rawCount = evalAtom(countTok, vars_);
                if (!std::isfinite(rawCount)) {
                    return Result<void>::err(ErrorCode::InvalidArgument, "Non-finite repeat count");
                }
                if (rawCount > static_cast<double>(maxInstructionsPerRun)) {
                    return Result<void>::err(ErrorCode::InvalidState,
                                             "ScriptVM sandbox instruction budget exceeded");
                }
                const std::int64_t count = rawCount > 0.0 ? static_cast<std::int64_t>(rawCount) : 0;
                for (std::int64_t iter = 0; iter < count; ++iter) {
                    if (++budget > maxInstructionsPerRun) {
                        return Result<void>::err(ErrorCode::InvalidState,
                                                 "ScriptVM sandbox instruction budget exceeded");
                    }
                    auto sub = self(self, openIdx + 1, closeIdx, depth + 1u);
                    if (!sub.isOk()) {
                        return sub;
                    }
                }
                i = closeIdx;
            } else if (op == "let" || op == "set") {
                std::string varName, eq, a, binOp, b;
                ls >> varName >> eq >> a;
                if (eq != "=") {
                    return Result<void>::err(ErrorCode::InvalidArgument, "Expected '=' in assignment");
                }
                double val = evalAtom(a, vars_);
                if (ls >> binOp >> b) {
                    const double rhs = evalAtom(b, vars_);
                    if (binOp == "+") val += rhs;
                    else if (binOp == "-") val -= rhs;
                    else if (binOp == "*") val *= rhs;
                    else if (binOp == "/" && rhs != 0.0) val /= rhs;
                }
                vars_[varName] = val;
            } else if (op == "move_entity") {
                std::string name, dxTok, dyTok;
                ls >> name >> dxTok >> dyTok;
                const auto ent = scene.findByName(name);
                if (!ent.isNull()) {
                    if (auto* tr = scene.world().tryGet<ECS::Transform2D>(ent)) {
                        tr->position.x += static_cast<float>(evalAtom(dxTok, vars_));
                        tr->position.y += static_cast<float>(evalAtom(dyTok, vars_));
                    }
                }
            } else if (op == "log") {
                std::string rest;
                std::getline(ls, rest);
                rest = trim(rest);
                if (onLog) {
                    onLog(rest);
                }
            }
        }
        return Result<void>::ok();
    };

    auto res = execRange(execRange, 0, lines_.size(), 0u);
    if (!res.isOk()) {
        return res;
    }
    scene.updateTransforms();
    return Result<void>::ok();
}

Result<void> VisualGraph::validate() const {
    for (const auto& n : nodes) {
        if (n.nextExec >= 0 && static_cast<std::size_t>(n.nextExec) >= nodes.size()) {
            return Result<void>::err(ErrorCode::InvalidArgument, "VisualGraph nextExec out of bounds");
        }
        if (n.altExec >= 0 && static_cast<std::size_t>(n.altExec) >= nodes.size()) {
            return Result<void>::err(ErrorCode::InvalidArgument, "VisualGraph altExec out of bounds");
        }
    }
    return Result<void>::ok();
}

Result<void> VisualGraph::executeFromEvent(
    VisualNodeKind eventKind,
    Scene& scene,
    float dt,
    const std::function<void(std::uint32_t nodeId)>& onBreakpoint,
    const std::function<void(const std::string&)>& onPrint) {
    auto valRes = validate();
    if (!valRes) {
        return valRes;
    }

    std::int32_t cur = -1;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].kind == eventKind) {
            cur = static_cast<std::int32_t>(i);
            break;
        }
    }

    std::uint32_t steps = 0;
    float accum = 0.0f;
    while (cur >= 0 && static_cast<std::size_t>(cur) < nodes.size()) {
        if (++steps > 1024u) {
            return Result<void>::err(ErrorCode::InvalidState,
                                     "VisualGraph cycle / step limit exceeded");
        }
        const auto& n = nodes[static_cast<std::size_t>(cur)];
        if (n.breakpoint && onBreakpoint) {
            onBreakpoint(n.id);
        }

        std::int32_t next = n.nextExec;
        switch (n.kind) {
        case VisualNodeKind::OnUpdate:
            break;
        case VisualNodeKind::AddFloat:
            accum = n.constA + n.constB;
            break;
        case VisualNodeKind::MoveEntity: {
            const auto ent = scene.findByName(n.targetName);
            if (!ent.isNull()) {
                if (auto* tr = scene.world().tryGet<ECS::Transform2D>(ent)) {
                    tr->position.x += n.constA * dt;
                    tr->position.y += n.constB * dt;
                }
            }
            break;
        }
        case VisualNodeKind::BranchGreater:
            next = (accum > n.constA) ? n.nextExec : n.altExec;
            break;
        case VisualNodeKind::DebugPrint:
            if (onPrint) {
                onPrint(n.targetName);
            }
            break;
        }
        cur = next;
    }
    scene.updateTransforms();
    return Result<void>::ok();
}

} // namespace Matrix::Scripting
