#include "orbduel/game/Game.hpp"

#include <SDL.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "BodyShape.hpp"
#include "BettingScreen.hpp"
#include "Forecast.hpp"
#include "Names.hpp"
#include "Predictor.hpp"
#include "audio/Audio.hpp"
#include "orbduel/bet/BetBook.hpp"
#include "orbduel/bet/Odds.hpp"
#include "orbduel/bet/Wallet.hpp"
#include "orbduel/content/ContentLoader.hpp"
#include "orbduel/content/MapWriter.hpp"
#include "orbduel/core/Event.hpp"
#include "orbduel/core/Log.hpp"
#include "orbduel/core/Rng.hpp"
#include "orbduel/core/Time.hpp"
#include "orbduel/editor/MapEditor.hpp"
#include "orbduel/game/BackgroundBalls.hpp"
#include "orbduel/game/Game.hpp"
#include "orbduel/game/Menu.hpp"
#include "orbduel/match/Match.hpp"
#include "orbduel/physics/Arena.hpp"
#include "orbduel/physics/World.hpp"
#include "orbduel/render/AssetCache.hpp"
#include "orbduel/render/Fx.hpp"
#include "orbduel/render/Renderer.hpp"
#include "io/UserSettings.hpp"
#include "render/ui/UiText.hpp"
#include "render/ui/Widgets.hpp"

namespace orbduel {

Game::Game() = default;
Game::~Game() = default;

namespace {

constexpr Rgba kHudBack{18, 20, 30, 220};
constexpr Rgba kHudBorder{90, 105, 150, 255};
constexpr Rgba kHudText{235, 240, 255, 255};
constexpr Rgba kHudDim{150, 160, 190, 255};
// 技能冷却条：统一金色，和两侧血条的橙/蓝区分开
constexpr Rgba kSkillFill{255, 210, 110, 255};

// 球的配色表：0/1 沿用老的橙/蓝（2 球观感不变），多球往后取。多于 8 个就循环。
constexpr Rgba kFighterColors[] = {
    {255, 130, 60, 255},  {90, 160, 255, 255},  {140, 230, 120, 255}, {230, 130, 235, 255},
    {240, 210, 90, 255},  {110, 230, 220, 255}, {245, 140, 160, 255}, {200, 200, 215, 255},
};

Rgba fighterColor(int index) {
    constexpr std::size_t count = sizeof(kFighterColors) / sizeof(kFighterColors[0]);
    if (index < 0) {
        return kFighterColors[0];
    }
    return kFighterColors[static_cast<std::size_t>(index) % count];
}

// 音效绑定槽位：顺序必须和 Menu.hpp 的 kSfxSlotCount、UiText 的槽位文案一致。
// key 是 sound_map.json 里的键，也是 Audio 的日志名。
struct SfxSlotDef {
    Sfx id;
    const char* key;
};

constexpr SfxSlotDef kSfxSlots[] = {
    {Sfx::HitLight, "hit_light"},     {Sfx::HitHeavy, "hit_heavy"},
    {Sfx::WallBounce, "wall"},        {Sfx::SkillImpact, "skill_impact"},
    {Sfx::SkillBurst, "skill_burst"}, {Sfx::Ko, "ko"},
    {Sfx::RoundStart, "round_start"}, {Sfx::RoundWin, "round_win"},
    {Sfx::RoundLose, "round_lose"},   {Sfx::UiClick, "ui_click"},
    {Sfx::UiPage, "ui_page"},         {Sfx::ObstacleCrush, "obstacle_crush"},
    {Sfx::SkillCast, "skill_cast"},   {Sfx::UiSelect, "ui_select"},
    {Sfx::CharSelect, "char_select"}, {Sfx::Damage, "damage"},
};
static_assert(sizeof(kSfxSlots) / sizeof(kSfxSlots[0]) == kSfxSlotCount,
              "音效槽位表和 Menu 的 kSfxSlotCount 不一致");

int sfxSlotFromKey(const std::string& key) {
    for (int i = 0; i < kSfxSlotCount; ++i) {
        if (key == kSfxSlots[i].key) {
            return i;
        }
    }
    return -1;
}

// 绝对路径 → 相对 content 根。sound_map.json 只存相对路径，换机器 / 换盘符还能用。
std::string contentRelativePath(const std::string& absolute, const std::string& root) {
    std::string base = root;
    std::replace(base.begin(), base.end(), '\\', '/');
    std::string path = absolute;
    std::replace(path.begin(), path.end(), '\\', '/');
    if (path.size() <= base.size() + 1 || path.compare(0, base.size(), base) != 0) {
        return std::string();
    }
    if (path[base.size()] != '/') {
        return std::string();
    }
    return path.substr(base.size() + 1);
}

// 音效试听页的文件清单：递归扫 <content>/audio/ 下的 .ogg / .wav，按「目录 + 文件名」排序。
// 扫盘归 game：audio 不认识内容包，Menu 也不碰文件系统（见 Menu.hpp 不变量 8）。
// 必须按目录先排：Menu 靠「同目录的路径相邻」直接切出目录分组，只按全路径排会把
// orbduel/ 拆成两段（sfx/ 子目录夹在 charge.wav 和 shield.wav 中间），分组就会裂开。
std::vector<std::string> collectAudioFiles(const std::string& contentRoot) {
    std::vector<std::string> files;
    const std::filesystem::path root = std::filesystem::path(contentRoot) / "audio";
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) {
        log::warn("audio 目录不存在，音效试听页为空: " + root.generic_string());
        return files;
    }
    for (std::filesystem::recursive_directory_iterator it(root, ec), end; it != end;
         it.increment(ec)) {
        if (ec) {
            break;
        }
        std::string ext = it->path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext != ".ogg" && ext != ".wav") {
            continue;
        }
        const std::string path = it->path().generic_string();
        // 人声播报包（"you win" 这种念词的）不进试听列表：挑游戏拟音时用不上，还容易和音效混淆。
        // 文件仍然留在 content 里（CC0），以后想用把这一行删掉就能重新看到。
        if (path.find("/voiceover-pack/") != std::string::npos) {
            continue;
        }
        files.push_back(path);
    }
    auto dirOf = [](const std::string& path) {
        const std::size_t slash = path.find_last_of("/\\");
        return slash == std::string::npos ? std::string() : path.substr(0, slash);
    };
    std::sort(files.begin(), files.end(), [&dirOf](const std::string& a, const std::string& b) {
        const std::string dirA = dirOf(a);
        const std::string dirB = dirOf(b);
        if (dirA != dirB) {
            return dirA < dirB;
        }
        return a < b;
    });
    return files;
}
constexpr Rgba kZoneWarn{255, 70, 70, 255};

// HUD 的坐标系：固定 1280×720，不跟地图缩放。地图可以是 960 / 1280 / 1920，
// 但血条、名字、倒计时、倍速按钮在任何地图上都一样大（8px 字缩到 5px 就看不清了）。
constexpr float kHudWidth = 1280.0f;
constexpr float kHudHeight = 720.0f;

// 结算后多久自动回选角页（秒）
constexpr float kReturnToSelectSeconds = 5.0f;

// 旁路模拟的「alpha 视线」：取总时长到这个比例时血比例领先的球当预测。
// 1.0 = 直接看结局（100%），越小越不准。一次模拟把整条曲线都算出来，标定见
// docs/STATUS.md；实际采用哪条由 kForecastAlpha 决定（现在按 55%~65% 的目标挑）。
const std::vector<float> kForecastAlphas{0.15f, 0.20f, 0.25f, 0.30f, 0.40f};
constexpr float kForecastAlpha = 0.25f;

// 菜单背景球的随机种子：固定值 = 每次启动都长同一对球，方便截图和复现。
// 它有自己的 Rng，跟对局用的 `--seed` 完全无关（不会改变对局结果）。
constexpr std::uint64_t kBackgroundSeed = 0x0BADC0DE5EEDULL;

// 朝向平滑：每秒最多转这么多弧度，撞墙反弹时才不会 180° 瞬闪
constexpr float kFacingTurnRate = 20.0f;
// 低于这个速度就不改朝向（atan2(0,0) 会把角度拽向 0）
constexpr float kFacingSpeedThreshold = 40.0f;

// 血条 / 技能条同一个画法：背板 + 按比例填充（可镜像）+ 1px 描边。
void drawBar(Renderer& renderer, Rect area, float ratio, Rgba fillColor, bool mirror) {
    renderer.drawRect(area, kHudBack);

    const float clamped = clampf(ratio, 0.0f, 1.0f);
    if (clamped > 0.0f) {
        Rect fill = area;
        fill.w = area.w * clamped;
        if (mirror) {
            fill.x = area.x + area.w - fill.w;
        }
        renderer.drawRect(fill, fillColor);
    }
    renderer.drawRectLines(area, 1.0f, kHudBorder);
}

std::string hpText(const Fighter& fighter) {
    const int hp = static_cast<int>(std::ceil(fighter.hp));
    const int maxHp = static_cast<int>(fighter.maxHp);
    return std::to_string(hp) + "/" + std::to_string(maxHp);
}

// 主动技能的冷却：0 = 刚放完，1 = 冷却好。蓄力/万向天引进行中冷却本来就是 0，
// 所以那时条是满的，真正出手或爆炸之后才清零重填。
struct SkillBarInfo {
    bool hasActive = false;
    float ratio = 0.0f;
};

SkillBarInfo skillBarInfo(const Match& match, int index) {
    SkillBarInfo info;
    for (const SkillState& state : match.skills(index).states()) {
        if (state.def == nullptr || !isActiveSkill(*state.def)) {
            continue;
        }
        info.hasActive = true;
        const float cooldown = state.def->trigger.cooldown;
        if (cooldown > 0.0f) {
            info.ratio = clampf(1.0f - state.cooldownLeft / cooldown, 0.0f, 1.0f);
        }
        return info;
    }
    return info;
}

// 没有主动技能（木人桩）只画空条，不画填充
void drawSkillBar(Renderer& renderer, Rect area, const SkillBarInfo& info, bool mirror) {
    drawBar(renderer, area, info.hasActive ? info.ratio : 0.0f, kSkillFill, mirror);
}

// 技能名飘字：施放瞬间弹在球上方，上浮 + 淡出
struct CastText {
    int bodyId = -1;   // 跟着球走，否则冲刺一冲出去字就留在原地了
    Vec2 pos{};
    std::string text;
    float age = 0.0f;
};

constexpr float kCastTextSeconds = 0.9f;

// 挤压形变（ADR-061）：受击后 0.13 s 内沿撞击轴压扁、垂直方向拉长。
// 只影响贴图绘制，不碰 Body —— 碰撞仍然是正圆。
constexpr float kSquashSeconds = 0.13f;

// 伤害飘字（ADR-061）：一条数字活 0.75 s；同一颗球 0.12 s 内只弹一条，
// 否则冰面 / 毒这类逐跳伤害会把画面刷成数字墙。
constexpr float kDamagePopupSeconds = 0.75f;
constexpr float kDamagePopupCooldown = 0.12f;

// 伤害飘字的一条：世界坐标 + 数值 + 年龄。画在 1:1 的 HUD 层，像素模式下才清晰。
struct DamagePopup {
    Vec2 pos{};
    float value = 0.0f;
    float age = 0.0f;
};

// 拾取物被吃掉时冒一下的粒子（纯渲染，不参与逻辑）
struct HazardPop {
    Vec2 pos{};
    Rgba color{};
    float age = 0.0f;
};

// 事件设置的一行日志：per-match=3, interval=auto。读存档 / 落盘两处都打这一串，
// 出错时先看日志就能判断「设置没读到」还是「设置没生效」。
std::string hazardSettingsText(const HazardSettings& settings) {
    std::string text = "per-match=" + std::to_string(settings.maxPerMatch);
    if (settings.maxPerMatch <= 0) {
        text += " (unlimited)";
    }
    if (settings.intervalSec > 0) {
        text += ", interval=" + std::to_string(settings.intervalSec) + "s";
    } else {
        text += ", interval=auto";
    }
    return text;
}

// ---- 倍速 ----
// 菜单点一下按钮按这个表循环：1x → 2x → 4x → 8x → 1x。
constexpr float kSpeedSteps[] = {1.0f, 2.0f, 4.0f, 8.0f};
constexpr float kMaxSpeed = 8.0f;
// 8x 时 60fps 每帧要补 16 步（8 × 60 / 120）。步长固定 1/120 不变，只放宽每帧预算，
// 所以同一 seed 在 1x 与 8x 下物理序列完全一致，只是每帧跑得更多。
constexpr int kMaxStepsPerFrame = 16;

// ---- 开场动画 ----
// 出生点先闪两下再开打。这段时间不喂 Clock、不跑 match.update，所以对局计时器 / 缩圈 /
// 技能冷却都停在 0（和 hit-stop 一个口径）——「开场动画不占对局时间」。
// 0.6 s 一拍：前 0.3 s 亮、后 0.3 s 暗，两拍正好 1.2 s。
constexpr float kIntroSeconds = 1.2f;
constexpr float kIntroBlinkPeriod = 0.6f;

// ---- 受击红闪 ----
// 掉血那一下把球染红 + 套一圈红光。按**真实秒**衰减，倍速和 hit-stop 都不改观感。
// 亮度看这一下掉了多少血：技能级伤害满红，持续伤害（冰面 / 引力井）只是淡红。
constexpr float kHitFlashSeconds = 0.16f;

constexpr Rgba kSpeedIdle{34, 39, 56, 220};
constexpr Rgba kSpeedHot{56, 66, 96, 235};

// 底部中央的倍速按钮。放页面下方，别挡住球和 HUD。
Rect speedButtonRect(float width, float height) {
    constexpr float w = 150.0f;
    constexpr float h = 40.0f;
    return Rect{(width - w) * 0.5f, height - 18.0f - h, w, h};
}

// 按钮点击后进入下一档；已经到 8x 就绕回 1x。
float nextSpeed(float speed) {
    for (float step : kSpeedSteps) {
        if (step > speed + 0.01f) {
            return step;
        }
    }
    return kSpeedSteps[0];
}

// ---- 随机事件的美化绘制（ADR-026）----
// SDL_Renderer 没有 shader、没有模糊、没有抗锯齿，所以「发光」是用几层半透明同心圆
// 叠出来的错觉；圆边依旧是硬的，靠「粗环带 + 顶部高光」把硬边变成设计的一部分。

// 五种事件统一降饱和、提亮，靠形状 + 图标区分，而不是靠五个抢戏的色相。
Rgba hazardColor(const HazardDef& def) {
    if (def.kind == HazardKind::ZoneDamage) {
        return Rgba{255, 90, 90, 255};
    }
    if (def.kind == HazardKind::ZoneSlow) {
        return Rgba{190, 165, 80, 255};
    }
    if (def.kind == HazardKind::Portal) {
        return Rgba{180, 130, 255, 255};
    }
    if (def.kind == HazardKind::Launcher) {
        // 玫红：和青色系的球、蓝紫的传送门都分得开
        return Rgba{255, 105, 190, 255};
    }
    if (def.kind == HazardKind::Spike) {
        // 冷钢白：贴在墙上，靠形状（一排三角）认出它，不靠色相
        return Rgba{205, 222, 240, 255};
    }
    if (def.kind == HazardKind::Block) {
        // 石灰色：它就是一块能撞碎的墙，和地形的墙同色系才读得懂
        return Rgba{176, 186, 196, 255};
    }
    if (def.kind == HazardKind::Meteor) {
        return Rgba{255, 140, 70, 255};
    }
    if (def.kind == HazardKind::Swap) {
        return Rgba{140, 240, 220, 255};
    }
    if (def.op == ModifierOp::Heal) {
        return Rgba{120, 240, 160, 255};
    }
    if (def.op == ModifierOp::Shield) {
        return Rgba{110, 190, 255, 255};
    }
    if (def.op == ModifierOp::CooldownReset) {
        return Rgba{255, 215, 120, 255};
    }
    if (def.op == ModifierOp::BounceBoost) {
        return Rgba{255, 150, 95, 255};
    }
    if (def.op == ModifierOp::AddSpeed) {
        return Rgba{255, 180, 80, 255};
    }
    return Rgba{200, 205, 220, 255};
}

// 假光晕：由外到内四层，alpha 递增。strength 用来在预警期压暗。
// 发光晶体碎片（光束余晖，ADR-046）：菱形 + 亮芯 + 四条棱线。
// 和冰面那套「半透明圆 + 刻痕」刻意不同 —— 观众要能一眼分出「这是光留下的」还是「这是冰面」。
void drawShardPatch(Renderer& renderer, const TrailPatch& patch, float fade, float lifeRatio) {
    const float r = patch.radius * (0.55f + 0.45f * lifeRatio);
    const unsigned char outerA = static_cast<unsigned char>(64.0f * fade);
    const unsigned char innerA = static_cast<unsigned char>(88.0f * fade);
    const unsigned char edgeA = static_cast<unsigned char>(150.0f * fade);

    const Vec2 outer[4] = {
        patch.pos + Vec2{0.0f, -r},
        patch.pos + Vec2{r * 0.74f, 0.0f},
        patch.pos + Vec2{0.0f, r},
        patch.pos + Vec2{-r * 0.74f, 0.0f},
    };
    const float r2 = r * 0.46f;
    const Vec2 inner[4] = {
        patch.pos + Vec2{0.0f, -r2},
        patch.pos + Vec2{r2 * 0.74f, 0.0f},
        patch.pos + Vec2{0.0f, r2},
        patch.pos + Vec2{-r2 * 0.74f, 0.0f},
    };

    renderer.drawConvexPoly(outer, 4, Rgba{150, 110, 255, outerA});
    renderer.drawConvexPoly(inner, 4, Rgba{230, 238, 255, innerA});
    for (int k = 0; k < 4; ++k) {
        renderer.drawLine(outer[k], outer[(k + 1) % 4], 1.5f, Rgba{206, 214, 255, edgeA});
    }
}

// 地面痕迹（冰面）：铺在地上的那一层，画在障碍之上、事件和球之下。
// 三层半透明圆 + 一圈亮边 + 六根短刻痕。老痕迹只留淡淡的底色，亮边和刻痕只给「新的」，
// 否则一串淡淡的圈叠起来像一堆肥皂泡（实拍对比后改的）。
void drawTrailPatch(Renderer& renderer, const TrailPatch& patch) {
    if (patch.radius < 2.0f) {
        return;
    }
    const float fadeIn = clampf(patch.age / 0.18f, 0.0f, 1.0f);
    const float lifeRatio = patch.permanent
                                ? 1.0f
                                : (patch.life > 0.01f
                                       ? clampf(patch.left / patch.life, 0.0f, 1.0f)
                                       : 0.0f);
    const float fade = fadeIn * (0.35f + 0.65f * lifeRatio);
    if (fade <= 0.0f) {
        return;
    }
    if (patch.spec.style == TrailStyle::Shard) {
        drawShardPatch(renderer, patch, fade, lifeRatio);
        return;
    }
    // 新鲜度：只有刚铺下的那 ~1.2 s 才画亮边和刻痕
    const float fresh = clampf(1.0f - patch.age / 1.2f, 0.0f, 1.0f);

    const float r = patch.radius;
    // 大块（主动技能的 190）和小块（被动 78）用同一套透明度会糊成一片，
    // 所以按半径反比压一下；永久痕迹再压一档，因为它不会消失、会一直叠着。
    const float areaScale = clampf(70.0f / std::max(1.0f, r), 0.4f, 1.0f);
    const float baseScale = patch.permanent ? areaScale * 0.55f : areaScale;
    renderer.drawCircle(
        patch.pos, r, Rgba{64, 140, 200, static_cast<unsigned char>(34.0f * fade * baseScale)});
    renderer.drawCircle(patch.pos, r * 0.78f,
                        Rgba{104, 186, 232, static_cast<unsigned char>(46.0f * fade * baseScale)});
    renderer.drawCircle(patch.pos, r * 0.55f,
                        Rgba{146, 214, 246, static_cast<unsigned char>(44.0f * fade * baseScale)});
    if (fresh > 0.0f || patch.permanent) {
        // 永久痕迹没有「新鲜」的淡出，边框一直留着，否则地上会一片看不见的冰
        const float rim = patch.permanent ? 0.5f : fresh * fade;
        renderer.drawCircleLines(
            patch.pos, r, Rgba{196, 238, 255, static_cast<unsigned char>(150.0f * rim)});
        if (fresh > 0.0f) {
            // 六根短刻痕：一眼读出这是「地面」，不是又一个圆球；只在新鲜时出现
            for (int k = 0; k < 6; ++k) {
                const float angle = degToRad(60.0f * static_cast<float>(k));
                const Vec2 dir{std::cos(angle), std::sin(angle)};
                renderer.drawLine(patch.pos + dir * (r * 0.74f),
                                  patch.pos + dir * (r * 0.94f), 2.0f,
                                  Rgba{214, 244, 255, static_cast<unsigned char>(110.0f * fresh)});
            }
        }
    }
}

// 光束前摇的充能光（ADR-046）：六颗菱形晶体从 2.4r 收拢到 1.05r，越近越亮、转得越快。
// 刻意不画方向线 —— 观众知道「有人要放光」，但猜不到往哪打，拐弯的惊喜留到出手那一瞬。
void drawBeamCharge(Renderer& renderer, const Body& body, float windup, float windupLeft,
                    float elapsed) {
    const float span = std::max(0.01f, windup);
    const float progress = clampf(1.0f - windupLeft / span, 0.0f, 1.0f);
    const float spin = degToRad(220.0f * progress) + elapsed * 1.6f;
    const float dist = body.radius * (2.4f - 1.35f * progress);
    const unsigned char alpha = static_cast<unsigned char>(55.0f + 200.0f * progress);

    for (int k = 0; k < 6; ++k) {
        const float angle = spin + degToRad(60.0f * static_cast<float>(k));
        const Vec2 dir{std::cos(angle), std::sin(angle)};
        const Vec2 center = body.pos + dir * dist;
        const float size = body.radius * (0.24f + 0.12f * progress);
        const Vec2 diamond[4] = {
            center + Vec2{0.0f, -size},
            center + Vec2{size * 0.7f, 0.0f},
            center + Vec2{0.0f, size},
            center + Vec2{-size * 0.7f, 0.0f},
        };
        renderer.drawConvexPoly(diamond, 4, Rgba{232, 238, 255, alpha});
        // 朝身体收的短尾：让「在收拢」这件事看得见
        renderer.drawLine(center, center - dir * (size * 2.4f), 1.5f,
                          Rgba{186, 214, 255, static_cast<unsigned char>(alpha / 2)});
    }
}

