#include "audio/Audio.hpp"

// SDL2_mixer 的具体用法都在这里：通道分配、淡入淡出、限流。
// 头文件（Audio.hpp）不出现任何 SDL 类型，换后端时只动这一个文件。

#include <SDL.h>
#include <SDL_mixer.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <set>
#include <vector>

#include "orbduel/core/Event.hpp"
#include "orbduel/core/Log.hpp"
#include "orbduel/core/Rng.hpp"

namespace orbduel {

namespace {

constexpr int kSfxCount = static_cast<int>(Sfx::Count);
constexpr int kMusicCount = 2;              // Menu / Match
constexpr int kMixChannels = 24;
constexpr int kReservedMusicChannels = 2;   // BGM 交叉淡入淡出要两条
constexpr int kMusicFadeInMs = 500;
constexpr int kMusicFadeOutMs = 350;
constexpr int kMusicVolumePercent = 45;     // BGM 永远比音效低一档，别盖住撞击

// 每个音效文件 + 「同一段音效最短间隔」。间隔是 8 倍速不刷屏的唯一保险：
// 事件按固定步长发，一帧可能有 8 个固定步的撞击，这里按**墙上时钟**把节奏压回 1x。
struct SfxFile {
    Sfx id;
    const char* file;
    int gapMs;
};

constexpr SfxFile kSfxFiles[] = {
    {Sfx::HitLight, "hit_light_0.ogg", 45},
    {Sfx::HitLight, "hit_light_1.ogg", 45},
    {Sfx::HitHeavy, "hit_heavy_0.ogg", 70},
    {Sfx::HitHeavy, "hit_heavy_1.ogg", 70},
    {Sfx::WallBounce, "wall_0.ogg", 55},
    {Sfx::WallBounce, "wall_1.ogg", 55},
    {Sfx::SkillImpact, "skill_impact_0.ogg", 90},
    {Sfx::SkillBurst, "skill_burst_0.ogg", 120},
    {Sfx::Ko, "ko.ogg", 400},
    {Sfx::RoundStart, "round_start.ogg", 0},
    {Sfx::RoundWin, "round_win.ogg", 0},
    {Sfx::RoundLose, "round_lose.ogg", 0},
    {Sfx::VolumeSample, "ui_volume.ogg", 120},
    // 技能施放音色：技能 JSON 的 `sfx` 字段选这三条（空串 / 未知 id 不出声）
    {Sfx::CastLaser, "cast_laser.ogg", 80},
    {Sfx::CastEnergy, "cast_energy.ogg", 120},
    {Sfx::CastDark, "cast_dark.ogg", 160},
    // 后加的默认音：菜单选中 / 换角色 / 受击。都是 Kenney CC0，登记在 content/ASSETS.md
    {Sfx::UiSelect, "ui_select.ogg", 40},
    {Sfx::CharSelect, "char_select.ogg", 80},
    {Sfx::Damage, "damage.ogg", 60},
    // UiClick / UiPage / ObstacleCrush / SkillCast 故意没有默认文件：留位置给用户在试听页绑
};

constexpr const char* kMusicFiles[kMusicCount] = {
    "bgm/bgm_menu.wav",
    "bgm/bgm_match.wav",
};

int musicIndex(Bgm bgm) {
    switch (bgm) {
    case Bgm::Menu:
        return 0;
    case Bgm::Match:
        return 1;
    case Bgm::None:
        break;
    }
    return -1;
}

float clamp01(float value) { return std::max(0.0f, std::min(1.0f, value)); }

// 某个槽位内置音效的最短间隔（多条变体取最大）。绑定换的是素材，不换限流节奏。
int defaultGapMsFor(Sfx id) {
    int gap = 0;
    for (const SfxFile& entry : kSfxFiles) {
        if (entry.id == id) {
            gap = std::max(gap, entry.gapMs);
        }
    }
    return gap;
}

// 按「相对 content 根」的路径载一段音频。缺文件只 warn，返回 nullptr。
Mix_Chunk* loadContentFile(const std::string& contentRoot, const std::string& relative) {
    const std::string path = contentRoot + "/" + relative;
    Mix_Chunk* chunk = Mix_LoadWAV(path.c_str());
    if (chunk == nullptr) {
        log::warn("audio: 读不到 " + path + "（这一段静音）");
    }
    return chunk;
}

// 日志 / 存档用的槽位名（和 game 的 sound_map 键一致）
const char* sfxName(Sfx id) {
    switch (id) {
    case Sfx::HitLight:
        return "hit_light";
    case Sfx::HitHeavy:
        return "hit_heavy";
    case Sfx::WallBounce:
        return "wall";
    case Sfx::SkillImpact:
        return "skill_impact";
    case Sfx::SkillBurst:
        return "skill_burst";
    case Sfx::Ko:
        return "ko";
    case Sfx::RoundStart:
        return "round_start";
    case Sfx::RoundWin:
        return "round_win";
    case Sfx::RoundLose:
        return "round_lose";
    case Sfx::UiClick:
        return "ui_click";
    case Sfx::UiPage:
        return "ui_page";
    case Sfx::ObstacleCrush:
        return "obstacle_crush";
    case Sfx::SkillCast:
        return "skill_cast";
    case Sfx::UiSelect:
        return "ui_select";
    case Sfx::CharSelect:
        return "char_select";
    case Sfx::Damage:
        return "damage";
    case Sfx::CastLaser:
        return "cast_laser";
    case Sfx::CastEnergy:
        return "cast_energy";
    case Sfx::CastDark:
        return "cast_dark";
    case Sfx::VolumeSample:
        break;
    case Sfx::Count:
        break;
    }
    return "?";
}

} // namespace

struct Audio::Impl {
    struct Track {
        std::vector<Mix_Chunk*> chunks;
        std::uint64_t lastMs = 0;
        int gapMs = 0;
    };

