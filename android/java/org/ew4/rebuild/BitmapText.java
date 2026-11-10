package org.ew4.rebuild;

import android.content.res.AssetManager;
import android.util.LruCache;
import java.io.*;
import java.util.*;

/** C++ owns font selection, metrics and wrapping; Android submits its glyph rectangles. */
final class BitmapText {
    private static native String[] nativeInitialize(byte[] catalog);
    private static native float[] nativeLayout(int font, String text, float wrapWidth);
    final String[] names;
    private final HashMap<String, Integer> indices = new HashMap<>();
    private final LruCache<String, float[]> layouts = new LruCache<String, float[]>(512 * 1024) {
        @Override
        protected int sizeOf(String key, float[] value) {
            return key.length() * 2 + value.length * 4;
        }
    };

    BitmapText(AssetManager assets) throws IOException {
        try (InputStream input = assets.open("visual/bitmap-fonts.txt");
             ByteArrayOutputStream output = new ByteArrayOutputStream()) {
            byte[] buffer = new byte[8192];
            for (int count; (count = input.read(buffer)) != -1;)
                output.write(buffer, 0, count);
            names = nativeInitialize(output.toByteArray());
        }
        for (int i = 0; i < names.length; i++)
            indices.put(names[i], i);
    }

    float[] layout(String font, String text, float width) {
        Integer index = indices.get(font);
        if (index == null)
            throw new IllegalArgumentException("Unknown bitmap font " + font);
        String key = font + '\0' + width + '\0' + text;
        float[] result = layouts.get(key);
        if (result == null) {
            result = nativeLayout(index, text, width);
            layouts.put(key, result);
        }
        return result;
    }
}