// 出手的光柱（ADR-046）：逐段换色（白 → 品红 → 青），所以「拐了几次」看颜色就知道。
// 每段三层叠加（宽光晕 + 主光 + 白芯）—— SDL_Renderer 没有 shader，发光只能靠叠。
void drawBeamFlash(Renderer& renderer, const BeamTrailView& beam) {
    static const Rgba kColors[3] = {
        Rgba{244, 248, 255, 255},
        Rgba{255, 92, 210, 255},
        Rgba{96, 232, 255, 255},
    };
    const float k = clampf(beam.left / std::max(0.01f, beam.life), 0.0f, 1.0f);
    const float width = std::max(2.0f, beam.width);
    for (int s = 0; s + 1 < beam.pointCount; ++s) {
        const Rgba base = kColors[std::min(s, 2)];
        renderer.drawLine(beam.points[s], beam.points[s + 1], width * 1.9f,
                          Rgba{base.r, base.g, base.b,
                               static_cast<unsigned char>(70.0f * k)});
        renderer.drawLine(beam.points[s], beam.points[s + 1], width * 0.75f,
                          Rgba{base.r, base.g, base.b,
                               static_cast<unsigned char>(215.0f * k)});
        renderer.drawLine(beam.points[s], beam.points[s + 1], std::max(1.5f, width * 0.22f),
                          Rgba{255, 255, 255, static_cast<unsigned char>(235.0f * k)});
    }
    // 折点亮斑：把「在这里拐弯」再强调一次
    for (int s = 1; s + 1 < beam.pointCount; ++s) {
        const Rgba base = kColors[std::min(s - 1, 2)];
        renderer.drawCircle(beam.points[s], width * 0.62f,
                            Rgba{base.r, base.g, base.b,
                                 static_cast<unsigned char>(110.0f * k)});
    }
}

// 陨火天降的地面落点：不画实心底色，只留一圈亮边 + 一圈从满缩到 0 的内圈。
// 20 颗同时排队，画实心底会叠成一团棕色肥皂泡（实拍确认过），所以：
//   - 还在排队（left > fall）的那批**什么都不画**；
//   - 快落地的才亮起来，一亮一闪就是「这颗要砸了」。
void drawMeteorGround(Renderer& renderer, const MeteorRock& rock) {
    const float fall = std::max(0.01f, rock.fall);
    if (rock.left > fall || rock.radius < 2.0f) {
        return;
    }
    const float progress = clampf(1.0f - rock.left / fall, 0.0f, 1.0f);
    const float blink = 0.62f + 0.38f * std::sin(rock.left * 40.0f);

    renderer.drawCircleLines(
        rock.pos, rock.radius,
        Rgba{255, 150, 80, static_cast<unsigned char>(125.0f * blink)});
    renderer.drawCircleLines(
        rock.pos, rock.radius * (1.0f - progress),
        Rgba{255, 228, 172, static_cast<unsigned char>(165.0f * blink)});
}

// 天上正在掉的那颗火球：统一从场地顶部外沿（y = -80）砸到落点，高度按 t² 收（越接近越快）。
// 这样每颗火球在屏幕上的时间一样长 —— 从固定 640 px 高处掉的话，落点在场地下半区的
// 那些几乎整段都在屏幕外，看不见。
void drawMeteorRock(Renderer& renderer, const MeteorRock& rock) {
    const float fall = std::max(0.01f, rock.fall);
    if (rock.left > fall) {
        return;  // 还在排队：地上只有（还没亮的）落点
    }
    const float progress = clampf(1.0f - rock.left / fall, 0.0f, 1.0f);
    const float startY = -80.0f;
    const Vec2 ball{rock.pos.x,
                    startY + (rock.pos.y - startY) * progress * progress};

    // 尾迹：6 段紧贴本体往上，越远越淡越小（间距太大会读成一串珠子）
    for (int k = 6; k >= 1; --k) {
        const float t = static_cast<float>(k) / 6.0f;
        renderer.drawCircle(
            ball + Vec2{0.0f, -9.0f * static_cast<float>(k)}, 11.0f * (1.0f - 0.55f * t),
            Rgba{255, 124, 52, static_cast<unsigned char>(105.0f * (1.0f - t) + 18.0f)});
    }
    renderer.drawCircle(ball, 22.0f, Rgba{255, 110, 40, 60});
    renderer.drawCircle(ball, 15.0f, Rgba{255, 165, 85, 160});
    renderer.drawCircle(ball, 9.0f, Rgba{255, 238, 195, 250});
}

// 环绕小球（熔火环）：一层外晕 + 亮核，和火球同一色系但小一圈。
void drawOrb(Renderer& renderer, Vec2 pos, float radius, Rgba color) {
    renderer.drawCircle(pos, radius * 2.2f, Rgba{color.r, color.g, color.b, 40});
    renderer.drawCircle(pos, radius * 1.4f, Rgba{color.r, color.g, color.b, 120});
    renderer.drawCircle(pos, radius, color);
    renderer.drawCircle(pos, radius * 0.48f, Rgba{255, 246, 220, 245});
}

// 钩锁的铁链：画成一段段短链节（比纯虚线更像链子），先铺一层暗色再压亮色。
void drawChain(Renderer& renderer, Vec2 from, Vec2 to) {
    const Vec2 delta = to - from;
    const float len = lengthOf(delta);
    if (len < 2.0f) {
        return;
    }
    const Vec2 dir = delta * (1.0f / len);
    constexpr float kLink = 13.0f;
    for (int pass = 0; pass < 2; ++pass) {
        const float width = pass == 0 ? 4.0f : 2.2f;
        const Rgba color = pass == 0 ? Rgba{58, 62, 78, 200} : Rgba{214, 222, 240, 235};
        for (float d = 0.0f; d < len; d += kLink) {
            const float end = std::min(d + 8.0f, len);
            renderer.drawLine(from + dir * d, from + dir * end, width, color);
        }
    }
}

// 钩头：亮核心 + 暗边，飞行途中要一眼看得到
void drawHookHead(Renderer& renderer, Vec2 pos) {
    renderer.drawCircle(pos, 12.0f, Rgba{255, 214, 140, 55});
    renderer.drawCircle(pos, 7.0f, Rgba{120, 124, 140, 255});
    renderer.drawCircle(pos, 4.0f, Rgba{255, 246, 214, 255});
    renderer.drawLine(pos + Vec2{-9.0f, -9.0f}, pos + Vec2{9.0f, 9.0f}, 2.0f,
                      Rgba{236, 240, 250, 200});
    renderer.drawLine(pos + Vec2{9.0f, -9.0f}, pos + Vec2{-9.0f, 9.0f}, 2.0f,
                      Rgba{236, 240, 250, 200});
}

// 眩晕：头顶转三颗小星 + 一圈黄环（和冰冻的冰壳区分开）
void drawStunMark(Renderer& renderer, Vec2 center, float radius, float phase) {
    renderer.drawRing(center, radius + 9.0f, 2.5f, Rgba{255, 226, 120, 170});
    for (int s = 0; s < 3; ++s) {
        const float angle = degToRad(phase * 210.0f + 120.0f * static_cast<float>(s));
        const Vec2 starPos = center + Vec2{0.0f, -radius - 16.0f} + fromAngle(angle) * 11.0f;
        renderer.drawCircle(starPos, 4.0f, Rgba{255, 240, 176, 235});
        renderer.drawCircle(starPos, 2.0f, Rgba{255, 255, 236, 255});
    }
}

// 飞出去的装甲板：缩小的六边形 + 琥珀核，和身体贴图同一套配色
// 地雷：未点火是暗红小圆，点火后画一圈收拢的引信圈（越收越快就是越危险）
void drawMine(Renderer& renderer, const Mine& mine) {
    const bool armed = mine.fuse >= 0.0f;
    const Rgba body = armed ? Rgba{255, 120, 70, 235} : Rgba{150, 70, 60, 200};
    renderer.drawCircle(mine.pos, 13.0f, Rgba{body.r, body.g, body.b, 40});
    renderer.drawCircle(mine.pos, 7.0f, body);
    renderer.drawCircle(mine.pos, 3.0f, Rgba{255, 226, 180, 230});
    if (armed) {
        const float fuse = clampf(mine.spec.fuse, 0.01f, 3.0f);
        const float k = clampf(mine.fuse / fuse, 0.0f, 1.0f);
        renderer.drawRing(mine.pos, 10.0f + 16.0f * (1.0f - k), 2.0f,
                          Rgba{255, 150, 80, static_cast<unsigned char>(120.0f + 120.0f * k)});
    }
}

// 导弹弹幕的圈（ADR-044）：淡红填充 + 虚线边界。这个圈对外人没有物理效果，
// 只对施法者自己是墙 —— 不画出来，观众会以为他穿墙。
void drawMissileZone(Renderer& renderer, const MissileZone& zone) {
    renderer.drawCircle(zone.center, zone.radius, Rgba{255, 92, 70, 16});
    constexpr int kSegments = 48;
    const float step = 2.0f * kPi / static_cast<float>(kSegments);
    for (int i = 0; i < kSegments; i += 2) {
        const float a0 = step * static_cast<float>(i);
        const float a1 = a0 + step;
        const Vec2 p0{zone.center.x + std::cos(a0) * zone.radius,
                      zone.center.y + std::sin(a0) * zone.radius};
        const Vec2 p1{zone.center.x + std::cos(a1) * zone.radius,
                      zone.center.y + std::sin(a1) * zone.radius};
        renderer.drawLine(p0, p1, 2.0f, Rgba{255, 130, 100, 160});
    }
}

// 落雷预警：外圈钉在落点，内圈从满半径收到 0（收完就砸）
void drawStrikeWarning(Renderer& renderer, Vec2 pos, float radius, float ratio) {
    renderer.drawCircle(pos, radius, Rgba{150, 190, 255, 26});
    renderer.drawCircleLines(pos, radius, Rgba{150, 200, 255, 190});
    renderer.drawRing(pos, radius * ratio, 2.5f, Rgba{190, 220, 255, 210});
}

// 定罪（ADR-045）：审判 → 被标记者一条金色虚线，被标记者脚下再套一圈金环。
// 虚线手工分段 —— SDL_Renderer 没有 dash 模式，一段一段画最直接。
void drawCondemnLink(Renderer& renderer, Vec2 from, Vec2 to, float radius, float pulse) {
    const Vec2 delta = to - from;
    const float dist = lengthOf(delta);
    if (dist < 1.0f) {
        return;
    }
    const Vec2 dir = delta * (1.0f / dist);
    const unsigned char lineAlpha = static_cast<unsigned char>(110.0f + 70.0f * pulse);
    const float dash = 12.0f;
    const float gap = 9.0f;
    const float endLen = std::max(0.0f, dist - radius - 4.0f);
    for (float s = 0.0f; s < endLen; s += dash + gap) {
        const float e = std::min(endLen, s + dash);
        renderer.drawLine(from + dir * s, from + dir * e, 2.0f, Rgba{255, 208, 100, lineAlpha});
    }
    renderer.drawRing(to, radius + 7.0f, 2.5f,
                      Rgba{255, 208, 100, static_cast<unsigned char>(140.0f + 90.0f * pulse)});
}

// 血包（血管吸完掉在地上的）：深红底 + 亮红心 + 一圈虚边，和地雷区分开（地雷偏橙）
void drawBloodPack(Renderer& renderer, const BloodPack& pack) {
    renderer.drawCircle(pack.pos, 18.0f, Rgba{200, 40, 70, 40});
    renderer.drawCircle(pack.pos, 10.0f, Rgba{140, 20, 40, 225});
    renderer.drawCircle(pack.pos, 5.0f, Rgba{255, 110, 120, 240});
    renderer.drawCircleLines(pack.pos, 10.0f, Rgba{255, 150, 165, 130});
}

// 危险物（ADR-048）：碎石带 / 毒雾这类只判伤害的区域。半透明圆 + 一圈边 + 中心几块碎石。
void drawFieldZone(Renderer& renderer, const FieldZone& zone) {
    renderer.drawCircle(zone.pos, zone.radius, Rgba{120, 96, 70, 26});
    renderer.drawCircle(zone.pos, zone.radius * 0.72f, Rgba{140, 112, 80, 22});
    renderer.drawCircleLines(zone.pos, zone.radius, Rgba{190, 160, 112, 70});
    for (int i = 0; i < 5; ++i) {
        const float angle = degToRad(72.0f * static_cast<float>(i) + 18.0f);
        const Vec2 spot = zone.pos + fromAngle(angle) * zone.radius * 0.45f;
        renderer.drawCircle(spot, zone.radius * 0.08f + 2.0f, Rgba{170, 148, 116, 90});
    }
}

// 铺场（ADR-049）：地面刺。底座圆 + 三根朝向不同的小尖刺。
void drawGroundPatch(Renderer& renderer, const GroundPatch& patch) {
    renderer.drawCircle(patch.pos, patch.radius, Rgba{90, 120, 80, 30});
    renderer.drawCircleLines(patch.pos, patch.radius, Rgba{150, 200, 120, 90});
    for (int i = 0; i < 3; ++i) {
        const float angle = degToRad(120.0f * static_cast<float>(i) + 30.0f);
        const Vec2 dir = fromAngle(angle);
        const Vec2 tip = patch.pos + dir * patch.radius * 0.9f;
        const Vec2 base = patch.pos + dir * patch.radius * 0.2f;
        const Vec2 side{-dir.y * patch.radius * 0.28f, dir.x * patch.radius * 0.28f};
        renderer.drawLine(base + side, tip, 2.0f, Rgba{196, 230, 168, 210});
        renderer.drawLine(base - side, tip, 2.0f, Rgba{196, 230, 168, 210});
    }
}

// 形态（ADR-050）：双刀形态时在球外侧画两道交叉短刃，一眼看出「现在不是投掷手」。
void drawStanceBlades(Renderer& renderer, Vec2 pos, float radius, float angleRad) {
    for (int i = 0; i < 2; ++i) {
        const float sign = i == 0 ? 1.0f : -1.0f;
        const Vec2 dir = fromAngle(angleRad + sign * 0.55f);
        const Vec2 from = pos + dir * (radius + 3.0f);
        const Vec2 to = pos + dir * (radius + 20.0f);
        renderer.drawLine(from, to, 3.0f, Rgba{255, 236, 178, 235});
    }
}

// 血管：两层线（暗底 + 亮红）+ 末端圆头；pulse 由对局时间给，粗细轻微起伏
void drawVessel(Renderer& renderer, Vec2 from, Vec2 to, float pulse) {
    const float width = 5.0f + 1.5f * pulse;
    renderer.drawLine(from, to, width + 3.0f, Rgba{110, 16, 34, 80});
    renderer.drawLine(from, to, width, Rgba{205, 48, 66, 225});
    renderer.drawCircle(to, 6.0f, Rgba{255, 130, 140, 240});
}

// 回旋镖：两片交叉的叶片（旋转靠位置变化读，不存角度）
void drawBoomerang(Renderer& renderer, Vec2 pos, float radius) {
    renderer.drawCircle(pos, radius * 2.0f, Rgba{255, 210, 120, 40});
    renderer.drawLine(pos + Vec2{-radius, -radius}, pos + Vec2{radius, radius}, 4.0f,
                      Rgba{255, 196, 90, 245});
    renderer.drawLine(pos + Vec2{radius, -radius}, pos + Vec2{-radius, radius}, 4.0f,
                      Rgba{255, 236, 190, 235});
    renderer.drawCircle(pos, 3.0f, Rgba{255, 252, 230, 255});
}

void drawPlateShot(Renderer& renderer, Vec2 pos, float radius) {    renderer.drawCircle(pos, radius * 1.7f, Rgba{255, 206, 120, 45});
    Vec2 hex[6];
    for (int i = 0; i < 6; ++i) {
        const float angle = degToRad(-90.0f + 60.0f * static_cast<float>(i));
        hex[i] = pos + fromAngle(angle) * radius;
    }
    renderer.drawConvexPoly(hex, 6, Rgba{74, 80, 96, 255});
    for (int i = 0; i < 6; ++i) {
        renderer.drawLine(hex[i], hex[(i + 1) % 6], 1.6f, Rgba{198, 206, 224, 230});
    }
    renderer.drawCircle(pos, radius * 0.45f, Rgba{255, 158, 62, 255});
}

void drawHazardHalo(Renderer& renderer, Vec2 center, float radius, Rgba color, float strength) {    const float scale[4] = {1.52f, 1.32f, 1.15f, 1.0f};
    const float alpha[4] = {6.0f, 11.0f, 18.0f, 30.0f};
    for (int i = 0; i < 4; ++i) {
        const unsigned char a =
            static_cast<unsigned char>(clampf(alpha[i] * strength, 0.0f, 255.0f));
        renderer.drawCircle(center, radius * scale[i], Rgba{color.r, color.g, color.b, a});
    }
}

// 顶部高光：renderer 没有 drawArc，用一小段折线拼一条弧
void drawHazardHighlight(Renderer& renderer, Vec2 center, float radius) {
    constexpr int kSegments = 14;
    const float from = degToRad(-158.0f);
    const float to = degToRad(-22.0f);
    Vec2 prev{};
    for (int i = 0; i <= kSegments; ++i) {
        const float t = from + (to - from) * (static_cast<float>(i) / kSegments);
        const Vec2 point{center.x + std::cos(t) * radius * 0.86f,
                         center.y + std::sin(t) * radius * 0.86f};
        if (i > 0) {
            renderer.drawLine(prev, point, 2.0f, Rgba{255, 255, 255, 52});
        }
        prev = point;
    }
}

// 圆里的图标：程序化画，不用外部素材（也就没有版权与风格统一问题）。
// 预警期也画，观众才知道「待会儿会冒出什么东西」。
// 事件图标（16x16 像素图，content/hazards/icons/）。像素模式下用它替掉几何线条拼的
// 标志：640x360 画布里那些 2~3px 的线会糊成一坨，贴图每格都是硬的。
SDL_Texture* hazardIconTexture(AssetCache& assets, const std::string& root, const HazardDef& def) {
    const char* name = nullptr;
    if (def.kind == HazardKind::ZoneDamage) {
        name = "damage";
    } else if (def.kind == HazardKind::Portal) {
        name = "portal";
    } else if (def.kind == HazardKind::Launcher) {
        name = "launcher";
    } else if (def.kind == HazardKind::Block) {
        name = "block";
    } else if (def.kind == HazardKind::Meteor) {
        name = "meteor";
    } else if (def.kind == HazardKind::Swap) {
        name = "swap";
    } else if (def.kind == HazardKind::Pickup) {
        if (def.op == ModifierOp::Heal) {
            name = "heal";
        } else if (def.op == ModifierOp::Shield) {
            name = "shield";
        } else if (def.op == ModifierOp::CooldownReset) {
            name = "cooldown";
        } else if (def.op == ModifierOp::BounceBoost) {
            name = "bounce";
        }
    }
    if (name == nullptr) {
        return nullptr;
    }
    return assets.get(root + "/hazards/icons/" + std::string(name) + ".png");
}

