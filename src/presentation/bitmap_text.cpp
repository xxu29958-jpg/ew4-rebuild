#include "presentation/bitmap_text.hpp"
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace ew4::presentation {
BitmapText BitmapText::read(std::istream &input) {
    BitmapText result;
    std::string magic;
    int version, count;
    if (!(input >> magic >> version >> count) || magic != "EW4-BITMAP-TEXT" || version != 1 || count < 2 ||
        count > 32)
        throw std::runtime_error("Invalid bitmap font catalog header");
    std::set<std::string> names;
    for (int i = 0; i < count; ++i) {
        BitmapFont font;
        int glyph_count;
        if (!(input >> font.name >> font.texture_width >> font.texture_height >> glyph_count) ||
            font.name.empty() ||
            font.name.find_first_not_of("abcdefghijklmnopqrstuvwxyz_0123456789") != std::string::npos ||
            !names.insert(font.name).second || font.texture_width <= 0 || font.texture_width > 16384 ||
            font.texture_height <= 0 || font.texture_height > 16384 || glyph_count < 1 || glyph_count > 65536)
            throw std::runtime_error("Invalid bitmap font definition");
        for (int j = 0; j < glyph_count; ++j) {
            int code;
            BitmapGlyph glyph;
            if (!(input >> code >> glyph.x >> glyph.y >> glyph.width >> glyph.height >> glyph.offset_x >>
                  glyph.offset_y >> glyph.advance) ||
                code < 0 || code > 65535 || glyph.x < 0 || glyph.y < 0 || glyph.width < 0 || glyph.height < 0 ||
                glyph.x > font.texture_width - glyph.width || glyph.y > font.texture_height - glyph.height ||
                glyph.offset_x < -32767 || glyph.offset_x > 32767 || glyph.offset_y < -32767 ||
                glyph.offset_y > 32767 || glyph.advance < 0 || glyph.advance > 65535 ||
                !font.glyphs.emplace(static_cast<char16_t>(code), glyph).second)
                throw std::runtime_error("Invalid bitmap glyph or texture bounds");
        }
        result.fonts_.push_back(std::move(font));
    }
    for (int i = 0; i < 2; ++i) {
        const auto name = i == 0 ? "font_text_1" : "font_text_2";
        const auto found = std::find_if(result.fonts_.begin(), result.fonts_.end(),
                                        [&](const auto &font) { return font.name == name; });
        if (found == result.fonts_.end())
            throw std::runtime_error("Bitmap fallback font missing");
        result.fallback_[i] = static_cast<int>(found - result.fonts_.begin());
    }
    if (!(input >> magic) || magic != "END" || input >> magic)
        throw std::runtime_error("Truncated or trailing bitmap font catalog");
    return result;
}

TextLayout BitmapText::layout(int font, std::u16string_view text, float wrap_width, float line_step) const {
    if (font < 0 || font >= static_cast<int>(fonts_.size()) || !std::isfinite(wrap_width) || wrap_width < 0 ||
        !std::isfinite(line_step) || line_step <= 0)
        throw std::invalid_argument("Invalid bitmap text layout request");
    TextLayout result;
    result.glyphs.reserve(text.size());
    float x = 0, y = 0;
    for (char16_t code : text) {
        const BitmapGlyph *glyph = nullptr;
        int resolved = -1;
        for (int candidate : {font, fallback_[0], fallback_[1]}) {
            const auto found = fonts_[candidate].glyphs.find(code);
            if (found != fonts_[candidate].glyphs.end()) {
                glyph = &found->second;
                resolved = candidate;
                break;
            }
        }
        const float advance = glyph ? static_cast<float>(glyph->advance) : 14;
        if (wrap_width > 0 && (code == u'\n' || x + advance > wrap_width)) {
            result.width = std::max(result.width, x);
            x = 0;
            y += line_step;
            ++result.lines;
        }
        if (wrap_width > 0 && code == u'\n')
            continue;
        if (glyph)
            result.glyphs.push_back({resolved, code, glyph->x, glyph->y, glyph->width, glyph->height,
                                     x + glyph->offset_x, y - glyph->offset_y});
        else
            result.glyphs.push_back({-1, code, 0, 0, 14, 14, x, y});
        x += advance;
    }
    result.width = std::max(result.width, x);
    return result;
}
} // namespace ew4::presentation
