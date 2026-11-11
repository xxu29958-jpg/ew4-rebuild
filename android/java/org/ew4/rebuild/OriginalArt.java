package org.ew4.rebuild;

import android.content.res.AssetManager;
import android.graphics.*;
import android.util.Log;
import java.io.*;
import java.security.MessageDigest;
import java.util.*;
import org.json.*;

/** Neutral artwork consumer. No rule state, private entity IDs, RNG or save access. */
final class OriginalArt {
    private final Map<String, Asset> entries = new LinkedHashMap<>();
    private final Map<String, String> bindings = new HashMap<>();
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Rect source = new Rect();
    private final RectF destination = new RectF();
    final JSONObject theme;
    final String themeId;
    private final JSONObject animationStates;

    static OriginalArt optional(AssetManager manager) throws Exception {
        if (!Arrays.asList(manager.list("artwork")).contains("manifest.json"))
            return null;
        return new OriginalArt(manager);
    }

    private static byte[] read(AssetManager manager, String file) throws IOException {
        if (!file.matches("[A-Za-z0-9_./-]+") || file.startsWith("/") || file.contains(".."))
            throw new IOException("Unsafe artwork path: " + file);
        try (InputStream input = manager.open("artwork/" + file);
             ByteArrayOutputStream output = new ByteArrayOutputStream()) {
            byte[] buffer = new byte[8192];
            for (int size; (size = input.read(buffer)) != -1;)
                output.write(buffer, 0, size);
            return output.toByteArray();
        }
    }

    private static JSONObject json(AssetManager manager, String file) throws IOException, JSONException {
        return new JSONObject(new String(read(manager, file), "UTF-8"));
    }

    private static void require(boolean condition, String message) throws IOException {
        if (!condition)
            throw new IOException(message);
    }

    OriginalArt(AssetManager manager) throws Exception {
        JSONObject manifest = json(manager, "manifest.json");
        require(manifest.getInt("contract_version") == 1, "Unsupported artwork contract version");
        themeId = manifest.getString("theme_id");
        theme = json(manager, manifest.getString("theme"));
        require(themeId.equals(theme.getString("id")), "Artwork theme identity mismatch");
        long totalBytes = 0;
        JSONArray data = manifest.getJSONArray("assets");
        for (int index = 0; index < data.length(); index++) {
            JSONObject definition = data.getJSONObject(index);
            String id = definition.getString("id");
            require(!entries.containsKey(id), "Duplicate artwork ID: " + id);
            byte[] bytes = read(manager, definition.getString("file"));
            byte[] digest = MessageDigest.getInstance("SHA-256").digest(bytes);
            StringBuilder hash = new StringBuilder();
            for (byte value : digest)
                hash.append(String.format(java.util.Locale.ROOT, "%02x", value & 255));
            require(hash.toString().equals(definition.getString("sha256")), "Artwork hash mismatch: " + id);
            BitmapFactory.Options bounds = new BitmapFactory.Options();
            bounds.inJustDecodeBounds = true;
            BitmapFactory.decodeByteArray(bytes, 0, bytes.length, bounds);
            require(bounds.outWidth > 0 && bounds.outHeight > 0 && bounds.outWidth <= 2048 && bounds.outHeight <= 2048,
                    "Artwork image dimensions invalid: " + id);
            JSONArray declared = definition.getJSONArray("size");
            require(bounds.outWidth == declared.getInt(0) && bounds.outHeight == declared.getInt(1),
                    "Artwork size mismatch: " + id);
            totalBytes += (long)bounds.outWidth * bounds.outHeight * 4;
            require(totalBytes <= 32 * 1024 * 1024, "Artwork decoded budget exceeds 32 MiB");
            Bitmap bitmap = BitmapFactory.decodeByteArray(bytes, 0, bytes.length);
            require(bitmap != null, "Cannot decode artwork: " + id);
            entries.put(id, new Asset(definition, bitmap));
        }
        JSONObject mapping = json(manager, "bindings.json");
        animationStates = mapping.getJSONObject("animation_states");
        require(mapping.getInt("version") == 1 && themeId.equals(mapping.getString("theme_id")),
                "Artwork binding identity mismatch");
        JSONObject active = mapping.getJSONObject("bindings");
        Iterator<String> slots = active.keys();
        while (slots.hasNext()) {
            String slot = slots.next();
            String id = active.getString(slot);
            require(entries.containsKey(id), "Artwork binding " + slot + " references missing " + id);
            bindings.put(slot, id);
        }
        Log.i("EW4OriginalArt", "Loaded theme=" + themeId + " assets=" + entries.size() +
              " bindings=" + bindings.size() + " decodedBytes=" + totalBytes);
    }

    List<String> identifiers() { return new ArrayList<>(entries.keySet()); }
    JSONObject definition(String id) throws IOException { return asset(id).definition; }
    String binding(String slot) { return bindings.get(slot); }
    String motion(String internalState) throws JSONException { return animationStates.getString(internalState); }
    private Asset asset(String id) throws IOException {
        Asset entry = entries.get(id);
        if (entry == null)
            throw new IOException("Missing declared artwork: " + id);
        return entry;
    }

