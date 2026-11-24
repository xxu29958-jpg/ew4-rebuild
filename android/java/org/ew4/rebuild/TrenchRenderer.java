package org.ew4.rebuild;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import android.util.SparseArray;
import java.util.NavigableMap;

/**
 * Dynamic 1805 fieldworks & directional breastwork renderer:
 * - L3 bakes the omnidirectional recessed duckboard fighting bay & hex-clipped sapper corridors.
 * - Layer 6 dynamically renders directional 3D-oblique sandbag breastworks, abatis stakes, and
 *   embrasure gun redoubts oriented toward the latest incoming attack vector (or nearest enemy
 *   threat before contact), depth-split into back-rim (behind defender) and front-rim (shielding
 *   defender's lower legs) passes.
 */
final class TrenchRenderer {
    private static final int CELL = 128;
    private static final float OBLIQUE_Y = 0.64f;
    private static final float SPLIT_SIN = 0.04f;

    private static final float[] BAG_LOWER_INTACT = {-52f, -26f, 0f, 26f, 52f};
    private static final float[] BAG_UPPER_INTACT = {-39f, -13f, 13f, 39f};
    private static final float[] BAG_LOWER_DAMAGED = {-52f, -25f, 25f, 52f};
    private static final float[] BAG_UPPER_DAMAGED = {-39f, 39f};
    private static final float[] BAG_LOWER_RUINED = {-42f, 42f};

    private static final float[] STAKE_INTACT = {-50f, -30f, -10f, 10f, 30f, 50f};
    private static final float[] STAKE_DAMAGED = {-46f, -22f, 22f, 46f};
    private static final float[] STAKE_RUINED = {-36f, 36f};

    private static final float[] REDOUBT_CHEEK_BAGS_INTACT = {-56f, -34f, 34f, 56f};
    private static final float[] REDOUBT_CHEEK_BAGS_DAMAGED = {-50f, 50f};

    private final Bitmap sheet;
    private final ArtInterfaces spec;
    private final Paint cutPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint spritePaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Path hexClip = new Path();
    private final Path neckPath = new Path();
    private final Path bermLitPath = new Path();
    private final Path bermShdPath = new Path();
    private final Path pennantPath = new Path();
    private final Path spikePath = new Path();
    private final Rect src = new Rect();
    private final RectF dst = new RectF();
    private final RectF bagRect = new RectF();
    private final float[] sortAlpha = new float[12];
    private final float[] sortY = new float[12];
    private final int[] sortCourse = new int[12];
    private final boolean[] sortBurnt = new boolean[12];

    TrenchRenderer(Bitmap sheet, ArtInterfaces spec) {
        this.sheet = sheet;
        this.spec = spec;
        cutPaint.setStyle(Paint.Style.STROKE);
        cutPaint.setStrokeCap(Paint.Cap.BUTT);
        cutPaint.setStrokeJoin(Paint.Join.ROUND);
        fillPaint.setStyle(Paint.Style.FILL);
    }

    static boolean isConnectedFort(int kind) {
        return kind == 0 || kind == 2;
    }

    static float groundAngle(float dx, float dy) {
        return (float) Math.atan2(dy / OBLIQUE_Y, dx);
    }

    static float groundAngleBetween(int fromTile, int toTile, int width) {
        float dx = BattlefieldArt.worldX(toTile, width) - BattlefieldArt.worldX(fromTile, width);
        float dy = BattlefieldArt.worldY(toTile, width) - BattlefieldArt.worldY(fromTile, width);
        return groundAngle(dx, dy);
    }

    static float slerpAngle(float fromRad, float toRad, float t) {
        float u = Math.max(0f, Math.min(1f, t));
        u = 1f - (1f - u) * (1f - u) * (1f - u);
        float diff = toRad - fromRad;
        while (diff > (float) Math.PI) diff -= (float) (Math.PI * 2.0);
        while (diff < -(float) Math.PI) diff += (float) (Math.PI * 2.0);
        return fromRad + diff * u;
    }

