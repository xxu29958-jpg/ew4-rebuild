package org.ew4.rebuild;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import java.util.NavigableMap;

/**
 * Terrain-adaptive 6-bit bitmask connected Vauban sapper trench & obstacle renderer:
 * blends outer glacis into local soil pigment (grassland/snow/sand/steppe), stamps
 * volumetric fighting pits on isolated tiles, and separates L3 ditches from L5 parapets.
 */
final class TrenchRenderer {
    private static final int CELL = 128;

    private final Bitmap sheet;
    private final ArtInterfaces spec;
    private final Paint cutPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint duckPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint spritePaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Path trenchPath = new Path();
    private final Path glacisPath = new Path();
    private final Rect src = new Rect();
    private final RectF dst = new RectF();

    TrenchRenderer(Bitmap sheet, ArtInterfaces spec) {
        this.sheet = sheet;
        this.spec = spec;
        cutPaint.setStyle(Paint.Style.STROKE);
        cutPaint.setStrokeCap(Paint.Cap.ROUND);
        cutPaint.setStrokeJoin(Paint.Join.ROUND);
        duckPaint.setStyle(Paint.Style.STROKE);
        duckPaint.setStrokeCap(Paint.Cap.BUTT);
        duckPaint.setPathEffect(new android.graphics.DashPathEffect(new float[] {2.1f, 3.2f}, 0f));
    }

    static boolean isConnectedFort(int kind) {
        return kind == 0 || kind == 2;
    }

    static int trenchMask(int[] tile, NavigableMap<Integer, int[]> tiles, int width) {
        if (tile.length > 34 && tile[34] >= 0) return tile[34];
        if (!isConnectedFort(tile[26]) || tiles == null || width <= 0) return 0;
        int id = tile[0];
        int owner = tile[2];
        int mask = 0;
        for (int side = 0; side < 6; side++) {
            int nid = BattlefieldBackground.neighbor(id, side, width);
            if (nid < 0) continue;
            int[] other = tiles.get(nid);
            if (other != null && other[1] != 1 && isConnectedFort(other[26]) && other[2] == owner) {
                mask |= (1 << side);
            }
        }
        return mask;
    }

    static int installationDurabilityTier(int[] tile) {
        int pct = tile.length > 33 && tile[33] > 0 ? tile[33] : 100;
        return ArtInterfaces.durabilityTier(pct);
    }

    private static int mixColor(int a, int b, float t) {
        float u = Math.max(0f, Math.min(1f, t));
        int r = Math.round(Color.red(a) * (1f - u) + Color.red(b) * u);
        int g = Math.round(Color.green(a) * (1f - u) + Color.green(b) * u);
        int bl = Math.round(Color.blue(a) * (1f - u) + Color.blue(b) * u);
        return Color.rgb(r, g, bl);
    }

    private void drawCell(Canvas c, int cell, float cx, float cy, float sizePx, int alpha, float angleDeg) {
        if (sheet == null || cell < 0 || alpha <= 0) return;
        int col = cell % 4, row = cell / 4;
        src.set(col * CELL, row * CELL, (col + 1) * CELL, (row + 1) * CELL);
        spritePaint.setAlpha(Math.max(0, Math.min(255, alpha)));
        if (Math.abs(angleDeg) > 0.5f) {
            int save = c.save();
            c.translate(cx, cy);
            c.rotate(angleDeg);
            dst.set(-sizePx * 0.5f, -sizePx * 0.5f, sizePx * 0.5f, sizePx * 0.5f);
            c.drawBitmap(sheet, src, dst, spritePaint);
            c.restoreToCount(save);
        } else {
            dst.set(cx - sizePx * 0.5f, cy - sizePx * 0.5f, cx + sizePx * 0.5f, cy + sizePx * 0.5f);
            c.drawBitmap(sheet, src, dst, spritePaint);
        }
    }

    /** Backwards-compatible default soil entrypoint. */
    void drawL3(Canvas c, int[] tile, int mask) {
        drawL3(c, tile, mask, spec.trenchBermColor);
    }

