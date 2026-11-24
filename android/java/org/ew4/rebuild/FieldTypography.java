package org.ew4.rebuild;

import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.util.LruCache;
import android.util.SparseArray;

/**
 * True continuous HarfBuzz/Minikin typography rendered at native resolution.
 * Eliminates 2014 per-glyph bitmap scatter spacing while keeping wrap heights
 * compatible with existing layout bounds.
 */
final class FieldTypography {
    private static final float SENTINEL = -7777f;

    static final Typeface SANS_REGULAR = Typeface.create("sans-serif", Typeface.NORMAL);
    static final Typeface SANS_MEDIUM = Typeface.create("sans-serif-medium", Typeface.NORMAL);
    static final Typeface SANS_BOLD = Typeface.create("sans-serif", Typeface.BOLD);

    private static final class Entry {
        final String text;
        final String font;
        final StaticLayout wrapped;
        final int[] lineStarts;
        final int[] lineEnds;
        final int[] lineBaselines;

        Entry(String text, String font, StaticLayout wrapped) {
            this.text = text;
            this.font = font;
            this.wrapped = wrapped;
            int count = wrapped.getLineCount();
            this.lineStarts = new int[count];
            this.lineEnds = new int[count];
            this.lineBaselines = new int[count];
            for (int i = 0; i < count; i++) {
                lineStarts[i] = wrapped.getLineStart(i);
                int end = wrapped.getLineVisibleEnd(i);
                lineEnds[i] = end;
                lineBaselines[i] = wrapped.getLineBaseline(i);
            }
        }
    }

