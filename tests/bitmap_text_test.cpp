#include "presentation/bitmap_text.hpp"
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
using namespace ew4::presentation;

void check(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
template <class F> void rejects(F action) {
    try {
        action();
    } catch (const std::exception &) {
        return;
    }
    throw std::runtime_error("Expected invalid font data to be rejected");
}
void embedded() {
    const std::string source = "EW4-BITMAP-TEXT 1 3\n"
                               "font_char_3 32 32 2\n65 0 0 5 7 1 2 7\n32 0 0 0 0 0 0 3\n"
                               "font_text_1 32 32 2\n20013 5 1 9 12 -1 3 10\n65 0 0 6 7 3 -2 8\n"
                               "font_text_2 32 32 2\n66 1 1 6 9 2 -4 9\n20013 0 0 10 10 0 0 12\nEND\n";
    std::istringstream input(source);
    const auto fonts = BitmapText::read(input);
    auto line = fonts.layout(0, u"A中B?");
    check(line.width == 40 && line.lines == 1 && line.glyphs.size() == 4, "Text width or glyph count");
    check(line.glyphs[0].font == 0 && line.glyphs[0].x == 1 && line.glyphs[0].y == -2,
          "Requested atlas and signed offsets");
    check(line.glyphs[1].font == 1 && line.glyphs[1].x == 6 && line.glyphs[1].y == -3 &&
              line.glyphs[1].source_x == 5 && line.glyphs[1].width == 9,
          "First fallback rectangle");
    check(line.glyphs[2].font == 2 && line.glyphs[2].x == 19 && line.glyphs[2].y == 4,
          "Second fallback rectangle");
    check(line.glyphs[3].font == -1 && line.glyphs[3].x == 26 && line.glyphs[3].character == u'?',
          "Missing glyph silently removed");
    auto wrapped = fonts.layout(0, u"A中B?", 17);
    check(wrapped.width == 17 && wrapped.lines == 3 && wrapped.glyphs[2].x == 2 && wrapped.glyphs[2].y == 19 &&
              wrapped.glyphs[3].y == 30,
          "Wrapping at measured boundary");
    auto newline = fonts.layout(0, u"A\n中\n", 17);
    check(newline.lines == 3 && newline.width == 10 && newline.glyphs.size() == 2,
          "Explicit newlines or trailing empty line");
    check(fonts.layout(0, u"").width == 0 && fonts.layout(0, u"").lines == 1, "Empty text");
    rejects([&] { fonts.layout(-1, u"A"); });
    rejects([&] { fonts.layout(0, u"A", -1); });
    for (auto broken : {source.substr(0, source.size() - 5), source + "trailing", std::string("wrong")})
        rejects([&] {
            std::istringstream data(broken);
            BitmapText::read(data);
        });
    for (auto replacement : {"65 32 0 5 7 1 2 7", "65 0 0 5 7 -2147483648 2 7", "65536 0 0 5 7 1 2 7"}) {
        auto broken = source;
        broken.replace(broken.find("65 0 0 5 7 1 2 7"), 16, replacement);
        rejects([&] {
            std::istringstream data(broken);
            BitmapText::read(data);
        });
    }
    std::cout << "Literal metrics, fallback, wrap/newline and rejected malformed font data passed\n";
}
void compare(const char *catalog_path, const char *golden_path) {
    std::ifstream catalog(catalog_path), golden(golden_path);
    const auto fonts = BitmapText::read(catalog);
    std::string magic;
    int version, cases;
    check(bool(golden >> magic >> version >> cases) && magic == "EW4-TEXT-GOLDEN" && version == 1 && cases > 0,
          "Golden header");
    for (int i = 0; i < cases; ++i) {
        int font, size, lines, count;
        float wrap, width;
        check(bool(golden >> font >> wrap >> size) && size >= 0 && size <= 10000, "Golden text size");
        std::u16string text;
        for (int j = 0, code; j < size; ++j) {
            check(bool(golden >> code) && code >= 0 && code <= 65535, "Golden character");
            text.push_back(static_cast<char16_t>(code));
        }
        golden >> width >> lines >> count;
        const auto actual = fonts.layout(font, text, wrap);
        check(bool(golden) && actual.width == width && actual.lines == lines &&
                  actual.glyphs.size() == static_cast<std::size_t>(count),
              "Frozen display metrics differ");
        for (const auto &glyph : actual.glyphs) {
            int atlas, code, x, y, w, h;
            float dx, dy;
            golden >> atlas >> code >> x >> y >> w >> h >> dx >> dy;
            check(bool(golden) && atlas == glyph.font && code == glyph.character && x == glyph.source_x &&
                      y == glyph.source_y && w == glyph.width && h == glyph.height && dx == glyph.x &&
                      dy == glyph.y,
                  "Frozen display glyph quad differs");
        }
    }
    check(bool(golden >> magic) && magic == "END" && !(golden >> magic), "Golden framing");
    std::cout << cases << " frozen-renderer text layouts match, including all glyph quads\n";
}
int main(int argc, char **argv) {
    try {
        if (argc == 1)
            embedded();
        else if (argc == 3)
            compare(argv[1], argv[2]);
        else
            throw std::runtime_error("bitmap-text-test [catalog golden]");
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
