#pragma once

// 角色球体与属性摘要（私有头）：图鉴页、选角页、竞猜赛前面板共用一套画法。
// 只画，不读文件、不碰对局状态。

#include <string>

#include "orbduel/content/DataModel.hpp"
#include "orbduel/core/Types.hpp"
#include "render/ui/UiText.hpp"

namespace orbduel {

class Renderer;
class AssetCache;

// 角色卡属性行：英文标签补齐到 6 个字符让数值对齐，中文标签后面留一个空格。
std::string statLine(UiKey key, const std::string& value, bool cjk);

// 数字转文本（固定小数位）：菜单和竞猜面板共用。
std::string numberText(float value, int decimals);

// 球体本身：程序化皮肤（三角形等）优先，否则读贴图，都失败就画个纯色圆。
void drawFighterBody(Renderer& renderer, AssetCache& assets, const CharacterDef& def, Vec2 center,
                     float radius, const std::string& contentRoot, Rgba fallback);

// 属性三行（HP / MASS / SPEED）。行距由调用方给：选角页 20/21，图鉴页 22。
void drawCoreStats(Renderer& renderer, float x, float y, float step, const CharacterDef& def,
                   bool cjk);

} // namespace orbduel