void drawHazardGlyph(Renderer& renderer, AssetCache& assets, const std::string& root,
                     const HazardDef& def, Vec2 center, float radius, Rgba color) {
    if (renderer.pixelDivisor() > 1) {
        SDL_Texture* icon = hazardIconTexture(assets, root, def);
        if (icon != nullptr) {
            int iconWidth = 1;
            SDL_QueryTexture(icon, nullptr, nullptr, &iconWidth, nullptr);
            const float side = radius * 1.25f;
            renderer.drawSprite(icon, center, 0.0f,
                                side / static_cast<float>(std::max(1, iconWidth)),
                                Rgba{255, 255, 255, 255});
            return;
        }
    }
    const Rgba ink{color.r, color.g, color.b, 245};
    const float r = radius * 0.42f;

    if (def.kind == HazardKind::ZoneSlow) {
        // 波纹本身就是图标，再叠图标只会更花
        return;
    }
    if (def.kind == HazardKind::ZoneDamage) {
        for (int i = 0; i < 3; ++i) {
            const float angle = degToRad(-90.0f + 45.0f * static_cast<float>(i));
            renderer.drawLine(center, center + fromAngle(angle) * r, 2.5f, ink);
        }
        renderer.drawCircle(center, r * 0.2f, ink);
        return;
    }
    if (def.kind == HazardKind::Portal) {
        renderer.drawRing(center, r, 3.0f, ink);
        renderer.drawRing(center, r * 0.5f, 2.0f, Rgba{color.r, color.g, color.b, 160});
        return;
    }
    if (def.kind == HazardKind::Launcher) {
        // 方向箭头和板面线已经由 drawLauncherBoard 画了。这里再叠图标会和它们
        // 搅成一团乱线（实拍确认过），所以弹射板干脆不用中心图标。
        return;
    }

    if (def.op == ModifierOp::Heal) {
        // 粗十字 + 圆头端点，比细线更像「加号」
        renderer.drawLine(Vec2{center.x - r, center.y}, Vec2{center.x + r, center.y}, 6.0f, ink);
        renderer.drawLine(Vec2{center.x, center.y - r}, Vec2{center.x, center.y + r}, 6.0f, ink);
        renderer.drawCircle(Vec2{center.x - r, center.y}, 3.0f, ink);
        renderer.drawCircle(Vec2{center.x + r, center.y}, 3.0f, ink);
        renderer.drawCircle(Vec2{center.x, center.y - r}, 3.0f, ink);
        renderer.drawCircle(Vec2{center.x, center.y + r}, 3.0f, ink);
        renderer.drawCircle(center, 3.0f, Rgba{255, 255, 255, 200});
        return;
    }
    if (def.op == ModifierOp::Shield) {
        // 六边形盾：半透明面 + 亮边，比实心五边形更有「护盾」的骨架感
        Vec2 hex[6];
        for (int i = 0; i < 6; ++i) {
            const float a = degToRad(-90.0f + 60.0f * static_cast<float>(i));
            hex[i] = Vec2{center.x + std::cos(a) * r * 0.95f,
                          center.y + std::sin(a) * r * 0.95f};
        }
        renderer.drawConvexPoly(hex, 6, Rgba{color.r, color.g, color.b, 70});
        for (int i = 0; i < 6; ++i) {
            renderer.drawLine(hex[i], hex[(i + 1) % 6], 2.5f, ink);
        }
        return;
    }
    if (def.op == ModifierOp::CooldownReset) {
        // 环形箭头：和 HUD 的冷却环呼应，一眼看出「把冷却转回去」
        constexpr int kSegments = 12;
        const float from = degToRad(-70.0f);
        const float to = degToRad(220.0f);
        Vec2 prev{};
        for (int i = 0; i <= kSegments; ++i) {
            const float t = from + (to - from) * (static_cast<float>(i) / kSegments);
            const Vec2 point{center.x + std::cos(t) * r, center.y + std::sin(t) * r};
            if (i > 0) {
                renderer.drawLine(prev, point, 3.0f, ink);
            }
            prev = point;
        }
        const Vec2 tip = prev;
        const Vec2 out{std::cos(to), std::sin(to)};
        const Vec2 side{-out.y, out.x};
        Vec2 arrow[3];
        arrow[0] = tip + side * (r * 0.4f);
        arrow[1] = tip - side * (r * 0.4f);
        arrow[2] = tip - out * (r * 0.55f);
        renderer.drawConvexPoly(arrow, 3, ink);
        return;
    }
    if (def.op == ModifierOp::BounceBoost) {
        // 箭杆 + 实心箭头，朝右上 / 左下。细线箭头在 30px 的球里会糊成一团。
        for (int s = 0; s < 2; ++s) {
            const float sign = s == 0 ? 1.0f : -1.0f;
            const Vec2 from{center.x - r * 0.55f * sign, center.y + r * 0.15f * sign};
            const Vec2 back{center.x + r * 0.15f * sign, center.y - r * 0.15f * sign};
            const Vec2 tip{center.x + r * 0.85f * sign, center.y - r * 0.85f * sign};
            renderer.drawLine(from, back, 3.0f, ink);
            const Vec2 dir = normalized(tip - back);
            const Vec2 side{-dir.y, dir.x};
            Vec2 tri[3];
            tri[0] = tip;
            tri[1] = back + side * (r * 0.36f);
            tri[2] = back - side * (r * 0.36f);
            renderer.drawConvexPoly(tri, 3, ink);
        }
        return;
    }
    if (def.op == ModifierOp::AddSpeed) {
        renderer.drawLine(Vec2{center.x - r * 0.8f, center.y},
                          Vec2{center.x + r * 0.85f, center.y}, 4.0f, ink);
        renderer.drawLine(Vec2{center.x + r * 0.85f, center.y},
                          Vec2{center.x + r * 0.15f, center.y - r * 0.6f}, 4.0f, ink);
        renderer.drawLine(Vec2{center.x + r * 0.85f, center.y},
                          Vec2{center.x + r * 0.15f, center.y + r * 0.6f}, 4.0f, ink);
        return;
    }

    renderer.drawCircle(center, r * 0.45f, ink);
}

// 主形状：拾取物是菱形（和球区分开）、泥沼是扩散波纹、其余是圆 + 粗环带。
void drawHazardBody(Renderer& renderer, const HazardDef& def, Vec2 center, float radius,
                    float age, Rgba color, bool active) {
    if (def.kind == HazardKind::Pickup) {
        const float s = radius * 0.95f;
        Vec2 diamond[4];
        diamond[0] = Vec2{center.x, center.y - s};
        diamond[1] = Vec2{center.x + s, center.y};
        diamond[2] = Vec2{center.x, center.y + s};
        diamond[3] = Vec2{center.x - s, center.y};
        const unsigned char faceAlpha = active ? 62 : 24;
        const unsigned char edgeAlpha = active ? 220 : 110;
        renderer.drawConvexPoly(diamond, 4, Rgba{color.r, color.g, color.b, faceAlpha});
        for (int i = 0; i < 4; ++i) {
            renderer.drawLine(diamond[i], diamond[(i + 1) % 4], active ? 2.5f : 1.5f,
                              Rgba{color.r, color.g, color.b, edgeAlpha});
        }
        if (active) {
            drawHazardHighlight(renderer, center, radius);
        }
        return;
    }

    if (def.kind == HazardKind::ZoneSlow) {
        // 泥沼：三层向外扩散的波纹 + 很淡的填充。
        // 这里**故意不叠光晕**：土黄叠四层半透明会糊成一圈咖啡渍，把波纹全吃掉了。
        renderer.drawCircle(center, radius, Rgba{color.r, color.g, color.b, 14});
        renderer.drawCircle(center, radius * 0.35f, Rgba{color.r, color.g, color.b, 26});
        for (int i = 0; i < 3; ++i) {
            float phase = age * 0.45f + static_cast<float>(i) / 3.0f;
            phase -= std::floor(phase);
            const float rr = radius * (0.2f + 0.8f * phase);
            const unsigned char a =
                static_cast<unsigned char>(clampf(150.0f * (1.0f - phase), 0.0f, 255.0f));
            renderer.drawRing(center, rr, 3.0f, Rgba{color.r, color.g, color.b, a});
        }
        return;
    }

    const unsigned char bodyAlpha = active ? 34 : 16;
    const unsigned char ringAlpha = active ? 220 : 110;
    renderer.drawCircle(center, radius, Rgba{color.r, color.g, color.b, bodyAlpha});
    renderer.drawRing(center, radius, radius * 0.13f,
                      Rgba{color.r, color.g, color.b, ringAlpha});
    if (active) {
        drawHazardHighlight(renderer, center, radius);
    }
}

// 弹射板的方向提示：一条垂直于弹射方向的粗线（板面）+ 朝向箭头。
// 没有旋转绘制 API，端点按 angle 手算。
void drawLauncherBoard(Renderer& renderer, Vec2 center, float radius, float angle, Rgba color,
                       unsigned char alpha) {
    const Vec2 dir = fromAngle(angle);
    const Vec2 side{-dir.y, dir.x};
    const Rgba ink{color.r, color.g, color.b, alpha};
    renderer.drawLine(center + side * (radius * 0.85f), center - side * (radius * 0.85f), 6.0f,
                      ink);
    // 箭杆从 0.35r 起画：从圆心穿过会让整个板子看起来像被划了一道
    const Vec2 tail = center + dir * (radius * 0.35f);
    const Vec2 tip = center + dir * (radius * 1.3f);
    const Vec2 back = center + dir * (radius * 0.85f);
    renderer.drawLine(tail, tip, 3.0f, ink);
    Vec2 head[3];
    head[0] = tip;
    head[1] = back + side * (radius * 0.34f);
    head[2] = back - side * (radius * 0.34f);
    renderer.drawConvexPoly(head, 3, ink);
}

// 地刺：沿墙铺开的一排三角。inward 是刺尖朝向（生成时算好，不跟着球走）。
// grow 管「预警期从墙里长出来」，dim 管闪烁。
void drawSpikeRow(Renderer& renderer, const HazardInstance& hazard, const HazardDef& def,
                  Rgba color, float grow, float dim) {
    if (grow <= 0.0f || dim <= 0.0f) {
        return;
    }
    const Vec2 inward =
        lengthOf(hazard.inward) > 0.5f ? normalized(hazard.inward) : Vec2{0.0f, 1.0f};
    const Vec2 tangent{-inward.y, inward.x};
    const float span = std::max(def.length, def.radius * 1.6f);
    int count = static_cast<int>(span / (def.radius * 0.85f));
    count = std::max(3, std::min(12, count));
    const float spacing = span / static_cast<float>(count);
    const float halfBase = spacing * 0.44f;
    const float tipOut = def.radius * grow;

    // 贴墙那条底线：把一排三角连成「一条刺带」，不然像几个独立的告示牌。
    // 底线正好压在上墙上（圆心离墙一个 radius），三角从墙上长进场内。
    const Vec2 baseCenter = hazard.pos - inward * def.radius;
    renderer.drawLine(baseCenter - tangent * (span * 0.5f), baseCenter + tangent * (span * 0.5f),
                      3.0f, Rgba{color.r, color.g, color.b, static_cast<unsigned char>(95.0f * dim)});

    for (int i = 0; i < count; ++i) {
        const float offset =
            (static_cast<float>(i) - static_cast<float>(count - 1) * 0.5f) * spacing;
        const Vec2 base = baseCenter + tangent * offset;
        Vec2 tri[3];
        tri[0] = base + tangent * halfBase;
        tri[1] = base - tangent * halfBase;
        tri[2] = base + inward * tipOut;
        renderer.drawConvexPoly(
            tri, 3, Rgba{color.r, color.g, color.b, static_cast<unsigned char>(195.0f * dim)});
        // 只给一条侧棱打高光：两条都亮会看成等边三角形，像装饰而不像刺
        renderer.drawLine(tri[0], tri[2], 2.0f,
                          Rgba{255, 255, 255, static_cast<unsigned char>(135.0f * dim)});
        renderer.drawLine(tri[1], tri[2], 1.5f,
                          Rgba{255, 255, 255, static_cast<unsigned char>(70.0f * dim)});
    }
}

} // namespace

