package org.ew4.rebuild;

import android.graphics.*;
import android.util.SparseArray;
import android.util.SparseIntArray;
import java.util.ArrayList;
import java.util.Iterator;
import java.util.Set;
import org.json.*;

/**
 * General-staff L8 overlays: movement reach perimeter, march arrow, hex-corner tactical sights,
 * and pure minimalist overhead damage/counterattack float pills (zero modal clutter).
 */
final class FieldOrders {
    private static final float[] CORNER_X = {27.5f, 27.5f, 0f, -27.5f, -27.5f, 0f};
    private static final float[] CORNER_Y = {-15.5f, 15.5f, 31.0f, 15.5f, -15.5f, -31.0f};

    private final Paint pen = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint chipFill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint chipText = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG | Paint.LINEAR_TEXT_FLAG);
    private final Paint.FontMetrics fm = new Paint.FontMetrics();
    private final SparseIntArray indices = new SparseIntArray();
    private final SparseArray<int[]> forecasts = new SparseArray<>();
    private final Path path = new Path();
    private final Path arrow = new Path();
    private final Path sightPath = new Path();
    private final ArrayList<Float> waypoints = new ArrayList<>();
    private final Path reachable = new Path(), perimeter = new Path(), hostile = new Path(), cell = new Path();
    private final RectF chipBounds = new RectF();
    private int[] tiles = {}, parents = {};
    private int distance;

    FieldOrders() {
        chipText.setTypeface(FieldTypography.SANS_BOLD);
        chipText.setFontFeatureSettings("tnum");
        chipText.setTextAlign(Paint.Align.LEFT);
        chipText.setTextSize(7.8f);
    }

    void load(JSONArray nodes) throws JSONException {
        indices.clear();
        path.rewind();
        arrow.rewind();
        waypoints.clear();
        distance = 0;
        tiles = new int[nodes.length()];
        parents = new int[nodes.length()];
        for (int i = 0; i < nodes.length(); i++) {
            JSONArray node = nodes.getJSONArray(i);
            tiles[i] = node.getInt(0);
            parents[i] = node.getInt(1);
            if (parents[i] >= i || (parents[i] < 0 && i != 0))
                throw new JSONException("Invalid movement predecessor " + i);
            indices.put(tiles[i], i);
        }
    }

    void loadForecasts(JSONObject table) {
        forecasts.clear();
        if (table == null) return;
        for (Iterator<String> it = table.keys(); it.hasNext(); ) {
            String key = it.next();
            JSONArray arr = table.optJSONArray(key);
            if (arr == null || arr.length() < 4) continue;
            try {
                int tid = Integer.parseInt(key);
                forecasts.put(tid, new int[]{
                        arr.optInt(0), arr.optInt(1), arr.optInt(2), arr.optInt(3),
                        arr.optInt(4), arr.optInt(5), arr.optInt(6, 100), arr.optInt(7, 0)
                });
            } catch (NumberFormatException ignored) {
            }
        }
    }

    int[] forecast(int tileId) {
        return tileId >= 0 ? forecasts.get(tileId) : null;
    }

    boolean preview(int target, int width) {
        int index = indices.get(target, -1);
        if (index <= 0) return false;
        path.rewind();
        arrow.rewind();
        waypoints.clear();
        distance = 0;
        float endX = 0f, endY = 0f, prevX = 0f, prevY = 0f;
        while (index >= 0) {
            float x = BattlefieldArt.worldX(tiles[index], width);
            float y = BattlefieldArt.worldY(tiles[index], width);
            if (distance == 0) {
                endX = x;
                endY = y;
                path.moveTo(x, y);
            } else {
                if (distance == 1) {
                    prevX = x;
                    prevY = y;
                }
                path.lineTo(x, y);
            }
            waypoints.add(x);
            waypoints.add(y);
            index = parents[index];
            distance++;
        }
        distance--;
        if (distance > 0) {
            float dx = endX - prevX, dy = endY - prevY;
            float len = Math.max(1f, (float) Math.hypot(dx, dy));
            float ux = dx / len, uy = dy / len;
            float tipX = endX - ux * 3f, tipY = endY - uy * 3f;
            float baseX = tipX - ux * 8.5f, baseY = tipY - uy * 8.5f;
            arrow.moveTo(tipX, tipY);
            arrow.lineTo(baseX - uy * 4.5f, baseY + ux * 4.5f);
            arrow.lineTo(tipX - ux * 6.0f, tipY - uy * 6.0f);
            arrow.lineTo(baseX + uy * 4.5f, baseY - ux * 4.5f);
            arrow.close();
        }
        return true;
    }

    int steps() { return distance; }

    void setDestinations(Set<Integer> destinations, Set<Integer> targets, int width) {
        hostile.rewind();
        for (int id : targets) {
            BattlefieldBackground.tileShape(cell, BattlefieldArt.worldX(id, width), BattlefieldArt.worldY(id, width));
            hostile.addPath(cell);
        }
        reachable.rewind();
        perimeter.rewind();
        for (int id : destinations) {
            float x = BattlefieldArt.worldX(id, width), y = BattlefieldArt.worldY(id, width);
            BattlefieldBackground.tileShape(cell, x, y);
            reachable.addPath(cell);
            for (int side = 0; side < 6; side++) {
                if (!destinations.contains(BattlefieldBackground.neighbor(id, side, width)))
                    BattlefieldBackground.appendSide(perimeter, x, y, side);
            }
        }
    }

    void drawReach(Canvas canvas) {
        if (reachable.isEmpty() && hostile.isEmpty()) return;
        pen.setStyle(Paint.Style.FILL);
        pen.setColor(0x183b84b4);
        canvas.drawPath(reachable, pen);
        pen.setStyle(Paint.Style.STROKE);
        pen.setStrokeCap(Paint.Cap.ROUND);
        pen.setStrokeWidth(1.0f);
        pen.setColor(0x68b9e0f2);
        canvas.drawPath(reachable, pen);
        pen.setStrokeWidth(3.4f);
        pen.setColor(0xff1e4363);
        canvas.drawPath(perimeter, pen);
        pen.setStrokeWidth(1.45f);
        pen.setColor(0xffefe7d2);
        canvas.drawPath(perimeter, pen);

        pen.setStyle(Paint.Style.FILL);
        pen.setColor(0x26c83e2b);
        canvas.drawPath(hostile, pen);
        pen.setStyle(Paint.Style.STROKE);
        pen.setStrokeWidth(1.65f);
        pen.setColor(0xd8f29e68);
        canvas.drawPath(hostile, pen);
    }

    void draw(Canvas canvas) {
        if (distance == 0) return;
        pen.setStyle(Paint.Style.STROKE);
        pen.setStrokeJoin(Paint.Join.ROUND);
        pen.setStrokeCap(Paint.Cap.ROUND);
        pen.setStrokeWidth(4.4f);
        pen.setColor(0xff2c3f39);
        canvas.drawPath(path, pen);
        pen.setStrokeWidth(2.1f);
        pen.setColor(0xffffe2a0);
        canvas.drawPath(path, pen);
        pen.setStyle(Paint.Style.FILL);
        for (int i = 2; i < waypoints.size(); i += 2) {
            float wx = waypoints.get(i), wy = waypoints.get(i + 1);
            pen.setColor(0xff2c3f39);
            canvas.drawCircle(wx, wy, 2.8f, pen);
            pen.setColor(0xffffe2a0);
            canvas.drawCircle(wx, wy, 1.6f, pen);
        }
        if (!arrow.isEmpty()) {
            pen.setStyle(Paint.Style.FILL);
            pen.setColor(0xffffe2a0);
            canvas.drawPath(arrow, pen);
            pen.setStyle(Paint.Style.STROKE);
            pen.setStrokeWidth(1.2f);
            pen.setColor(0xff2c3f39);
            canvas.drawPath(arrow, pen);
        }
    }

    void attackTarget(Canvas canvas, float x, float y) {
        attackTargetSight(canvas, -1, x, y);
        attackTargetFloat(canvas, -1, x, y, null);
    }

    void attackTarget(Canvas canvas, int tileId, float x, float y) {
        attackTargetSight(canvas, tileId, x, y);
        attackTargetFloat(canvas, tileId, x, y, null);
    }

    void attackTarget(Canvas canvas, int tileId, float x, float y, int[] targetTile) {
        attackTargetSight(canvas, tileId, x, y);
        attackTargetFloat(canvas, tileId, x, y, targetTile);
    }

    void attackTargetSight(Canvas canvas, int tileId, float x, float y) {
        int[] f = tileId >= 0 ? forecasts.get(tileId) : null;
        int grade = f != null ? f[3] : 1;
        int sightRim = grade == 0 ? 0xff7ce89e : grade == 2 ? 0xffff8672 : 0xfff5cb76;

        sightPath.rewind();
        for (int i = 0; i < 6; i++) {
            float vx = x + CORNER_X[i], vy = y + CORNER_Y[i];
            float prevX = x + CORNER_X[(i + 5) % 6], prevY = y + CORNER_Y[(i + 5) % 6];
            float nextX = x + CORNER_X[(i + 1) % 6], nextY = y + CORNER_Y[(i + 1) % 6];
            sightPath.moveTo(vx + (prevX - vx) * 0.22f, vy + (prevY - vy) * 0.22f);
            sightPath.lineTo(vx, vy);
            sightPath.lineTo(vx + (nextX - vx) * 0.22f, vy + (nextY - vy) * 0.22f);
        }
        pen.setStyle(Paint.Style.STROKE);
        pen.setStrokeCap(Paint.Cap.ROUND);
        pen.setStrokeJoin(Paint.Join.ROUND);
        pen.setStrokeWidth(2.4f);
        pen.setColor(0xb818120e);
        canvas.drawPath(sightPath, pen);
        pen.setStrokeWidth(1.25f);
        pen.setColor(sightRim);
        canvas.drawPath(sightPath, pen);
    }

    void attackTargetFloat(Canvas canvas, int tileId, float x, float y, int[] targetTile) {
        int[] f = tileId >= 0 ? forecasts.get(tileId) : null;
        if (f == null || (f[0] <= 0 && f[4] <= 0 && f[5] <= 0)) return;
        int grade = f[3];
        int sightRim = grade == 0 ? 0xff7ce89e : grade == 2 ? 0xffff8672 : 0xfff5cb76;

        String dmgOnly = f[0] > 0
                ? ("-" + f[0] + (f[2] >= 50 ? "★" : ""))
                : ("-" + Math.max(f[5], f[4]) + "%");

        chipText.setTextSize(7.2f);
        chipText.getFontMetrics(fm);
        float textW = chipText.measureText(dmgOnly);
        float padH = 4.4f;
        float totalW = Math.max(19.5f, textW + padH * 2f);
        float pillH = 10.2f;

        boolean hasCommander = targetTile != null && targetTile[11] >= 0;
        float cx = x;
        float cy = hasCommander ? (y - 29.6f) : (y - 22.4f);
        chipBounds.set(cx - totalW * 0.5f, cy - pillH * 0.5f, cx + totalW * 0.5f, cy + pillH * 0.5f);

        chipFill.setStyle(Paint.Style.FILL);
        chipFill.setColor(0x6e080c10);
        canvas.drawRoundRect(chipBounds.left + 0.5f, chipBounds.top + 0.8f,
                chipBounds.right + 0.5f, chipBounds.bottom + 0.8f, 3.0f, 3.0f, chipFill);
        chipFill.setColor(0xf2141c24);
        canvas.drawRoundRect(chipBounds, 3.0f, 3.0f, chipFill);

        chipFill.setStyle(Paint.Style.STROKE);
        chipFill.setStrokeWidth(0.9f);
        chipFill.setColor(sightRim);
        canvas.drawRoundRect(chipBounds, 3.0f, 3.0f, chipFill);

        float baseline = cy - (fm.ascent + fm.descent) * 0.5f;
        chipText.setColor(0xfffff3d4);
        canvas.drawText(dmgOnly, cx - textW * 0.5f, baseline, chipText);
    }
}