    bool enabled = false;
    bool logging = false;
    int volume = 66;
    int played = 0;
    Rng rng{20261117u};

    std::array<Track, kSfxCount> sfx;
    std::array<Mix_Chunk*, kMusicCount> music{};   // Menu / Match

    int musicChannel = 0;
    Bgm current = Bgm::None;
    std::set<std::string> warnedCast;
    // 试听页的「当前这一段」：换文件时才重新加载，连点同一条不重读盘。
    Mix_Chunk* previewChunk = nullptr;
    std::string previewPath;
    std::set<std::string> warnedPreview;
    // 音效绑定：下标 = Sfx，值是相对 content 根的路径；空串 = 用内置默认那几条。
    std::string contentRoot;
    std::array<std::string, kSfxCount> overridePath;

    int sfxChannelVolume() const { return volume * 128 / 100; }
    int musicChannelVolume() const {
        return volume * kMusicVolumePercent / 100 * 128 / 100;
    }
};

Audio::Audio() : impl_(std::make_unique<Impl>()) {}
Audio::~Audio() { shutdown(); }

bool Audio::init(const std::string& contentRoot, int volume) {
    Impl& im = *impl_;
    if (im.enabled) {
        return true;
    }
    setVolume(volume);

    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        log::warn(std::string("audio: 音频子系统起不来，静音继续: ") + SDL_GetError());
        return false;
    }
    // OGG 是可选编解码器：没有它 WAV 还能放，所以只提醒不失败。
    if ((Mix_Init(MIX_INIT_OGG) & MIX_INIT_OGG) == 0) {
        log::warn(std::string("audio: OGG 解码不可用，.ogg 音效会静音: ") + Mix_GetError());
    }
    if (Mix_OpenAudio(44100, MIX_DEFAULT_FORMAT, 2, 1024) != 0) {
        log::warn(std::string("audio: 打不开音频设备，静音继续: ") + Mix_GetError());
        Mix_Quit();
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return false;
    }
    Mix_AllocateChannels(kMixChannels);
    Mix_ReserveChannels(kReservedMusicChannels);

    im.contentRoot = contentRoot;
    // 音效：一个槽位一段（默认可能有多条变体）；有绑定的槽位只载绑定的那一条。
    for (int i = 0; i < kSfxCount; ++i) {
        loadSfxTrack(static_cast<Sfx>(i));
    }
    for (int i = 0; i < kMusicCount; ++i) {
        im.music[static_cast<std::size_t>(i)] =
            loadContentFile(contentRoot, std::string("audio/orbduel/") + kMusicFiles[i]);
    }

    im.enabled = true;
    const char* driver = SDL_GetCurrentAudioDriver();
    log::info(std::string("audio: 就绪 driver=") + (driver != nullptr ? driver : "?") +
              " volume=" + std::to_string(im.volume));
    return true;
}