int Game::run(const Options& options) {
    ContentLoader loader(options.contentRoot);
    // --dummy：把 hidden 角色也装进来（木人桩）；玩家侧菜单仍然看不到它们
    loader.setIncludeHidden(options.testDummy);
    if (!loader.loadAll()) {
        log::error("内容加载失败，检查 " + options.contentRoot + " 目录");
        return 3;
    }

    const ContentPack& pack = loader.pack();

    const MapDef* map = nullptr;
    if (options.mapId.empty()) {
        // 没指定就用内置图：玩家自建图（custom-*）多了以后，默认开局不能变成他自己的图
        for (const MapDef& candidate : pack.maps) {
            if (!isCustomMapId(candidate.id)) {
                map = &candidate;
                break;
            }
        }
        if (map == nullptr) {
            map = &pack.maps.front();
        }
    } else {
        map = pack.findMap(options.mapId);
    }
    if (map == nullptr) {
        log::error("找不到地图: " + options.mapId);
        return 3;
    }

    const CharacterDef* left = nullptr;
    if (options.characterId.empty()) {
        left = &pack.characters.front();
    } else {
        left = pack.findCharacter(options.characterId);
    }
    if (left == nullptr) {
        log::error("找不到角色: " + options.characterId);
        return 3;
    }

    const CharacterDef* right = nullptr;
    if (options.enemyId.empty()) {
        right = pack.characters.size() > 1 ? &pack.characters[1] : left;
    } else {
        right = pack.findCharacter(options.enemyId);
    }
    if (right == nullptr) {
        log::error("找不到对手角色: " + options.enemyId);
        return 3;
    }

    // 一局几个球：--ffa N（默认 2，行为与老版本完全一致）。
    int desiredFighters = options.fighters;
    if (desiredFighters < 2) {
        desiredFighters = 2;
    }
    if (desiredFighters > kMaxFighters) {
        desiredFighters = kMaxFighters;
    }
    if (desiredFighters > 2 && static_cast<int>(pack.characters.size()) < 2) {
        log::warn("内容包里角色不够，退回 1v1");
        desiredFighters = 2;
    }

    // 种子优先级：--seed > 工具模式用地图 seed > 交互模式用时钟。
    // headless 与 --screenshot 是回归 / 文档模式，必须可复现，所以继续吃地图 seed；
    // 手动开局每局换一个，否则同一张图每次的事件位置完全一样。
    std::uint32_t seed = options.seed;
    if (seed == 0) {
        const bool toolMode = options.headless || !options.screenshotPath.empty();
        if (toolMode) {
            seed = map->seed != 0 ? map->seed : 20261124u;
        } else {
            seed = static_cast<std::uint32_t>(
                std::chrono::steady_clock::now().time_since_epoch().count());
        }
    }
    Rng rng(seed);
    // 反作弊（BETTING_MODE.md §11）：竞猜局不许把 seed 写进日志。
    // 启动就停在菜单的运行可能进竞猜，这时候还判不出来，所以推迟到 setupMatchCore 里按
    // bettingMatch 判；直接开局的运行（--no-menu / --headless / --relay）不经过菜单启动，
    // 照旧第一行打，观战回归的行序不变。
    // 残留：--no-menu 里按 ESC 仍能回到菜单再进竞猜，那条路径 seed 已经打出去了（§13 未决 6）。
    const bool menuLaunch = options.startInMenu && !options.headless &&
                            options.screenshotPath.empty();
    bool seedLogged = !menuLaunch;
    if (seedLogged) {
        log::info("seed = " + std::to_string(seed));
    }

    Renderer renderer;
    // 菜单固定按 1280×720 设计（所有页面布局都按这个尺寸写死）；
    // 对局里再切成地图自己的逻辑分辨率，进出对局时切换（见 Screen 初始化处与 startChosenMatch）。
    if (!renderer.init(1280, 720, "OrbDuel", options.headless, options.fullscreen)) {
        log::error(std::string("SDL 初始化失败: ") + SDL_GetError());
        return 2;
    }

    // 像素画风（ADR-056）：世界层按低分辨率画布画再放大。--smooth 退回原来的高清画法。
    renderer.setPixelDivisor(options.pixelDivisor);
    if (options.pixelDivisor > 1) {
        log::info("像素模式: 世界层画布宽 " +
                  std::to_string(1280 / options.pixelDivisor) + "px");
    }

    const std::string fontPath = loader.root() + "/fonts/PressStart2P-Regular.ttf";
    if (!renderer.loadFont(fontPath, 10)) {
        log::warn("字体加载失败，HUD 文字不会显示: " + fontPath);
    }

    // 中文名：借系统字体；一个都打不开就继续显示英文名。
    // shortcut: 只认 Windows 系统字体路径，换平台得换成打包进 content/fonts 的字体
    for (const char* cjkPath : {"C:/Windows/Fonts/msyh.ttc", "C:/Windows/Fonts/msyhbd.ttc",
                                "C:/Windows/Fonts/simhei.ttf"}) {
        if (renderer.loadFallbackFont(cjkPath, 10)) {
            log::info(std::string("中文字体: ") + cjkPath);
            break;
        }
    }
    // 语言：中文字体决定能不能显示中文；运行时可由主菜单右上角按钮切换
    const bool cjkFontAvailable = renderer.hasFallbackFont();
    bool chinese = options.language.rfind("zh", 0) == 0 && cjkFontAvailable;
    if (options.language.rfind("zh", 0) == 0 && !chinese) {
        log::warn("--lang zh 但没找到中文字体，界面仍用英文");
    }

    AssetCache assets(renderer.backend());

    // 音频：headless / 截图 / --no-audio 一律不初始化——没有声卡时本来就会静音降级，
    // 但这三种模式的机器差异太大（CI、录屏机），少开一次设备少一类问题。
    // 声明在 renderer 之后：析构先于 SDL 收摊，Mix 的句柄不会用到已经关掉的子系统。
    Audio audio;
    const usersettings::SoundSettings soundSettings = usersettings::loadSoundSettings();
    // BGM 总开关：关掉只停背景音乐，音效照放。所有权在 Game，落盘在 sound.json。
    bool bgmEnabled = soundSettings.bgmEnabled;
    if (!options.headless && options.screenshotPath.empty() && !options.noAudio) {
        audio.setLogging(options.audioLog);
        audio.init(loader.root(), soundSettings.volume);
    }

    // 音效绑定：读 sound_map.json（槽位 → 相对 content 根的路径），音频起来后一条条套上去。
    // 文件已经不在的项：audio 会回退默认，这里顺手把失效绑定清掉并回写，别让那个槽位静音。
    std::vector<std::string> soundBindings(static_cast<std::size_t>(kSfxSlotCount));
    for (const auto& entry : usersettings::loadSoundMap()) {
        const int slot = sfxSlotFromKey(entry.first);
        if (slot < 0) {
            log::warn("sound map: 不认识的槽位 '" + entry.first + "'，忽略");
            continue;
        }
        soundBindings[static_cast<std::size_t>(slot)] = entry.second;
    }
    bool soundMapDropped = false;
    for (int i = 0; i < kSfxSlotCount; ++i) {
        std::string& path = soundBindings[static_cast<std::size_t>(i)];
        if (!path.empty() && !audio.bindOverride(kSfxSlots[i].id, path)) {
            path.clear();
            soundMapDropped = true;
        }
    }
    auto saveSoundBindings = [&soundBindings]() {
        std::vector<std::pair<std::string, std::string>> entries;
        for (int i = 0; i < kSfxSlotCount; ++i) {
            const std::string& path = soundBindings[static_cast<std::size_t>(i)];
            if (!path.empty()) {
                entries.emplace_back(kSfxSlots[i].key, path);
            }
        }
        usersettings::saveSoundMap(entries);
    };
    if (soundMapDropped) {
        log::warn("sound map: 有绑定文件不存在，已回退默认并清理");
        saveSoundBindings();
    }

    EventBus events;
    Arena arena;
    World world(events, arena);
    Match match(events, world, arena);
    Fx fx;
    fx.bind(events);
    audio.bind(events);

    // 命中事件 → 结算伤害（Match 不是事件源，必须显式订阅）
    events.subscribe(EventType::Hit, [&match](const Event& event) { match.onEvent(event); });
    // 障碍被缩圈压碎 → 压碎爆伤（地图没配 crush 就什么都不做）
    events.subscribe(EventType::ObstacleCrushed,
                     [&match](const Event& event) { match.onEvent(event); });
    // 墙反弹 → 混沌碰撞（ADR-044）把工兵自己那一侧的速度偏一下
    events.subscribe(EventType::WallBounce,
                     [&match](const Event& event) { match.onEvent(event); });

    // 夺冠预测器：五个只会数数的模型，每个事件之后各押一次「谁会赢」，成绩单在结算页揭晓。
    // 订阅必须在 match 的 Hit 之后：押注时血量已经扣完，用的是本步的最终状态。
    PredictorBoard predictors;
    for (const EventType predictType :
         {EventType::Hit, EventType::WallBounce, EventType::ObstacleCrushed,
          EventType::SkillCast, EventType::ZoneShrink, EventType::SkillExpire,
          EventType::SkillImpact, EventType::Death, EventType::Damage}) {
        events.subscribe(predictType, [&predictors, &match, &world, &arena](const Event& event) {
            predictors.observe(event, match, world, arena);
        });
    }

    // 开局旁路模拟：同一份随机源状态把整局重跑一遍。这是**确定性**的，所以结果不是
    // 「预测」而是这一局的真实结局；顺带取 alpha 视线那一刻的领先者当「会错的预测」。
    Forecast forecast;
    ForecastResult forecastResult;
    bool forecastChecked = false;

    // 技能名飘字：Match 只发事件，文字内容在这里查（技能名在 SkillDef 里）
    std::vector<CastText> castTexts;
    // 随机事件的消失粒子 + 上一帧的实例快照（用来判断谁「没了」）
    std::vector<HazardPop> hazardPops;
    std::vector<HazardInstance> prevHazards;
    // hit-stop 还剩多少真实秒：>0 的帧冻结物理（见主循环）。
    float hitStopLeft = 0.0f;
    // 开场动画还剩多少真实秒：>0 的帧只放特效与闪烁，不跑 match.update / 物理。
    // 按**真实秒**走，不受倍速影响；--headless 不放（没有画面，放它只会拖慢回归）。
    float introLeft = 0.0f;
    float introNextFlash = 0.0f;
    const bool introEnabled = !options.headless;
    // 每个球的绘制朝向（弧度），只影响渲染，不参与物理
    // 每个球的绘制朝向（弧度），只影响渲染，不参与物理
    std::array<float, kMaxFighters> bodyAngle{};
    // 受击红闪：剩余真实秒 + 这一下的强度（0~1），纯表现，不进 Match
    std::array<float, kMaxFighters> hitFlashLeft{};
    std::array<float, kMaxFighters> hitFlashStrength{};
    // 挤压形变（ADR-061）：剩余秒数 / 幅度 / 受压轴。纯表现，不改 Body。
    std::array<float, kMaxFighters> squashLeft{};
    std::array<float, kMaxFighters> squashAmp{};
    std::array<Vec2, kMaxFighters> squashNormal{};
    // 伤害飘字（ADR-061）：世界坐标存下来，绘制时再换算到 HUD 层
    std::vector<DamagePopup> damagePopups;
    std::array<float, kMaxFighters> damagePopupCd{};
    events.subscribe(EventType::SkillCast, [&match, &castTexts, &chinese, &audio](const Event& event) {
        const int slot = static_cast<int>(event.value);
        for (int i = 0; i < match.fighterCount(); ++i) {
            if (match.fighter(i).bodyId != event.a) {
                continue;
            }
            const std::vector<SkillState>& states = match.skills(i).states();
            if (slot < 0 || slot >= static_cast<int>(states.size()) || states[static_cast<std::size_t>(slot)].def == nullptr) {
                return;
            }
            const SkillDef& castDef = *states[static_cast<std::size_t>(slot)].def;
            // 通用施放音：默认静音槽位，用户绑了才会响（每个技能都会走这里）
            audio.playSfx(Sfx::SkillCast, 1.0f);
            // 施放音色是内容数据：技能 JSON 里写 sfx 才有声，默认静默（ADR-041）
            audio.playCast(castDef.sfx);
            castTexts.push_back(CastText{event.a, event.pos, skillLabel(castDef, chinese), 0.0f});
            return;
        }
    });

    // ---- 事件控制台：每个对局事件打一行到终端（同时进 orbduel.log）----
    // 撞墙是物理步事件，贴墙/被压角时会连着触发，所以每球每 0.2 s 只放行一条，
    // 被压掉的次数并在下一条后面，免得 8 倍速把日志刷爆。
    constexpr float kEventLogWindow = 0.2f;

    auto fmt1 = [](float value) {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%.1f", static_cast<double>(value));
        return std::string(buffer);
    };
    // 事件里只有 body id；id → 「第几个球 + 角色 id」只在这里翻译
    auto fighterIndexOf = [&match](int bodyId) {
        for (int i = 0; i < match.fighterCount(); ++i) {
            if (match.fighter(i).bodyId == bodyId) {
                return i;
            }
        }
        return -1;
    };
    auto fighterTag = [&match](int index) {
        const CharacterDef* def = match.fighter(index).def;
        if (def == nullptr) {
            return std::string("P") + std::to_string(index);
        }
        return std::string("P") + std::to_string(index) + "(" + def->id + ")";
    };
    auto eventLine = [&match, &fmt1](const std::string& text) {
        return text + " t=" + fmt1(match.elapsed()) + "s";
    };

    events.subscribe(EventType::Hit, [&](const Event& event) {
        const int a = fighterIndexOf(event.a);
        const int b = fighterIndexOf(event.b);
        if (a < 0 || b < 0 || a == b) {
            return;
        }
        log::info(eventLine("ball.hit " + fighterTag(a) + " x " + fighterTag(b) + " closing=" +
                            fmt1(event.value) + "px/s"));

        // 挤压形变（ADR-061）：两个球都沿撞击轴压扁。a 用 normal，b 用反向 ——
        // 方向只决定轴，压扁是对称的，所以两边看着是「被夹了一下」。
        const float amount = clampf(0.10f + event.value / 2600.0f, 0.10f, 0.26f);
        squashLeft[static_cast<std::size_t>(a)] = kSquashSeconds;
        squashAmp[static_cast<std::size_t>(a)] = amount;
        squashNormal[static_cast<std::size_t>(a)] = event.normal;
        squashLeft[static_cast<std::size_t>(b)] = kSquashSeconds;
        squashAmp[static_cast<std::size_t>(b)] = amount;
        squashNormal[static_cast<std::size_t>(b)] = Vec2{-event.normal.x, -event.normal.y};
    });

    // 持续伤害（冰面、引力井）是每步零点几点的，逐条打会把日志刷爆：单次够痛就立刻报，
    // 零碎的先攒着，每 kDamageWindow 秒汇总成一行。
    constexpr float kDamageBurst = 5.0f;
    constexpr float kDamageWindow = 1.0f;
    // 按 kMaxFighters 开：自由混战最多 8 个球，按「球序号」当下标，写死 2 会越界写栈
    std::array<float, kMaxFighters> damagePending{};
    std::array<int, kMaxFighters> damageTicks{};
    std::array<float, kMaxFighters> damageWindowStart{};

    // 受击红闪：伤害事件一响就记一笔，绘制那一步按剩余时间把球染红（纯表现，不改 Match）
    events.subscribe(EventType::Damage, [&](const Event& event) {
        const int index = fighterIndexOf(event.a);
        if (index < 0) {
            return;
        }
        const std::size_t slot = static_cast<std::size_t>(index);
        hitFlashLeft[slot] = kHitFlashSeconds;
        // 0.03 点是冰面的一步，30 点是技能一发：按伤害给亮度，别让持续伤害常亮整块红
        hitFlashStrength[slot] = clampf(0.4f + event.value / 25.0f, 0.4f, 1.0f);

        // 伤害飘字（ADR-061）：只弹够看的伤害，并且按球限流。
        // 位置取受害球当前中心，所以数字就压在它头上，不会飘到别处。
        if (event.value >= 3.0f && damagePopupCd[slot] <= 0.0f) {
            const Body* body = world.body(event.a);
            if (body != nullptr) {
                if (damagePopups.size() >= 32) {
                    damagePopups.erase(damagePopups.begin());
                }
                DamagePopup popup;
                popup.pos = body->pos;
                popup.value = event.value;
                damagePopups.push_back(popup);
                damagePopupCd[slot] = kDamagePopupCooldown;
            }
        }
    });

    events.subscribe(EventType::Damage, [&](const Event& event) {
        const int victim = fighterIndexOf(event.a);
        if (victim < 0) {
            return;
        }
        const std::size_t slot = static_cast<std::size_t>(victim);
        const float now = match.elapsed();
        if (damageTicks[slot] == 0) {
            damageWindowStart[slot] = now;
        }
        damagePending[slot] += event.value;
        damageTicks[slot] += 1;
        if (event.value < kDamageBurst && now - damageWindowStart[slot] < kDamageWindow) {
            return;
        }
        std::string line =
            "ball.damage " + fighterTag(victim) + " -" + fmt1(damagePending[slot]) + " HP " +
            fmt1(event.value2) + "/" + fmt1(match.fighter(victim).maxHp);
        if (damageTicks[slot] > 1) {
            line += " (" + std::to_string(damageTicks[slot]) + " ticks)";
        }
        log::info(eventLine(line));
        damagePending[slot] = 0.0f;
        damageTicks[slot] = 0;
    });

    std::array<float, kMaxFighters> wallLoggedAt{};
    std::array<int, kMaxFighters> wallSuppressed{};
    wallLoggedAt.fill(-1.0f);
    events.subscribe(EventType::WallBounce, [&](const Event& event) {
        const int index = fighterIndexOf(event.a);
        if (index < 0) {
            return;
        }
        const std::size_t slot = static_cast<std::size_t>(index);
        if (match.elapsed() - wallLoggedAt[slot] < kEventLogWindow) {
            wallSuppressed[slot] += 1;
            return;
        }
        std::string line =
            "ball.wall " + fighterTag(index) + " speed=" + fmt1(event.value) + "px/s";
        if (wallSuppressed[slot] > 0) {
            line += " (+" + std::to_string(wallSuppressed[slot]) + " suppressed)";
        }
        log::info(eventLine(line));
        wallLoggedAt[slot] = match.elapsed();
        wallSuppressed[slot] = 0;
    });

    events.subscribe(EventType::Death, [&](const Event& event) {
        const int index = fighterIndexOf(event.a);
        if (index < 0) {
            return;
        }
        log::info(eventLine("ball.death " + fighterTag(index)));
    });

    events.subscribe(EventType::RoundEnd, [&](const Event& event) {
        const int winner = fighterIndexOf(event.a);
        std::string who = "draw";
        if (winner >= 0) {
            who = fighterTag(winner);
        }
        log::info(eventLine("round.end winner=" + who));
    });

    // 随机事件设置：先读用户目录里的存档，读不到就用默认（每局 3 个）。
    // 设置归 Game 持有，Menu 只拿一份副本改，改完由这里落盘。
    HazardSettings hazardSettings = usersettings::loadHazardSettings();

    // 阵容：前两个用 --char / --enemy（菜单里选的两个也一样），其余按内容包顺序补，
    // 不写死任何角色名（AGENTS 铁律 3）。菜单目前只能选两个，多出来的由这里决定。
    std::vector<const CharacterDef*> lineup;
    std::vector<int> ffaPicks;   // 非空 = 这一局从多球混战页开局，lineup 就是它
    // 团队作战页的名单：pair = (队号, 角色下标)。非空 = 这一局从团队作战页开局。
    // lineupTeams 和 lineup 一一对应，交给 Match::setup；空 = 每个球自成一队。
    std::vector<std::pair<int, int>> teamPicks;
    std::vector<int> lineupTeams;
    // 接力（车轮战）：relayPicks 是每队按入场顺序排的角色下标；relayFighterRosters 是
    // 同一份顺序翻译成 lineup 里的球序号（buildLineup 填），交给 Match::setRelayPlan。
    std::vector<std::vector<int>> relayPicks;
    std::vector<std::vector<int>> relayFighterRosters;
    bool relayMode = false;
    std::array<std::string, kMaxFighters> texturePaths{};

    auto buildLineup = [&]() {
        lineup.clear();
        lineupTeams.clear();
        relayFighterRosters.clear();
        if (relayMode && relayPicks.size() != 2) {
            // 名单不完整（CLI 写错 / 菜单状态坏了）：退回普通对局，别把空 lineup 交给 Match。
            relayMode = false;
            relayPicks.clear();
        }
        if (relayMode && relayPicks.size() == 2) {
            // 接力：球序号按「队 0 全部 → 队 1 全部」排，每队内部保持入场顺序。
            int nextIndex = 0;
            for (int team = 0; team < 2; ++team) {
                std::vector<int> roster;
                for (int pick : relayPicks[static_cast<std::size_t>(team)]) {
                    if (pick < 0 || pick >= static_cast<int>(pack.characters.size())) {
                        continue;
                    }
                    lineup.push_back(&pack.characters[static_cast<std::size_t>(pick)]);
                    lineupTeams.push_back(team);
                    roster.push_back(nextIndex);
                    ++nextIndex;
                }
                relayFighterRosters.push_back(roster);
            }
            if (relayFighterRosters[0].empty() || relayFighterRosters[1].empty()) {
                // 名单不完整就别硬开：退回普通 1v1，别把半套名单塞给 Match。
                relayMode = false;
                relayFighterRosters.clear();
                lineup.clear();
                lineupTeams.clear();
            }
        }
        if (!relayMode && !teamPicks.empty()) {
            // 团队作战页：按队号顺序排，球序号 = P1..Pn，队号 0..3 就是红/蓝/绿/黄
            for (const std::pair<int, int>& pick : teamPicks) {
                if (pick.second >= 0 && pick.second < static_cast<int>(pack.characters.size())) {
                    lineup.push_back(&pack.characters[static_cast<std::size_t>(pick.second)]);
                    lineupTeams.push_back(pick.first);
                }
            }
        } else if (!relayMode && !ffaPicks.empty()) {
            // 多球混战页选的球：顺序就是球序号 P1..Pn
            for (int pick : ffaPicks) {
                if (pick >= 0 && pick < static_cast<int>(pack.characters.size())) {
                    lineup.push_back(&pack.characters[static_cast<std::size_t>(pick)]);
                }
            }
        } else if (!relayMode) {
            lineup.push_back(left);
            lineup.push_back(right);
            for (int i = 2; i < desiredFighters; ++i) {
                const std::size_t pick = static_cast<std::size_t>(i) % pack.characters.size();
                lineup.push_back(&pack.characters[pick]);
            }
        }
        for (std::size_t i = 0; i < lineup.size(); ++i) {
            const CharacterDef* def = lineup[i];
            texturePaths[i] = loader.root() + "/" + def->sourceDir + "/" + def->skin.texture;
            assets.get(texturePaths[i]);
        }
    };

    // 开场闪光的一拍：每个球的出生点放一圈扩散环 + 一小撮粒子（颜色跟球一致）。
    // 只是表现层，不改 Body，也不进对局时间。
    auto emitIntroFlash = [&]() {
        for (int i = 0; i < match.fighterCount(); ++i) {
            const Body* body = world.body(match.fighter(i).bodyId);
            if (body == nullptr || !body->active) {
                continue;
            }
            const Rgba base = fighterColor(i);
            fx.spawnRing(body->pos, body->radius * 3.5f, Rgba{base.r, base.g, base.b, 210});
            fx.spawnBurst(body->pos, 12, 150.0f, Rgba{255, 255, 255, 170});
        }
    };

    // 本局是不是竞猜开的：setupMatchCore 靠它决定打不打 seed、跑不跑 Forecast，
    // 所以必须早于它声明。钱包 / 注单要等内容包和菜单准备好，仍在下面初始化。
    bool bettingMatch = false;

    auto setupMatchCore = [&](bool fromStartup) {
        // 反作弊（§11）：菜单启动的运行到这一步已经能判模式了 —— 竞猜局不打 seed；
        // 启动那一次装配（fromStartup）在菜单出来之前跑，同样判不出模式，也跳过。
        // 那次装配在菜单启动的运行里只是一次空转（玩家开局会重建），旁路模拟跑了也没人看，
        // 所以一并省掉：竞猜运行的日志里才不会混进 forecast 行。
        const bool idleAssembly = fromStartup && menuLaunch;
        if (!fromStartup && !seedLogged && !bettingMatch) {
            log::info("seed = " + std::to_string(seed));
            seedLogged = true;
        }
        // 随机事件设置必须在 setup() 之前给：setup() 会 configure + reset，
        // 名额（每局几个）就是在 reset 时按设置排出来的。
        buildLineup();

        // 旁路模拟必须在正式 setup() **之前**读 rng.state()：两边从同一个状态出发，
        // 模拟出来的冠军才等于这一局的结局。它自己造一套 Arena / World / Match，跑完就丢。
        // 团队战不跑：Forecast 内部每个球自成一队，冠军对不上，跑也是白跑。
        // 竞猜局也不跑（§11 反作弊）：旁路模拟能把整局重跑一遍，等于看答案。
        const bool teamMatch = !lineupTeams.empty();
        if (teamMatch || bettingMatch || idleAssembly) {
            forecastResult = ForecastResult{};
        } else {
            forecastResult = forecast.run(lineup, *map, pack, rng.state(), hazardSettings,
                                          kForecastAlphas);
        }
        forecastChecked = false;
        const auto fighterTag = [&](int index) -> std::string {
            if (index < 0 || index >= static_cast<int>(lineup.size())) {
                return "-";
            }
            return "P" + std::to_string(index) + "(" +
                   characterLabel(*lineup[static_cast<std::size_t>(index)], chinese) + ")";
        };
        if (bettingMatch || idleAssembly) {
            // 竞猜局 / 菜单前的空转装配：一行 forecast 都不写，连「团队战不预测」也不写（§11）。
        } else if (teamMatch) {
            log::info("forecast: 团队战不预测");
        } else if (forecastResult.valid) {
            char secondsText[16];
            std::snprintf(secondsText, sizeof(secondsText), "%.1f",
                          static_cast<double>(forecastResult.seconds));
            // 采用的那条视线（kForecastAlpha）才是「模型」的答案，其余几个只用来画标定曲线。
            int picked = -1;
            for (std::size_t i = 0; i < kForecastAlphas.size() &&
                                    i < forecastResult.guesses.size();
                 ++i) {
                if (kForecastAlphas[i] == kForecastAlpha) {
                    picked = forecastResult.guesses[i];
                    break;
                }
            }
            char pickedAlpha[16];
            std::snprintf(pickedAlpha, sizeof(pickedAlpha), "%.2f",
                          static_cast<double>(kForecastAlpha));
            std::string line = std::string("forecast: truth=") +
                               fighterTag(forecastResult.truth) + " in " + secondsText +
                               "s | pick a" + pickedAlpha + "=" + fighterTag(picked) + " " +
                               (picked == forecastResult.truth ? "hit" : "miss") + " | curve";
            for (std::size_t i = 0; i < forecastResult.guesses.size() &&
                                    i < kForecastAlphas.size();
                 ++i) {
                char alphaText[16];
                std::snprintf(alphaText, sizeof(alphaText), "%.2f",
                              static_cast<double>(kForecastAlphas[i]));
                line += std::string(" a") + alphaText +
                        (forecastResult.guesses[i] == forecastResult.truth ? "=hit" : "=miss");
            }
            log::info(line);
        } else {
            log::warn("forecast: 旁路模拟没跑完，这一局没有预测");
        }

        match.hazards().setSettings(hazardSettings);
        // 终结方式：缩圈（默认）或全图毒物，来自设置页的 MATCH 页签（events.json）。
        match.setPoisonEndgame(hazardSettings.poisonEndgame);
        // 测试靶的运动方式（--dummy-mode）：只对 testTarget 的球生效
        match.setTestDummyMode(options.dummyMode == 1   ? TestDummyMode::Circle
                               : options.dummyMode == 2 ? TestDummyMode::Chase
                                                        : TestDummyMode::Still);
        // 接力名单要在 setup() 之前交进去：setup 会按它决定谁先上场、谁先停在场外。
        // 关掉接力时传空，把上一局的名单清掉。
        if (relayMode) {
            match.setRelayPlan(relayFighterRosters);
        } else {
            match.setRelayPlan({});
        }
        match.setup(lineup, *map, pack, rng, lineupTeams);
        match.start();
        fx.clear();
        // 每局重开都要清空押注记录，否则上一局的命中率会算进这一局
        predictors.reset();
        hazardPops.clear();
        prevHazards.clear();
        hitStopLeft = 0.0f;
        hitFlashLeft.fill(0.0f);
        hitFlashStrength.fill(0.0f);
        for (int i = 0; i < match.fighterCount(); ++i) {
            const Body* body = world.body(match.fighter(i).bodyId);
            bodyAngle[static_cast<std::size_t>(i)] = body != nullptr ? angleOf(body->vel) : 0.0f;
        }
        // 每局（含 R 重开）都从开场动画开始：第一拍立刻闪，第二拍在 0.6 s 后。
        introLeft = introEnabled ? kIntroSeconds : 0.0f;
        introNextFlash = kIntroBlinkPeriod;
        if (introLeft > 0.0f) {
            emitIntroFlash();
        }
    };
    // 玩家开的每一局都走这里；启动那一次装配单独走 setupMatchCore(true)（不打 seed）。
    auto setupMatch = [&]() { setupMatchCore(false); };

    // --relay "a,b|c,d"：把角色 id 解析成内容包下标，启动直接开接力（跳过菜单）。
    // 写错 id 直接退出（和 --char 同一口径）：静默退回普通对局会让回归跑成另一场球。
    if (!options.relaySpec.empty()) {
        relayPicks.clear();
        std::vector<int> current;
        std::string token;
        bool unknownId = false;
        const auto flushToken = [&]() {
            if (token.empty()) {
                return;
            }
            const CharacterDef* def = pack.findCharacter(token);
            if (def == nullptr) {
                // hidden 角色不在包里（要 --dummy 才装），和真写错一样当错误报
                log::error("--relay: 找不到角色 '" + token +
                           "'（hidden 角色要加 --dummy，可用 --list 看 id）");
                unknownId = true;
            } else {
                current.push_back(static_cast<int>(def - pack.characters.data()));
            }
            token.clear();
        };
        for (char ch : options.relaySpec) {
            if (ch == ',') {
                flushToken();
            } else if (ch == '|') {
                flushToken();
                relayPicks.push_back(current);
                current.clear();
            } else if (ch != ' ' && ch != '\t') {
                token.push_back(ch);
            }
        }
        flushToken();
        relayPicks.push_back(current);
        relayMode = relayPicks.size() == 2 && !relayPicks[0].empty() && !relayPicks[1].empty();
        if (unknownId) {
            return 3;
        }
        if (!relayMode) {
            log::error("--relay 格式应为 \"a,b|c,d\"（两队、每队至少 1 个）");
            return 3;
        }
    }

    // 启动装配：只建好第一局（--no-menu 直接用它），不打 seed —— 那时还判不出会不会进竞猜。
    setupMatchCore(true);

    Menu menu;
    menu.open(pack, left->id, right->id, cjkFontAvailable);
    menu.selectMap(map->id);
    // 随机事件设置：界面拿一份副本，改完由 Game 落盘。
    menu.setHazardSettings(hazardSettings);
    menu.setSoundVolume(audio.volume());
    menu.setBgmEnabled(bgmEnabled);
    // 音效试听页的清单：启动时扫一次（七百多段，几百 KB 的路径字符串，不值得每次进页都扫）
    menu.setSoundFiles(collectAudioFiles(loader.root()));
    menu.setAudioAvailable(audio.enabled());
    menu.setSoundBindings(soundBindings);
    log::info("hazard settings: " + hazardSettingsText(hazardSettings));

    // ---- 竞猜模式（ADR-062 阶段 2）----
    // 钱包 / 注单只在本次运行内保留：阶段 2 不落盘，重启回 economy.json 的 startingCash。
    const BettingEconomy& bettingEconomy = pack.betting;
    Wallet bettingWallet(bettingEconomy.startingCash);
    BetBook bettingBook(bettingEconomy.minStake, bettingEconomy.maxStake);
    // 当前这一局是不是竞猜开的（声明在 setupMatchCore 之前）：禁 R、ESC 走确认框、
    // 结算不自动返回、隐藏 seed、禁用 Forecast 都靠它。
    bool bettingSettled = false;  // 本局注单已经结算（只结一次）
    bool bettingConfirm = false;  // 弃局确认框开着
    BetSettlement bettingResult{};
    // 本局已经用过哪个加注窗口（0/1；-1 = 还没用）。设计稿 §2：每段窗口只能加一次。
    int bettingWindowUsed = -1;
    // 确认框点 YES 的那一下已经被「弃局」吃掉；同一帧切回主菜单时不能再让菜单吃到它。
    bool swallowMenuClick = false;

    MapEditor editor;
    // 菜单背景球：两球纯物理对撞，只给非对局 / 非编辑器的页面当背景（ADR-020）。
    // 迟初始化：--headless / --no-menu 直接开局，压根不会生成背景球。
    BackgroundBalls background;
    // 六态：主菜单 / 选角页 / 图鉴页 / 地图页 / 地图编辑器 / 对局。headless 没有任何输入来源，
    // 停在菜单等于什么都不做，所以直接开局。
    enum class Screen { MainMenu, Betting, Select, Roster, Maps, Events, Ffa, Teams, Settings, Editor, Match };
    Screen screen = Screen::Match;
    if (options.startInMenu && !options.headless) {
        screen = Screen::MainMenu;
    }
    // --no-menu / --headless 直接开局：补一记开场音（菜单里开局的那条路在下面的 started 分支里）
    if (screen == Screen::Match) {
        audio.playSfx(Sfx::RoundStart, 1.0f);
    }
    if (screen == Screen::Match) {
        // 跳过菜单直接开局：逻辑分辨率立刻对齐地图尺寸
        renderer.setLogicalSize(static_cast<int>(map->size.x), static_cast<int>(map->size.y));
    }

    // 选角页点了 FIGHT：换角色 / 换地图 → 换贴图 → 重新开局。
    auto startChosenMatch = [&]() -> bool {
        ffaPicks.clear();
        teamPicks.clear();
        relayPicks.clear();
        relayMode = false;
        const CharacterDef* chosenLeft = pack.findCharacter(menu.leftId());
        const CharacterDef* chosenRight = pack.findCharacter(menu.rightId());
        const MapDef* chosenMap = pack.findMap(menu.selectedMapId());
        if (chosenLeft == nullptr || chosenRight == nullptr || chosenMap == nullptr) {
            return false;
        }
        left = chosenLeft;
        right = chosenRight;
        if (chosenMap != map) {
            map = chosenMap;
        }
        // 每次开局都把逻辑分辨率对齐当前地图（回菜单时会切回 1280×720，所以不能只在换图时设）
        renderer.setLogicalSize(static_cast<int>(map->size.x), static_cast<int>(map->size.y));
        log::info("match: " + left->id + " vs " + right->id + " on " + map->id);
        setupMatch();
        return true;
    };

    // 多球混战页点了 FIGHT：阵容 = 勾中的那些角色（顺序就是球序号），地图用地图条选的。
    auto startFfaMatch = [&]() -> bool {
        ffaPicks.clear();
        teamPicks.clear();
        relayPicks.clear();
        relayMode = false;
        const std::vector<char>& picked = menu.ffaSelected();
        for (std::size_t i = 0; i < picked.size(); ++i) {
            if (picked[i] != 0) {
                ffaPicks.push_back(static_cast<int>(i));
            }
        }
        if (ffaPicks.size() < 2) {
            return false;
        }
        const MapDef* chosenMap = pack.findMap(menu.selectedMapId());
        if (chosenMap == nullptr) {
            return false;
        }
        map = chosenMap;
        // 和选角页一样，每次开局把逻辑分辨率对齐当前地图
        renderer.setLogicalSize(static_cast<int>(map->size.x), static_cast<int>(map->size.y));
        log::info("ffa match: " + std::to_string(ffaPicks.size()) + " orbs on " + map->id);
        setupMatch();
        return true;
    };

    // 团队作战页点了 FIGHT：阵容 = 每个队框里的有序名单（队号 0..3），同一个角色可以出现在多队。
    // 接力（RELAY）打开时只取 2 队，顺序就是换人顺序。
    auto startTeamsMatch = [&]() -> bool {
        teamPicks.clear();
        ffaPicks.clear();
        relayPicks.clear();
        relayMode = menu.relayEnabled();
        const int teams = relayMode ? 2 : menu.teamCount();
        for (int team = 0; team < teams; ++team) {
            const std::vector<int>& order = menu.teamOrder(team);
            if (order.empty()) {
                continue;
            }
            relayPicks.push_back(order);
            for (int pick : order) {
                teamPicks.push_back(std::make_pair(team, pick));
            }
        }
        if (!relayMode) {
            relayPicks.clear();
        }
        // 每个队至少 1 人、总数 2~kMaxFighters：菜单那边 FIGHT 已经灰掉了，这里再兜一次
        if (teamPicks.size() < 2 || teamPicks.size() > static_cast<std::size_t>(kMaxFighters) ||
            (relayMode && relayPicks.size() != 2)) {
            relayMode = false;
            return false;
        }
        const MapDef* chosenMap = pack.findMap(menu.selectedMapId());
        if (chosenMap == nullptr) {
            relayMode = false;
            return false;
        }
        map = chosenMap;
        renderer.setLogicalSize(static_cast<int>(map->size.x), static_cast<int>(map->size.y));
        if (relayMode) {
            log::info("relay match: " + std::to_string(teamPicks.size()) + " orbs on " + map->id);
        } else {
            log::info("teams match: " + std::to_string(teamPicks.size()) + " orbs / " +
                      std::to_string(teams) + " teams on " + map->id);
        }
        setupMatch();
        return true;
    };

    float speed = clampf(options.speed, 1.0f, kMaxSpeed);
    Clock clock(1.0f / 120.0f, kMaxStepsPerFrame);
    log::info("speed = " + speedButtonText(speed, false));
    std::uint32_t lastTicks = SDL_GetTicks();
    std::uint32_t lastFrameEndMs = 0;
    float fpsTimer = 0.0f;
    float fpsValue = 0.0f;
    int fpsFrames = 0;
    float totalSeconds = 0.0f;
    float finishedSeconds = 0.0f;
    // M 键静音的还原档：静音前是多少，恢复时还回多少
    int volumeBeforeMute = audio.volume() > 0 ? audio.volume() : usersettings::kDefaultSoundVolume;
    // 当前这一局是从哪个页面开的：打完 / ESC 退回那一页，而不是永远回选角页
    Screen matchReturn = Screen::Select;
    // 上一帧结束时的屏幕：下一帧开头比较它，用来放「页面切换」音（不占对局时间）
    Screen lastFrameScreen = screen;

    // 竞猜：从内容包里随机挑两个不同角色（hidden 已经不在包里），配成这一局的双方。
    auto pickBettingPair = [&](const CharacterDef*& outLeft, const CharacterDef*& outRight) -> bool {
        const int count = static_cast<int>(pack.characters.size());
        if (count < 2) {
            return false;
        }
        const int first = rng.rangeInt(0, count);
        int second = rng.rangeInt(0, count - 1);
        if (second >= first) {
            second += 1;
        }
        outLeft = &pack.characters[static_cast<std::size_t>(first)];
        outRight = &pack.characters[static_cast<std::size_t>(second)];
        return true;
    };

    auto openBettingSetup = [&]() -> bool {
        const CharacterDef* betLeft = nullptr;
        const CharacterDef* betRight = nullptr;
        if (!pickBettingPair(betLeft, betRight)) {
            return false;
        }
        bettingBook.reset();
        bettingSettled = false;
        bettingConfirm = false;
        bettingResult = BetSettlement{};
        bettingWindowUsed = -1;
        log::info("betting setup: " + betLeft->id + " vs " + betRight->id + " balance=" +
                  std::to_string(static_cast<int>(bettingWallet.cash())));
        menu.openBetting(betLeft->id, betRight->id, bettingWallet.cash());
        return true;
    };

    auto startBettingMatch = [&]() -> bool {
        const CharacterDef* betLeft = pack.findCharacter(menu.bettingLeftId());
        const CharacterDef* betRight = pack.findCharacter(menu.bettingRightId());
        const MapDef* betMap = pack.findMap(menu.selectedMapId());
        if (betLeft == nullptr || betRight == nullptr || betMap == nullptr) {
            return false;
        }
        left = betLeft;
        right = betRight;
        if (betMap != map) {
            map = betMap;
        }
        renderer.setLogicalSize(static_cast<int>(map->size.x), static_cast<int>(map->size.y));
        // 竞猜标志要在 setupMatch 之前置上：setupMatch 靠它决定不打 seed、不跑 Forecast。
        bettingMatch = true;
        log::info("betting match: " + left->id + " vs " + right->id + " on " + map->id);
        setupMatch();
        finishedSeconds = 0.0f;
        bettingSettled = false;
        bettingConfirm = false;
        bettingWindowUsed = -1;
        return true;
    };

    auto leaveBettingToMenu = [&]() {
        // 注单作废、钱不退：钱包里已经扣掉的注金 / 保费留在庄家那边。
        bettingBook.reset();
        bettingMatch = false;
        bettingSettled = false;
        bettingConfirm = false;
        bettingResult = BetSettlement{};
        renderer.setLogicalSize(1280, 720);
        screen = Screen::MainMenu;
        log::info("betting: leave to menu balance=" +
                  std::to_string(static_cast<int>(bettingWallet.cash())));
    };

    while (!renderer.shouldClose()) {
        const std::uint32_t now = SDL_GetTicks();
        float frameSeconds = static_cast<float>(now - lastTicks) / 1000.0f;
        lastTicks = now;
        if (frameSeconds > 0.05f) {
            frameSeconds = 0.05f;
        }
        totalSeconds += frameSeconds;

        // 游戏时间：菜单 / 选角页按真实秒（都不推进模拟），对局里按物理时间，结算后继续按真实秒。
        // --seconds / --shot-at 都按这个时间算，所以 8x 下「对局第 12 秒」是真实的第 1.5 秒。
        float gameSeconds = totalSeconds;
        if (screen == Screen::Match) {
            gameSeconds = match.elapsed() + finishedSeconds;
        }

        if (options.runSeconds > 0.0f && gameSeconds >= options.runSeconds) {
            renderer.requestClose();
            break;
        }

        renderer.pumpEvents();

        // 页面切换音：菜单类页面之间切（主菜单 ↔ 选角 / 图鉴 / 地图 / 随机事件 / 混战 / 试听 / 编辑器）响一次；
        // 进出对局不算，那边有开场音和结算音。默认是静音槽位，绑了才有声。
        if (screen != lastFrameScreen) {
            if (screen != Screen::Match && lastFrameScreen != Screen::Match) {
                audio.playSfx(Sfx::UiPage, 1.0f);
            }
            lastFrameScreen = screen;
        }

        // F11：全屏切换（菜单和对局里都能用）
        if (renderer.wasKeyPressed(SDL_SCANCODE_F11)) {
            renderer.setFullscreen(!renderer.isFullscreen());
        }

        // M：一键静音 / 恢复（投屏、录屏时最常用）。菜单里的 SOUND 按钮跟着同步并落盘，
        // 下次启动还是这个音量。
        if (renderer.wasKeyPressed(SDL_SCANCODE_M)) {
            if (audio.volume() > 0) {
                volumeBeforeMute = audio.volume();
                audio.setVolume(0);
            } else {
                audio.setVolume(volumeBeforeMute);
            }
            menu.setSoundVolume(audio.volume());
            usersettings::saveSoundSettings({audio.volume(), bgmEnabled});
            log::info("sound volume -> " + std::to_string(audio.volume()) + " (M)");
        }

        // BGM 跟屏幕走：对局中放对局曲；结算画面静音（RoundEnd 已经让曲子淡出，等回菜单）；
        // 其余页面（含编辑器）放菜单曲。setBgm 幂等，同一首不会每帧重启。
        // 设置页的「音效」页签例外：那里点 BGM 试听要立刻换曲、允许打断菜单曲，不被每帧的菜单曲顶回去。
        // BGM 总开关关掉时一律推 None（音效页签仍然例外，试听是显式请求）。
        const bool onSoundTab = screen == Screen::Settings && menu.settingsTab() == 2;
        if (!onSoundTab) {
            if (!bgmEnabled) {
                audio.setBgm(Bgm::None);
            } else {
                audio.setBgm(screen != Screen::Match
                                 ? Bgm::Menu
                                 : (match.phase() == MatchPhase::Finished ? Bgm::None
                                                                          : Bgm::Match));
            }
        }

        // ESC 不退出进程：对局里放弃并回选角页；选角页 / 图鉴页 / 地图页里回主菜单；主菜单里只关退出确认框（Menu 自己处理）。
        // 页面切换只在 Game 做一次，避免同一帧里 Menu 把这次 ESC 又当成一次 BACK。
        if (renderer.wasKeyPressed(SDL_SCANCODE_ESCAPE)) {
            if (screen == Screen::Match) {
                if (bettingMatch) {
                    // 竞猜：ESC 先确认；确认后注单作废、钱不退（设计稿 §11）。
                    if (bettingConfirm) {
                        bettingConfirm = false;
                    } else if (match.phase() == MatchPhase::Fighting) {
                        bettingConfirm = true;
                    } else if (match.phase() == MatchPhase::Finished) {
                        leaveBettingToMenu();
                    }
                } else {
                    renderer.setLogicalSize(1280, 720);   // 菜单按 1280×720 布局
                    menu.open(pack, left->id, right->id, cjkFontAvailable);
                    menu.selectMap(map->id);
                    screen = matchReturn;
                }
            } else if (screen == Screen::Betting) {
                renderer.setLogicalSize(1280, 720);
                screen = Screen::MainMenu;
            } else if (screen == Screen::Editor) {
                // 编辑器自己决定：确认框开着就只关确认框，否则取消本次编辑回地图页
                editor.requestBack();
            } else if (screen == Screen::Select || screen == Screen::Roster ||
                       screen == Screen::Maps || screen == Screen::Events ||
                       screen == Screen::Ffa || screen == Screen::Teams ||
                       screen == Screen::Settings) {
                screen = Screen::MainMenu;
            }
        }

        // 竞猜弃局确认框：YES 作废注单回主菜单，NO / 点框外关掉。
        if (screen == Screen::Match && bettingMatch && bettingConfirm &&
            renderer.wasMouseClicked()) {
            const Vec2 click = renderer.mousePosition();
            if (widgets::inside(betui::confirmYesButton(), click)) {
                leaveBettingToMenu();
                swallowMenuClick = true;
            } else if (widgets::inside(betui::confirmNoButton(), click) ||
                       !widgets::inside(betui::confirmDialogRect(), click)) {
                bettingConfirm = false;
            }
        }

        // 截图必须在 SDL_RenderPresent 之前读 backbuffer（SDL_render.h 明确要求），
        // 所以放在 endFrame 之前；放到循环末尾读的是下一帧，全屏时还会错位。
        const bool shotNow =
            !options.screenshotPath.empty() && gameSeconds >= options.shotAtSeconds;
        auto captureIfDue = [&]() {
            if (!shotNow) {
                return;
            }
            if (renderer.saveScreenshot(options.screenshotPath)) {
                log::info("screenshot saved: " + options.screenshotPath);
            } else {
                log::warn("screenshot failed: " + options.screenshotPath);
            }
        };

        if (screen == Screen::Editor) {
            editor.update(renderer, chinese);
            if (editor.finish() != MapEditor::Finish::None) {
                // 地图文件已经变了：重新读盘，再把所有指向 pack 的指针重新绑一遍。
                // left / right / map 都是裸指针，loadAll() 之后全部悬空，这里不重绑就一定崩。
                const MapEditor::Finish finish = editor.finish();
                const std::string savedId = editor.savedId();
                if (finish != MapEditor::Finish::Canceled) {
                    const std::string leftKeep = left->id;
                    const std::string rightKeep = right->id;
                    const std::string mapKeep = map->id;
                    if (!loader.loadAll() || pack.maps.empty() || pack.characters.empty()) {
                        log::error("重新加载内容失败，退出");
                        renderer.requestClose();
                        break;
                    }
                    map = pack.findMap(mapKeep);
                    if (map == nullptr) {
                        map = &pack.maps.front();
                    }
                    left = pack.findCharacter(leftKeep);
                    if (left == nullptr) {
                        left = &pack.characters.front();
                    }
                    right = pack.findCharacter(rightKeep);
                    if (right == nullptr) {
                        right = &pack.characters.front();
                    }
                    menu.open(pack, left->id, right->id, cjkFontAvailable);
                    if (finish == MapEditor::Finish::Saved) {
                        menu.selectMap(savedId);
                    } else {
                        menu.selectMap(mapKeep);
                    }
                }
                screen = Screen::Maps;
                continue;   // 本帧不画编辑器，跳过去画下一页
            }

            renderer.setPixelWorld(false);   // 编辑器是 UI 层，不缩像素
            renderer.beginFrame(editor.background());
            editor.draw(renderer, chinese);
            captureIfDue();
            renderer.endFrame();
        } else if (screen != Screen::Match) {
            // 背景球只在菜单类页面活（主菜单 / 选角 / 图鉴 / 地图）；编辑器那支分支在上面，见不到它
            if (!background.ready()) {
                background.reset(kBackgroundSeed, pack);
                log::info("background demo: seed=" + std::to_string(background.seed()));
            }
            background.update(static_cast<double>(frameSeconds));

            // 本帧用哪一页，以进来时为准；请求改了 screen 从下一帧生效
            Menu::Page page = Menu::Page::Main;
            if (screen == Screen::Betting) {
                page = Menu::Page::Betting;
            } else if (screen == Screen::Select) {
                page = Menu::Page::Select;
            } else if (screen == Screen::Roster) {
                page = Menu::Page::Roster;
            } else if (screen == Screen::Maps) {
                page = Menu::Page::Maps;
            } else if (screen == Screen::Events) {
                page = Menu::Page::Events;
            } else if (screen == Screen::Ffa) {
                page = Menu::Page::Ffa;
            } else if (screen == Screen::Teams) {
                page = Menu::Page::Teams;
            } else if (screen == Screen::Settings) {
                page = Menu::Page::Settings;
            }
            if (swallowMenuClick) {
                // 这一下是确认框的 YES，不是菜单点击：本帧不跑 menu.update，下一帧恢复。
                swallowMenuClick = false;
            } else {
                menu.update(renderer, page);
            }
            // 这一帧点中了菜单里的某个控件？具体是哪个交给下面的请求分支处理，
            // 这里只负责「点击声」：所有按钮 / 格子 / 文件 / 翻页都算一次点击。
            const bool menuActed =
                menu.wantsStart() || menu.wantsBetting() || menu.wantsFfa() ||
                menu.wantsTeams() || menu.wantsRoster() || menu.wantsMaps() ||
                menu.wantsSettings() || menu.wantsNewMap() || menu.wantsEditMap() ||
                menu.wantsBack() || menu.wantsBegin() || menu.wantsBettingStart() ||
                menu.wantsQuit() ||
                menu.wantsLanguageToggle() || menu.wantsSoundChange() || menu.wantsPreview() ||
                menu.wantsBind() || menu.bgmRequest() >= 0;
            // 随机事件页改过东西：立刻落盘（改一次写一次，文件很小）。
            // 下一局开局时 setupMatch() 会把它交给 HazardSystem。
            if (menu.wantsHazardChange()) {
                hazardSettings = menu.hazardSettings();
                menu.clearHazardChange();
                if (usersettings::saveHazardSettings(hazardSettings)) {
                    log::info("hazard settings saved: " + hazardSettingsText(hazardSettings));
                }
            }
            if (menu.wantsQuit()) {
                renderer.requestClose();
                break;
            }
            if (menu.wantsStart()) {
                menu.clearRequests();
                screen = Screen::Select;
            }
            if (menu.wantsBetting()) {
                menu.clearRequests();
                if (openBettingSetup()) {
                    renderer.setLogicalSize(1280, 720);
                    screen = Screen::Betting;
                }
            }
            if (menu.wantsRoster()) {
                menu.clearRequests();
                screen = Screen::Roster;
            }
            if (menu.wantsMaps()) {
                menu.clearRequests();
                screen = Screen::Maps;
            }
            if (menu.wantsFfa()) {
                menu.clearRequests();
                screen = Screen::Ffa;
            }
            if (menu.wantsTeams()) {
                menu.clearRequests();
                screen = Screen::Teams;
            }
            if (menu.wantsSettings()) {
                menu.clearRequests();
                // 每次进设置页重扫：挑素材时很可能刚往 content/audio/ 里塞了新文件
                menu.setSoundFiles(collectAudioFiles(loader.root()));
                screen = Screen::Settings;
            }
            if (menu.wantsNewMap()) {
                menu.clearRequests();
                editor.openNew(pack, loader.root());
                screen = Screen::Editor;
            }
            if (menu.wantsEditMap()) {
                menu.clearRequests();
                const MapDef* editing = pack.findMap(menu.selectedMapId());
                if (editing != nullptr) {
                    editor.openExisting(*editing, loader.root());
                    screen = Screen::Editor;
                }
            }
            if (menu.wantsBack()) {
                menu.clearRequests();
                screen = Screen::MainMenu;
            }            if (menu.wantsBegin()) {
                menu.clearRequests();
                bool started = false;
                if (screen == Screen::Ffa) {
                    started = startFfaMatch();
                    matchReturn = Screen::Ffa;
                } else if (screen == Screen::Teams) {
                    started = startTeamsMatch();
                    matchReturn = Screen::Teams;
                } else {
                    started = startChosenMatch();
                    matchReturn = Screen::Select;
                }
                if (started) {
                    finishedSeconds = 0.0f;
                    screen = Screen::Match;
                    // 第一声「开打」：BGM 由每帧的 setBgm 同步推上去，这里只管提示音
                    audio.playSfx(Sfx::RoundStart, 1.0f);
                }
            }
            if (menu.wantsBettingStart()) {
                menu.clearRequests();
                const int side = menu.bettingSide();
                const float stake = menu.bettingStake();
                const bool insured = menu.bettingInsured();
                const float premium =
                    insured ? insurancePremium(0.5f, stake, bettingEconomy.vig) : 0.0f;
                const float odds = oddsFromProbability(0.5f, bettingEconomy.vig);
                bool placed = false;
                if (side >= 0 && bettingWallet.canAfford(stake + premium)) {
                    const BetSide betSide = side == 0 ? BetSide::A : BetSide::B;
                    // 全押 / 半押算出来的注额可以超过 maxStake，四档注额仍受 BetBook 限制。
                    placed = bettingBook.placeMain(betSide, stake, odds, insured, premium,
                                                   bettingWallet,
                                                   stake > bettingEconomy.maxStake);
                }
                if (placed && startBettingMatch()) {
                    screen = Screen::Match;
                    audio.playSfx(Sfx::RoundStart, 1.0f);
                } else if (placed) {
                    // 开局失败（内容包被换掉等）：把刚扣的钱退回，注单也作废。
                    bettingWallet.credit(stake + premium);
                    bettingBook.reset();
                }
            }
            if (menu.wantsLanguageToggle()) {
                chinese = !chinese;
                menu.clearRequests();
                log::info(chinese ? "language -> zh" : "language -> en");
            }
            // SOUND 按钮只改副本；真音量、试听和落盘在这里一次做完
            if (menu.wantsSoundChange()) {
                const int volume = menu.soundVolume();
                audio.setVolume(volume);
                menu.clearSoundChange();
                usersettings::saveSoundSettings({volume, bgmEnabled});
                if (volume > 0) {
                    audio.playSfx(Sfx::VolumeSample, 1.0f);
                }
                log::info("sound volume -> " + std::to_string(volume));
            }
            // BGM 总开关：关掉立刻淡出，写盘；开回来下一帧按屏幕重新推曲
            if (menu.wantsBgmToggle()) {
                bgmEnabled = !bgmEnabled;
                menu.clearBgmToggle();
                menu.setBgmEnabled(bgmEnabled);
                usersettings::saveSoundSettings({audio.volume(), bgmEnabled});
                if (!bgmEnabled) {
                    audio.setBgm(Bgm::None);
                }
                log::info(std::string("bgm ") + (bgmEnabled ? "enabled" : "disabled"));
            }
            // 音效试听页：点文件名 → 现载现播；BGM 三个按钮 → 立刻换曲（允许打断菜单曲）
            if (menu.wantsPreview()) {
                audio.previewFile(menu.previewPath());
                menu.clearPreview();
            }
            const int bgmRequest = menu.bgmRequest();
            if (bgmRequest >= 0) {
                if (bgmRequest == 0) {
                    audio.setBgm(Bgm::Menu);
                } else if (bgmRequest == 1) {
                    audio.setBgm(Bgm::Match);
                } else {
                    audio.setBgm(Bgm::None);
                }
                menu.clearBgmRequest();
            }
            // 绑定请求：把选中的文件绑到当前槽位（或清掉该槽位），立刻生效并落盘
            if (menu.wantsBind()) {
                const int slot = menu.bindSlot();
                if (slot >= 0 && slot < kSfxSlotCount) {
                    const bool clearing = menu.bindClear();
                    std::string relative;
                    if (!clearing) {
                        relative = contentRelativePath(menu.selectedSoundPath(), loader.root());
                    }
                    if (clearing || !relative.empty()) {
                        if (audio.bindOverride(kSfxSlots[slot].id, relative)) {
                            soundBindings[static_cast<std::size_t>(slot)] = relative;
                            saveSoundBindings();
                            log::info(std::string("sound map: ") + kSfxSlots[slot].key + " -> " +
                                      (relative.empty() ? "default" : relative));
                        }
                    } else if (!menu.selectedSoundPath().empty()) {
                        log::warn("sound map: 选中的文件不在 content 目录下，忽略");
                    }
                    menu.setSoundBindings(soundBindings);
                }
                menu.clearBind();
            }
            // 点击声放在所有请求处理完之后：这一帧确实点中了控件才响
            if (menuActed) {
                audio.playSfx(Sfx::UiClick, 1.0f);
            }
            // 选择 / 换角色的反馈音：和点击分开，只在选中项真的变了时响
            if (menu.wantsCharSelect()) {
                audio.playSfx(Sfx::CharSelect, 1.0f);
            }
            if (menu.wantsSelect()) {
                audio.playSfx(Sfx::UiSelect, 1.0f);
            }
            menu.clearSelectionSounds();

            renderer.setPixelWorld(false);   // 菜单 / 选角 / 图鉴都是 UI 层：文字保持 1:1
            renderer.beginFrame(menu.background());
            // 先画背景（两个随机角色真打，技能照放），菜单面板压在它上面
            background.draw(renderer, assets, loader.root());
            menu.draw(renderer, assets, loader.root(), chinese, page);
            captureIfDue();
            renderer.endFrame();
        } else {
            // 竞猜模式禁 R 重开（设计稿 §11）：一局打完必须换新对局。
            if (!bettingMatch && renderer.wasKeyPressed(SDL_SCANCODE_R)) {
                setupMatch();
                finishedSeconds = 0.0f;
                audio.playSfx(Sfx::RoundStart, 1.0f);
            }

            // 倍速只改「每帧喂给时钟的模拟时间」，不改固定步长，物理序列因此保持可复现
            const float simSeconds = frameSeconds * speed;

            // hit-stop：冻结一小段真实时间。不能用负的 clock.tick —— Clock 会直接丢掉
            // 非正数，那样这行就是空操作。冻结期间不喂时钟、不跑物理，也不丢时间。
            if (fx.hitStopActive()) {
                hitStopLeft = std::max(hitStopLeft, fx.consumeHitStop());
            }

            // 开场动画：闪出生点。这段时间不喂 Clock、不跑物理也不跑 match.update，
            // 所以对局计时器停在 0.0 s，缩圈 / 冷却 / 随机事件都还没开始。
            // 特效要自己推进（frozen 分支不调 fx.update），否则光圈会卡在第一帧。
            if (introLeft > 0.0f) {
                introLeft = std::max(0.0f, introLeft - frameSeconds);
                fx.update(frameSeconds);
                const float introElapsed = kIntroSeconds - introLeft;
                while (introNextFlash <= introElapsed && introNextFlash < kIntroSeconds) {
                    emitIntroFlash();
                    introNextFlash += kIntroBlinkPeriod;
                }
            }

            const bool frozen = hitStopLeft > 0.0f || introLeft > 0.0f;
            if (frozen) {
                hitStopLeft = std::max(0.0f, hitStopLeft - frameSeconds);
            } else {
                clock.tick(static_cast<double>(simSeconds));

                const float stepDt = clock.fixedDt();
                const int steps = clock.consumeSteps();
                for (int step = 0; step < steps; ++step) {
                    match.update(stepDt);
                    world.step(stepDt);

                    // 压碎事件带障碍的真实位置：压碎爆伤要用它当爆炸中心
                    const std::vector<Obstacle> crushed = arena.update(stepDt);
                    for (const Obstacle& obstacle : crushed) {
                        // 运行时障碍（ADR-048 的石柱）被缩圈吞掉时只是消失，不触发压碎爆伤
                        if (obstacle.dynamic) {
                            continue;
                        }
                        Event event;
                        event.type = EventType::ObstacleCrushed;
                        event.a = obstacle.id;
                        event.pos = obstacle.pos;
                        event.value = obstacle.shape == ObstacleShape::Circle
                                          ? obstacle.radius
                                          : std::max(obstacle.size.x, obstacle.size.y) * 0.5f;
                        events.publish(event);
                    }

                    events.dispatch();
                    fx.update(stepDt);

                    if (step % 6 == 0) {
                        for (int i = 0; i < match.fighterCount(); ++i) {
                            const Body* body = world.body(match.fighter(i).bodyId);
                            if (body == nullptr || !body->active) {
                                continue;
                            }
                            if (lengthOf(body->vel) < 260.0f) {
                                continue;
                            }
                            // 拖尾带一点本球颜色的意图：多球时靠它分清谁在动
                            const Rgba base = fighterColor(i);
                            const Rgba trailColor{base.r, base.g, base.b, 70};
                            fx.spawnTrail(body->pos, body->radius * 0.55f, trailColor);
                        }
                    }
                }

                for (CastText& cast : castTexts) {
                    cast.age += simSeconds;
                }
            }
            castTexts.erase(std::remove_if(castTexts.begin(), castTexts.end(),
                                           [](const CastText& cast) {
                                               return cast.age >= kCastTextSeconds;
                                           }),
                            castTexts.end());

            // 红闪按真实秒衰减：倍速 8x 时伤害更密集，但单次闪光时长不变
            for (float& left : hitFlashLeft) {
                left = std::max(0.0f, left - frameSeconds);
            }
            // 挤压形变与飘字冷却按真实秒走（和红闪一致），倍速不影响手感
            for (float& left : squashLeft) {
                left = std::max(0.0f, left - frameSeconds);
            }
            for (float& cd : damagePopupCd) {
                cd = std::max(0.0f, cd - frameSeconds);
            }
            for (DamagePopup& popup : damagePopups) {
                popup.age += frameSeconds;
            }
            damagePopups.erase(
                std::remove_if(damagePopups.begin(), damagePopups.end(),
                               [](const DamagePopup& popup) {
                                   return popup.age >= kDamagePopupSeconds;
                               }),
                damagePopups.end());

            // 上一帧还在、这一帧没了的拾取物 → 冒一圈粒子。
            // 过期和被吃掉都算「没了」，观感一致，不用区分。
            const std::vector<HazardInstance>& liveHazards = match.hazards().instances();
            const std::vector<HazardDef>& hazardDefs = match.hazards().defs();
            for (const HazardInstance& gone : prevHazards) {
                if (gone.phase != HazardPhase::Active) {
                    continue;
                }
                if (gone.defIndex < 0 || gone.defIndex >= static_cast<int>(hazardDefs.size())) {
                    continue;
                }
                const std::size_t slot = static_cast<std::size_t>(gone.defIndex);
                if (hazardDefs[slot].kind != HazardKind::Pickup) {
                    continue;
                }
                bool stillThere = false;
                for (const HazardInstance& cur : liveHazards) {
                    if (cur.defIndex == gone.defIndex && lengthSq(cur.pos - gone.pos) < 1.0f) {
                        stillThere = true;
                        break;
                    }
                }
                if (!stillThere) {
                    hazardPops.push_back(HazardPop{gone.pos, hazardColor(hazardDefs[slot]), 0.0f});
                }
            }
            prevHazards = liveHazards;
            for (HazardPop& pop : hazardPops) {
                pop.age += frameSeconds;
            }
            hazardPops.erase(std::remove_if(hazardPops.begin(), hazardPops.end(),
                                            [](const HazardPop& pop) { return pop.age >= 0.45f; }),
                             hazardPops.end());

            // ---- 绘制 ----
            // 世界层按地图尺寸画：球 / 障碍 / 特效跟着地图缩放。
            // 像素模式（ADR-056）下这一层先画进 1/2 分辨率的离屏画布，到 HUD 之前再整块放大，
            // 所以球和特效的像素是「大像素」，HUD 的文字仍然是 1:1 的清晰小字。
            renderer.setPixelWorld(true);
            renderer.setLogicalSize(static_cast<int>(map->size.x), static_cast<int>(map->size.y));
            renderer.beginFrame(map->theme.bgColor);

            const Rect bounds = arena.bounds();
            renderer.drawRectLines(bounds, map->theme.wallThickness, map->theme.wallColor);

            for (const Obstacle& obstacle : arena.obstacles()) {
                // 运行时生成的障碍（巨像的石柱、可破坏掩体）用亮一档的配色：
                // 和地图里的死墙分开，观众才知道「这个是可以被打掉的」。
                const Rgba color = obstacle.dynamic ? Rgba{58, 64, 82, 255}
                                                    : Rgba{40, 44, 60, 255};
                const Rgba edge = obstacle.dynamic ? Rgba{150, 160, 184, 255}
                                                   : Rgba{80, 90, 130, 255};
                if (obstacle.shape == ObstacleShape::Rect) {
                    const Rect rect = obstacle.rect();
                    renderer.drawRect(rect, color);
                    renderer.drawRectLines(rect, 1.0f, edge);
                } else {
                    renderer.drawCircle(obstacle.pos, obstacle.radius, color);
                    renderer.drawCircleLines(obstacle.pos, obstacle.radius, edge);
                }
            }

            // 可破坏掩体（ADR-059）：血条画在障碍上方，不然观众看不出「这块墙能砸开」。
            // 只画中立柱（owner < 0）；巨像的石柱是技能产物，给血条等于泄露对手技能状态。
            for (const Pillar& pillar : match.pillars()) {
                if (pillar.owner >= 0 || pillar.hpMax <= 0.0f) {
                    continue;
                }
                const float ratio = clampf(pillar.hp / pillar.hpMax, 0.0f, 1.0f);
                const float halfW = std::max(18.0f, pillar.radius * 0.9f);
                const Rect back{pillar.pos.x - halfW, pillar.pos.y - pillar.radius - 12.0f,
                                halfW * 2.0f, 6.0f};
                renderer.drawRect(back, Rgba{18, 20, 28, 200});
                if (ratio > 0.0f) {
                    renderer.drawRect(Rect{back.x + 1.0f, back.y + 1.0f,
                                           (back.w - 2.0f) * ratio, back.h - 2.0f},
                                      Rgba{198, 212, 226, 240});
                }
            }

            // 冰面（地面痕迹）：画在事件和球下面，免得把球糊掉
            for (const TrailPatch& patch : match.trails().patches()) {
                drawTrailPatch(renderer, patch);
            }

            // 地雷与落雷预警：都贴在地上，画在球下面
            for (const MissileZone& zone : match.missileZones()) {
                drawMissileZone(renderer, zone);
            }
            for (const Mine& mine : match.mines()) {
                drawMine(renderer, mine);
            }
            // 血包：也贴在地上，画在球下面（球盖过去才知道是「路过」）
            for (const BloodPack& pack : match.packs()) {
                drawBloodPack(renderer, pack);
            }
            // 危险物的区域形态（碎石带 / 毒雾）：贴地，画在球下面
            for (const FieldZone& zone : match.fields()) {
                drawFieldZone(renderer, zone);
            }
            // 铺场（地面刺）：同样贴地
            for (const GroundPatch& patch : match.groundPatches()) {
                drawGroundPatch(renderer, patch);
            }
            for (int i = 0; i < match.fighterCount(); ++i) {
                Vec2 warnPos{};
                float warnRadius = 0.0f;
                float warnRatio = 0.0f;
                if (match.strikeWarning(i, warnPos, warnRadius, warnRatio)) {
                    drawStrikeWarning(renderer, warnPos, warnRadius, warnRatio);
                }
            }

            // 陨火天降的地面落点：和痕迹同一层（贴在场上），火球本体稍后才画
            for (const MeteorRock& rock : match.meteors().rocks()) {
                drawMeteorGround(renderer, rock);
            }

            // 地图随机事件（世界层，跟着地图缩放）：光晕 + 主形状 + 图标三层。
            // 进场 0.15 s 放大；拾取物有呼吸；预警期外圈闪烁 + 内圈收敛。
            const HazardSystem& hazards = match.hazards();
            for (const HazardInstance& hazard : hazards.instances()) {
                if (hazard.defIndex < 0 ||
                    hazard.defIndex >= static_cast<int>(hazards.defs().size())) {
                    continue;
                }
                const HazardDef& def = hazards.defs()[static_cast<std::size_t>(hazard.defIndex)];
                const Rgba color = hazardColor(def);

                const float grow = clampf(hazard.age / 0.15f, 0.0f, 1.0f);
                float radius = def.radius * grow;
                if (def.kind == HazardKind::Pickup && hazard.phase == HazardPhase::Active) {
                    radius *= 0.96f + 0.05f * std::sin(hazard.age * 4.5f);
                }
                if (radius < 2.0f) {
                    continue;
                }

                // 地刺：整排三角贴在墙上，不走「光晕 + 圆 + 图标」那套
                if (def.kind == HazardKind::Spike) {
                    if (hazard.phase == HazardPhase::Warning) {
                        const float blink =
                            0.45f + 0.55f * (0.5f + 0.5f * std::sin(hazard.age * 25.0f));
                        drawSpikeRow(renderer, hazard, def, color, grow, blink);
                    } else {
                        drawSpikeRow(renderer, hazard, def, color, 1.0f, 1.0f);
                    }
                    continue;
                }

                // 泥沼不叠光晕：土黄叠四层半透明会糊成一圈咖啡渍，波纹全被吃掉。
                // 弹射板压暗一点：它经常和球叠在一起，光晕太亮会把球糊掉。
                float haloStrength = 0.75f;
                if (def.kind == HazardKind::ZoneSlow) {
                    haloStrength = 0.0f;
                } else if (def.kind == HazardKind::Launcher) {
                    haloStrength = 0.5f;
                }

                if (hazard.phase == HazardPhase::Warning) {
                    // 4 Hz 闪烁：比静止的轮廓更容易被眼睛抓到
                    const float blink = 0.55f + 0.45f * std::sin(hazard.age * 25.0f);
                    const float ratio = def.warnTime > 0.01f
                                            ? clampf(hazard.timer / def.warnTime, 0.0f, 1.0f)
                                            : 0.0f;
                    drawHazardHalo(renderer, hazard.pos, radius, color,
                                   haloStrength * 0.7f * blink);
                    drawHazardBody(renderer, def, hazard.pos, radius, hazard.age, color, false);
                    // 内圈从满半径收到 0：不用文字也能读出「还有多久」
                    renderer.drawCircleLines(
                        hazard.pos, radius * ratio,
                        Rgba{color.r, color.g, color.b,
                             static_cast<unsigned char>(210.0f * blink)});
                    drawHazardGlyph(renderer, assets, loader.root(), def, hazard.pos, radius, color);
                    if (def.kind == HazardKind::Launcher) {
                        drawLauncherBoard(renderer, hazard.pos, radius, hazard.angle, color,
                                          static_cast<unsigned char>(150.0f * blink));
                    }
                    if (hazard.hasPartner) {
                        renderer.drawLine(hazard.pos, hazard.partner, 1.0f,
                                          Rgba{color.r, color.g, color.b, 55});
                        drawHazardHalo(renderer, hazard.partner, radius, color,
                                       haloStrength * 0.45f * blink);
                        drawHazardBody(renderer, def, hazard.partner, radius, hazard.age, color,
                                       false);
                    }
                    continue;
                }

                drawHazardHalo(renderer, hazard.pos, radius, color, haloStrength);
                drawHazardBody(renderer, def, hazard.pos, radius, hazard.age, color, true);
                drawHazardGlyph(renderer, assets, loader.root(), def, hazard.pos, radius, color);
                if (def.kind == HazardKind::Launcher) {
                    drawLauncherBoard(renderer, hazard.pos, radius, hazard.angle, color, 220);
                }
                if (def.kind == HazardKind::ZoneDamage) {
                    // 炮击落地：activeTime 里放一圈快速外扩的冲击波
                    const float blast =
                        1.0f - clampf(hazard.timer / std::max(def.activeTime, 0.01f), 0.0f, 1.0f);
                    const unsigned char a =
                        static_cast<unsigned char>(clampf(230.0f * (1.0f - blast), 0.0f, 255.0f));
                    renderer.drawRing(hazard.pos, radius * (1.0f + 0.45f * blast),
                                      5.0f - 3.0f * blast, Rgba{255, 220, 190, a});
                }
                if (hazard.hasPartner) {
                    renderer.drawLine(hazard.pos, hazard.partner, 2.0f,
                                      Rgba{color.r, color.g, color.b, 110});
                    drawHazardHalo(renderer, hazard.partner, radius, color, haloStrength * 0.7f);
                    drawHazardBody(renderer, def, hazard.partner, radius, hazard.age, color, true);
                    drawHazardGlyph(renderer, assets, loader.root(), def, hazard.partner, radius, color);
                }
            }

            // 拾取物被吃掉时冒的一圈粒子（不用 Fx：颜色跟事件走，自己画更省事）
            for (const HazardPop& pop : hazardPops) {
                const float t = clampf(pop.age / 0.45f, 0.0f, 1.0f);
                const unsigned char a = static_cast<unsigned char>(190.0f * (1.0f - t));
                renderer.drawRing(pop.pos, 10.0f + 72.0f * t, 2.0f,
                                  Rgba{pop.color.r, pop.color.g, pop.color.b, a});
                for (int k = 0; k < 8; ++k) {
                    const Vec2 dir = fromAngle(degToRad(45.0f * static_cast<float>(k)));
                    const Vec2 point = pop.pos + dir * (12.0f + 58.0f * t);
                    renderer.drawCircle(point, 3.0f * (1.0f - t) + 1.0f,
                                        Rgba{pop.color.r, pop.color.g, pop.color.b, a});
                }
            }

            // 朝向：蓄力时朝瞄准方向慢慢转（剩余时间不够就提速），其余时间朝速度方向。
            for (int i = 0; i < match.fighterCount(); ++i) {
                const Body* body = world.body(match.fighter(i).bodyId);
                if (body == nullptr) {
                    continue;
                }
                const std::size_t slot = static_cast<std::size_t>(i);
                const SkillState* charge = nullptr;
                for (const SkillState& state : match.skills(i).states()) {
                    if (state.charging) {
                        charge = &state;
                        break;
                    }
                }
                if (charge != nullptr) {
                    float delta = angleOf(charge->aimDir) - bodyAngle[slot];
                    while (delta > kPi) {
                        delta -= 2.0f * kPi;
                    }
                    while (delta < -kPi) {
                        delta += 2.0f * kPi;
                    }
                    float step = degToRad(charge->def->charge.turnSpeed) * frameSeconds;
                    // 追及：按剩余蓄力时间算，留 20% 余量；越接近释放转得越快，避免最后一帧硬闪
                    if (charge->chargeLeft > 0.0f) {
                        const float catchStep =
                            std::fabs(delta) * frameSeconds / (charge->chargeLeft * 0.8f);
                        if (catchStep > step) {
                            step = catchStep;
                        }
                    }
                    if (step > std::fabs(delta)) {
                        step = std::fabs(delta);
                    }
                    if (delta < 0.0f) {
                        step = -step;
                    }
                    bodyAngle[slot] += step;
                    continue;
                }
                if (lengthOf(body->vel) < kFacingSpeedThreshold) {
                    continue;
                }
                float delta = angleOf(body->vel) - bodyAngle[slot];
                while (delta > kPi) {
                    delta -= 2.0f * kPi;
                }
                while (delta < -kPi) {
                    delta += 2.0f * kPi;
                }
                bodyAngle[slot] += clampf(delta, -kFacingTurnRate * frameSeconds,
                                          kFacingTurnRate * frameSeconds);
            }

            // 钩锁：飞行时画「自己 → 钩头」的链子；咬住之后链子直接连到被拽的人身上
            for (int i = 0; i < match.fighterCount(); ++i) {
                const Fighter& fighter = match.fighter(i);
                const Body* body = world.body(fighter.bodyId);
                if (body == nullptr || !body->active) {
                    continue;
                }
                if (fighter.hookFlying) {
                    drawChain(renderer, body->pos, fighter.hookPos);
                    drawHookHead(renderer, fighter.hookPos);
                } else if (fighter.hookTethered && fighter.hookTarget >= 0 &&
                           fighter.hookTarget < match.fighterCount()) {
                    const Body* foe = world.body(match.fighter(fighter.hookTarget).bodyId);
                    if (foe != nullptr) {
                        drawChain(renderer, body->pos, foe->pos);
                    }
                }
            }

            // 蓄力虚线：沿身体当前朝向从尖角画出去，身体慢慢转，线跟着扫过去
            // 光束前摇不画方向线（ADR-046）：只让身体周围的晶体收拢、变亮，观众知道
            // 「它要出手了」，但不知道打哪 —— 拐弯的惊喜留到出手那一瞬。
            for (int i = 0; i < match.fighterCount(); ++i) {
                const Body* body = world.body(match.fighter(i).bodyId);
                const CharacterDef* self = match.fighter(i).def;
                if (body == nullptr || self == nullptr) {
                    continue;
                }
                const std::size_t slot = static_cast<std::size_t>(i);
                const float tip = skinTipDistance(self->skin, body->radius);
                const Vec2 aim = fromAngle(bodyAngle[slot]);
                for (const SkillState& state : match.skills(i).states()) {
                    if (state.winding && state.def != nullptr && state.def->beam.enabled) {
                        drawBeamCharge(renderer, *body, state.def->beam.windup,
                                       state.windupLeft, match.elapsed());
                        continue;
                    }
                    if (!state.charging) {
                        continue;
                    }
                    for (float d = 0.0f; d < 460.0f; d += 22.0f) {
                        renderer.drawLine(body->pos + aim * (tip + d),
                                          body->pos + aim * (tip + d + 12.0f), 2.0f,
                                          Rgba{255, 215, 120, 170});
                    }
                }
            }

            // 万向天引：把吸力范围画成圈，否则看不出自己被吸在哪
            for (int i = 0; i < match.fighterCount(); ++i) {
                PullField field;
                if (!match.skills(i).pullField(field)) {
                    continue;
                }
                const Body* body = world.body(match.fighter(i).bodyId);
                if (body != nullptr) {
                    renderer.drawRing(body->pos, field.radius, 2.0f, Rgba{190, 140, 255, 150});
                }
            }

            // 腐蚀光环：只有观众看得见的那圈边界（伤害不看这个圈，看数据里的半径）
            for (int i = 0; i < match.fighterCount(); ++i) {
                const float auraRadius = match.auraRadius(i);
                if (auraRadius <= 0.0f) {
                    continue;
                }
                const Body* body = world.body(match.fighter(i).bodyId);
                if (body != nullptr) {
                    renderer.drawRing(body->pos, auraRadius, 2.0f, Rgba{150, 220, 110, 90});
                    renderer.drawCircle(body->pos, auraRadius, Rgba{120, 200, 90, 12});
                }
            }

            for (int i = 0; i < match.fighterCount(); ++i) {
                const Fighter& fighter = match.fighter(i);
                const Body* body = world.body(fighter.bodyId);
                if (body == nullptr || !body->active || fighter.def == nullptr) {
                    continue;
                }

                // 同一个角色出现两次时，后面那个整体偏蓝，否则两个一模一样的球分不清
                Rgba tint = fighter.def->skin.tint;
                bool duplicated = false;
                for (int k = 0; k < i; ++k) {
                    const Fighter& earlier = match.fighter(k);
                    if (earlier.def != nullptr && earlier.def->id == fighter.def->id) {
                        duplicated = true;
                        break;
                    }
                }
                if (duplicated) {
                    tint.r = static_cast<unsigned char>(tint.r * 140 / 255);
                    tint.g = static_cast<unsigned char>(tint.g * 190 / 255);
                }

                // 开场动画：球体闪两下 —— 每拍前半段实心、后半段压暗，观众先看清位置再开打
                if (introLeft > 0.0f) {
                    const float introElapsed = kIntroSeconds - introLeft;
                    if (std::fmod(introElapsed, kIntroBlinkPeriod) >= kIntroBlinkPeriod * 0.5f) {
                        tint.a = static_cast<unsigned char>(tint.a * 90 / 255);
                    }
                }

                const std::size_t slot = static_cast<std::size_t>(i);

                // 受击红闪：球体整体往红色混，外面再套一圈红光。贴图和程序化皮肤吃的是
                // 同一个 tint，所以两条绘制路径都自动有。
                const float flash =
                    hitFlashStrength[slot] * hitFlashLeft[slot] / kHitFlashSeconds;
                if (flash > 0.0f) {
                    tint.r = static_cast<unsigned char>(tint.r + (255 - tint.r) * flash);
                    tint.g = static_cast<unsigned char>(tint.g * (1.0f - 0.9f * flash));
                    tint.b = static_cast<unsigned char>(tint.b * (1.0f - 0.9f * flash));
                    renderer.drawCircle(body->pos, body->radius * (1.0f + 0.35f * flash),
                                        Rgba{255, 50, 40,
                                             static_cast<unsigned char>(120.0f * flash)});
                }

                // 护膜：护盾还在亮着的时候套一圈冷色环
                if (fighter.shield > 0.0f) {
                    renderer.drawRing(body->pos, body->radius + 5.0f, 2.5f,
                                      Rgba{130, 205, 255, 200});
                }

                // 冻住：身体外面一圈冰壳 + 六根冰刺。放在贴图之前，程序化皮肤也能看到
                if (fighter.frozenLeft > 0.0f) {
                    const float k = clampf(fighter.frozenLeft / 0.7f, 0.0f, 1.0f);
                    renderer.drawRing(body->pos, body->radius + 7.0f, 3.0f,
                                      Rgba{190, 240, 255,
                                           static_cast<unsigned char>(120.0f + 135.0f * k)});
                    for (int s = 0; s < 6; ++s) {
                        const float angle = degToRad(60.0f * static_cast<float>(s) + 30.0f);
                        const Vec2 dir{std::cos(angle), std::sin(angle)};
                        renderer.drawLine(body->pos + dir * (body->radius + 4.0f),
                                          body->pos + dir * (body->radius + 16.0f), 2.0f,
                                          Rgba{214, 248, 255, 200});
                    }
                }

                // 眩晕：钩锁撞中之后，头顶三颗星 + 一圈黄环
                if (fighter.stunLeft > 0.0f) {
                    drawStunMark(renderer, body->pos, body->radius,
                                 static_cast<float>(match.elapsed()));
                }

                // 开场动画：从球体朝初速方向画一条短线 + 端点，提示「开局往哪冲」
                if (introLeft > 0.0f) {
                    const Vec2 aim = normalized(body->vel);
                    if (lengthSq(aim) > 0.5f) {
                        const float inner = body->radius + 8.0f;
                        renderer.drawLine(body->pos + aim * inner,
                                          body->pos + aim * (inner + 42.0f), 3.0f,
                                          Rgba{255, 255, 255, 190});
                        renderer.drawCircle(body->pos + aim * (inner + 42.0f), 3.5f,
                                            Rgba{255, 255, 255, 220});
                    }
                }

                // 程序化皮肤（三角形等）不读贴图
                if (drawShapeSkin(renderer, fighter.def->skin, body->pos, body->radius,
                                  bodyAngle[slot], tint)) {
                    continue;
                }

                SDL_Texture* texture = assets.get(texturePaths[slot]);
                if (texture == nullptr) {
                    renderer.drawCircle(body->pos, body->radius, tint);
                    continue;
                }

                int texWidth = 1;
                int texHeight = 1;
                SDL_QueryTexture(texture, nullptr, nullptr, &texWidth, &texHeight);
                const float scale = (body->radius * 2.0f * fighter.def->skin.scale) /
                                    static_cast<float>(std::max(1, texWidth));

                // 通用假光晕：同一张图放大两层叠在身后，任何贴图角色都自动生效。
                // 和 ADR-026 同一个思路 —— SDL_Renderer 没有 shader / 模糊，只能靠半透明叠加。
                // 像素模式下只留一层：两层放大在 640×360 画布里会糊成一团雾，像素画要的是硬边。
                const float angleDeg = radToDeg(bodyAngle[slot]);
                // 挤压形变（ADR-061）：受击后的 0.13 s 里沿撞击轴压扁、垂直方向拉长。
                // 用 drawSpriteEx 的非等比缩放 + 把旋转临时对到撞击轴 —— 球的皮肤本来就是
                // 圆的，短暂换轴几乎看不出来，但「被夹扁」一眼就能看出来。
                Vec2 spriteScale{scale, scale};
                float spriteAngle = angleDeg;
                if (squashLeft[slot] > 0.0f) {
                    const float k = squashLeft[slot] / kSquashSeconds;
                    const float amount = squashAmp[slot] * k;
                    const Vec2& normal = squashNormal[slot];
                    if (lengthOf(normal) > 0.001f) {
                        spriteAngle = radToDeg(angleOf(normal));
                    }
                    spriteScale.x = scale * (1.0f - amount);
                    spriteScale.y = scale * (1.0f + amount * 0.55f);
                }
                if (renderer.pixelDivisor() > 1) {
                    renderer.drawSprite(texture, body->pos, angleDeg, scale * 1.22f,
                                        Rgba{tint.r, tint.g, tint.b, 60});
                } else {
                    renderer.drawSprite(texture, body->pos, angleDeg, scale * 1.38f,
                                        Rgba{tint.r, tint.g, tint.b, 50});
                    renderer.drawSprite(texture, body->pos, angleDeg, scale * 1.18f,
                                        Rgba{tint.r, tint.g, tint.b, 86});
                }
                renderer.drawSpriteEx(texture, body->pos, spriteAngle, spriteScale, tint);
            }

            // 贯穿光束：出手那一瞬的折线，画在球之后（光压在身上，不该被身体挡住）
            for (int i = 0; i < match.fighterCount(); ++i) {
                BeamTrailView beam;
                if (match.beamView(i, beam)) {
                    drawBeamFlash(renderer, beam);
                }
            }

            // 形态（ADR-050）：双刀形态的交叉短刃。画在身体之后，刀刃压在球外侧
            for (int i = 0; i < match.fighterCount(); ++i) {
                const Fighter& fighter = match.fighter(i);
                if (!fighter.stanceActive) {
                    continue;
                }
                const Body* body = world.body(fighter.bodyId);
                if (body == nullptr || !body->active || !fighter.alive) {
                    continue;
                }
                drawStanceBlades(renderer, body->pos, body->radius,
                                 bodyAngle[static_cast<std::size_t>(i)]);
            }

            // 团队战：每个球外面套一圈队伍色。画在身体循环之后 —— 那条循环里
            // 「程序化皮肤 / 贴图 / 纯色圆」三条路都是 continue，塞在里面会漏画。
            if (!lineupTeams.empty()) {
                for (int i = 0; i < match.fighterCount(); ++i) {
                    const Fighter& fighter = match.fighter(i);
                    const Body* body = world.body(fighter.bodyId);
                    if (body == nullptr || !body->active || !fighter.alive) {
                        continue;
                    }
                    renderer.drawRing(body->pos, body->radius + 2.0f, 2.5f,
                                      teamColor(fighter.team));
                }
            }

            // 定罪（ADR-045）：被标记者脚下金环 + 审判到它一条金色虚线。
            // 和队伍环一样画在身体循环之后 —— 身体循环三条绘制路径都会 continue。
            for (int i = 0; i < match.fighterCount(); ++i) {
                const Fighter& fighter = match.fighter(i);
                const Body* body = world.body(fighter.bodyId);
                if (body == nullptr || !body->active || !fighter.alive ||
                    fighter.markLeft <= 0.0f || fighter.markBy < 0 ||
                    fighter.markBy >= match.fighterCount()) {
                    continue;
                }
                const Body* marker = world.body(match.fighter(fighter.markBy).bodyId);
                if (marker == nullptr || !marker->active) {
                    continue;
                }
                const float pulse = 0.5f + 0.5f * std::sin(match.elapsed() * 5.0f);
                drawCondemnLink(renderer, marker->pos, body->pos, body->radius, pulse);
            }

            // 陨火天降：天上正在掉的火球（画在球之后 —— 它是从球上方砸下来的）
            for (const MeteorRock& rock : match.meteors().rocks()) {
                drawMeteorRock(renderer, rock);
            }

            // 装甲板齐射：飞出去的板（画在球之后，避免被身体挡住）
            for (const PlateShot& shot : match.plateShots()) {
                drawPlateShot(renderer, shot.pos, shot.radius);
            }

            // 血管：飞行中的那根 / 连住时两球之间的那根（画在球之后，压在身体上）
            for (int i = 0; i < match.fighterCount(); ++i) {
                Vec2 head{};
                int target = -1;
                if (!match.vesselView(i, head, target)) {
                    continue;
                }
                const Body* self = world.body(match.fighter(i).bodyId);
                if (self == nullptr || !self->active) {
                    continue;
                }
                Vec2 end = head;
                if (target >= 0) {
                    const Body* other = world.body(match.fighter(target).bodyId);
                    if (other != nullptr && other->active) {
                        end = other->pos;
                    }
                }
                const float pulse = 0.5f + 0.5f * std::sin(match.elapsed() * 9.0f);
                drawVessel(renderer, self->pos, end, pulse);
            }

            // 回旋镖：飞行中的那一发
            for (int i = 0; i < match.fighterCount(); ++i) {
                Vec2 boomPos{};
                float boomRadius = 0.0f;
                if (match.boomerangView(i, boomPos, boomRadius)) {
                    drawBoomerang(renderer, boomPos, boomRadius);
                }
            }

            // 环绕小球（熔火环）：绕着自己转，位置每步由 Match 算好角度
            for (int i = 0; i < match.fighterCount(); ++i) {
                const Fighter& fighter = match.fighter(i);
                const Body* body = world.body(fighter.bodyId);
                if (body == nullptr || !body->active || !fighter.orbitEnabled ||
                    fighter.orbCap <= 0) {
                    continue;
                }
                // 小球用本球颜色的暖化版：多球时一眼能认出是谁的环绕
                const Rgba base = fighterColor(i);
                const Rgba orbColor{
                    static_cast<unsigned char>(std::min(255, static_cast<int>(base.r) + 30)),
                    static_cast<unsigned char>(std::min(255, static_cast<int>(base.g) + 20)),
                    static_cast<unsigned char>(std::min(255, static_cast<int>(base.b) + 10)), 255};
                for (int slot = 0; slot < fighter.orbCap; ++slot) {
                    if (fighter.orbSpent[slot]) {
                        continue;
                    }
                    const float angle =
                        degToRad(fighter.orbitAngle +
                                 360.0f * static_cast<float>(slot) /
                                     static_cast<float>(fighter.orbCap));
                    drawOrb(renderer, body->pos + fromAngle(angle) * fighter.orbit.radius,
                            fighter.orbit.orbRadius, orbColor);
                }
            }

            fx.draw(renderer);
            for (const CastText& cast : castTexts) {
                const float k = clampf(cast.age / kCastTextSeconds, 0.0f, 1.0f);
                const Rgba color{255, 235, 150, static_cast<unsigned char>((1.0f - k) * 255.0f)};
                const Body* body = world.body(cast.bodyId);
                const Vec2 anchor = body != nullptr ? body->pos : cast.pos;
                const int castSize = chinese ? 14 : 8;
                const int width = renderer.measureText(cast.text, castSize);
                renderer.drawText(cast.text,
                                  Vec2{anchor.x - static_cast<float>(width) * 0.5f,
                                       anchor.y - 56.0f - k * 20.0f},
                                  castSize, color);
            }

            // 缩圈预警的场地红框画在世界层（和场地同尺寸），文字留到 HUD 层
            if (match.zone().warningActive()) {
                renderer.drawRectLines(bounds, 3.0f, kZoneWarn);
            }

            // ---- HUD ----
            // 世界层收尾：画布放大贴回窗口，之后画的都是 1:1 的界面层。
            renderer.flushPixelWorld();
            // HUD 固定按 1280×720 屏幕像素画，不跟地图缩放：1920 的图上 8px 字只剩 5px。
            renderer.setLogicalSize(static_cast<int>(kHudWidth), static_cast<int>(kHudHeight));

            // 全图毒物：世界层上盖一层很淡的紫，血自己在掉的时候观众能看出来。
            if (!match.relayEnabled() && match.endgameDps() > 0.0f) {
                const float k = clampf(match.endgameDps() / 20.0f, 0.0f, 1.0f);
                renderer.drawRect(Rect{0.0f, 0.0f, kHudWidth, kHudHeight},
                                  Rgba{120, 60, 160,
                                       static_cast<unsigned char>(18.0f + 54.0f * k)});
            }

            // 伤害飘字（ADR-061）：画在 1:1 的 HUD 层，像素模式下数字才是硬的。
            // 世界坐标 → HUD 坐标按地图尺寸等比换算；字号随伤害长，大数字变金色。
            const float hudScaleX = kHudWidth / std::max(1.0f, map->size.x);
            const float hudScaleY = kHudHeight / std::max(1.0f, map->size.y);
            for (const DamagePopup& popup : damagePopups) {
                const float k = clampf(popup.age / kDamagePopupSeconds, 0.0f, 1.0f);
                // 前 60% 全不透明，后 40% 淡出：数字先看清，再消失
                const float fadeK = k > 0.6f ? (1.0f - k) / 0.4f : 1.0f;
                char text[16];
                if (popup.value >= 10.0f) {
                    std::snprintf(text, sizeof(text), "%.0f", static_cast<double>(popup.value));
                } else {
                    std::snprintf(text, sizeof(text), "%.1f", static_cast<double>(popup.value));
                }
                int size = 18;
                Rgba color{235, 240, 255, 255};
                if (popup.value >= 22.0f) {
                    size = 30;
                    color = Rgba{255, 208, 88, 255};
                } else if (popup.value >= 10.0f) {
                    size = 24;
                    color = Rgba{255, 240, 176, 255};
                }
                color.a = static_cast<unsigned char>(clampf(fadeK, 0.0f, 1.0f) * 255.0f);
                const int width = renderer.measureText(text, size);
                const Vec2 at{popup.pos.x * hudScaleX - static_cast<float>(width) * 0.5f,
                              popup.pos.y * hudScaleY - 46.0f - k * 34.0f};
                renderer.drawText(text, at, size, color);
            }

            const float barWidth = 340.0f;
            const float barHeight = 16.0f;
            const float margin = 20.0f;
            const float skillBarHeight = 4.0f;
            const int fighterCount = match.fighterCount();
            // 接力：场上永远每队 1 个，所以强制走 1v1 布局；left/right 取两队的 on-field，
            // 不是固定的 0/1 号球（0/1 号球可能在名单里更靠前，也可能已经退场）。
            const bool relay = match.relayEnabled();
            const int leftIndex = relay ? match.relayOnField(0) : 0;
            const int rightIndex = relay ? match.relayOnField(1) : 1;
            const Fighter* leftFighter =
                (leftIndex >= 0 && leftIndex < fighterCount) ? &match.fighter(leftIndex) : nullptr;
            const Fighter* rightFighter =
                (rightIndex >= 0 && rightIndex < fighterCount) ? &match.fighter(rightIndex) : nullptr;

            if (fighterCount > 2 && !relay) {
                // 多球：顶部一排等宽血条。名字在血条上方，血量画在条内右端。
                // 技能冷却/脱困点这些 1v1 才看得清的细节不画（N 栏会挤成一团）。
                const float gap = 10.0f;
                const float stripWidth = kHudWidth - margin * 2.0f;
                const float oneWidth =
                    (stripWidth - gap * static_cast<float>(fighterCount - 1)) /
                    static_cast<float>(fighterCount);

                for (int i = 0; i < fighterCount; ++i) {
                    const Rect bar{margin + (oneWidth + gap) * static_cast<float>(i), margin,
                                   oneWidth, 12.0f};
                    const Fighter& fighter = match.fighter(i);
                    const float ratio = fighter.maxHp > 0.0f ? fighter.hp / fighter.maxHp : 0.0f;
                    drawBar(renderer, bar, ratio, fighterColor(i), false);

                    const std::string label =
                        fighter.def != nullptr ? characterLabel(*fighter.def, chinese) : "?";
                    const int smallSize = chinese ? 12 : 8;
                    renderer.drawText(label, Vec2{bar.x, bar.bottom() + 3.0f}, smallSize,
                                      kHudText);

                    const std::string hp = std::to_string(static_cast<int>(std::ceil(fighter.hp)));
                    const int hpWidth = renderer.measureText(hp, 8);
                    renderer.drawText(hp, Vec2{bar.right() - static_cast<float>(hpWidth) - 4.0f,
                                               bar.y + 2.0f},
                                      8, kHudText);
                }
            } else if (leftFighter != nullptr && rightFighter != nullptr) {
                Rect leftBar{margin, margin, barWidth, barHeight};
                Rect rightBar{kHudWidth - margin - barWidth, margin, barWidth, barHeight};
                const Rgba leftColor = relay ? teamColor(0) : Rgba{255, 130, 60, 255};
                const Rgba rightColor = relay ? teamColor(1) : Rgba{90, 160, 255, 255};

                drawBar(renderer, leftBar,
                        leftFighter->maxHp > 0.0f ? leftFighter->hp / leftFighter->maxHp : 0.0f,
                        leftColor, false);
                drawBar(renderer, rightBar,
                        rightFighter->maxHp > 0.0f ? rightFighter->hp / rightFighter->maxHp : 0.0f,
                        rightColor, true);

                // 低速脱困指示：血条右端（右侧镜像到左端）一个小白点。
                // 亮 = 随时可用，暗 = 冷却中。位置固定，不跟血条长度走。
                for (int i = 0; i < 2; ++i) {
                    const float dotRadius = 4.0f;
                    const Rect& bar = i == 0 ? leftBar : rightBar;
                    const float dotX = i == 0 ? bar.right() + 8.0f : bar.x - 8.0f;
                    const Vec2 dot{dotX, bar.y + bar.h * 0.5f};
                    const bool ready = match.escapeReady(i == 0 ? leftIndex : rightIndex);
                    if (ready) {
                        renderer.drawCircle(dot, dotRadius, Rgba{255, 255, 255, 235});
                        renderer.drawCircle(dot, dotRadius + 2.0f, Rgba{255, 255, 255, 45});
                    } else {
                        renderer.drawCircle(dot, dotRadius, Rgba{52, 58, 78, 255});
                        renderer.drawCircleLines(dot, dotRadius, Rgba{96, 104, 128, 255});
                    }
                }

                // 技能冷却条：紧贴血条下方，满格 = 下一发好了
                const float skillBarY = leftBar.bottom() + 3.0f;
                Rect leftSkill{leftBar.x, skillBarY, barWidth, skillBarHeight};
                Rect rightSkill{rightBar.x, skillBarY, barWidth, skillBarHeight};
                drawSkillBar(renderer, leftSkill, skillBarInfo(match, leftIndex), false);
                drawSkillBar(renderer, rightSkill, skillBarInfo(match, rightIndex), true);

                const int nameSize = chinese ? 14 : 8;
                if (leftFighter->def != nullptr) {
                    renderer.drawText(characterLabel(*leftFighter->def, chinese),
                                      Vec2{leftBar.x, leftSkill.bottom() + 6.0f}, nameSize,
                                      kHudText);
                }
                if (rightFighter->def != nullptr) {
                    renderer.drawText(characterLabel(*rightFighter->def, chinese),
                                      Vec2{rightBar.x, rightSkill.bottom() + 6.0f}, nameSize,
                                      kHudText);
                }

                renderer.drawText(hpText(*leftFighter),
                                  Vec2{leftBar.x + 6.0f, leftBar.y + 3.0f}, 8, kHudText);
                renderer.drawText(hpText(*rightFighter),
                                  Vec2{rightBar.x + rightBar.w - 6.0f - 60.0f, rightBar.y + 3.0f},
                                  8, kHudText);
            }

            // 顶部中间：接力先画 ROUND n，再往下挪一格画对局计时；普通对局只有计时。
            float hudTopText = margin;
            if (relay) {
                const std::string roundLabel = std::string(ui(UiKey::Round, chinese)) + " " +
                                               std::to_string(match.relayRound());
                const int roundSize = chinese ? 14 : 8;
                const int roundWidth = renderer.measureText(roundLabel, roundSize);
                renderer.drawText(roundLabel,
                                  Vec2{kHudWidth * 0.5f - static_cast<float>(roundWidth) * 0.5f,
                                       margin},
                                  roundSize, kHudText);
                hudTopText = margin + 20.0f;
            } else if (fighterCount > 2) {
                hudTopText = margin + 26.0f;
            }
            renderer.drawText("T " + std::to_string(static_cast<int>(match.elapsed())),
                              Vec2{kHudWidth * 0.5f - 18.0f, hudTopText}, 8, kHudDim);

            if (relay) {
                // 两队各一排 20px 头像：亮 = 在场、半透明 = 待命、灰度 + 红叉 = 已退场。
                const float badgeSize = 20.0f;
                const float badgeGap = 4.0f;
                for (int team = 0; team < 2; ++team) {
                    const std::vector<int>& roster =
                        relayFighterRosters[static_cast<std::size_t>(team)];
                    for (std::size_t slot = 0; slot < roster.size(); ++slot) {
                        const int index = roster[slot];
                        if (index < 0 || index >= fighterCount) {
                            continue;
                        }
                        const float bx =
                            team == 0
                                ? margin + (badgeSize + badgeGap) * static_cast<float>(slot)
                                : kHudWidth - margin - badgeSize -
                                      (badgeSize + badgeGap) * static_cast<float>(slot);
                        const Rect box{bx, margin + barHeight + 30.0f, badgeSize, badgeSize};
                        const Fighter& fighter = match.fighter(index);
                        const bool eliminated = match.relayEliminated(index);
                        const unsigned char alpha =
                            eliminated ? 90 : (fighter.alive ? 255 : 90);
                        if (SDL_Texture* tex =
                                assets.get(texturePaths[static_cast<std::size_t>(index)])) {
                            int texWidth = 1;
                            int texHeight = 1;
                            SDL_QueryTexture(tex, nullptr, nullptr, &texWidth, &texHeight);
                            const float scale =
                                badgeSize / static_cast<float>(std::max(1, texWidth));
                            renderer.drawSprite(tex, box.center(), 0.0f, scale,
                                                Rgba{255, 255, 255, alpha});
                        } else {
                            renderer.drawCircle(box.center(), badgeSize * 0.45f,
                                                fighterColor(index));
                        }
                        if (eliminated) {
                            renderer.drawLine(Vec2{box.x + 3.0f, box.y + 3.0f},
                                              Vec2{box.right() - 3.0f, box.bottom() - 3.0f}, 1.5f,
                                              Rgba{255, 90, 80, 220});
                            renderer.drawLine(Vec2{box.right() - 3.0f, box.y + 3.0f},
                                              Vec2{box.x + 3.0f, box.bottom() - 3.0f}, 1.5f,
                                              Rgba{255, 90, 80, 220});
                        }
                        if (index == leftIndex || index == rightIndex) {
                            renderer.drawRectLines(box, 1.5f, teamColor(fighter.team));
                        }
                    }
                }

                // 过场：NEXT 名字 + 倒计时（哪队在等就画哪队，颜色跟队伍走）。
                for (int team = 0; team < 2; ++team) {
                    const float left = match.relayEntryCountdown(team);
                    if (left <= 0.0f) {
                        continue;
                    }
                    const int next = match.relayNext(team);
                    std::string nextName = "?";
                    if (next >= 0 && next < fighterCount && match.fighter(next).def != nullptr) {
                        nextName = characterLabel(*match.fighter(next).def, chinese);
                    }
                    char seconds[16];
                    std::snprintf(seconds, sizeof(seconds), " %.1fs",
                                  static_cast<double>(left));
                    const std::string line =
                        std::string(ui(UiKey::Next, chinese)) + ": " + nextName + seconds;
                    const int lineSize = chinese ? 14 : 8;
                    const int lineWidth = renderer.measureText(line, lineSize);
                    renderer.drawText(
                        line,
                        Vec2{kHudWidth * 0.5f - static_cast<float>(lineWidth) * 0.5f,
                             margin + 44.0f},
                        lineSize, teamColor(team));
                }

                // 90s 后的环境伤害：观众得知道血为什么自己在掉。
                if (match.relaySuddenDps() > 0.0f) {
                    const std::string line =
                        std::string(ui(UiKey::SuddenDeath, chinese)) + "  -" +
                        std::to_string(static_cast<int>(match.relaySuddenDps())) + "/s";
                    const int lineSize = chinese ? 14 : 8;
                    const int lineWidth = renderer.measureText(line, lineSize);
                    renderer.drawText(
                        line,
                        Vec2{kHudWidth * 0.5f - static_cast<float>(lineWidth) * 0.5f,
                             margin + 62.0f},
                        lineSize, kZoneWarn);
                }
            }

            // 测试靶面板（ADR-043）：只有场上真有 testTarget 时才画，正式对局永远不出现。
            // 数字和 Match::logTestSummary() 是同一份统计，截图就能读到，不用去翻日志。
            for (int i = 0; i < match.fighterCount(); ++i) {
                const Fighter& dummy = match.fighter(i);
                if (!dummy.testTarget) {
                    continue;
                }
                const float secs = std::max(1.0f, match.elapsed());
                const std::string line =
                    "DUMMY  dmg " + std::to_string(static_cast<int>(dummy.takenDamage)) + "  hits " +
                    std::to_string(dummy.takenHits) + "  abs " +
                    std::to_string(static_cast<int>(dummy.absorbed)) + "  heal " +
                    std::to_string(static_cast<int>(dummy.healedTotal)) + "  dps " +
                    std::to_string(static_cast<int>(dummy.takenDamage / secs)) + "  saves " +
                    std::to_string(dummy.deathSaves);
                renderer.drawText(line, Vec2{margin, kHudHeight - 26.0f}, 8, kHudDim);
                break;
            }

            // 倍速按钮：只在对局进行中能点 / 显示，结算遮罩一盖就收起来
            const Rect speedButton = speedButtonRect(kHudWidth, kHudHeight);
            if (match.phase() == MatchPhase::Fighting) {
                const Vec2 hudMouse = renderer.mousePosition();
                if (renderer.wasMouseClicked() && widgets::inside(speedButton, hudMouse)) {
                    speed = nextSpeed(speed);
                    log::info("speed -> " + speedButtonText(speed, false));
                }
                const bool hot = widgets::inside(speedButton, hudMouse);
                renderer.drawRect(speedButton, hot ? kSpeedHot : kSpeedIdle);
                renderer.drawRectLines(speedButton, 1.0f, kHudBorder);
                const std::string label = speedButtonText(speed, chinese);
                const int labelSize = chinese ? 14 : 16;
                const int labelWidth = renderer.measureText(label, labelSize);
                renderer.drawText(label,
                                  Vec2{speedButton.center().x - static_cast<float>(labelWidth) * 0.5f,
                                       speedButton.center().y - static_cast<float>(labelSize) * 0.6f},
                                  labelSize, kHudText);
            }

            // 竞猜 HUD：当前赔率 / 加注窗口 / 余额 / 加注按钮。只在竞猜对局里出现。
            if (bettingMatch && match.phase() != MatchPhase::Finished) {
                betui::HudView hud;
                const Fighter& f0 = match.fighter(0);
                const Fighter& f1 = match.fighter(1);
                const float liveP0 =
                    liveProbability(f0.hp, f0.maxHp, f1.hp, f1.maxHp, match.elapsed(), OddsParams{});
                hud.oddsA = oddsFromProbability(liveP0, bettingEconomy.vig);
                hud.oddsB = oddsFromProbability(1.0f - liveP0, bettingEconomy.vig);
                const betui::WindowStatus window =
                    betui::windowStatus(bettingEconomy, match.elapsed());
                hud.windowOpen = window.phase == betui::WindowPhase::Open;
                hud.windowLeft = window.left;
                hud.beforeFirst = window.phase == betui::WindowPhase::Before;
                hud.closed = window.phase == betui::WindowPhase::Closed;
                if (bettingBook.side() == BetSide::A) {
                    hud.side = 0;
                } else if (bettingBook.side() == BetSide::B) {
                    hud.side = 1;
                }
                hud.stake = menu.bettingStake();
                hud.balance = bettingWallet.cash();
                const int windowIndex =
                    match.elapsed() >= bettingEconomy.window1At + 15.0f ? 1 : 0;
                hud.canAdd = hud.windowOpen && bettingBook.open() &&
                             bettingWindowUsed != windowIndex &&
                             bettingWallet.canAfford(hud.stake);
                if (hud.canAdd && renderer.wasMouseClicked() &&
                    widgets::inside(betui::hudAddButton(), renderer.mousePosition())) {
                    const float addOdds = hud.side == 0 ? hud.oddsA : hud.oddsB;
                    if (bettingBook.addStake(bettingBook.side(), hud.stake, addOdds,
                                             bettingWallet)) {
                        bettingWindowUsed = windowIndex;
                        audio.playSfx(Sfx::UiClick, 1.0f);
                    }
                }
                betui::drawHud(renderer, hud, chinese);
                if (bettingConfirm) {
                    betui::drawConfirm(renderer, chinese, renderer.mousePosition());
                }
            }

            if (match.zone().warningActive()) {
                const std::string zoneLabel = ui(UiKey::ZoneClosing, chinese);
                const int zoneSize = chinese ? 14 : 8;
                const int zoneWidth = renderer.measureText(zoneLabel, zoneSize);
                renderer.drawText(zoneLabel,
                                  Vec2{kHudWidth * 0.5f - static_cast<float>(zoneWidth) * 0.5f,
                                       margin + 22.0f},
                                  zoneSize, kZoneWarn);
            }

            // 全图毒物：和接力的 SUDDEN DEATH 同一个提示位。
            if (!match.relayEnabled() && match.endgameDps() > 0.0f) {
                const std::string toxicLine =
                    std::string(ui(UiKey::Toxic, chinese)) + "  -" +
                    std::to_string(static_cast<int>(match.endgameDps())) + "/s";
                const int toxicSize = chinese ? 14 : 8;
                const int toxicWidth = renderer.measureText(toxicLine, toxicSize);
                renderer.drawText(
                    toxicLine,
                    Vec2{kHudWidth * 0.5f - static_cast<float>(toxicWidth) * 0.5f,
                         margin + 22.0f},
                    toxicSize, kZoneWarn);
            }

            if (match.phase() == MatchPhase::Finished) {
                finishedSeconds += frameSeconds;   // 结算画面按真实秒，不跟倍速
                predictors.settle(match);          // 幂等：算一次命中率，顺便打日志

                // 竞猜：结算一次，然后停在这一页等按钮（不走 5 秒自动返回）。
                const bool bettingRound = bettingMatch;
                if (bettingRound) {
                    bettingConfirm = false;   // 对局已经结束，残留的弃局确认框作废
                    if (!bettingSettled) {
                        BetSide outcome = BetSide::None;
                        const int winnerId = match.result().winnerId;
                        if (winnerId >= 0) {
                            for (int i = 0; i < match.fighterCount(); ++i) {
                                if (match.fighter(i).bodyId == winnerId) {
                                    if (i == 0) {
                                        outcome = BetSide::A;
                                    } else {
                                        outcome = BetSide::B;
                                    }
                                    break;
                                }
                            }
                        }
                        bettingResult = bettingBook.settle(outcome, bettingWallet);
                        bettingSettled = true;
                        char summary[192];
                        std::snprintf(summary, sizeof(summary),
                                      "betting settled: won=%d returned=%.1f profit=%.1f balance=%.1f",
                                      bettingResult.won ? 1 : 0,
                                      static_cast<double>(bettingResult.returned),
                                      static_cast<double>(bettingResult.profit),
                                      static_cast<double>(bettingWallet.cash()));
                        log::info(summary);
                    }

                    betui::SettleView view;
                    view.left = match.fighterCount() > 0 ? match.fighter(0).def : nullptr;
                    view.right = match.fighterCount() > 1 ? match.fighter(1).def : nullptr;
                    if (bettingResult.side == BetSide::A) {
                        view.side = 0;
                    } else if (bettingResult.side == BetSide::B) {
                        view.side = 1;
                    }
                    if (bettingResult.outcome == BetSide::A) {
                        view.outcome = 0;
                    } else if (bettingResult.outcome == BetSide::B) {
                        view.outcome = 1;
                    }
                    view.won = bettingResult.won;
                    view.insured = bettingResult.insured;
                    view.staked = bettingResult.staked;
                    view.premium = bettingResult.premium;
                    view.returned = bettingResult.returned;
                    view.profit = bettingResult.profit;
                    view.balance = bettingWallet.cash();
                    betui::drawSettle(renderer, view, chinese);

                    if (renderer.wasMouseClicked()) {
                        const Vec2 click = renderer.mousePosition();
                        if (widgets::inside(betui::settleNextButton(), click)) {
                            bettingMatch = false;
                            bettingSettled = false;
                            bettingConfirm = false;
                            bettingResult = BetSettlement{};
                            renderer.setLogicalSize(1280, 720);
                            if (openBettingSetup()) {
                                screen = Screen::Betting;
                            } else {
                                screen = Screen::MainMenu;
                            }
                        } else if (widgets::inside(betui::settleMenuButton(), click)) {
                            leaveBettingToMenu();
                        }
                    }
                }
                if (!bettingRound) {
                // 自检：旁路模拟号称是确定性的，跑出来的冠军必须和这一局一致。
                // 不一致说明模拟漏配了东西（或少订阅了一条事件），比预测不准严重得多。
                if (!bettingMatch && !forecastChecked && forecastResult.valid) {
                    forecastChecked = true;
                    const int winnerId = match.result().winnerId;
                    int actualWinner = -1;
                    for (int i = 0; i < match.fighterCount(); ++i) {
                        if (match.fighter(i).bodyId == winnerId) {
                            actualWinner = i;
                            break;
                        }
                    }
                    if (actualWinner >= 0 && actualWinner != forecastResult.truth) {
                        log::warn("forecast mismatch: 模拟冠军=#" +
                                  std::to_string(forecastResult.truth) + " 实际冠军=#" +
                                  std::to_string(actualWinner) +
                                  "（旁路模拟漏了什么，确定性被破坏了）");
                    }
                }
                // --headless 没有画面，结算遮罩等 5 秒纯属浪费回归时间：直接收工。
                if (finishedSeconds >= (options.headless ? 0.0f : kReturnToSelectSeconds)) {
                    if (options.runSeconds > 0.0f) {
                        renderer.requestClose();   // 自动化模式：一局打完就退，不空等到 --seconds
                    } else {
                        renderer.setLogicalSize(1280, 720);
                        menu.open(pack, left->id, right->id, cjkFontAvailable);
                        menu.selectMap(map->id);
                        screen = matchReturn;
                    }
                } else {
                    renderer.drawRect(Rect{0.0f, 0.0f, kHudWidth, kHudHeight}, Rgba{8, 9, 14, 190});

                    const MatchResult& result = match.result();
                    std::string winnerName;
                    if (result.winnerId >= 0) {
                        for (int i = 0; i < match.fighterCount(); ++i) {
                            const Fighter& winner = match.fighter(i);
                            if (winner.bodyId != result.winnerId || winner.def == nullptr) {
                                continue;
                            }
                            // 团队战报队名（TEAM RED），其余照旧报角色名
                            if (lineupTeams.empty()) {
                                winnerName = characterLabel(*winner.def, chinese);
                            } else {
                                winnerName = teamName(winner.team, chinese);
                            }
                            break;
                        }
                    }
                    const std::string headline =
                        winnerName.empty() ? ui(UiKey::Draw, chinese) : winnerName;

                    // 胜者名字要「一眼看到」：像素字体按 8 的倍数设计，56 = 7×8；
                    // 名字长（中文 / Singularity）就降一档，别让它顶到血条。
                    int nameSize = 56;
                    const float maxNameWidth = kHudWidth - 160.0f;
                    while (nameSize > 24 && static_cast<float>(renderer.measureText(
                                                headline, nameSize)) > maxNameWidth) {
                        nameSize -= 8;
                    }
                    const float nameY = kHudHeight * 0.28f;
                    const int nameWidth = renderer.measureText(headline, nameSize);
                    const float nameX = (kHudWidth - static_cast<float>(nameWidth)) * 0.5f;
                    // 先画一遍偏移的暗色投影：名字压在背景球 / 冰面上也能读清
                    renderer.drawText(headline, Vec2{nameX + 4.0f, nameY + 5.0f}, nameSize,
                                      Rgba{0, 0, 0, 150});
                    renderer.drawText(headline, Vec2{nameX, nameY}, nameSize, kHudText);

                    if (!winnerName.empty()) {
                        const std::string wins = ui(UiKey::Wins, chinese);
                        const int winsSize = chinese ? 22 : 16;
                        const int winsWidth = renderer.measureText(wins, winsSize);
                        renderer.drawText(
                            wins,
                            Vec2{(kHudWidth - static_cast<float>(winsWidth)) * 0.5f,
                                 nameY + static_cast<float>(nameSize) + 12.0f},
                            winsSize, kSkillFill);
                    }

                    // 接力：报「还剩几个 / 报名几个」，一眼看出这队是怎么熬下来的。
                    if (relayMode && !winnerName.empty()) {
                        int remaining = 0;
                        int total = 0;
                        for (int i = 0; i < match.fighterCount(); ++i) {
                            const Fighter& winner = match.fighter(i);
                            if (winner.bodyId != result.winnerId) {
                                continue;
                            }
                            remaining = match.relayRemaining(winner.team);
                            if (winner.team >= 0 && winner.team < 2) {
                                total = static_cast<int>(
                                    relayFighterRosters[static_cast<std::size_t>(winner.team)]
                                        .size());
                            }
                            break;
                        }
                        if (total > 0) {
                            const std::string line = std::to_string(remaining) + " / " +
                                                     std::to_string(total) + "  " +
                                                     ui(UiKey::Remaining, chinese);
                            const int lineSize = chinese ? 14 : 8;
                            const int lineWidth = renderer.measureText(line, lineSize);
                            renderer.drawText(
                                line,
                                Vec2{(kHudWidth - static_cast<float>(lineWidth)) * 0.5f,
                                     nameY + static_cast<float>(nameSize) + 40.0f},
                                lineSize, kHudText);
                        }
                    }

                    const int remaining = static_cast<int>(kReturnToSelectSeconds - finishedSeconds);
                    const std::string hint = returningText(remaining, chinese);
                    const int hintSize = chinese ? 14 : 8;
                    const int hintWidth = renderer.measureText(hint, hintSize);
                    const float hintY = nameY + static_cast<float>(nameSize) +
                                        (winnerName.empty() ? 34.0f
                                                            : (relayMode ? 84.0f : 62.0f));
                    renderer.drawText(hint,
                                      Vec2{(kHudWidth - static_cast<float>(hintWidth)) * 0.5f,
                                           hintY},
                                      hintSize, kHudDim);
                }
                }   // if (!bettingRound)
            } else {
                finishedSeconds = 0.0f;
            }

            captureIfDue();
            renderer.endFrame();
        }

        if (shotNow) {
            break;
        }

        // 帧率统计
        fpsFrames += 1;
        fpsTimer += frameSeconds;
        if (fpsTimer >= 0.5f) {
            fpsValue = static_cast<float>(fpsFrames) / fpsTimer;
            fpsFrames = 0;
            fpsTimer = 0.0f;
        }
        (void)fpsValue;

        // 长时间卡顿留痕：一帧超过 1 秒就写进日志，事后能知道卡在哪一帧、多久。
        // Windows 判「未响应」的阈值是 5 秒，所以这里能抓到 1~4 秒的毛刺。
        const std::uint32_t frameEndMs = SDL_GetTicks();
        if (lastFrameEndMs != 0 && frameEndMs - lastFrameEndMs > 1000) {
            log::warn("frame gap " + std::to_string(frameEndMs - lastFrameEndMs) + "ms (screen " +
                      std::to_string(static_cast<int>(screen)) + ", t=" +
                      std::to_string(static_cast<int>(gameSeconds)) + "s)");
        }
        lastFrameEndMs = frameEndMs;
    }

    // 测试靶（ADR-043）：提前退出（--seconds / --screenshot）也要把统计打出来
    match.logTestSummary();
    log::info("run finished: phase=" + std::to_string(static_cast<int>(match.phase())) +
              " elapsed=" + std::to_string(static_cast<int>(match.elapsed())) +
              "s hits=" + std::to_string(match.hitCount()) +
              " hp0=" + std::to_string(static_cast<int>(std::ceil(match.fighter(0).hp))) +
              " hp1=" + std::to_string(static_cast<int>(std::ceil(match.fighter(1).hp))));
    return 0;
}

} // namespace orbduel
