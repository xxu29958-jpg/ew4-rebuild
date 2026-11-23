package org.ew4.rebuild;

import android.graphics.Canvas;
import android.graphics.DashPathEffect;
import android.graphics.Paint;
import android.graphics.PathEffect;
import java.util.Map;
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * Zoom-tiered public theater overlay:
 * - Global (< 0.72x): national support posture & strategic hegemony objectives
 * - Theater (0.72x .. 1.32x): friendly directives, committed/in-transit/arrived reserves, disrupted facilities
 * - Close tactical (>= 1.32x): overlays converge out cleanly so hexes and units stay uncluttered
 */
final class TheaterOverlay {
    static final float GLOBAL_THRESHOLD = 0.72f;
    static final float TACTICAL_THRESHOLD = 1.32f;

    private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint text = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final PathEffect dashed = new DashPathEffect(new float[]{8f, 6f}, 0f);
    private final PathEffect march = new DashPathEffect(new float[]{12f, 5f}, 0f);

    static String zoomTier(float zoom) {
        if (zoom < GLOBAL_THRESHOLD) return "总览";
        if (zoom < TACTICAL_THRESHOLD) return "战区";
        return "近景";
    }

    void draw(Canvas canvas, JSONObject snapshot, Map<Integer, int[]> tiles, int width, float zoom) {
        if (snapshot == null || !snapshot.optBoolean("cityIndustry") || snapshot.has("tutorial")) return;
        if (zoom >= TACTICAL_THRESHOLD || width <= 0) return;

        float theaterAlpha = zoom <= 1.16f ? 1f : Math.max(0f, (TACTICAL_THRESHOLD - zoom) / (TACTICAL_THRESHOLD - 1.16f));
        float globalAlpha = zoom < GLOBAL_THRESHOLD ? 1f : Math.max(0f, (0.88f - zoom) / (0.88f - GLOBAL_THRESHOLD));
        if (theaterAlpha <= 0.02f) return;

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
                boolean mine = t[2] == playerCountry || t[3] == playerGroup;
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
            int reserveTile = d.optInt("reserveTile", -1);
            String status = d.optString("status", "committed");

            if ("in_transit".equals(status) && reserveTile >= 0 && tiles.containsKey(reserveTile)) {
                int dest = targetTile >= 0 ? targetTile : centerTile;
                if (dest >= 0 && dest != reserveTile) {
                    drawArrow(canvas, width, reserveTile, dest, 0xffd98a2b, Math.round(215 * theaterAlpha), true);
                    if (zoom < 1.15f) {
                        drawBadge(canvas, BattlefieldArt.worldX(reserveTile, width),
                                BattlefieldArt.worldY(reserveTile, width) - 24f, "预备队在途",
                                0xff704314, Math.round(220 * theaterAlpha));
                    }
                }
            } else if ("arrived".equals(status) && targetTile >= 0) {
                float tx = BattlefieldArt.worldX(targetTile, width);
                float ty = BattlefieldArt.worldY(targetTile, width);
                stroke.setStyle(Paint.Style.STROKE);
                stroke.setStrokeWidth(2.4f);
                stroke.setPathEffect(null);
                stroke.setColor(0xff4fa58f);
                stroke.setAlpha(Math.round(200 * theaterAlpha));
                canvas.drawCircle(tx, ty, 20f, stroke);
                if (zoom < 0.92f) {
                    drawArrow(canvas, width, centerTile >= 0 ? centerTile : targetTile, targetTile,
                            0xff4fa58f, Math.round(165 * theaterAlpha), false);
                }
            } else if ("committed".equals(status) && centerTile >= 0 && targetTile >= 0 && centerTile != targetTile) {
                drawArrow(canvas, width, centerTile, targetTile, 0xff467a99, Math.round(150 * theaterAlpha), true);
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
}
