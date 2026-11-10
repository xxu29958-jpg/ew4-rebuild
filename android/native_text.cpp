#include "presentation/bitmap_text.hpp"
#include <jni.h>
#include <optional>
#include <sstream>

namespace {
// UI-thread presentation asset, independent of the serial authoritative game worker.
std::optional<ew4::presentation::BitmapText> fonts;
void failure(JNIEnv *env, const std::exception &error) {
    env->ThrowNew(env->FindClass("java/lang/IllegalArgumentException"), error.what());
}
} // namespace

extern "C" JNIEXPORT jobjectArray JNICALL Java_org_ew4_rebuild_BitmapText_nativeInitialize(JNIEnv *env, jclass,
                                                                                           jbyteArray bytes) {
    try {
        const auto length = env->GetArrayLength(bytes);
        std::string data(static_cast<std::size_t>(length), '\0');
        env->GetByteArrayRegion(bytes, 0, length, reinterpret_cast<jbyte *>(data.data()));
        if (env->ExceptionCheck())
            return nullptr;
        std::istringstream input(data);
        auto next = ew4::presentation::BitmapText::read(input);
        const auto count = static_cast<jsize>(next.fonts().size());
        auto names = env->NewObjectArray(count, env->FindClass("java/lang/String"), nullptr);
        if (!names)
            return nullptr;
        for (jsize i = 0; i < count; ++i) {
            auto name = env->NewStringUTF(next.fonts()[i].name.c_str());
            if (!name)
                return nullptr;
            env->SetObjectArrayElement(names, i, name);
            env->DeleteLocalRef(name);
        }
        fonts = std::move(next);
        return names;
    } catch (const std::exception &error) {
        failure(env, error);
        return nullptr;
    }
}

extern "C" JNIEXPORT jfloatArray JNICALL Java_org_ew4_rebuild_BitmapText_nativeLayout(JNIEnv *env, jclass,
                                                                                      jint font, jstring text,
                                                                                      jfloat width) {
    try {
        if (!fonts)
            throw std::runtime_error("Bitmap fonts are not initialized");
        const auto length = env->GetStringLength(text);
        std::u16string value(static_cast<std::size_t>(length), u'\0');
        static_assert(sizeof(char16_t) == sizeof(jchar));
        env->GetStringRegion(text, 0, length, reinterpret_cast<jchar *>(value.data()));
        if (env->ExceptionCheck())
            return nullptr;
        const auto layout = fonts->layout(font, value, width);
        std::vector<jfloat> result{layout.width, static_cast<float>(layout.lines)};
        result.reserve(2 + layout.glyphs.size() * 8);
        for (const auto &glyph : layout.glyphs)
            result.insert(result.end(),
                          {static_cast<float>(glyph.font), static_cast<float>(glyph.character),
                           static_cast<float>(glyph.source_x), static_cast<float>(glyph.source_y),
                           static_cast<float>(glyph.width), static_cast<float>(glyph.height), glyph.x, glyph.y});
        const auto count = static_cast<jsize>(result.size());
        auto array = env->NewFloatArray(count);
        if (array)
            env->SetFloatArrayRegion(array, 0, count, result.data());
        return array;
    } catch (const std::exception &error) {
        failure(env, error);
        return nullptr;
    }
}
