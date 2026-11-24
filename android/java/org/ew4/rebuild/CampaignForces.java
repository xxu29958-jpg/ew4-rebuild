package org.ew4.rebuild;

import android.graphics.*;
import java.io.IOException;
import org.json.*;

/**
 * Classic EW4 formation rendering:
 * - Infantry & Cavalry figure counts strictly represent stack rank (1..4编 = grade + 1),
 *   never arbitrarily deleting figures on HP loss.
 * - Artillery & Ships maintain true 1:1 crew/hull proportions (no shrunken 0.52x dwarf rifleman
 *   and no sideways rotation of human gunners), expressing battle damage via subtle smoke/scorch
 *   and the segmented vitality bar in UnitInsignia.
 */
final class CampaignForces {
    static final int TRANSPORT = 22;
    private static final int GRID = 6;
    private final BattlefieldArt art;
    private final Frame ferry;
    private final Frame[] types = new Frame[TRANSPORT + 1], action = new Frame[TRANSPORT + 1];
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Paint rearPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final float[] mesh = new float[(GRID + 1) * (GRID + 1) * 2];

    private static final class Frame {
        final String sheet, cutout;
        final Rect source;
        final RectF local;
        final float width, height, muzzleX, muzzleY;

        Frame(String name, JSONArray rect, float maxWidth, float maxHeight) throws JSONException {
            sheet = "forces-" + name;
            int x = rect.getInt(0), y = rect.getInt(1), w = rect.getInt(2), h = rect.getInt(3);
            source = new Rect(x, y, x + w, y + h);
            cutout = sheet + ":" + x + "," + y;
            float fit = Math.min(maxWidth / w, maxHeight / h);
            width = w * fit;
            height = h * fit;
            local = new RectF(-width / 2, -height, width / 2, 0);
            muzzleX = (float) rect.getDouble(4);
            muzzleY = (float) rect.getDouble(5);
        }

        void paint(Canvas canvas, BattlefieldArt art, Paint brush, float x, float footY, float scale) throws IOException {
            canvas.save();
            canvas.translate(x, footY);
            canvas.scale(scale, scale);
            canvas.drawBitmap(art.figureCutout(cutout, sheet, source), null, local, brush);
            canvas.restore();
        }
    }

    CampaignForces(BattlefieldArt art, JSONObject catalog, String country) throws JSONException {
        this.art = art;
        paint.setColorFilter(new LightingColorFilter(0xfffaf4e6, 0x060503));
        rearPaint.setColorFilter(new LightingColorFilter(0xffe7e5dd, 0x020305));
        String region = catalog.getJSONObject("regions").getString(country);
        JSONObject plates = catalog.getJSONObject("plates"), nation = plates.getJSONObject(country), local = plates.getJSONObject(region);
        JSONObject field = plates.getJSONObject(country + "-field");
        String boat = Integer.toString(catalog.getJSONObject("ferries").getInt(country));
        ferry = new Frame("ferries", plates.getJSONObject("ferries").getJSONArray(boat), 38, 19);
        for (int type = 0; type < types.length; ++type) {
            String id = Integer.toString(type);
            boolean national = nation.has(id);
            JSONArray box = (national ? nation : local).getJSONArray(id);
            float width, height;
            if (type < 5) { width = 29; height = 34; }
            else if (type >= 6 && type <= 8) { width = 36; height = 35; }
            else if (type >= 14 && type <= 17) { width = 48 + 2 * (type - 14); height = 35 + (type - 14); }
            else if (type >= 18 && type <= 21) { width = 48; height = 38; }
            else { width = 42; height = 34; }
            types[type] = new Frame(national ? country : region, box, width, height);
            if (field.has(id)) {
                Frame rest = types[type];
                float maxWidth = type < 5 ? 46 : type <= 8 ? 48 : 48;
                float maxHeight = rest.height * (type < 5 ? .92f : 1);
                action[type] = new Frame(country + "-field", field.getJSONArray(id), maxWidth, maxHeight);
            } else {
                action[type] = types[type];
            }
        }
    }