void Audio::shutdown() {
    Impl& im = *impl_;
    if (!im.enabled) {
        return;
    }
    Mix_HaltChannel(-1);
    for (Impl::Track& track : im.sfx) {
        for (Mix_Chunk* chunk : track.chunks) {
            Mix_FreeChunk(chunk);
        }
        track.chunks.clear();
    }
    for (Mix_Chunk*& chunk : im.music) {
        if (chunk != nullptr) {
            Mix_FreeChunk(chunk);
            chunk = nullptr;
        }
    }
    if (im.previewChunk != nullptr) {
        Mix_FreeChunk(im.previewChunk);
        im.previewChunk = nullptr;
    }
    im.previewPath.clear();
    im.enabled = false;
    Mix_CloseAudio();
    Mix_Quit();
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

bool Audio::enabled() const { return impl_->enabled; }
int Audio::volume() const { return impl_->volume; }
int Audio::playedCount() const { return impl_->played; }
void Audio::setLogging(bool on) { impl_->logging = on; }

void Audio::setVolume(int volume) {
    Impl& im = *impl_;
    im.volume = std::max(0, std::min(100, volume));
    if (!im.enabled) {
        return;
    }
    Mix_Volume(-1, im.sfxChannelVolume());
    // 预留的两条 BGM 通道单独压回音乐音量
    Mix_Volume(im.musicChannel, im.musicChannelVolume());
    Mix_Volume(1 - im.musicChannel, im.musicChannelVolume());
}

Bgm Audio::bgm() const { return impl_->current; }

void Audio::setBgm(Bgm next) {
    Impl& im = *impl_;
    if (!im.enabled || next == im.current) {
        return;
    }
    const int index = musicIndex(next);
    Mix_Chunk* chunk = index >= 0 ? im.music[static_cast<std::size_t>(index)] : nullptr;
    if (next != Bgm::None && chunk == nullptr) {
        im.current = Bgm::None;   // 缺曲子就当没有，别一直重试
        return;
    }
    // 旧曲在一条预留通道上淡出，新曲在另一条上淡入：这样切曲不靠硬切，也不互相打断。
    Mix_FadeOutChannel(im.musicChannel, kMusicFadeOutMs);
    if (chunk != nullptr) {
        const int channel = 1 - im.musicChannel;
        Mix_Volume(channel, im.musicChannelVolume());
        Mix_FadeInChannel(channel, chunk, -1, kMusicFadeInMs);
        im.musicChannel = channel;
    }
    im.current = next;
    // 切曲很少发生（开局 / 回菜单 / 结算），留一条日志方便查「BGM 到底切没切」
    log::info(next == Bgm::None ? "audio: bgm -> none"
                                : (next == Bgm::Menu ? "audio: bgm -> menu" : "audio: bgm -> match"));
}

bool Audio::loadSfxTrack(Sfx id) {
    Impl& im = *impl_;
    const std::size_t index = static_cast<std::size_t>(id);
    Impl::Track& track = im.sfx[index];
    for (Mix_Chunk* chunk : track.chunks) {
        Mix_FreeChunk(chunk);
    }
    track.chunks.clear();
    track.gapMs = defaultGapMsFor(id);
    track.lastMs = 0;

    bool ok = true;
    const std::string bound = im.overridePath[index];
    if (!bound.empty()) {
        if (Mix_Chunk* chunk = loadContentFile(im.contentRoot, bound)) {
            track.chunks.push_back(chunk);
            return true;
        }
        // 绑定的文件没了：清掉绑定、回退内置默认，别让这个槽位静音
        log::warn("audio: 绑定文件读不到，回退内置默认: " + bound);
        im.overridePath[index].clear();
        ok = false;
    }
    for (const SfxFile& entry : kSfxFiles) {
        if (entry.id != id) {
            continue;
        }
        if (Mix_Chunk* chunk =
                loadContentFile(im.contentRoot, std::string("audio/orbduel/sfx/") + entry.file)) {
            track.chunks.push_back(chunk);
        }
    }
    return ok;
}

bool Audio::bindOverride(Sfx slot, const std::string& relativePath) {
    Impl& im = *impl_;
    const std::size_t index = static_cast<std::size_t>(slot);
    if (index >= im.overridePath.size()) {
        return false;
    }
    if (im.overridePath[index] == relativePath) {
        return true;   // 没变：别重载，正在响的那一段也不该被打断
    }
    im.overridePath[index] = relativePath;
    if (!im.enabled) {
        // 静音模式：只记住，等音频真的起来时 init() 会一起载
        return true;
    }
    const bool ok = loadSfxTrack(slot);
    log::info(std::string("audio: bind ") + sfxName(slot) + " -> " +
              (relativePath.empty() ? std::string("default") : relativePath) +
              (ok ? "" : " (fallback)"));
    return ok;
}

void Audio::playSfx(Sfx id, float gain) {
    Impl& im = *impl_;
    if (!im.enabled) {
        return;
    }
    const int index = static_cast<int>(id);
    if (index < 0 || index >= kSfxCount) {
        return;
    }
    Impl::Track& track = im.sfx[static_cast<std::size_t>(index)];
    if (track.chunks.empty()) {
        return;
    }
    const std::uint64_t now = SDL_GetTicks64();
    if (now - track.lastMs < static_cast<std::uint64_t>(track.gapMs)) {
        return;
    }
    Mix_Chunk* chunk = track.chunks[static_cast<std::size_t>(
        im.rng.rangeInt(0, static_cast<int>(track.chunks.size())))];
    const int channel = Mix_PlayChannel(-1, chunk, 0);
    if (channel < 0) {
        return;   // 通道满了就丢，别抢 BGM 的预留通道
    }
    Mix_Volume(channel, static_cast<int>(static_cast<float>(im.sfxChannelVolume()) *
                                         clamp01(gain)));
    track.lastMs = now;
    ++im.played;
    if (im.logging) {
        log::info("audio: sfx#" + std::to_string(index) + " gain=" + std::to_string(gain));
    }
}

void Audio::playCast(const std::string& castId) {
    Impl& im = *impl_;
    if (!im.enabled || castId.empty()) {
        return;
    }
    // 技能 JSON 只认这三个内置音色；它们和别的槽位一样可以在试听页换文件。
    Sfx slot = Sfx::Count;
    if (castId == "laser") {
        slot = Sfx::CastLaser;
    } else if (castId == "energy") {
        slot = Sfx::CastEnergy;
    } else if (castId == "dark") {
        slot = Sfx::CastDark;
    } else {
        if (im.warnedCast.insert(castId).second) {
            log::warn("audio: 技能 sfx '" + castId + "' 不认识（只认 laser / energy / dark）");
        }
        return;
    }
    playSfx(slot, 1.0f);
}

bool Audio::previewFile(const std::string& path) {
    Impl& im = *impl_;
    if (!im.enabled || path.empty()) {
        return false;
    }
    if (path != im.previewPath) {
        if (im.previewChunk != nullptr) {
            Mix_FreeChunk(im.previewChunk);
            im.previewChunk = nullptr;
        }
        im.previewPath = path;
        im.previewChunk = Mix_LoadWAV(path.c_str());
        if (im.previewChunk == nullptr && im.warnedPreview.insert(path).second) {
            log::warn("audio: 预览读不到 " + path + ": " + Mix_GetError());
        }
    }
    if (im.previewChunk == nullptr) {
        return false;
    }
    // 走普通通道就够了：限流是给对局事件用的，试听要的是「点了就响」。
    const int channel = Mix_PlayChannel(-1, im.previewChunk, 0);
    if (channel < 0) {
        return false;
    }
    Mix_Volume(channel, im.sfxChannelVolume());
    ++im.played;
    if (im.logging) {
        log::info("audio: preview " + path);
    }
    return true;
}

void Audio::bind(EventBus& events) {
    events.subscribe(EventType::Hit, [this](const Event& event) {
        // value = 相对速度，value2 = 实际伤害
        const bool heavy = event.value2 >= 9.0f || event.value >= 560.0f;
        const float gain = clamp01(0.30f + event.value / 1100.0f);
        playSfx(heavy ? Sfx::HitHeavy : Sfx::HitLight, gain);
    });
    events.subscribe(EventType::WallBounce, [this](const Event& event) {
        if (event.value < 70.0f) {
            return;   // 贴着墙蹭出来的零碎碰撞不出声
        }
        playSfx(Sfx::WallBounce, clamp01(0.18f + event.value / 700.0f));
    });
    events.subscribe(EventType::SkillImpact, [this](const Event& event) {
        playSfx(Sfx::SkillImpact, clamp01(0.35f + event.value / 220.0f));
    });
    events.subscribe(EventType::SkillExpire, [this](const Event& event) {
        playSfx(Sfx::SkillBurst, clamp01(0.40f + event.value / 300.0f));
    });
    // 缩圈把障碍压碎：默认没有音，留给用户在试听页绑（event.value = 障碍尺寸）
    events.subscribe(EventType::ObstacleCrushed, [this](const Event& event) {
        playSfx(Sfx::ObstacleCrush, clamp01(0.45f + event.value / 160.0f));
    });
    events.subscribe(EventType::Death, [this](const Event&) { playSfx(Sfx::Ko, 1.0f); });
    // 受击掉血：和「撞击」音分开——撞击音是两球相撞的质感，这个是挨打时的反馈
    events.subscribe(EventType::Damage, [this](const Event& event) {
        playSfx(Sfx::Damage, clamp01(0.35f + event.value / 30.0f));
    });
    events.subscribe(EventType::RoundEnd, [this](const Event& event) {
        setBgm(Bgm::None);
        playSfx(event.a >= 0 ? Sfx::RoundWin : Sfx::RoundLose, 1.0f);
    });
}

} // namespace orbduel
