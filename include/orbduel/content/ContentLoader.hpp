#pragma once

// 内容加载器：扫描 content/ → 解析 → 校验 → 热重载。
//
// 不变量（content 契约）：
//   1. 永不向调用方抛异常；错误进 issues()
//   2. 坏包不进入 ContentPack；同 id 的旧数据继续可用
//   3. poll() 只在文件时间戳变化时重载

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "orbduel/content/DataModel.hpp"

namespace orbduel {

enum class IssueSeverity {
    Warning = 0,
    Error
};

struct LoadIssue {
    IssueSeverity severity = IssueSeverity::Error;
    std::string source;     // 例如 "characters/lancer"
    std::string message;    // 英文为主，屏幕控制台直接显示
};

class ContentLoader {
public:
    explicit ContentLoader(std::string contentRoot);
    ~ContentLoader() = default;

    ContentLoader(const ContentLoader&) = delete;
    ContentLoader& operator=(const ContentLoader&) = delete;

    // 全量扫描并加载。至少加载了一个角色和一个地图、且没有 error 级问题时返回 true；
    // 否则 Game 拒绝启动（违反「一个角色最多 1 个主动技能」也算 error）。
    bool loadAll();

    // 是否把 hidden 角色也装进内容包（默认 false = 老行为：hidden 直接跳过）。
    // 只给 --dummy 测试用：玩家侧（主菜单 / 胜率矩阵）始终看不到它们。
    void setIncludeHidden(bool include);

    // 每帧调用；内部节流 0.5 s 一次，检测到变化就只重载受影响的包。
    void poll();

    const ContentPack& pack() const;

    std::vector<std::string> characterIds() const;
    std::vector<std::string> skillIds() const;
    std::vector<std::string> mapIds() const;

    const std::vector<LoadIssue>& issues() const;

    // 有 error 级问题时为 true（此时 loadAll() 返回 false）。
    bool hasFatal() const;

    void clearIssues();

    const std::string& root() const;

private:
    std::string root_;
    ContentPack pack_;
    std::vector<LoadIssue> issues_;
    bool includeHidden_ = false;

    // 文件相对路径 → 最后写入时间（跨平台统一成 64 位计数）
    std::unordered_map<std::string, std::int64_t> stamps_;
    float pollTimer_ = 0.0f;
};

} // namespace orbduel