    private static int count(int type, int grade) {
        int rank = Math.max(1, Math.min(4, grade + 1));
        if (type < 5) return rank;
        if (type >= 6 && type <= 8) return rank;
        return 1;
    }

    static int visibleCount(int type, int grade, int strength, int maximum) {
        return count(type, grade);
    }

    static float x(int type, int i, int count) {
        if (type < 5) {
            if (count <= 1) return 0.0f;
            if (count == 2) return i == 0 ? -6.8f : 6.8f;
            if (count == 3) return i == 0 ? -10.5f : (i == 1 ? 0.5f : 10.5f);
            float spread = type == 2 ? 1.12f : 1.0f;
            return (i == 0 ? -10.2f : i == 1 ? 4.8f : i == 2 ? -5.2f : 9.8f) * spread;
        }
        if (type >= 6 && type <= 8) {
            if (count <= 1) return 0.0f;
            if (count == 2) return i == 0 ? -8.2f : 8.2f;
            if (count == 3) return i == 0 ? -10.0f : (i == 1 ? 0.5f : 10.0f);
            return i == 0 ? -10.2f : i == 1 ? 6.8f : i == 2 ? -5.8f : 10.8f;
        }
        return (i - (count - 1) * .5f) * 16;
    }

    static float y(int type, int i) {
        return y(type, i, 4);
    }

    static float y(int type, int i, int count) {
        if (type < 5) {
            if (count <= 1) return 2.2f;
            if (count == 2) return i == 0 ? 2.6f : 1.0f;
            if (count == 3) return i == 1 ? -1.4f : (i == 0 ? 3.0f : 2.2f);
            return i == 0 ? 4.2f : i == 1 ? 3.6f : i == 2 ? -3.8f : -4.4f;
        }
        if (type >= 6 && type <= 8) {
            if (count <= 1) return 2.5f;
            if (count == 2) return i == 0 ? 2.8f : 1.2f;
            if (count == 3) return i == 1 ? -2.2f : (i == 0 ? 3.0f : 2.2f);
            return i == 0 ? 3.2f : i == 1 ? 2.4f : i == 2 ? -4.2f : -5.2f;
        }
        return count <= 1 ? 6.5f : (9 - i * 6);
    }

    private static boolean hasGarrison(int type) {
        return type == 5 || type == 9 || (type >= 17 && type <= 21);
    }

    private float crewX(int type) { return -types[type].width * .30f; }
    private float crewFeet(int type) { return type >= 17 ? 8 - types[type].height * .42f : 9; }
    private float crewScale(int type) { return type == 17 ? .27f : type >= 18 ? .42f : .60f; }

    private void crew(Canvas canvas, int type, int grade) throws IOException {
        Frame person = types[type >= 18 ? 4 : 1];
        person.paint(canvas, art, paint, crewX(type), crewFeet(type), crewScale(type));
        if (grade > 0 && type != 9)
            person.paint(canvas, art, paint, crewX(type) + 4 + grade, crewFeet(type) - 1, crewScale(type) * .9f);
    }

    void lakeFerry(Canvas canvas, int army, boolean right) throws IOException {
        int saved = canvas.save();
        if (!right) canvas.scale(-1, 1);
        Frame passenger = types[army < 5 ? army : 1];
        passenger.paint(canvas, art, paint, 2, 5, .42f);
        ferry.paint(canvas, art, paint, 0, 8, 1);
        canvas.restoreToCount(saved);
    }