    long duration(String id, String clip) throws IOException, JSONException {
        JSONObject data = asset(id).definition.getJSONObject("clips").getJSONObject(clip);
        return (long)Math.ceil(data.getJSONArray("frames").length() * 1000 / data.getDouble("fps"));
    }

    void draw(Canvas canvas, String id, String clip, long elapsed, float x, float y, float scale, boolean left)
        throws IOException, JSONException {
        Asset entry = asset(id);
        int frame = entry.frame(clip, elapsed);
        int saved = canvas.save();
        try {
            canvas.translate(x, y);
            canvas.scale(scale * (left && entry.mirror ? -1 : 1), scale);
            entry.source(frame, source);
            destination.set(-entry.anchorX * entry.width, -entry.anchorY * entry.height,
                            (1 - entry.anchorX) * entry.width, (1 - entry.anchorY) * entry.height);
            paint.setXfermode(entry.additive ? new PorterDuffXfermode(PorterDuff.Mode.ADD) : null);
            canvas.drawBitmap(entry.bitmap, source, destination, paint);
        } finally {
            paint.setXfermode(null);
            canvas.restoreToCount(saved);
        }
    }

    void box(Canvas canvas, String id, String clip, RectF bounds) throws IOException, JSONException {
        Asset entry = asset(id);
        entry.source(entry.frame(clip, 0), source);
        JSONArray insets = entry.definition.optJSONArray("stretch");
        if (insets == null) {
            canvas.drawBitmap(entry.bitmap, source, bounds, paint);
            return;
        }
        int left = insets.getInt(0), top = insets.getInt(1), right = insets.getInt(2), bottom = insets.getInt(3);
        float sx = entry.width / entry.frameWidth;
        float sy = entry.height / entry.frameHeight;
        float shrink = Math.min(1, Math.min(bounds.width() / Math.max(1, (left + right) * sx),
                                           bounds.height() / Math.max(1, (top + bottom) * sy)));
        int[] xs = {source.left, source.left + left, source.right - right, source.right};
        int[] ys = {source.top, source.top + top, source.bottom - bottom, source.bottom};
        float[] dx = {bounds.left, bounds.left + left * sx * shrink,
                      bounds.right - right * sx * shrink, bounds.right};
        float[] dy = {bounds.top, bounds.top + top * sy * shrink,
                      bounds.bottom - bottom * sy * shrink, bounds.bottom};
        for (int row = 0; row < 3; row++) {
            for (int column = 0; column < 3; column++) {
                source.set(xs[column], ys[row], xs[column + 1], ys[row + 1]);
                destination.set(dx[column], dy[row], dx[column + 1], dy[row + 1]);
                canvas.drawBitmap(entry.bitmap, source, destination, paint);
            }
        }
    }

    private static final class Asset {
        final JSONObject definition;
        final Bitmap bitmap;
        final int frameWidth, frameHeight, columns;
        final float width, height, anchorX, anchorY;
        final boolean mirror, additive;

        Asset(JSONObject definition, Bitmap bitmap) throws JSONException, IOException {
            this.definition = definition;
            this.bitmap = bitmap;
            JSONArray size = definition.getJSONArray("frame_size");
            frameWidth = size.getInt(0);
            frameHeight = size.getInt(1);
            require(frameWidth > 0 && frameHeight > 0 && bitmap.getWidth() % frameWidth == 0 &&
                    bitmap.getHeight() % frameHeight == 0, "Invalid artwork frame grid");
            columns = bitmap.getWidth() / frameWidth;
            JSONArray display = definition.getJSONArray("display_size");
            width = (float)display.getDouble(0);
            height = (float)display.getDouble(1);
            JSONArray anchor = definition.getJSONArray("anchor");
            anchorX = (float)anchor.getDouble(0);
            anchorY = (float)anchor.getDouble(1);
            mirror = definition.getString("directions").equals("mirror-x");
            additive = definition.getString("blend").equals("add");
            JSONObject clips = definition.getJSONObject("clips");
            Iterator<String> names = clips.keys();
            int frameCount = columns * (bitmap.getHeight() / frameHeight);
            while (names.hasNext()) {
                JSONObject clip = clips.getJSONObject(names.next());
                JSONArray frames = clip.getJSONArray("frames");
                require(frames.length() > 0 && clip.getDouble("fps") >= 1 && clip.getDouble("fps") <= 30,
                        "Invalid artwork clip duration");
                for (int i = 0; i < frames.length(); i++)
                    require(frames.getInt(i) >= 0 && frames.getInt(i) < frameCount, "Artwork frame outside sheet");
            }
        }

        int frame(String name, long elapsed) throws JSONException {
            JSONObject clip = definition.getJSONObject("clips").getJSONObject(name);
            JSONArray frames = clip.getJSONArray("frames");
            long position = (long)Math.floor(Math.max(0, elapsed) * clip.getDouble("fps") / 1000);
            int index = clip.getBoolean("loop") ? (int)(position % frames.length())
                                               : (int)Math.min(position, frames.length() - 1);
            return frames.getInt(index);
        }

        void source(int frame, Rect result) {
            int x = (frame % columns) * frameWidth;
            int y = (frame / columns) * frameHeight;
            result.set(x, y, x + frameWidth, y + frameHeight);
        }
    }
}
