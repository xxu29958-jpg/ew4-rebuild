package org.ew4.rebuild;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.RectF;

/**
 * Reusable decal & tier overlay renderer driven by v25-decals.png and
 * v25-settlement-tiers.png without per-tile bitmap allocations.
 */
final class UniversalDecals {
    private static final int CELL = 128;

    private final Bitmap decalSheet;
    private final Bitmap tierSheet;
    private final ArtInterfaces spec;
    private final Paint brush = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Rect src = new Rect();
    private final RectF dst = new RectF();

    UniversalDecals(Bitmap decalSheet, Bitmap tierSheet, ArtInterfaces spec) {
        this.decalSheet = decalSheet;
        this.tierSheet = tierSheet;
        this.spec = spec;
    }

    private void drawCell(Canvas c, Bitmap sheet, int cell, float cx, float cy, float w, float h, int alpha) {
        if (sheet == null || cell < 0 || alpha <= 0) return;
        int col = cell % 4, row = cell / 4;
        src.set(col * CELL, row * CELL, (col + 1) * CELL, (row + 1) * CELL);
        dst.set(cx - w * 0.5f, cy - h * 0.5f, cx + w * 0.5f, cy + h * 0.5f);
        brush.setAlpha(Math.max(0, Math.min(255, alpha)));
        c.drawBitmap(sheet, src, dst, brush);
    }

    /** Unified NW-315 light cast shadow toward SE (+3.0, +4.5) at 38% (alpha=97) opacity. */
    void drawContactShadow(Canvas c, float cx, float cy, float widthPx, float heightPx, int alphaOverride) {
        int alpha = alphaOverride >= 0 ? alphaOverride : spec.shadowAlpha;
        drawCell(c, decalSheet, spec.decalCell("contact_shadow_soft"),
                 cx + spec.shadowOffsetX, cy + spec.shadowOffsetY, widthPx, heightPx, alpha);
    }

    /** L2 recessed earth / masonry base shadow beneath settlements. */
    void drawFoundationDarkening(Canvas c, float spanPx) {
        drawCell(c, decalSheet, spec.decalCell("foundation_darkening"),
                 0f, 3f, spanPx, spanPx * 0.58f, spec.foundationDarkeningAlpha);
    }

    /** L2 crater / scorched earth decals driven by authoritative C++ battlefield scars or active fire. */
    void drawScarsL2(Canvas c, int[] tile) {
        int scars = tile.length > 35 ? tile[35] : 0;
        boolean fire = tile[14] > 0;
        if ((scars & 2) != 0 || fire) {
            drawCell(c, decalSheet, spec.decalCell((scars & 1) != 0 ? "scorch_craters_multi" : "scorched_earth"),
                     0f, 2f, 44f, 30f, 220);
        } else if ((scars & 1) != 0) {
            drawCell(c, decalSheet, spec.decalCell("crater_single"), 4f, 6f, 34f, 22f, 215);
        }
    }

    /** L4 culture-specific structured plinth underneath city/port body. */
    void drawPlinthL4(Canvas c, ArtInterfaces.CultureSpec culture, float scale) {
        int cell = culture == null ? 3 : culture.plinthCell;
        drawCell(c, tierSheet, cell, 0f, 6f * scale, 44f * scale, 26f * scale, 225);
    }

    /** L4 3-tier prosperity courtyard extensions (depressed / standard / thriving). */
    void drawProsperityOutskirtsL4(Canvas c, int prosperityTier, float scale) {
        int t = Math.max(0, Math.min(2, prosperityTier));
        int cell = spec.prosperityCell(t);
        int alpha = spec.prosperityOutskirtsAlpha(t);
        drawCell(c, tierSheet, cell, 0f, -1f * scale, 48f * scale, 46f * scale, alpha);
    }

    /** L4 shore-normal aligned pier (pier reach strictly <= 19px / <= 30% sea hex). */
    void drawShorePierL4(Canvas c, float nx, float ny, boolean timberJetty, float reachPx) {
        float clampedReach = Math.min(spec.maxPierReach, Math.max(10f, reachPx));
        float angleDeg = (float) Math.toDegrees(Math.atan2(ny, nx));
        float span = clampedReach * (128f / 38f);
        int cell = timberJetty ? 9 : 8;
        int save = c.save();
        c.translate(nx * 6f, ny * 6f + 6f);
        c.rotate(angleDeg);
        drawCell(c, tierSheet, cell, 0f, 0f, span, span, 248);
        c.restoreToCount(save);
    }

    /** L5 structural damage cracks, rubble & smoke/fire over settlement/damaged buildings. */
    void drawBuildingDamageL5(Canvas c, int durabilityTier, boolean onFire) {
        int[] cells = spec.settlementDamage(durabilityTier);
        if (cells[2] >= 0) {
            drawCell(c, decalSheet, cells[2], 0f, 4f, 48f, 38f, 245);
        }
        if (cells[0] >= 0) {
            drawCell(c, decalSheet, cells[0], 0f, -8f, 42f, 42f, 235);
        }
        if (onFire) {
            drawCell(c, decalSheet, spec.decalCell("smoke_fire_plume"), 2f, -14f, 42f, 42f, 240);
        } else if (cells[1] >= 0) {
            drawCell(c, decalSheet, cells[1], 3f, -15f, 38f, 38f, 210);
        }
    }

    void drawDecalCell(Canvas c, int cell, float cx, float cy, float sizePx, int alpha) {
        drawCell(c, decalSheet, cell, cx, cy, sizePx, sizePx, alpha);
    }

    /** L6 fresh muster tents seated in right courtyard skirt away from centered unit & palace roof. */
    void drawMusterCampL6(Canvas c) {
        drawCell(c, decalSheet, spec.decalCell("muster_camp_tents"), 14f, 7f, 26f, 26f, 225);
    }

    /** Zero-allocation gentle breathing smoke & ember drift over burning or battered cities. */
    void drawLiveBattleSmoke(Canvas c, int durabilityTier, boolean onFire, long elapsedMs, int tileId) {
        if (!onFire && durabilityTier >= 2) return;
        float phase = (float) ((elapsedMs * 0.0022) + (tileId * 1.37));
        float dx = (float) Math.sin(phase) * 2.2f;
        float dy = -(float) ((elapsedMs * 0.004 + (tileId * 17)) % 7) * 0.65f;
        int pulseAlpha = onFire ? 155 + Math.round(55f * (float) Math.sin(phase * 1.7f)) : 105;
        int cell = onFire ? spec.decalCell("smoke_fire_plume") : spec.decalCell("smoke_plume_light");
        drawCell(c, decalSheet, cell, 3f + dx, -15f + dy, onFire ? 34f : 30f, onFire ? 34f : 30f, pulseAlpha);
    }
}