    void portrait(Canvas canvas, int type, int grade, RectF box) throws IOException {
        Frame f = types[type];
        float left = Float.POSITIVE_INFINITY, top = left, right = Float.NEGATIVE_INFINITY, bottom = right;
        int count = count(type, grade);
        for (int i = 0; i < count; ++i) {
            float cx = x(type, i, count), feet = y(type, i, count);
            left = Math.min(left, cx - f.width / 2);
            right = Math.max(right, cx + f.width / 2);
            top = Math.min(top, feet - f.height);
            bottom = Math.max(bottom, feet);
        }
        if (hasGarrison(type)) {
            Frame g = types[type >= 18 ? 4 : 1];
            float scale = crewScale(type);
            left = Math.min(left, crewX(type) - g.width * scale / 2);
            top = Math.min(top, crewFeet(type) - g.height * scale);
        }
        float fit = Math.min(1.18f, Math.min(box.width() / (right - left), box.height() / (bottom - top)));
        int saved = canvas.save();
        canvas.translate(box.centerX(), box.centerY());
        canvas.scale(fit, fit);
        canvas.translate(-(left + right) * .5f, -(top + bottom) * .5f);
        draw(canvas, type, grade, count, true, "ready", 0);
        canvas.restoreToCount(saved);
    }

    void gunfire(PointF point, int type, int count, boolean right, int file) {
        Frame f = action[type];
        int c = Math.max(1, count);
        int i = file % c;
        float partX = f.muzzleX;
        if (type >= 14 && type <= 17) partX = .22f + .14f * (file % 5);
        point.set((x(type, i, c) + (partX - .5f) * f.width) * (right ? 1 : -1),
                  y(type, i, c) - (1 - f.muzzleY) * f.height);
    }

    void draw(Canvas canvas, int type, int grade, int count, boolean right, String motion, long time) throws IOException {
        draw(canvas, type, grade, count, right, motion, time, null, 3);
    }

    void draw(Canvas canvas, int type, int grade, int count, boolean right, String motion, long time, FieldMotion.Files files) throws IOException {
        draw(canvas, type, grade, count, right, motion, time, files, 3);
    }

