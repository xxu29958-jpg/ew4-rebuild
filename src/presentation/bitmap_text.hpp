#pragma once
#include <istream>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace ew4::presentation {
struct BitmapGlyph {
    int x, y, width, height, offset_x, offset_y, advance;
};
struct BitmapFont {
    std::string name;
    int texture_width, texture_height;
    std::map<char16_t, BitmapGlyph> glyphs;
};
struct PlacedGlyph {
    int font; // -1 asks the platform to draw a visible fallback character.
    char16_t character;
    int source_x, source_y, width, height;
    float x, y;
};
struct TextLayout {
    float width = 0;
    int lines = 1;
    std::vector<PlacedGlyph> glyphs;
};
class BitmapText {
  public:
    static BitmapText read(std::istream &input);
    const std::vector<BitmapFont> &fonts() const { return fonts_; }
    // UTF-16 matches Android's text input. Original CJK and numeric fonts are
    // BMP atlases; missing code units retain a visible platform fallback.
    TextLayout layout(int font, std::u16string_view text, float wrap_width = 0, float line_step = 15) const;

  private:
    std::vector<BitmapFont> fonts_;
    int fallback_[2]{};
};
} // namespace ew4::presentation