    private final TextPaint ink = new TextPaint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG | Paint.LINEAR_TEXT_FLAG);
    private final Paint.FontMetrics fm = new Paint.FontMetrics();
    private final LruCache<String, float[]> metaCache = new LruCache<>(512);
    private final SparseArray<Entry> entryPool = new SparseArray<>();
    private final int ringSize = 256;
    private int nextToken = 1;

    FieldTypography() {
        ink.setStrokeJoin(Paint.Join.ROUND);
        ink.setStrokeCap(Paint.Cap.ROUND);
        ink.setTextAlign(Paint.Align.LEFT);
    }

    private void configure(String font) {
        if ("font_text_1".equals(font)) {
            ink.setTypeface(SANS_REGULAR);
            ink.setTextSize(11.4f);
            ink.setFontFeatureSettings(null);
        } else if ("font_text_2".equals(font)) {
            ink.setTypeface(SANS_MEDIUM);
            ink.setTextSize(12.2f);
            ink.setFontFeatureSettings(null);
        } else if ("font_text_3".equals(font)) {
            ink.setTypeface(SANS_BOLD);
            ink.setTextSize(13.8f);
            ink.setFontFeatureSettings(null);
        } else if ("font_text_4".equals(font)) {
            ink.setTypeface(SANS_BOLD);
            ink.setTextSize(12.4f);
            ink.setFontFeatureSettings("tnum");
        } else if ("font_char_1".equals(font)) {
            ink.setTypeface(SANS_BOLD);
            ink.setTextSize(10.5f);
            ink.setFontFeatureSettings("tnum");
        } else if ("font_char_2".equals(font)) {
            ink.setTypeface(SANS_BOLD);
            ink.setTextSize(11.2f);
            ink.setFontFeatureSettings("tnum");
        } else if ("font_char_3".equals(font)) {
            ink.setTypeface(SANS_BOLD);
            ink.setTextSize(12.4f);
            ink.setFontFeatureSettings("tnum");
        } else if ("font_char_4".equals(font)) {
            ink.setTypeface(SANS_BOLD);
            ink.setTextSize(11.8f);
            ink.setFontFeatureSettings("tnum");
        } else {
            ink.setTypeface(SANS_MEDIUM);
            ink.setTextSize(12.0f);
            ink.setFontFeatureSettings(null);
        }
    }

    float measureWidth(String font, String text) {
        if (text == null || text.isEmpty()) return 0f;
        configure(font);
        return Layout.getDesiredWidth(text, ink);
    }

    float[] layout(String font, String text, float wrapWidth) {
        String safe = text == null ? "" : text;
        String key = font + '\0' + wrapWidth + '\0' + safe;
        float[] cached = metaCache.get(key);
        if (cached != null) {
            int token = (int) cached[3];
            if (entryPool.get(token) != null) return cached;
        }
        configure(font);
        int widthPx = wrapWidth <= 0f ? 100000 : Math.max(24, Math.round(wrapWidth));
        StaticLayout sl = StaticLayout.Builder.obtain(safe, 0, safe.length(), ink, widthPx)
                .setAlignment(Layout.Alignment.ALIGN_NORMAL)
                .setIncludePad(false)
                .setLineSpacing(2.0f, 1.0f)
                .build();
        float maxW = 0f;
        for (int i = 0; i < sl.getLineCount(); i++) {
            float lw = sl.getLineWidth(i);
            if (lw > maxW) maxW = lw;
        }
        int token = nextToken++;
        if (token > 1000000) nextToken = 1;
        int evict = token - ringSize;
        if (evict > 0) entryPool.remove(evict);
        entryPool.put(token, new Entry(safe, font, sl));
        float[] result = new float[]{maxW, (float) Math.max(1, sl.getLineCount()), SENTINEL, (float) token};
        metaCache.put(key, result);
        return result;
    }

    void drawString(Canvas c, String font, String text, float x, float y, int color) {
        if (text == null || text.isEmpty()) return;
        configure(font);
        ink.getFontMetrics(fm);
        float baseline = y - fm.ascent;
        boolean lightText = Color.red(color) + Color.green(color) + Color.blue(color) > 560;
        if (lightText) {
            ink.setStyle(Paint.Style.STROKE);
            ink.setStrokeWidth(1.6f);
            ink.setColor(0xb8121a22);
            c.drawText(text, x, baseline, ink);
        }
        ink.setStyle(Paint.Style.FILL);
        ink.setColor(color);
        c.drawText(text, x, baseline, ink);
    }

    private final SparseArray<String> legacyChars = new SparseArray<>();

    void drawLayout(Canvas c, float[] layout, float x, float y, int color) {
        if (layout == null || layout.length <= 2) return;
        if (layout.length < 4 || layout[2] != SENTINEL) {
            drawLegacyBitmapLayout(c, layout, x, y, color);
            return;
        }
        int token = (int) layout[3];
        Entry entry = entryPool.get(token);
        if (entry == null || entry.text.isEmpty()) return;
        configure(entry.font);
        boolean lightText = Color.red(color) + Color.green(color) + Color.blue(color) > 560;
        for (int i = 0; i < entry.lineStarts.length; i++) {
            int start = entry.lineStarts[i];
            int end = entry.lineEnds[i];
            if (start >= end) continue;
            float baseline = y + entry.lineBaselines[i];
            if (lightText) {
                ink.setStyle(Paint.Style.STROKE);
                ink.setStrokeWidth(1.6f);
                ink.setColor(0xb8121a22);
                c.drawText(entry.text, start, end, x, baseline, ink);
            }
            ink.setStyle(Paint.Style.FILL);
            ink.setColor(color);
            c.drawText(entry.text, start, end, x, baseline, ink);
        }
    }

    private void drawLegacyBitmapLayout(Canvas c, float[] layout, float x, float y, int color) {
        configure("font_text_1");
        boolean lightText = Color.red(color) + Color.green(color) + Color.blue(color) > 560;
        for (int i = 2; i + 7 < layout.length; i += 8) {
            char code = (char) layout[i + 1];
            if (Character.isWhitespace(code)) continue;
            String s = legacyChars.get(code);
            if (s == null) {
                s = Character.toString(code);
                legacyChars.put(code, s);
            }
            float h = layout[i + 5] > 0f ? layout[i + 5] : 14f;
            ink.setTextSize(Math.max(9.5f, h * 0.88f));
            ink.getFontMetrics(fm);
            float baseline = y + layout[i + 7] + (h - (fm.descent - fm.ascent)) * 0.5f - fm.ascent;
            if (lightText) {
                ink.setStyle(Paint.Style.STROKE);
                ink.setStrokeWidth(1.4f);
                ink.setColor(0xb8121a22);
                c.drawText(s, x + layout[i + 6], baseline, ink);
            }
            ink.setStyle(Paint.Style.FILL);
            ink.setColor(color);
            c.drawText(s, x + layout[i + 6], baseline, ink);
        }
    }
}
