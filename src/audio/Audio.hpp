#pragma once

// 音频：对战音效 + 循环 BGM（ADR-041）。
//
// 为什么是这个位置：只有 render/ game/ editor/ 允许碰 SDL2（AGENTS 铁律 2），
// 音频是 SDL_mixer 的活，所以它自成一层，和 render/ 平级；私有头（不进 include/orbduel），
// 只有 game/ 拿它。include/ 里不留任何 SDL 类型。
//
// 不变量：
//   1. 任何一步失败（没声卡 / 内容里缺文件 / 设备被独占）都降级成静音，
//      绝不阻止启动、绝不抛异常。enabled() 说真话。
//      （`SDL2_mixer.dll` 缺失是另一回事：那是链接期导入表要求，进程起不来，和缺 `SDL2.dll` 同级。）
//   2. 只认「事件」和显式的 playSfx()：不认识 match / content 规则，也不读内容包。
//   3. 同一段音效有最短间隔（见 Audio.cpp 的表）：8 倍速下一帧推 8 个固定步、
//      撞墙事件成串，音频必须保持 1x 的听觉节奏，不跟着刷屏。

#include <memory>
#include <string>

namespace orbduel {

class EventBus;

// 引擎内置音效。内容是数据，但「怎么发声」是引擎表现层的事，所以是枚举不是字符串。
// 后加的槽位默认**没有音**（kSfxFiles 里没有条目 = 静音），等用户在试听页绑文件。
enum class Sfx : int {
    HitLight = 0,   // 球撞球，伤害/速度小的那一下
    HitHeavy,       // 球撞球，打得动的那一下
    WallBounce,     // 撞场地边界
    SkillImpact,    // 技能命中/落点（火球落地、小珠撞人这一类）
    SkillBurst,     // 技能到期爆开（冰爆、力场这一类）
    Ko,             // 有球被打死
    RoundStart,     // 开场倒计时结束
    RoundWin,       // 结算：有胜者
    RoundLose,      // 结算：平局
    VolumeSample,   // 菜单里改音量时试听一下
    UiClick,        // 菜单里点了任何控件（默认静音，留给用户绑）
    UiPage,         // 菜单页面切换（默认静音）
    ObstacleCrush,  // 缩圈把障碍压碎（默认静音）
    SkillCast,      // 任意技能施放（默认静音；内容指定音色时还会再叠一条）
    UiSelect,       // 菜单里选中某一项（角色格子 / 地图 / 目录 / 槽位）
    CharSelect,     // 选角页 / 图鉴页换角色
    Damage,         // 受击掉血（和撞击音分开，管「我挨打」的反馈）
    CastLaser,      // 技能 sfx = laser
    CastEnergy,     // 技能 sfx = energy
    CastDark,       // 技能 sfx = dark
    Count
};

// 循环曲。None = 淡出到静音。
enum class Bgm : int {
    None = 0,
    Menu,   // 主菜单/图鉴/地图/随机事件页
    Match   // 对局中
};

class Audio {
public:
    Audio();
    ~Audio();

    Audio(const Audio&) = delete;
    Audio& operator=(const Audio&) = delete;

    // contentRoot = 内容包根目录（音效在 <root>/audio/orbduel/ 下）。
    // volume 0..100。返回「音频真的起来了」；false 之后所有调用都是空操作。
    bool init(const std::string& contentRoot, int volume);
    void shutdown();

    bool enabled() const;

    // 0 = 静音。只改输出音量，不卸载资源；BGM 固定比音效低（见 Audio.cpp）。
    int volume() const;
    void setVolume(int volume);

    // 换 BGM：同一首不重来；旧的淡出、新的淡入。缺文件就当没有这首。
    void setBgm(Bgm bgm);
    Bgm bgm() const;

    // 放一次音效。gain 0..1 用来做「撞得越狠越响」；间隔不够会被丢掉。
    void playSfx(Sfx id, float gain = 1.0f);

    // 技能 JSON 里的 `sfx` 字段：只认内置的几个 id（laser / energy / dark）。
    // 空串 = 不出声（默认）；不认识 id 记一次警告后静默。
    void playCast(const std::string& castId);

    // 音效试听页用：按路径放一段音频（.ogg / .wav），现载现播。
    // 只保留最近一段预览资源，同一路径连点不重载；返回「这一次真的放出去了」。
    // 路径由 game 传进来：audio 不认识内容包，也不扫目录。
    bool previewFile(const std::string& path);

    // 把某个内置音效槽位换成任意音频文件（音效绑定页用）。
    // relativePath 相对 content 根（如 "audio/kenney/impact-sounds/x.ogg"）；空串 = 回到内置默认。
    // 立即生效（重新载入那一段），失败（文件读不到）自动回退默认并返回 false。
    bool bindOverride(Sfx slot, const std::string& relativePath);

    // 订阅对战事件：Hit / WallBounce / SkillImpact / SkillExpire / Death / RoundEnd。
    // 结算音也在这里放（有胜者 = 胜利旋律，平局 = 低沉那条）。
    void bind(EventBus& events);

    // --audio-log：每次真的放出声就打一行，回归测试靠它数次数。
    void setLogging(bool on);

    // 累计真的播出去过的次数（被间隔/通道数挡掉的不算）。
    int playedCount() const;

private:
    // 重新载入某个槽位的音效：有绑定就只载绑定文件，否则载内置默认那几条（init / 改绑定共用）。
    // 返回「绑定现在生效」：没绑定算成功；绑定文件读不到会清掉绑定并回退默认，返回 false。
    bool loadSfxTrack(Sfx id);

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace orbduel