    /** L3 excavated Vauban sapper ditches & organic terrain-blended glacis. */
    void drawL3(Canvas c, int[] tile, int mask, int soil) {
        if (!isConnectedFort(tile[26])) return;
        int tier = installationDurabilityTier(tile);
        int alpha = spec.trenchAlpha(tier);
        float wf = tier == 2 ? 1.0f : tier == 1 ? 0.88f : 0.72f;
        int id = tile[0];

        int glacis = mixColor(soil, spec.trenchBermColor, 0.42f);
        int sunlitParapet = mixColor(soil, 0xffe2ce9d, 0.44f);
        int cutShadow = mixColor(soil, spec.trenchShadowColor, 0.80f);
        int bedFloor = mixColor(soil, spec.trenchFloorColor, 0.78f);

        if (mask == 0) {
            // Isolated hex: volumetric sunken crescent pit + organic berm wash (never a flat grey pill!)
            drawCell(c, tier == 0 ? 15 : 12, 0f, 1f, 38f, Math.round(alpha * 0.55f), ((id * 37) % 35) - 17f);
            int hubCell = tier == 2 ? 0 : tier == 1 ? 10 : 11;
            drawCell(c, hubCell, 0f, 1f, tile[26] == 2 ? 39f : 35f, alpha, 0f);
            return;
        }

        trenchPath.rewind();
        glacisPath.rewind();
        for (int bit = 0; bit < 6; bit++) {
            if ((mask & (1 << bit)) == 0) continue;
            float mx = spec.edgeMx[bit];
            float my = spec.edgeMy[bit];
            // Historical zigzag traverse elbow hitting exact shared midpoint (mx, my) so connected neighbors weld cleanly
            float sign = ((id ^ bit) & 1) == 0 ? 1f : -1f;
            float len = Math.max(1f, (float) Math.hypot(mx, my));
            float nx = -my / len, ny = mx / len;
            float elbowX = mx * 0.48f + nx * sign * 3.1f;
            float elbowY = my * 0.48f + ny * sign * 2.5f;
            trenchPath.moveTo(0f, 0f);
            trenchPath.lineTo(elbowX, elbowY);
            trenchPath.lineTo(mx, my);

            glacisPath.moveTo(0f, 0f);
            glacisPath.lineTo(elbowX, elbowY);
            glacisPath.lineTo(mx, my);

            // Stamp painterly soil berm accent along longer horizontal/diagonal arms
            drawCell(c, tier == 0 ? 15 : 12, mx * 0.5f, my * 0.5f, 20f, Math.round(alpha * 0.42f), bit * 30f);
        }

        // Pass 1: Soft outer terrain-blended glacis berm slope
        cutPaint.setColor(glacis);
        cutPaint.setAlpha(Math.round(alpha * 0.56f));
        cutPaint.setStrokeWidth(11.6f * wf);
        c.drawPath(glacisPath, cutPaint);

        // Pass 2: Warm NW-lit SE earthen parapet crest (+1.2, +1.4)
        int saveLit = c.save();
        c.translate(1.2f, 1.4f);
        cutPaint.setColor(sunlitParapet);
        cutPaint.setAlpha(Math.round(alpha * 0.72f));
        cutPaint.setStrokeWidth(7.8f * wf);
        c.drawPath(glacisPath, cutPaint);
        c.restoreToCount(saveLit);

        // Pass 3: Steep NW inner revetment cutwall shadow (-0.9, -0.9)
        int saveShd = c.save();
        c.translate(-0.9f, -0.9f);
        cutPaint.setColor(cutShadow);
        cutPaint.setAlpha(Math.round(alpha * 0.94f));
        cutPaint.setStrokeWidth(6.4f * wf);
        c.drawPath(trenchPath, cutPaint);
        c.restoreToCount(saveShd);

        // Pass 4: Deep damp trench bed
        cutPaint.setColor(bedFloor);
        cutPaint.setAlpha(alpha);
        cutPaint.setStrokeWidth(4.0f * wf);
        c.drawPath(trenchPath, cutPaint);

        // Pass 5: Oak duckboard cross-slats
        if (wf > 0.75f) {
            duckPaint.setColor(spec.trenchDuckboardColor);
            duckPaint.setAlpha(Math.round(alpha * 0.72f));
            duckPaint.setStrokeWidth(2.9f * wf);
            c.drawPath(trenchPath, duckPaint);
        }

        // Hub pit + corner traverse revetment
        int hubCell = tier == 2 ? 0 : tier == 1 ? 10 : 11;
        drawCell(c, hubCell, 0f, 0f, tile[26] == 2 ? 36f : 27f, alpha, 0f);
        if (tier >= 1 && Integer.bitCount(mask) >= 2 && tile[26] == 0) {
            drawCell(c, 14, 0f, 2f, 24f, Math.round(alpha * 0.78f), 0f);
        }
    }

    /** Backwards-compatible default L5 entrypoint. */
    void drawL5(Canvas c, int[] tile, int mask) {
        drawL5(c, tile, mask, spec.trenchBermColor);
    }

    /** L5 protruding sandbag parapets, chevaux-de-frise stakes and gabion gun pits. */
    void drawL5(Canvas c, int[] tile, int mask, int soil) {
        int kind = tile[26];
        if (kind < 0) return;
        int tier = installationDurabilityTier(tile);
        int alpha = spec.trenchAlpha(tier);
        if (kind == 2) {
            if (tier > 0) drawCell(c, 12, 0f, 2f, 44f, Math.round(alpha * 0.35f), 0f);
            drawCell(c, spec.trenchCell(tier, 2), 0f, -2f, 43f, alpha, 0f);
        } else if (kind == 1) {
            int glacis = mixColor(soil, spec.trenchBermColor, 0.35f);
            cutPaint.setColor(glacis);
            cutPaint.setAlpha(Math.round(alpha * 0.35f));
            cutPaint.setStrokeWidth(7f);
            c.drawLine(-13f, 3f, 13f, -1f, cutPaint);
            drawCell(c, spec.trenchCell(tier, 1), 0f, 1f, 37f, alpha, 0f);
        } else if (kind == 0) {
            int sandCell = spec.trenchCell(tier, 0);
            if (mask == 0) {
                drawCell(c, sandCell, 0f, 5f, 35f, alpha, 0f);
            } else {
                float offX = 0f, offY = 8f;
                if ((mask & (1 << 0)) != 0 && (mask & (1 << 3)) == 0) offX = -5f;
                else if ((mask & (1 << 3)) != 0 && (mask & (1 << 0)) == 0) offX = 5f;
                if ((mask & ((1 << 1) | (1 << 2))) != 0) offY = -8.5f;
                drawCell(c, sandCell, offX, offY, 33f, alpha, 0f);
            }
        }
    }
}
