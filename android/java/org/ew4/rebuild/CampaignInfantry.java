package org.ew4.rebuild;

import android.graphics.*;
import org.json.*;

/** Whole figures with a common foot anchor across the four painted poses (classic EW4 1..4 stack ranks). */
final class CampaignInfantry {
    private static final int CELL = 224, FOOT_X = 82, FOOT_Y = 213;
    private static final float SCALE = .205f;
    private final Bitmap sheet;
    private final Rect[] frames = new Rect[4];
    private final RectF[] local = new RectF[4];
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Paint rearPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final RectF portraitArea = new RectF();
    private final float muzzleX, muzzleY;

    CampaignInfantry(Bitmap sheet, JSONObject layout) throws JSONException {
        this.sheet = sheet;
        if (sheet.getWidth() != 4 * CELL || sheet.getHeight() != CELL)
            throw new JSONException("Unexpected historical figure sheet dimensions");
        paint.setColorFilter(new LightingColorFilter(0xfffaf4e6, 0x060503));
        rearPaint.setColorFilter(new LightingColorFilter(0xffe7e5dd, 0x020305));
        JSONArray boxes = layout.getJSONArray("poses");
        for (int i = 0; i < 4; ++i) {
            JSONArray box = boxes.getJSONArray(i);
            int l = box.getInt(0), t = box.getInt(1), r = box.getInt(2), b = box.getInt(3);
            frames[i] = new Rect(i * CELL + l, t, i * CELL + r, b);
            local[i] = new RectF((l - FOOT_X) * SCALE, (t - FOOT_Y) * SCALE, (r - FOOT_X) * SCALE, (b - FOOT_Y) * SCALE);
        }
        JSONArray muzzle = layout.getJSONArray("muzzle");
        muzzleX = ((float) muzzle.getDouble(0) - FOOT_X) * SCALE;
        muzzleY = ((float) muzzle.getDouble(1) - FOOT_Y) * SCALE;
    }

    private static float footX(int i, int type, int count) {
        if (count <= 1) return 0.0f;
        if (count == 2) return i == 0 ? -6.8f : 6.8f;
        if (count == 3) return i == 0 ? -10.5f : (i == 1 ? 0.5f : 10.5f);
        float spread = type == 2 ? 1.12f : 1.0f;
        return (i == 0 ? -10.2f : i == 1 ? 4.8f : i == 2 ? -5.2f : 9.8f) * spread;
    }

    private static float footY(int i, int count) {
        if (count <= 1) return 1.8f;
        if (count == 2) return i == 0 ? 2.2f : 0.6f;
        if (count == 3) return i == 1 ? -1.8f : (i == 0 ? 2.6f : 1.8f);
        return i == 0 ? 3.6f : i == 1 ? 3.2f : i == 2 ? -4.4f : -4.8f;
    }

    void gunfire(PointF point, int type, int count, boolean right, int file) {
        int c = Math.max(1, count);
        int i = file % c;
        point.set((footX(i, type, c) + muzzleX) * (right ? 1 : -1), footY(i, c) + muzzleY);
    }

    void portrait(Canvas canvas, int type, int grade, RectF box) throws JSONException {
        portraitArea.setEmpty();
        int count = Math.max(1, Math.min(4, grade + 1));
        for (int i = 0; i < count; ++i) {
            RectF pose = local[0];
            float x = footX(i, type, count), y = footY(i, count);
            portraitArea.union(pose.left + x, pose.top + y, pose.right + x, pose.bottom + y);
        }
        int saved = canvas.save();
        canvas.translate(box.centerX(), box.centerY());
        float fit = Math.min(1.20f, Math.min(box.width() / portraitArea.width(), box.height() / portraitArea.height()));
        canvas.scale(fit, fit);
        canvas.translate(-portraitArea.centerX(), -portraitArea.centerY());
        draw(canvas, type, count, true, "ready", 0, null, null, null, 3);
        canvas.restoreToCount(saved);
    }

    void draw(Canvas canvas, int type, int count, boolean right, String motion, long time, JSONArray cues) throws JSONException {
        draw(canvas, type, count, right, motion, time, cues, null, null, 3);
    }

    void draw(Canvas canvas, int type, int count, boolean right, String motion, long time, JSONArray cues, FieldMotion.Files files) throws JSONException {
        draw(canvas, type, count, right, motion, time, cues, files, null, 3);
    }

    void draw(Canvas canvas, int type, int count, boolean right, String motion, long time, JSONArray cues, FieldMotion.Files files, UniversalDecals decals) throws JSONException {
        draw(canvas, type, count, right, motion, time, cues, files, decals, 3);
    }

    void draw(Canvas canvas, int type, int count, boolean right, String motion, long time, JSONArray cues, FieldMotion.Files files, UniversalDecals decals, int strengthTier) throws JSONException {
        int c = Math.max(1, count);
        if (decals != null) {
            if (strengthTier == 0) {
                decals.drawDecalCell(canvas, 3, 0f, 2.5f, 30f, 110);
            }
            for (int i = c - 1; i >= 0; --i) {
                float sx = files == null ? footX(i, type, c) : files.x[i];
                float sy = files == null ? footY(i, c) : files.y[i];
                float ux = right ? sx : -sx;
                decals.drawContactShadow(canvas, ux + 0.8f, sy - 4.4f, 14f, 5.8f, 104);
                decals.drawContactShadow(canvas, ux, sy - 5.2f, 7.6f, 2.5f, 88);
            }
        }
        int saved = canvas.save();
        if (!right) canvas.scale(-1, 1);
        int split = c > 1 ? Math.max(1, c / 2) : c;
        for (int i = c - 1; i >= 0; --i) {
            int pose = 0;
            float x = files == null ? footX(i, type, c) : files.x[i];
            float y = files == null ? footY(i, c) : files.y[i];
            if (motion.equals("move")) {
                long step = (time + i * 65) % 640;
                if (step < 226) pose = 1;
                else if (step >= 320 && step < 546) pose = 2;
                y -= .8f * (float) Math.abs(Math.sin(step * Math.PI / 320));
            } else if (motion.equals("attack") && cues != null && cues.length() > 0) {
                long cue = Math.round(cues.getJSONObject(i % cues.length()).getDouble("at") * 1000);
                if (time >= cue - 350) {
                    pose = 3;
                    if (time >= cue) x -= .8f * (float) Math.exp(-(time - cue) / 80.0);
                }
            } else if (motion.equals("ready") && time > 0) {
                y += 0.28f * (float) Math.sin(time * 0.0024 + i * 1.35);
            }
            int figure = canvas.save();
            canvas.translate(x, y);
            canvas.drawBitmap(sheet, frames[pose], local[pose], i >= split ? rearPaint : paint);
            canvas.restoreToCount(figure);
        }
        canvas.restoreToCount(saved);
        if (decals != null && strengthTier <= 1) {
            decals.drawDecalCell(canvas, strengthTier == 0 ? 8 : 7, right ? -3f : 3f, -15f, 26f, strengthTier == 0 ? 155 : 115);
        }
    }
}
