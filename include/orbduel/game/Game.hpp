#pragma once

// 可执行入口的装配层。
//
// 不变量（game 契约）：
//   1. 物理步数只由 Clock 决定
//   2. 场景切换不重建 ContentLoader（热重载跨场景保持）
//   3. --autotest 不开窗口，输出一行机器可读汇总

#include <cstdint>
#include <string>

namespace orbduel {

struct Options {
    std::string contentRoot = "content";
    std::string mapId;          // 空 = 用第一个地图
    std::string characterId;    // 空 = 用第一个角色
    std::string enemyId;        // 空 = 用第二个角色（不足则复用第一个）
    std::uint32_t seed = 0;     // 0 = 用地图 seed，地图没有则用时间戳
    bool selftest = false;      // 只验证环境，不玩游戏
    bool list = false;          // 只列内容包
    bool headless = false;      // 不创建窗口
    bool startInMenu = true;    // false = 跳过主菜单直接开局（--no-menu）
    bool debug = false;         // 打开调试层
    float autotestSeconds = 0.0f; // >0 时无窗口跑物理回归
    float runSeconds = 0.0f;    // >0 时跑够这么多秒自动退出（自测用）
    std::string screenshotPath; // 非空时在 shotAtSeconds 存一张 PNG 然后退出
    float shotAtSeconds = 2.0f; // 截图时刻（按游戏时间计，秒）；调试/文档用
    std::string language = "en"; // 界面语言：en = 英文名（默认）/ zh = 中文名（需要系统中文字体）
    float speed = 1.0f;         // 起始倍速（1/2/4/8 档；对局中还可点按钮切）
    bool fullscreen = false;    // 启动即全屏（--fullscreen；对局中 F11 也能切）
    // 像素画风（ADR-056）：世界层画进「1280/divisor 宽」的离屏画布再放大。
    // 2 = 640×360（默认），3 = 426×240，4 = 320×180，1 = 关掉（--smooth）。
    int pixelDivisor = 2;
    int fighters = 2;           // 一局几个球（--ffa N；2 = 传统 1v1）
    // --relay "a,b|c,d"：接力（车轮战）名单。竖线分队、逗号是入场顺序，元素是角色 id。
    // 非空 = 启动直接开接力，跳过主菜单。空 = 普通流程。
    std::string relaySpec;
    bool noAudio = false;       // 不初始化音频（--no-audio；headless / 截图模式本来就不开）
    bool audioLog = false;      // 每放一次音效打一行日志（--audio-log，回归用）
    // --dummy：把 hidden 角色也装进内容包（测试木人桩用；玩家侧仍然看不到）。
    // --dummy-mode：木人桩的运动方式 0 = 静止 / 1 = 绕圈 / 2 = 追人（ADR-043）。
    bool testDummy = false;
    int dummyMode = 0;
};

class Game {
public:
    Game();
    ~Game();

    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;

    // 返回进程退出码：0 正常 / 2 初始化失败 / 3 内容致命错误。
    int run(const Options& options);
};

} // namespace orbduel