    /**
     * Resolves the active defense azimuth (ground-plane radians):
     * 1. Exact incoming attack bearing if this fortification has been attacked (with smooth pivot).
     * 2. Nearest hostile unit vector within 4 hexes (weighted 1/d^3 so imminent attackers dominate).
     * 3. Nearest hostile territory frontline vector + outward bias from friendly trench line.
     */
    static float resolveDefenseAngle(int[] tile, NavigableMap<Integer, int[]> tiles, int width,
                                     SparseArray<Float> attackedAngles,
                                     SparseArray<Float> animFromAngles,
                                     SparseArray<Long> animStartMs,
                                     long nowUptimeMs) {
        int id = tile[0];
        if (attackedAngles != null) {
            Float hitPhi = attackedAngles.get(id);
            if (hitPhi != null) {
                if (animFromAngles != null && animStartMs != null) {
                    Float prev = animFromAngles.get(id);
                    Long t0 = animStartMs.get(id);
                    if (prev != null && t0 != null) {
                        long dt = nowUptimeMs - t0;
                        if (dt >= 0L && dt < 380L) {
                            return slerpAngle(prev, hitPhi, dt / 380f);
                        }
                    }
                }
                return hitPhi;
            }
        }
        if (tiles == null || width <= 0) return (float) (Math.PI * 0.5);

        float tx = BattlefieldArt.worldX(id, width);
        float ty = BattlefieldArt.worldY(id, width);
        int owner = tile[2];
        int group = tile[3];
        int row = id / width;
        int col = id % width;

        float unitVx = 0f, unitVy = 0f;
        float terrVx = 0f, terrVy = 0f;
        for (int dr = -4; dr <= 4; dr++) {
            int nr = row + dr;
            if (nr < 0) continue;
            for (int dc = -4; dc <= 4; dc++) {
                if (dr == 0 && dc == 0) continue;
                int nc = col + dc;
                if (nc < 0 || nc >= width) continue;
                int nid = nr * width + nc;
                int[] other = tiles.get(nid);
                if (other == null) continue;
                float dx = BattlefieldArt.worldX(nid, width) - tx;
                float dy = BattlefieldArt.worldY(nid, width) - ty;
                float distSq = dx * dx + dy * dy;
                if (distSq > 235f * 235f || distSq < 1f) continue;
                float gdy = dy / OBLIQUE_Y;
                if (other[4] >= 0 && other[3] != group && other[2] != owner) {
                    float w = 12000f / (distSq * (float) Math.sqrt(distSq));
                    unitVx += dx * w;
                    unitVy += gdy * w;
                } else if (other[1] != 1 && other[2] >= 0 && other[2] != owner && other[3] != group) {
                    float w = 80f / (distSq + 120f);
                    terrVx += dx * w;
                    terrVy += gdy * w;
                }
            }
        }
        if (Math.hypot(unitVx, unitVy) > 1e-3f) {
            return (float) Math.atan2(unitVy, unitVx);
        }
        if (Math.hypot(terrVx, terrVy) > 1e-3f) {
            return (float) Math.atan2(terrVy, terrVx);
        }
        return (float) (Math.PI * 0.5);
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

    void drawL3(Canvas c, int[] tile, int mask) {
        drawL3(c, tile, mask, spec.trenchBermColor, 0);
    }

    void drawL3(Canvas c, int[] tile, int mask, int soil) {
        drawL3(c, tile, mask, soil, 0);
    }

    /** L3 omnidirectional recessed fighting bay & seamless hex-clipped sapper communication trenches. */
    void drawL3(Canvas c, int[] tile, int mask, int soil, int ownerColor) {
        int kind = tile[26];
        if (kind < 0) return;
        int tier = installationDurabilityTier(tile);
        int alpha = spec.trenchAlpha(tier);
        float wf = tier == 2 ? 1.0f : tier == 1 ? 0.88f : 0.72f;

        if (!isConnectedFort(kind)) {
            drawCell(c, tier == 0 ? 15 : 12, 0f, 2.4f, 38f, Math.round(alpha * 0.42f), 0f);
            return;
        }

        int glacisCol = mixColor(soil, spec.trenchBermColor, 0.46f);
        int slopeShade = mixColor(soil, 0xff56442f, 0.56f);
        int sunlitCrest = mixColor(soil, 0xffe2ce9c, 0.48f);
        int revetStep = mixColor(soil, spec.trenchShadowColor, 0.84f);
        int floorCol = mixColor(soil, spec.trenchFloorColor, 0.82f);

        if (mask != 0) {
            int clipSave = c.save();
            BattlefieldBackground.tileShape(hexClip, 0f, 0f);
            c.clipPath(hexClip);

            neckPath.rewind();
            bermLitPath.rewind();
            bermShdPath.rewind();
            for (int bit = 0; bit < 6; bit++) {
                if ((mask & (1 << bit)) == 0) continue;
                float mx = spec.edgeMx[bit];
                float my = spec.edgeMy[bit];
                float len = Math.max(1f, (float) Math.hypot(mx, my));
                float ux = mx / len, uy = my / len;
                float nx = -uy, ny = ux;
                float sx = mx * 0.24f, sy = my * 0.24f + 1.0f;
                float ex = mx + ux * 2.0f, ey = my + uy * 2.0f;
                float sign = ((tile[0] ^ bit) & 1) == 0 ? 1f : -1f;
                float midX = mx * 0.62f + nx * sign * 1.5f;
                float midY = my * 0.62f + 0.4f + ny * sign * 1.2f;

                neckPath.moveTo(sx, sy);
                neckPath.lineTo(midX, midY);
                neckPath.lineTo(ex, ey);

                float bOff = 3.2f * wf;
                boolean sideAIsNW = (nx + ny) < 0f;
                Path litP = sideAIsNW ? bermLitPath : bermShdPath;
                Path shdP = sideAIsNW ? bermShdPath : bermLitPath;
                litP.moveTo(sx + nx * bOff, sy + ny * bOff);
                litP.lineTo(midX + nx * bOff, midY + ny * bOff);
                litP.lineTo(ex + nx * bOff, ey + ny * bOff);

                shdP.moveTo(sx - nx * bOff, sy - ny * bOff);
                shdP.lineTo(midX - nx * bOff, midY - ny * bOff);
                shdP.lineTo(ex - nx * bOff, ey - ny * bOff);
            }

            cutPaint.setStrokeCap(Paint.Cap.ROUND);
            cutPaint.setColor(glacisCol);
            cutPaint.setAlpha(Math.round(alpha * 0.50f));
            cutPaint.setStrokeWidth(11.5f * wf);
            c.drawPath(neckPath, cutPaint);

            cutPaint.setStrokeCap(Paint.Cap.BUTT);
            cutPaint.setColor(slopeShade);
            cutPaint.setAlpha(tier == 0 ? 185 : 245);
            cutPaint.setStrokeWidth(2.6f * wf);
            c.drawPath(bermShdPath, cutPaint);

            cutPaint.setColor(sunlitCrest);
            cutPaint.setAlpha(tier == 0 ? 185 : 245);
            cutPaint.setStrokeWidth(2.4f * wf);
            c.drawPath(bermLitPath, cutPaint);

            cutPaint.setColor(revetStep);
            cutPaint.setAlpha(tier == 0 ? 190 : 255);
            cutPaint.setStrokeWidth(4.8f * wf);
            c.drawPath(neckPath, cutPaint);

            cutPaint.setColor(floorCol);
            cutPaint.setAlpha(tier == 0 ? 190 : 255);
            cutPaint.setStrokeWidth(3.2f * wf);
            c.drawPath(neckPath, cutPaint);

            c.restoreToCount(clipSave);
        }

        int hubCell = tier == 2 ? 0 : tier == 1 ? 10 : 11;
        drawCell(c, hubCell, 0f, 1.2f, kind == 2 ? 44f : 40f, alpha, 0f);
    }

    /**
     * Draws directional 3D-oblique sandbag breastworks, abatis stakes, or cannon-embrasure redoubts
     * centered at ground-plane azimuth {@code phiRad}.
     */
    void drawDirectionalParapet(Canvas c, int[] tile, int soil, float phiRad,
                                boolean drawBack, boolean drawFront, int ownerColor) {
        int kind = tile[26];
        if (kind < 0 || (!drawBack && !drawFront)) return;
        int tier = installationDurabilityTier(tile);
        float rx = kind == 2 ? 14.0f : 12.6f;
        float ry = rx * OBLIQUE_Y;
        float pitCy = 1.4f;

        if (drawBack && tile[4] < 0 && ownerColor != 0) {
            float rearA = phiRad + (float) Math.PI;
            float px = (float) Math.cos(rearA) * (rx * 0.80f);
            float py = pitCy + (float) Math.sin(rearA) * (ry * 0.80f) - 1.2f;
            drawOwnerPennant(c, px, py, ownerColor, tier);
        }

        if (kind == 0) {
            drawBermArc(c, phiRad, -64f, 64f, rx + 1.0f, ry + 0.65f, pitCy, soil, tier, 5.2f, drawBack, drawFront);
            drawRetainingStakes(c, phiRad, rx - 1.0f, ry - 0.65f, pitCy, tier, drawBack, drawFront);
            drawSandbagCourses(c, tile[0], phiRad, rx, ry, pitCy, tier, false, drawBack, drawFront);
        } else if (kind == 1) {
            drawBermArc(c, phiRad, -56f, 56f, rx, ry, pitCy, soil, tier, 3.8f, drawBack, drawFront);
            drawAbatisStakes(c, phiRad, rx, ry, pitCy, tier, drawBack, drawFront);
        } else if (kind == 2) {
            float cheekThick = tier == 0 ? 5.2f : 7.4f;
            drawBermArc(c, phiRad, -74f, -17f, rx + 0.8f, ry + 0.5f, pitCy, soil, tier, cheekThick, drawBack, drawFront);
            drawBermArc(c, phiRad, 17f, 74f, rx + 0.8f, ry + 0.5f, pitCy, soil, tier, cheekThick, drawBack, drawFront);
            drawEmbrasureThroat(c, phiRad, rx, ry, pitCy, soil, tier, drawBack, drawFront);
            drawSandbagCourses(c, tile[0], phiRad, rx + 0.3f, ry + 0.2f, pitCy - 0.4f, tier, true, drawBack, drawFront);
        }
    }

    private void drawBermArc(Canvas c, float phiRad, float degStart, float degEnd,
                             float rx, float ry, float cy0, int soil, int tier, float widthBase,
                             boolean drawBack, boolean drawFront) {
        int steps = 8;
        int glacisToe = mixColor(soil, 0xff6e5b3e, 0.58f);
        int glacisSun = mixColor(soil, 0xffdec792, 0.56f);
        int glacisShade = mixColor(soil, 0xff4c3b28, 0.68f);
        int alphaToe = tier == 0 ? 135 : 195;
        int alphaCrest = tier == 0 ? 160 : 235;

        cutPaint.setStrokeCap(Paint.Cap.ROUND);
        for (int pass = 0; pass < 2; pass++) {
            for (int i = 0; i < steps; i++) {
                float d0 = degStart + (degEnd - degStart) * (i / (float) steps);
                float d1 = degStart + (degEnd - degStart) * ((i + 1) / (float) steps);
                float aMid = phiRad + (float) Math.toRadians((d0 + d1) * 0.5f);
                boolean front = Math.sin(aMid) >= SPLIT_SIN;
                if ((front && !drawFront) || (!front && !drawBack)) continue;

                float a0 = phiRad + (float) Math.toRadians(d0);
                float a1 = phiRad + (float) Math.toRadians(d1);
                float x0 = (float) Math.cos(a0) * rx;
                float y0 = cy0 + (float) Math.sin(a0) * ry;
                float x1 = (float) Math.cos(a1) * rx;
                float y1 = cy0 + (float) Math.sin(a1) * ry;

                if (pass == 0) {
                    cutPaint.setColor(glacisToe);
                    cutPaint.setAlpha(alphaToe);
                    cutPaint.setStrokeWidth(widthBase);
                    c.drawLine(x0, y0 + 0.6f, x1, y1 + 0.6f, cutPaint);
                } else {
                    boolean nwLit = Math.cos(aMid + 2.35f) > -0.1f;
                    cutPaint.setColor(nwLit ? glacisSun : glacisShade);
                    cutPaint.setAlpha(alphaCrest);
                    cutPaint.setStrokeWidth(widthBase * 0.48f);
                    c.drawLine(x0, y0 - 0.5f, x1, y1 - 0.5f, cutPaint);
                }
            }
        }
    }

    private void drawEmbrasureThroat(Canvas c, float phiRad, float rx, float ry, float cy0,
                                     int soil, int tier, boolean drawBack, boolean drawFront) {
        if (tier == 0) return;
        boolean front = Math.sin(phiRad) >= SPLIT_SIN;
        if ((front && !drawFront) || (!front && !drawBack)) return;

        int cheekWall = mixColor(soil, 0xff3f2f1e, 0.78f);
        int sillFloor = mixColor(soil, 0xff624e35, 0.70f);
        cutPaint.setStrokeCap(Paint.Cap.ROUND);

        float aCenter = phiRad;
        float sx0 = (float) Math.cos(aCenter) * (rx - 2.2f);
        float sy0 = cy0 + (float) Math.sin(aCenter) * (ry - 1.4f);
        float sx1 = (float) Math.cos(aCenter) * (rx + 2.8f);
        float sy1 = cy0 + (float) Math.sin(aCenter) * (ry + 1.8f);
        cutPaint.setColor(sillFloor);
        cutPaint.setAlpha(220);
        cutPaint.setStrokeWidth(3.4f);
        c.drawLine(sx0, sy0, sx1, sy1, cutPaint);

        for (float sideDeg : new float[]{-15f, 15f}) {
            float a = phiRad + (float) Math.toRadians(sideDeg);
            float ix = (float) Math.cos(a) * (rx - 1.8f);
            float iy = cy0 + (float) Math.sin(a) * (ry - 1.1f);
            float ox = (float) Math.cos(a) * (rx + 2.6f);
            float oy = cy0 + (float) Math.sin(a) * (ry + 1.6f);
            cutPaint.setColor(cheekWall);
            cutPaint.setAlpha(235);
            cutPaint.setStrokeWidth(1.6f);
            c.drawLine(ix, iy - 0.6f, ox, oy - 0.2f, cutPaint);
        }
    }

    private void drawRetainingStakes(Canvas c, float phiRad, float rx, float ry, float cy0,
                                     int tier, boolean drawBack, boolean drawFront) {
        if (tier == 0) return;
        float[] degs = tier == 2 ? new float[]{-46f, -16f, 16f, 46f} : new float[]{-44f, 44f};
        cutPaint.setStrokeCap(Paint.Cap.ROUND);
        for (float d : degs) {
            float a = phiRad + (float) Math.toRadians(d);
            boolean front = Math.sin(a) >= SPLIT_SIN;
            if ((front && !drawFront) || (!front && !drawBack)) continue;
            float sx = (float) Math.cos(a) * rx;
            float sy = cy0 + (float) Math.sin(a) * ry;
            cutPaint.setColor(0xff3e2c1a);
            cutPaint.setAlpha(240);
            cutPaint.setStrokeWidth(1.35f);
            c.drawLine(sx, sy + 0.8f, sx, sy - 2.6f, cutPaint);
            cutPaint.setColor(0xff9a784e);
            cutPaint.setStrokeWidth(0.55f);
            c.drawLine(sx - 0.25f, sy + 0.5f, sx - 0.25f, sy - 2.5f, cutPaint);
        }
    }

    private void drawSandbagCourses(Canvas c, int seed, float phiRad, float rx, float ry, float cy0,
                                    int tier, boolean redoubtCheeks, boolean drawBack, boolean drawFront) {
        float[] lower;
        float[] upper;
        if (redoubtCheeks) {
            lower = tier == 2 ? REDOUBT_CHEEK_BAGS_INTACT : tier == 1 ? REDOUBT_CHEEK_BAGS_DAMAGED : new float[0];
            upper = tier == 2 ? new float[]{-45f, 45f} : new float[0];
        } else {
            lower = tier == 2 ? BAG_LOWER_INTACT : tier == 1 ? BAG_LOWER_DAMAGED : BAG_LOWER_RUINED;
            upper = tier == 2 ? BAG_UPPER_INTACT : tier == 1 ? BAG_UPPER_DAMAGED : new float[0];
        }

        int n = 0;
        for (int i = 0; i < lower.length; i++) {
            float a = phiRad + (float) Math.toRadians(lower[i]);
            boolean front = Math.sin(a) >= SPLIT_SIN;
            if ((front && !drawFront) || (!front && !drawBack)) continue;
            sortAlpha[n] = a;
            sortY[n] = cy0 + (float) Math.sin(a) * ry;
            sortCourse[n] = 0;
            sortBurnt[n] = tier == 0 || (tier == 1 && Math.abs(lower[i]) < 32f);
            n++;
        }
        for (int i = 0; i < upper.length; i++) {
            float a = phiRad + (float) Math.toRadians(upper[i]);
            boolean front = Math.sin(a) >= SPLIT_SIN;
            if ((front && !drawFront) || (!front && !drawBack)) continue;
            sortAlpha[n] = a;
            sortY[n] = cy0 + (float) Math.sin(a) * ry + 0.05f;
            sortCourse[n] = 1;
            sortBurnt[n] = tier < 2;
            n++;
        }

        for (int i = 1; i < n; i++) {
            float ka = sortAlpha[i], ky = sortY[i];
            int kc = sortCourse[i];
            boolean kb = sortBurnt[i];
            int j = i - 1;
            while (j >= 0 && (sortCourse[j] > kc || (sortCourse[j] == kc && sortY[j] > ky))) {
                sortAlpha[j + 1] = sortAlpha[j];
                sortY[j + 1] = sortY[j];
                sortCourse[j + 1] = sortCourse[j];
                sortBurnt[j + 1] = sortBurnt[j];
                j--;
            }
            sortAlpha[j + 1] = ka;
            sortY[j + 1] = ky;
            sortCourse[j + 1] = kc;
            sortBurnt[j + 1] = kb;
        }

        for (int i = 0; i < n; i++) {
            float a = sortAlpha[i];
            int course = sortCourse[i];
            float bx = (float) Math.cos(a) * rx;
            float by = cy0 + (float) Math.sin(a) * ry - course * 2.05f;
            float tx = -(float) Math.sin(a) * rx;
            float ty = (float) Math.cos(a) * ry;
            float tangSpeed = (float) Math.hypot(tx, ty);
            float bagW = Math.max(5.0f, Math.min(7.8f, tangSpeed * 0.54f));
            float bagH = course == 0 ? 3.1f : 2.85f;
            float deg = (float) Math.toDegrees(Math.atan2(ty, tx));
            while (deg > 90f) deg -= 180f;
            while (deg < -90f) deg += 180f;
            float tiltDeg = Math.max(-46f, Math.min(46f, deg * 0.68f));
            drawSandbagPillow(c, bx, by, bagW, bagH, tiltDeg, (seed + i * 7) & 3, sortBurnt[i]);
        }
    }

    private void drawSandbagPillow(Canvas c, float cx, float cy, float w, float h,
                                   float tiltDeg, int variant, boolean burnt) {
        int save = c.save();
        c.translate(cx, cy);
        c.rotate(tiltDeg);

        float hw = w * 0.5f, hh = h * 0.5f;
        float r = hh * 0.85f;

        // Ground / lower-course contact shadow
        fillPaint.setColor(0x6c19120b);
        bagRect.set(-hw + 0.2f, -hh + 0.65f, hw + 0.4f, hh + 0.75f);
        c.drawRoundRect(bagRect, r, r, fillPaint);

        // Burlap body fill + crisp sepia outline
        int baseCol = burnt ? 0xff77644c
                : (variant == 0 ? 0xffcdb27e : variant == 1 ? 0xffc3a773 : variant == 2 ? 0xffd3b986 : 0xffbca06d);
        int hiCol = burnt ? 0xff968166 : 0xfff0e1b6;

        bagRect.set(-hw, -hh, hw, hh);
        fillPaint.setColor(baseCol);
        c.drawRoundRect(bagRect, r, r, fillPaint);

        // NW sunlit upper bevel
        fillPaint.setColor(hiCol);
        bagRect.set(-hw + 0.55f, -hh + 0.35f, hw - 0.75f, -0.05f);
        c.drawRoundRect(bagRect, r * 0.7f, r * 0.7f, fillPaint);

        // SE lower shade band
        fillPaint.setColor(0x3624180c);
        bagRect.set(-hw + 0.55f, 0.15f, hw - 0.35f, hh - 0.25f);
        c.drawRoundRect(bagRect, r * 0.6f, r * 0.6f, fillPaint);

        // Tied sack waist crease & end-stitching
        cutPaint.setStrokeCap(Paint.Cap.ROUND);
        cutPaint.setColor(0x7848341e);
        cutPaint.setStrokeWidth(0.55f);
        c.drawLine(0f, -hh + 0.45f, 0.15f, hh - 0.45f, cutPaint);

        cutPaint.setColor(0xd83b2b1b);
        cutPaint.setStrokeWidth(0.68f);
        bagRect.set(-hw, -hh, hw, hh);
        c.drawRoundRect(bagRect, r, r, cutPaint);

        c.restoreToCount(save);
    }

    private void drawAbatisStakes(Canvas c, float phiRad, float rx, float ry, float cy0,
                                  int tier, boolean drawBack, boolean drawFront) {
        // Curved anchor beam
        int steps = 6;
        cutPaint.setStrokeCap(Paint.Cap.ROUND);
        for (int i = 0; i < steps; i++) {
            float d0 = -52f + 104f * (i / (float) steps);
            float d1 = -52f + 104f * ((i + 1) / (float) steps);
            float aMid = phiRad + (float) Math.toRadians((d0 + d1) * 0.5f);
            boolean front = Math.sin(aMid) >= SPLIT_SIN;
            if ((front && !drawFront) || (!front && !drawBack)) continue;
            float a0 = phiRad + (float) Math.toRadians(d0);
            float a1 = phiRad + (float) Math.toRadians(d1);
            float x0 = (float) Math.cos(a0) * rx, y0 = cy0 + (float) Math.sin(a0) * ry;
            float x1 = (float) Math.cos(a1) * rx, y1 = cy0 + (float) Math.sin(a1) * ry;
            cutPaint.setColor(0xff4a341e);
            cutPaint.setAlpha(tier == 0 ? 175 : 245);
            cutPaint.setStrokeWidth(2.3f);
            c.drawLine(x0, y0, x1, y1, cutPaint);
            cutPaint.setColor(0xffa98455);
            cutPaint.setStrokeWidth(0.8f);
            c.drawLine(x0, y0 - 0.45f, x1, y1 - 0.45f, cutPaint);
        }

        float[] stakes = tier == 2 ? STAKE_INTACT : tier == 1 ? STAKE_DAMAGED : STAKE_RUINED;
        float outLen = tier == 0 ? 3.2f : 5.2f;
        float lift = tier == 0 ? 1.4f : 2.8f;
        for (float d : stakes) {
            float a = phiRad + (float) Math.toRadians(d);
            boolean front = Math.sin(a) >= SPLIT_SIN;
            if ((front && !drawFront) || (!front && !drawBack)) continue;

            float bx = (float) Math.cos(a) * (rx - 0.8f);
            float by = cy0 + (float) Math.sin(a) * (ry - 0.5f) + 0.5f;
            float ux = (float) Math.cos(a);
            float uy = (float) Math.sin(a) * OBLIQUE_Y;
            float tx = bx + ux * outLen;
            float ty = by + uy * outLen - lift;

            // Ground shadow
            cutPaint.setColor(0x5518120b);
            cutPaint.setStrokeWidth(1.5f);
            c.drawLine(bx, by + 0.6f, bx + ux * outLen, by + uy * outLen + 0.6f, cutPaint);

            // Sharpened oak stake
            cutPaint.setColor(0xff4d3620);
            cutPaint.setAlpha(250);
            cutPaint.setStrokeWidth(1.55f);
            c.drawLine(bx, by, tx, ty, cutPaint);
            cutPaint.setColor(0xffcfa670);
            cutPaint.setStrokeWidth(0.55f);
            c.drawLine(bx - 0.2f, by - 0.2f, tx - 0.2f, ty - 0.2f, cutPaint);

            if (tier > 0) {
                float dx = tx - bx, dy = ty - by;
                float l = Math.max(0.5f, (float) Math.hypot(dx, dy));
                float sx = dx / l, sy = dy / l;
                spikePath.rewind();
                spikePath.moveTo(tx + sx * 1.4f, ty + sy * 1.4f);
                spikePath.lineTo(tx - sx * 0.8f - sy * 0.7f, ty - sy * 0.8f + sx * 0.7f);
                spikePath.lineTo(tx - sx * 0.8f + sy * 0.7f, ty - sy * 0.8f - sx * 0.7f);
                spikePath.close();
                fillPaint.setColor(0xffd4dde2);
                c.drawPath(spikePath, fillPaint);
            }
        }
    }

    private void drawOwnerPennant(Canvas c, float px, float py, int ownerColor, int tier) {
        cutPaint.setStrokeCap(Paint.Cap.ROUND);
        cutPaint.setColor(0xff3a2918);
        cutPaint.setAlpha(235);
        cutPaint.setStrokeWidth(1.2f);
        c.drawLine(px, py + 4.5f, px - 0.8f, py - 5.8f, cutPaint);

        pennantPath.rewind();
        pennantPath.moveTo(px - 0.6f, py - 5.5f);
        pennantPath.lineTo(px + 6.2f, py - 4.3f);
        pennantPath.lineTo(px + 4.4f, py - 2.9f);
        pennantPath.lineTo(px + 6.2f, py - 1.5f);
        pennantPath.lineTo(px - 0.5f, py - 2.0f);
        pennantPath.close();

        fillPaint.setColor(ownerColor | 0xff000000);
        c.drawPath(pennantPath, fillPaint);
        cutPaint.setColor(0xd8ebd296);
        cutPaint.setStrokeWidth(0.55f);
        c.drawPath(pennantPath, cutPaint);

        if (tier < 2) {
            fillPaint.setColor(0xdd141a1e);
            c.drawCircle(px + 2.6f, py + 2.8f, 2.0f, fillPaint);
            fillPaint.setColor(tier == 1 ? 0xffe6a93e : 0xffde5448);
            c.drawCircle(px + 2.6f, py + 2.8f, 1.35f, fillPaint);
        }
    }

    void drawL5(Canvas c, int[] tile, int mask) {
    }

    void drawL5(Canvas c, int[] tile, int mask, int soil) {
    }

    void drawForegroundParapet(Canvas c, int[] tile, int mask, int soil) {
        drawDirectionalParapet(c, tile, soil, (float) (Math.PI * 0.5), false, true, 0);
    }
}
