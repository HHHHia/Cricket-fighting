#include "FighterPreview.hpp"

#include <algorithm>
#include <cstdio>

#include "BodyShape.hpp"
#include "Names.hpp"
#include "orbduel/render/AssetCache.hpp"
#include "orbduel/render/Renderer.hpp"
#include "render/ui/Widgets.hpp"

namespace orbduel {

std::string numberText(float value, int decimals) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, static_cast<double>(value));
    return std::string(buffer);
}

std::string statLine(UiKey key, const std::string& value, bool cjk) {
    std::string label = ui(key, cjk);
    if (cjk) {
        label += " ";
    } else {
        while (label.size() < 6) {
            label += ' ';
        }
        label += ' ';
    }
    return label + value;
}

void drawFighterBody(Renderer& renderer, AssetCache& assets, const CharacterDef& def, Vec2 center,
                     float radius, const std::string& contentRoot, Rgba fallback) {
    if (drawShapeSkin(renderer, def.skin, center, radius, 0.0f, def.skin.tint)) {
        return;
    }
    const std::string path = contentRoot + "/" + def.sourceDir + "/" + def.skin.texture;
    SDL_Texture* texture = assets.get(path);
    if (texture == nullptr) {
        renderer.drawCircle(center, radius, fallback);
        return;
    }
    int textureWidth = 1;
    int textureHeight = 1;
    SDL_QueryTexture(texture, nullptr, nullptr, &textureWidth, &textureHeight);
    const float scale = (radius * 2.0f) / static_cast<float>(std::max(1, textureWidth));
    renderer.drawSprite(texture, center, 0.0f, scale, def.skin.tint);
}

void drawCoreStats(Renderer& renderer, float x, float y, float step, const CharacterDef& def,
                   bool cjk) {
    const int size = cjk ? 14 : 8;
    renderer.drawText(statLine(UiKey::StatHp, numberText(def.stats.maxHp, 0), cjk), Vec2{x, y},
                      size, kDim);
    renderer.drawText(statLine(UiKey::StatMass, numberText(def.stats.mass, 2), cjk),
                      Vec2{x, y + step}, size, kDim);
    renderer.drawText(statLine(UiKey::StatSpeed, numberText(def.stats.startSpeed, 0), cjk),
                      Vec2{x, y + step * 2.0f}, size, kDim);
}

} // namespace orbduel
