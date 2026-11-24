package org.ew4.rebuild;

import android.graphics.*;
import android.util.SparseArray;
import android.util.SparseIntArray;
import java.util.ArrayList;
import java.util.Iterator;
import java.util.Set;
import org.json.*;

/** General-staff L8 overlays: movement reach perimeter, march arrow, graded target crosshairs & forecasts. */
final class FieldOrders {
    private final Paint pen = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint chipFill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint chipText = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final SparseIntArray indices = new SparseIntArray();
    private final SparseArray<int[]> forecasts = new SparseArray<>();
    private final Path path = new Path();
    private final Path arrow = new Path();
    private final ArrayList<Float> waypoints = new ArrayList<>();
    private final Path reachable = new Path(), perimeter = new Path(), hostile = new Path(), cell = new Path();
    private final RectF chipBounds = new RectF();
    private int[] tiles = {}, parents = {};
    private int distance;

    FieldOrders() {
        chipText.setTypeface(Typeface.create("serif", Typeface.BOLD));
        chipText.setTextAlign(Paint.Align.CENTER);
        chipText.setTextSize(8.2f);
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
                forecasts.put(tid, new int[] {
                    arr.optInt(0), arr.optInt(1), arr.optInt(2), arr.optInt(3), arr.optInt(4), arr.optInt(5)
                });
            } catch (NumberFormatException ignored) {
            }
        }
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
        // Soft Prussian-blue general-staff map wash & clean double border
        pen.setStyle(Paint.Style.FILL);
        pen.setColor(0x243b84b4);
        canvas.drawPath(reachable, pen);
        pen.setStyle(Paint.Style.STROKE);
        pen.setStrokeCap(Paint.Cap.ROUND);
        pen.setStrokeWidth(1.0f);
        pen.setColor(0x90b9e0f2);
        canvas.drawPath(reachable, pen);
        pen.setStrokeWidth(3.4f);
        pen.setColor(0xff1e4363);
        canvas.drawPath(perimeter, pen);
        pen.setStrokeWidth(1.45f);
        pen.setColor(0xffefe7d2);
        canvas.drawPath(perimeter, pen);

        pen.setStyle(Paint.Style.FILL);
        pen.setColor(0x2cc84a32);
        canvas.drawPath(hostile, pen);
        pen.setStyle(Paint.Style.STROKE);
        pen.setStrokeWidth(1.7f);
        pen.setColor(0xdcf5b578);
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
        attackTarget(canvas, -1, x, y);
    }

    void attackTarget(Canvas canvas, int tileId, float x, float y) {
        int[] f = tileId >= 0 ? forecasts.get(tileId) : null;
        int grade = f != null ? f[3] : 1;
        int outerCol = grade == 0 ? 0xff1d4029 : grade == 2 ? 0xff4b1c17 : 0xfffbdfad;
        int innerCol = grade == 0 ? 0xff62d482 : grade == 2 ? 0xffff7e6a : 0xff9e4233;
        pen.setStyle(Paint.Style.STROKE);
        pen.setStrokeCap(Paint.Cap.ROUND);
        for (int i = 0; i < 4; i++) {
            pen.setStrokeWidth(3.6f);
            pen.setColor(outerCol);
            canvas.drawArc(x - 23, y - 17, x + 23, y + 17, 19 + 90 * i, 39, false, pen);
            pen.setStrokeWidth(1.9f);
            pen.setColor(innerCol);
            canvas.drawArc(x - 23, y - 17, x + 23, y + 17, 19 + 90 * i, 39, false, pen);
        }
        if (f != null && f[0] > 0) {
            String tag = "-" + f[0] + (f[2] >= 50 || grade == 0 ? "★" : "");
            float w = chipText.measureText(tag) + 7f;
            float cx = x + 15f, cy = y - 22f;
            chipBounds.set(cx - w * 0.5f, cy - 6.5f, cx + w * 0.5f, cy + 4.5f);
            chipFill.setStyle(Paint.Style.FILL);
            chipFill.setColor(grade == 0 ? 0xe01a4a2b : grade == 2 ? 0xe069231d : 0xe0203e55);
            canvas.drawRoundRect(chipBounds, 2.5f, 2.5f, chipFill);
            chipFill.setStyle(Paint.Style.STROKE);
            chipFill.setStrokeWidth(0.8f);
            chipFill.setColor(grade == 0 ? 0xff8fe6a4 : grade == 2 ? 0xffff9b8a : FieldChrome.BRASS);
            canvas.drawRoundRect(chipBounds, 2.5f, 2.5f, chipFill);
            chipText.setColor(0xfffff3d6);
            canvas.drawText(tag, cx, cy + 2.0f, chipText);
        }
    }
}