    void draw(Canvas canvas, int type, int grade, int count, boolean right, String motion, long time, FieldMotion.Files files, int strengthTier) throws IOException {
        Frame f = motion.equals("attack") || motion.equals("reload") ? action[type] : types[type];
        boolean isArtillery = type >= 10 && type <= 13;
        boolean isNavy = (type >= 14 && type <= 17) || type == TRANSPORT;
        boolean isLandUnit = !isNavy;
        int c = Math.max(1, count);

        if (isLandUnit && art.decals != null) {
            if (strengthTier == 0) {
                art.decals.drawDecalCell(canvas, art.interfaces.decalCell("scorched_earth"), 0f, 3f, 32f, 115);
            }
            float sw = type < 5 ? 14f : (type <= 8 ? 21f : 25f);
            float sh = type < 5 ? 5.8f : (type <= 8 ? 8.0f : 9.5f);
            for (int i = c - 1; i >= 0; --i) {
                float cx = files == null ? x(type, i, c) : files.x[i];
                float feet = files == null ? y(type, i, c) : files.y[i];
                art.decals.drawContactShadow(canvas, right ? cx + 0.8f : -cx + 0.8f, feet - 4.4f, sw, sh, 104);
                art.decals.drawContactShadow(canvas, right ? cx : -cx, feet - 5.2f, sw * 0.56f, sh * 0.45f, 88);
            }
        }

        int saved = canvas.save();
        if (!right) canvas.scale(-1, 1);
        boolean march = motion.equals("move");
        float navyHeel = isNavy ? art.interfaces.navyHeelDeg(strengthTier) * 0.55f : 0f;

        // Draw rear rank first (higher index = smaller y = further north) so front rank overlaps cleanly!
        int split = c > 1 ? Math.max(1, c / 2) : c;
        for (int i = c - 1; i >= 0; --i) {
            float cx = files == null ? x(type, i, c) : files.x[i];
            float feet = files == null ? y(type, i, c) : files.y[i];
            Paint rankBrush = i >= split ? rearPaint : paint;
            float idleY = motion.equals("ready") && time > 0 ? 0.28f * (float) Math.sin(time * 0.0024 + i * 1.35) : 0f;
            int poseSave = canvas.save();
            if (navyHeel != 0f) canvas.rotate(navyHeel, cx, feet - 4f);
            if (march && (type < 5 || (type >= 6 && type <= 8))) {
                double phase = time * (type < 5 ? .018 : .022) + i * 1.6;
                stride(canvas, f, type, cx, feet, phase, rankBrush);
            } else if (march && isNavy) {
                billow(canvas, f, cx, feet, time, rankBrush);
            } else {
                f.paint(canvas, art, rankBrush, cx, feet + idleY, 1);
            }
            canvas.restoreToCount(poseSave);
        }
        if (!isArtillery && hasGarrison(type)) {
            crew(canvas, type, grade);
        }
        canvas.restoreToCount(saved);

        // Subtle battle-wear smoke decals for heavily damaged (<50% HP) formations
        if (art.decals != null && strengthTier <= 1) {
            if (isNavy) {
                int sailPatch = art.interfaces.navySailPatchCell(strengthTier);
                if (sailPatch >= 0) art.decals.drawDecalCell(canvas, sailPatch, 0f, -15f, 30f, 185);
                int nSmoke = art.interfaces.navySmokeCell(strengthTier);
                if (nSmoke >= 0) art.decals.drawDecalCell(canvas, nSmoke, 2f, -19f, 32f, 195);
            } else if (isArtillery) {
                int aSmoke = art.interfaces.artillerySmokeCell(strengthTier);
                if (aSmoke >= 0) art.decals.drawDecalCell(canvas, aSmoke, right ? -5f : 5f, -14f, 28f, 175);
            } else {
                art.decals.drawDecalCell(canvas, strengthTier == 0 ? 8 : 7, right ? -3f : 3f, -16f, 26f, strengthTier == 0 ? 155 : 115);
            }
        }
    }

    private void billow(Canvas canvas, Frame f, float x, float feet, long time, Paint brush) throws IOException {
        for (int row = 0; row <= GRID; ++row) for (int col = 0; col <= GRID; ++col) {
            float u = col / (float) GRID, v = row / (float) GRID;
            int k = 2 * (row * (GRID + 1) + col);
            float sail = Math.max(0, 1 - v / .70f) * (float) Math.sin(Math.PI * u);
            mesh[k] = x + (u - .5f) * f.width + sail * (float) Math.sin(time * .006 + v * 3) * .8f;
            mesh[k + 1] = feet + (v - 1) * f.height;
        }
        canvas.drawBitmapMesh(art.figureCutout(f.cutout, f.sheet, f.source), GRID, GRID, mesh, 0, null, 0, brush);
    }

    private void stride(Canvas canvas, Frame f, int type, float x, float feet, double phase, Paint brush) throws IOException {
        boolean mounted = type >= 6;
        for (int row = 0; row <= GRID; ++row) for (int col = 0; col <= GRID; ++col) {
            float u = col / (float) GRID, v = row / (float) GRID;
            float step = Math.max(0, (v - (mounted ? .57f : .62f)) / (mounted ? .43f : .38f));
            double leg = Math.sin(phase + (u < .5f ? 0 : Math.PI));
            int k = 2 * (row * (GRID + 1) + col);
            mesh[k] = x + (u - .5f) * f.width + (float) leg * step * (mounted ? 2.8f : 1.8f);
            mesh[k + 1] = feet + (v - 1) * f.height - step * (float) Math.max(0, leg) * (mounted ? 1.5f : 1.0f);
        }
        Bitmap cutout = art.figureCutout(f.cutout, f.sheet, f.source);
        canvas.drawBitmapMesh(cutout, GRID, GRID, mesh, 0, null, 0, brush);
    }
}
