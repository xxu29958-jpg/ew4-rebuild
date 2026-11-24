package org.ew4.rebuild;

import android.graphics.Canvas;
import android.graphics.DashPathEffect;
import android.graphics.Paint;
import android.graphics.PathEffect;
import android.graphics.Rect;
import android.graphics.RectF;
import java.util.Map;
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * Zoom-tiered public theater overlay:
 * - Global (< 0.72x): national support posture & strategic hegemony objectives
 * - Theater (0.72x .. 1.32x): friendly directives, committed/in-transit/arrived reserves, disrupted facilities
 * - Close tactical (>= 1.32x): overlays converge out cleanly so hexes and units stay uncluttered
 * - Optional toggleable tactical lens: connected trench spines, city durability/prosperity micro-bars & isolation alerts
 */
final class TheaterOverlay {
    static final float GLOBAL_THRESHOLD = 0.72f;
    static final float TACTICAL_THRESHOLD = 1.32f;
    private static final int[] EVEN_DX = {1, 0, -1, -1, -1, 0};
    private static final int[] ODD_DX = {1, 1, 0, -1, 0, 1};
    private static final int[] DY = {0, 1, 1, 0, -1, -1};

    private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint text = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG | Paint.LINEAR_TEXT_FLAG);
    private final PathEffect dashed = new DashPathEffect(new float[]{8f, 6f}, 0f);
    private final PathEffect march = new DashPathEffect(new float[]{12f, 5f}, 0f);
    private final Rect clipBounds = new Rect();
    private final RectF microBar = new RectF();
    private final android.graphics.Path diamond = new android.graphics.Path();
    private final android.graphics.Path shieldEdges = new android.graphics.Path();
    private boolean tacticalLens = false;

    TheaterOverlay() {
        text.setTypeface(FieldTypography.SANS_BOLD);
        text.setFontFeatureSettings("tnum");
    }

    void toggleLens() {
        tacticalLens = !tacticalLens;
    }

    boolean isLensActive() {
        return tacticalLens;
    }

    static String zoomTier(float zoom) {
        if (zoom < GLOBAL_THRESHOLD) return "总览";
        if (zoom < TACTICAL_THRESHOLD) return "战区";
        return "近景";
    }

    void draw(Canvas canvas, JSONObject snapshot, Map<Integer, int[]> tiles, int width, float zoom) {
        if (snapshot == null || snapshot.has("tutorial") || width <= 0) return;

        if (snapshot.optBoolean("cityIndustry") && zoom < TACTICAL_THRESHOLD) {
            float theaterAlpha = zoom <= 1.16f ? 1f : Math.max(0f, (TACTICAL_THRESHOLD - zoom) / (TACTICAL_THRESHOLD - 1.16f));
            float globalAlpha = zoom < GLOBAL_THRESHOLD ? 1f : Math.max(0f, (0.88f - zoom) / (0.88f - GLOBAL_THRESHOLD));
            if (theaterAlpha > 0.02f) {
                drawTheaterLayer(canvas, snapshot, tiles, width, zoom, theaterAlpha, globalAlpha);
            }
        }
        if (tacticalLens && snapshot.optBoolean("dynamicBattlefield")) {
            drawTacticalLens(canvas, snapshot, tiles, width, zoom);
        }
    }

    private void drawTheaterLayer(Canvas canvas, JSONObject snapshot, Map<Integer, int[]> tiles,
                                  int width, float zoom, float theaterAlpha, float globalAlpha) {

        int playerCountry = snapshot.optInt("playerCountry", -1);
        int playerGroup = snapshot.optInt("playerGroup", -1);

        // 1. Hegemony strategic city rings (visible across Global & Theater tiers).
        JSONObject hegemony = snapshot.optJSONObject("hegemony");
        if (hegemony != null) {
            JSONArray reqTiles = hegemony.optJSONArray("tiles");
            for (int i = 0; reqTiles != null && i < reqTiles.length(); ++i) {
                int tileId = reqTiles.optInt(i, -1);
                int[] t = tiles.get(tileId);
                if (t == null) continue;
                float px = BattlefieldArt.worldX(tileId, width);
                float py = BattlefieldArt.worldY(tileId, width);
                boolean mine = BattlefieldArt.side(t, false, playerCountry, playerGroup) <= 1;
                stroke.setStyle(Paint.Style.STROKE);
                stroke.setStrokeWidth(zoom < GLOBAL_THRESHOLD ? 3.2f : 2.2f);
                stroke.setPathEffect(mine ? null : dashed);
                stroke.setColor(mine ? 0xffe4be5a : 0xffd25b4a);
                stroke.setAlpha(Math.round((mine ? 210 : 200) * theaterAlpha));
                float radius = zoom < GLOBAL_THRESHOLD ? 26f : 22f;
                canvas.drawCircle(px, py, radius, stroke);
            }
            stroke.setPathEffect(null);
        }

        // 2. Friendly/allied theater directives (committed vs in-transit vs arrived).
        JSONArray directives = snapshot.optJSONArray("friendlyDirectives");
        for (int i = 0; directives != null && i < directives.length(); ++i) {
            JSONObject d = directives.optJSONObject(i);
            if (d == null) continue;
            int centerTile = d.optInt("centerTile", -1);
            int targetTile = d.optInt("target", -1);
            JSONArray reserves = d.optJSONArray("reserves");
            int dest = targetTile >= 0 ? targetTile : centerTile;
            if (dest < 0) continue;
            boolean deployed = false;
            for (int j = 0; reserves != null && j < reserves.length(); ++j) {
                JSONObject reserve = reserves.optJSONObject(j);
                if (reserve == null) continue;
                int tile = reserve.optInt("tile", -1);
                if (!tiles.containsKey(tile)) continue;
                String status = reserve.optString("status");
                if ("in_transit".equals(status)) {
                    drawArrow(canvas, width, tile, dest, 0xffd98a2b, Math.round(215 * theaterAlpha), true);
                    if (zoom < 1.15f) {
                        drawBadge(canvas, BattlefieldArt.worldX(tile, width), BattlefieldArt.worldY(tile, width) - 24f,
                                "预备队在途", 0xff704314, Math.round(220 * theaterAlpha));
                    }
                    deployed = true;
                } else if ("arrived".equals(status)) {
                    stroke.setStyle(Paint.Style.STROKE);
                    stroke.setStrokeWidth(2.4f);
                    stroke.setPathEffect(null);
                    stroke.setColor(0xff4fa58f);
                    stroke.setAlpha(Math.round(200 * theaterAlpha));
                    canvas.drawCircle(BattlefieldArt.worldX(tile, width), BattlefieldArt.worldY(tile, width), 20f, stroke);
                    deployed = true;
                }
            }
            if (!deployed && centerTile >= 0 && centerTile != dest) {
                drawArrow(canvas, width, centerTile, dest, 0xff467a99, Math.round(150 * theaterAlpha), true);
            }
        }

        // 3. Disrupted industrial facilities (friendly only).
        JSONArray disrupted = snapshot.optJSONArray("disruptedTiles");
        for (int i = 0; disrupted != null && i < disrupted.length(); ++i) {
            int tileId = disrupted.optInt(i, -1);
            if (!tiles.containsKey(tileId)) continue;
            float px = BattlefieldArt.worldX(tileId, width);
            float py = BattlefieldArt.worldY(tileId, width);
            stroke.setStyle(Paint.Style.STROKE);
            stroke.setStrokeWidth(2.2f);
            stroke.setPathEffect(dashed);
            stroke.setColor(0xffe07b39);
            stroke.setAlpha(Math.round(210 * theaterAlpha));
            canvas.drawCircle(px, py, 16f, stroke);
        }
        stroke.setPathEffect(null);

        // 4. National support priority badges at Global Overview zoom.
        if (globalAlpha > 0.05f) {
            JSONArray supports = snapshot.optJSONArray("supportSectors");
            for (int i = 0; supports != null && i < supports.length(); ++i) {
                JSONObject sup = supports.optJSONObject(i);
                if (sup == null) continue;
                int tileId = sup.optInt("centerTile", -1);
                if (!tiles.containsKey(tileId)) continue;
                float px = BattlefieldArt.worldX(tileId, width);
                float py = BattlefieldArt.worldY(tileId, width);
                int cId = sup.optInt("country", -1);
                String tag = (cId == playerCountry ? "国家主重点·" : "盟邦重点·") + sup.optString("countryName");
                drawBadge(canvas, px, py - 28f, tag, cId == playerCountry ? 0xff204766 : 0xff3b5f49,
                        Math.round(230 * globalAlpha));
            }
        }
    }

    private void drawArrow(Canvas canvas, int width, int fromTile, int toTile, int color, int alpha, boolean dashedLine) {
        if (fromTile < 0 || toTile < 0 || fromTile == toTile || alpha <= 5) return;
        float fx = BattlefieldArt.worldX(fromTile, width);
        float fy = BattlefieldArt.worldY(fromTile, width);
        float tx = BattlefieldArt.worldX(toTile, width);
        float ty = BattlefieldArt.worldY(toTile, width);
        float dx = tx - fx, dy = ty - fy;
        float len = (float) Math.hypot(dx, dy);
        if (len < 12f) return;

        stroke.setStyle(Paint.Style.STROKE);
        stroke.setStrokeWidth(2.6f);
        stroke.setColor(color);
        stroke.setAlpha(alpha);
        stroke.setPathEffect(dashedLine ? march : null);
        canvas.drawLine(fx, fy, tx, ty, stroke);
        stroke.setPathEffect(null);

        float ux = dx / len, uy = dy / len;
        float ax = tx - ux * 10f, ay = ty - uy * 10f;
        canvas.drawLine(tx, ty, ax - uy * 5f, ay + ux * 5f, stroke);
        canvas.drawLine(tx, ty, ax + uy * 5f, ay - ux * 5f, stroke);
    }

    private void drawBadge(Canvas canvas, float cx, float cy, String label, int bgColor, int alpha) {
        if (label.isEmpty() || alpha <= 5) return;
        text.setTextSize(11.5f);
        text.setTextAlign(Paint.Align.CENTER);
        float w = text.measureText(label) + 12f;
        fill.setStyle(Paint.Style.FILL);
        fill.setColor(bgColor);
        fill.setAlpha(alpha);
        canvas.drawRoundRect(cx - w / 2f, cy - 11f, cx + w / 2f, cy + 4f, 3f, 3f, fill);
        stroke.setStyle(Paint.Style.STROKE);
        stroke.setPathEffect(null);
        stroke.setStrokeWidth(1f);
        stroke.setColor(FieldChrome.BRASS);
        stroke.setAlpha(alpha);
        canvas.drawRoundRect(cx - w / 2f, cy - 11f, cx + w / 2f, cy + 4f, 3f, 3f, stroke);
        text.setColor(FieldChrome.PAPER);
        text.setAlpha(alpha);
        canvas.drawText(label, cx, cy, text);
    }

    private void drawTacticalLens(Canvas canvas, JSONObject snapshot, Map<Integer, int[]> tiles, int width, float zoom) {
        canvas.getClipBounds(clipBounds);
        int left = Math.max(0, Math.floorDiv(clipBounds.left, 64) - 1);
        int right = Math.min(width - 1, Math.floorDiv(clipBounds.right, 64) + 2);
        int top = Math.max(0, Math.floorDiv(clipBounds.top, 54) - 1);
        int bottom = Math.floorDiv(clipBounds.bottom, 54) + 2;

        stroke.setStyle(Paint.Style.STROKE);
        stroke.setPathEffect(null);
        stroke.setStrokeCap(Paint.Cap.ROUND);
        for (int r = top; r <= bottom; ++r) {
            int[] dx = (r & 1) == 0 ? EVEN_DX : ODD_DX;
            for (int c = left; c <= right; ++c) {
                int tid = r * width + c;
                int[] t = tiles.get(tid);
                if (t == null || t.length <= 37) continue;
                float px = BattlefieldArt.worldX(tid, width);
                float py = BattlefieldArt.worldY(tid, width);
                if (t[26] >= 0 && t[33] > 0 && t[33] < 100 && zoom >= 0.85f) {
                    drawBadge(canvas, px, t[4] >= 0 ? py + 25.5f : py + 14.5f, "工事 " + t[33] + "%", 0xff192629, 220);
                }
                if (t[9] >= 0 && t[9] <= 3) {
                    int dur = Math.max(0, Math.min(100, t[32]));
                    int pros = Math.max(0, Math.min(100, t[37]));
                    float barX = t[4] >= 0 ? (px - 18f) : px;
                    float barY = t[4] >= 0 ? (py + 7.5f) : (py + 9.5f);
                    fill.setStyle(Paint.Style.FILL);
                    fill.setColor(0xd8141a1e);
                    microBar.set(barX - 11f, barY, barX + 11f, barY + 4.8f);
                    canvas.drawRoundRect(microBar, 1.4f, 1.4f, fill);
                    fill.setColor(dur >= 70 ? 0xff5ec97a : dur >= 30 ? 0xffe6a93e : 0xffde5448);
                    microBar.set(barX - 10f, barY + 0.8f, barX - 10f + 20f * (dur / 100f), barY + 2.6f);
                    canvas.drawRect(microBar, fill);
                    fill.setColor(0xff10161a);
                    canvas.drawRect(barX - 10f + 20f * 0.30f - 0.35f, barY + 0.7f, barX - 10f + 20f * 0.30f + 0.35f, barY + 2.7f, fill);
                    canvas.drawRect(barX - 10f + 20f * 0.70f - 0.35f, barY + 0.7f, barX - 10f + 20f * 0.70f + 0.35f, barY + 2.7f, fill);
                    fill.setColor(0xffe8c455);
                    microBar.set(barX - 10f, barY + 2.9f, barX - 10f + 20f * (pros / 100f), barY + 4.2f);
                    canvas.drawRect(microBar, fill);
                }
            }
        }
        JSONObject brief = snapshot.optJSONObject("advisorBrief");
        JSONArray hotspots = brief != null ? brief.optJSONArray("hotspots") : null;
        for (int i = 0; hotspots != null && i < hotspots.length(); ++i) {
            JSONArray hs = hotspots.optJSONArray(i);
            if (hs == null || hs.length() < 3) continue;
            int tid = hs.optInt(0, -1);
            if (!tiles.containsKey(tid)) continue;
            int kind = hs.optInt(1, 1);
            int intensity = Math.max(20, Math.min(100, hs.optInt(2, 50)));
            float px = BattlefieldArt.worldX(tid, width);
            float py = BattlefieldArt.worldY(tid, width);
            if (kind == 1) {
                fill.setStyle(Paint.Style.FILL);
                fill.setColor(0xffff6e40);
                fill.setAlpha(Math.round(16f + intensity * 0.24f));
                canvas.drawCircle(px, py, 18.0f, fill);
                stroke.setStyle(Paint.Style.STROKE);
                stroke.setStrokeWidth(1.8f);
                stroke.setPathEffect(dashed);
                stroke.setColor(0xffff8a5c);
                stroke.setAlpha(Math.round(110f + intensity * 0.9f));
                canvas.drawCircle(px, py, 19.0f, stroke);
                stroke.setPathEffect(null);
            } else if (kind == 2) {
                float r = 6.2f;
                diamond.reset();
                diamond.moveTo(px, py - 24f - r);
                diamond.lineTo(px + r, py - 24f);
                diamond.lineTo(px, py - 24f + r);
                diamond.lineTo(px - r, py - 24f);
                diamond.close();
                fill.setStyle(Paint.Style.FILL);
                fill.setColor(0xe61c2f3c);
                canvas.drawPath(diamond, fill);
                stroke.setStyle(Paint.Style.STROKE);
                stroke.setPathEffect(null);
                stroke.setStrokeWidth(1.1f);
                stroke.setColor(FieldChrome.BRASS);
                canvas.drawPath(diamond, stroke);
                if (zoom >= 0.74f) {
                    drawBadge(canvas, px, py - 32f, "隘口", 0xff284254, 215);
                }
            }
        }
        JSONArray isolated = brief != null ? brief.optJSONArray("isolatedUnits") : null;
        for (int i = 0; isolated != null && i < isolated.length(); ++i) {
            JSONArray item = isolated.optJSONArray(i);
            if (item == null || item.length() < 2) continue;
            int tid = item.optInt(0, -1);
            if (!tiles.containsKey(tid)) continue;
            float px = BattlefieldArt.worldX(tid, width);
            float py = BattlefieldArt.worldY(tid, width);
            stroke.setStyle(Paint.Style.STROKE);
            stroke.setStrokeWidth(2.4f);
            stroke.setPathEffect(dashed);
            stroke.setColor(0xffe85d4a);
            canvas.drawCircle(px, py, 21f, stroke);
            stroke.setPathEffect(null);
            drawBadge(canvas, px, py - 24f, "断粮" + item.optInt(1), 0xff6e211b, 225);
        }
        stroke.setAlpha(255);
        fill.setAlpha(255);
    }
}
