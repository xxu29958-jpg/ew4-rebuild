#include "display_json.hpp"

namespace ew4::android_ui {
std::string json_quote(std::string_view value) {
    std::string result = "\"";
    for (const unsigned char c : value) {
        if (c == '"' || c == '\\') {
            result += '\\';
            result += static_cast<char>(c);
        } else if (c == '\n')
            result += "\\n";
        else if (c == '\r')
            result += "\\r";
        else if (c == '\t')
            result += "\\t";
        else if (c >= 32)
            result += static_cast<char>(c);
    }
    return result + '"';
}
}
