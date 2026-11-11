package org.ew4.rebuild;

import android.content.res.AssetManager;
import android.graphics.*;
import android.opengl.ETC1;
import android.opengl.ETC1Util;
import android.util.Log;
import android.util.LruCache;
import java.io.*;
import java.nio.*;
import java.util.*;
import org.json.*;

/** Presentation only: no rule changes, random draws or writes to the game state. */
final class BattlefieldArt {
    private final AssetManager assets;
    private final JSONObject catalog;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Paint health = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint particlePaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Paint unitFramePaint = new Paint();
    private final PorterDuffXfermode additive = new PorterDuffXfermode(PorterDuff.Mode.ADD);
    private final Rect source = new Rect();
    private final RectF destination = new RectF();
    private final java.util.concurrent.ConcurrentHashMap<String, Animation> animations =
        new java.util.concurrent.ConcurrentHashMap<>();
    private final Set<String> reported = java.util.concurrent.ConcurrentHashMap.newKeySet();
    private final LruCache<String, Bitmap> bitmaps = new LruCache<String, Bitmap>(48 * 1024 * 1024) {
        @Override
        protected int sizeOf(String key, Bitmap bitmap) {
            return bitmap.getAllocationByteCount();
        }
    };
    private static final class UnitFrame {
        final Bitmap bitmap;
        final RectF bounds;
        UnitFrame(Bitmap bitmap, RectF bounds) {
            this.bitmap = bitmap;
            this.bounds = bounds;
        }
    }
    // UI-owned, disposable presentation data. Eviction leaves in-flight Canvas
    // references alive; recycling here could invalidate the render thread.
    private final LruCache<String, UnitFrame> unitFrames = new LruCache<String, UnitFrame>(16 * 1024 * 1024) {
        @Override protected int sizeOf(String key, UnitFrame frame) {
            return frame.bitmap.getAllocationByteCount();
        }
    };
    final BitmapShader ground;
    private final BitmapText typography;
    private final OriginalArt originalArt;
    private boolean originalEnabled;

    BattlefieldArt(AssetManager assets) throws IOException, JSONException {
        this.assets = assets;
        catalog = json("catalog.json");
        typography = new BitmapText(assets);
        try {
            originalArt = OriginalArt.optional(assets);
        } catch (Exception failure) {
            throw new IOException("Original artwork package failed: " + failure.getMessage(), failure);
        }
        try (InputStream input = assets.open("visual/map_pt.pkm")) {
            ETC1Util.ETC1Texture texture = ETC1Util.createTexture(input);
            int width = texture.getWidth(), height = texture.getHeight();
            ByteBuffer pixels = ByteBuffer.allocateDirect(width * height * 2).order(ByteOrder.nativeOrder());
            ETC1.decodeImage(texture.getData(), pixels, width, height, 2, width * 2);
            Bitmap bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.RGB_565);
            pixels.position(0);
            bitmap.copyPixelsFromBuffer(pixels);
            ground = new BitmapShader(bitmap, Shader.TileMode.REPEAT, Shader.TileMode.REPEAT);
        }
    }

    private JSONObject json(String name) throws IOException, JSONException {
        try (InputStream input = assets.open("visual/" + name);
             ByteArrayOutputStream output = new ByteArrayOutputStream()) {
            byte[] bytes = new byte[8192];
            for (int count; (count = input.read(bytes)) != -1;)
                output.write(bytes, 0, count);
            return new JSONObject(new String(output.toByteArray(), "UTF-8"));
        }
    }

    GameOptions defaultOptions() throws JSONException {
        return GameOptions.fromJson(catalog.getJSONObject("optionsDefaults"));
    }

    private Bitmap bitmap(String name) throws IOException {
        Bitmap result = bitmaps.get(name);
        if (result == null) {
            String file = catalog.optJSONObject("textures").optString(name, name + ".png");
            try (InputStream input = assets.open("visual/" + file)) {
                if (file.endsWith(".pkm")) {
                    ETC1Util.ETC1Texture texture = ETC1Util.createTexture(input);
                    int width = texture.getWidth(), height = texture.getHeight();
                    ByteBuffer pixels =
                        ByteBuffer.allocateDirect(width * height * 2).order(ByteOrder.nativeOrder());
                    ETC1.decodeImage(texture.getData(), pixels, width, height, 2, width * 2);
                    result = Bitmap.createBitmap(width, height, Bitmap.Config.RGB_565);
                    pixels.position(0);
                    result.copyPixelsFromBuffer(pixels);
                } else
                    result = BitmapFactory.decodeStream(input);
            }
            if (result == null)
                throw new IOException("Cannot decode original texture " + name);
            bitmaps.put(name, result);
        }
        return result;
    }

    static float worldX(int id, int width) { return (id % width) * 64 - ((id / width) % 2 == 0 ? 32 : 0); }
    static float worldY(int id, int width) { return (id / width - 1) * 54; }

    boolean hasOriginalArt() { return originalArt != null; }
    void useOriginalArt(boolean enabled) {
        if (enabled && originalArt == null)
            throw new IllegalStateException("No original artwork package is installed");
        originalEnabled = enabled;
        Log.i("EW4OriginalArt", "Theme selected: " + (enabled ? originalArt.themeId : "legacy"));
    }
    private String originalBinding(String slot) {
        return originalEnabled ? originalArt.binding(slot) : null;
    }
    private String originalMotion(String kind) throws JSONException {
        return originalArt.motion(kind);
    }
    boolean originalGround(Canvas canvas, int id, int width) throws JSONException, IOException {
        if (!originalEnabled)
            return false;
        JSONArray cell = catalog.getJSONObject("maps").getJSONObject(Integer.toString(width))
                            .getJSONArray("cells").getJSONArray(id);
        String resource = originalBinding("terrain/" + cell.getInt(0));
        if (resource == null)
            return false;
        originalArt.draw(canvas, resource, "still", 0, worldX(id, width), worldY(id, width), 1, false);
        return true;
    }
    boolean originalUi(Canvas canvas, String name, RectF bounds, String state) throws IOException, JSONException {
        String resource = originalBinding("ui/" + name);
        if (resource == null)
            return false;
        originalArt.box(canvas, resource, state, bounds);
        return true;
    }
    long originalEffectDuration() throws IOException, JSONException {
        String resource = originalBinding("effect/attack");
        return resource == null ? 0 : originalArt.duration(resource, "play");
    }
    void originalEffect(Canvas canvas, long elapsed, float x, float y) throws IOException, JSONException {
        // An already queued cue finishes even if the user changes the theme while paused.
        String resource = originalArt.binding("effect/attack");
        if (resource == null)
            throw new IOException("Original effect binding disappeared during playback");
        originalArt.draw(canvas, resource, "play", elapsed, x, y, 1, false);
    }

    private String scenario(String session) {
        int end = session.indexOf(".btl");
        return end < 0 ? "" : session.substring(0, end + 4);
    }

    JSONObject areaNames(String session) throws JSONException {
        return catalog.getJSONObject("areaNames").getJSONObject(scenario(session));
    }

    int countryColor(String session, int country) throws JSONException {
        JSONArray colors = catalog.getJSONObject("countryColors").optJSONArray(scenario(session));
        if (country < 0 || colors == null || country >= colors.length())
            return Color.TRANSPARENT;
        JSONArray rgba = colors.getJSONArray(country);
        return Color.argb(rgba.getInt(3), rgba.getInt(0), rgba.getInt(1), rgba.getInt(2));
    }

    String countryFlag(String session, int country, String fallback) throws JSONException {
        JSONArray flags = catalog.getJSONObject("countryFlags").optJSONArray(scenario(session));
        return flags == null ? fallback : flags.optString(country, fallback);
    }

    void commanderMark(Canvas canvas, int id, float x, float y) throws JSONException, IOException {
        String name = catalog.getJSONObject("commanders").getString(Integer.toString(id));
        sprite(canvas, "commandermark", "board_smallgenerals.png", x, y);
        sprite(canvas, "commandermark", name, x, y - 25);
    }

    void portrait(Canvas canvas, int id, RectF bounds) throws JSONException, IOException {
        String name = catalog.getJSONObject("commanders").getString(Integer.toString(id));
        namedPortrait(canvas, name, bounds);
    }

    void namedPortrait(Canvas canvas, String name, RectF bounds) throws JSONException, IOException {
        String original = originalBinding("portrait/" + name);
        if (original != null) {
            originalArt.box(canvas, original, "still", bounds);
            return;
        }
        for (String atlas : new String[] {"commanders1", "commanders2", "princesses"}) {
            JSONArray rect = catalog.getJSONObject("atlases").getJSONObject(atlas).optJSONArray(name);
            if (rect != null) {
                drawRegion(canvas, atlas, rect, bounds);
                return;
            }
        }
        throw new IOException("Missing commander portrait " + name);
    }

    void princessSketch(Canvas canvas, int id, RectF bounds) throws JSONException, IOException {
        String name = catalog.getJSONObject("commanders").getString(Integer.toString(id));
        name = name.substring(0, name.length() - 4) + "_sketch.png";
        drawRegion(canvas, "princesses_sketch",
                   catalog.getJSONObject("atlases").getJSONObject("princesses_sketch").getJSONArray(name), bounds);
    }

    JSONObject hudElement(String id) throws JSONException {
        return catalog.getJSONObject("battleHud").getJSONObject(id);
    }

    String technologyName(int type) throws JSONException {
        return catalog.getJSONArray("technologyNames").getString(type);
    }
    String unitDescription(int type) throws JSONException {
        return catalog.getJSONArray("unitDescriptions").getString(type);
    }
    JSONObject battleInspectionForm(String name) throws JSONException {
        return catalog.getJSONObject("battleInspectionForms").getJSONObject(name);
    }
    String technologyIcon(int type) throws JSONException {
        return catalog.getJSONArray("technologyIcons").getString(type);
    }
    JSONObject selectionForm(String id) throws JSONException {
        return catalog.getJSONObject("selectionForms").getJSONObject(id);
    }

    JSONObject selectionLine(int line) throws JSONException {
        return catalog.getJSONArray("selectionLines").getJSONObject(line);
    }

    JSONObject selectionBattle(String file) throws JSONException {
        return catalog.getJSONObject("selectionBattles").getJSONObject(file);
    }

    String selectionFlag(String file, String country) throws JSONException {
        return catalog.getJSONObject("selectionCountryFlags").getJSONObject(file).getString(country);
    }

    void texture(Canvas canvas, String name, Rect crop, RectF bounds) throws IOException {
        paint.setAlpha(255);
        canvas.drawBitmap(bitmap(name), crop, bounds, paint);
    }

    JSONObject homeText() throws JSONException { return catalog.getJSONObject("homeText"); }
    JSONObject conquestResultForm() throws JSONException { return catalog.getJSONObject("conquestResultForm"); }
    JSONObject outcomeForm(String name) throws JSONException {
        return catalog.getJSONObject("outcomeForms").getJSONObject(name);
    }
    String outcomeText(String name) throws JSONException { return catalog.getJSONObject("outcomeText").getString(name); }
    JSONArray outcomeCommanderProfile(int id) throws JSONException {
        return catalog.getJSONObject("outcomeCommanderProfiles").getJSONArray(Integer.toString(id));
    }
    void naturalTexture(Canvas canvas, String name, float x, float y) throws IOException {
        paint.setAlpha(255);
        canvas.drawBitmap(bitmap(name), x, y, paint);
    }
    String conquestResultText(String name) throws JSONException {
        return catalog.getJSONObject("conquestResultText").getString(name);
    }
    String conquestResultPicture(String file) throws JSONException {
        int index = Integer.parseInt(file.substring("conquest".length(), file.indexOf('.'))) - 1;
        return catalog.getJSONArray("conquestResultPictures").getString(index);
    }
    JSONObject purchaseCards() throws JSONException { return catalog.getJSONObject("purchaseCards"); }
    JSONObject battleMessageForm(String name) throws JSONException {
        return catalog.getJSONObject("battleMessageForms").getJSONObject(name);
    }
    JSONObject purchaseForm(String name) throws JSONException {
        return catalog.getJSONObject("purchaseForms").getJSONObject(name).getJSONObject("attributes");
    }
    JSONObject itemInfo(int id) throws JSONException {
        return catalog.getJSONObject("headquartersItems").getJSONObject(Integer.toString(id));
    }
    JSONObject skillInfo(int id) throws JSONException {
        return catalog.getJSONObject("headquartersSkills").getJSONObject(Integer.toString(id));
    }

    void mainTitle(Canvas canvas, float x, float y, float scale) throws JSONException, IOException {
        JSONArray r = catalog.getJSONArray("mainTitle");
        texture(canvas, "main-title.png",
                new Rect(r.getInt(0), r.getInt(1), r.getInt(0) + r.getInt(2), r.getInt(1) + r.getInt(3)),
                new RectF(x, y, x + r.getInt(2) * scale, y + r.getInt(3) * scale));
    }

    void flag(Canvas canvas, String name, RectF bounds) throws JSONException, IOException {
        drawRegion(canvas, "image_flag_hd",
                   catalog.getJSONObject("atlases").getJSONObject("image_flag_hd").getJSONArray(name + "1.png"),
                   bounds);
    }

    void uiNatural(Canvas canvas, String name, float x, float y) throws JSONException, IOException {
        JSONArray rect = catalog.getJSONObject("atlases").getJSONObject(uiAtlas(name)).getJSONArray(name);
        uiImage(canvas, name, new RectF(x, y, x + rect.getInt(2), y + rect.getInt(3)));
    }

    private String uiAtlas(String name) throws JSONException {
        for (String atlas : new String[] {"image_ui", "image_recruit", "image_recruit2", "image_recruit3", "image_complete_hd"})
            if (catalog.getJSONObject("atlases").getJSONObject(atlas).has(name))
                return atlas;
        throw new JSONException("Missing original UI image " + name);
    }

    private void drawRegion(Canvas canvas, String atlas, JSONArray rect, RectF bounds)
        throws JSONException, IOException {
        int x = rect.getInt(0), y = rect.getInt(1);
        source.set(x, y, x + rect.getInt(2), y + rect.getInt(3));
        paint.setAlpha(255);
        canvas.drawBitmap(bitmap(atlas), source, bounds, paint);
    }

    void uiImage(Canvas canvas, String name, RectF bounds) throws JSONException, IOException {
        if (originalUi(canvas, name, bounds, "normal"))
            return;
        String atlas = uiAtlas(name);
        drawRegion(canvas, atlas, catalog.getJSONObject("atlases").getJSONObject(atlas).getJSONArray(name),
                   bounds);
    }
    void uiTinted(Canvas canvas, String name, RectF bounds, int color) throws JSONException, IOException {
        paint.setColorFilter(new PorterDuffColorFilter(color, PorterDuff.Mode.MULTIPLY));
        try { uiImage(canvas, name, bounds); }
        finally { paint.setColorFilter(null); }
    }

    void uiBox(Canvas canvas, String name, RectF bounds, int border) throws JSONException, IOException {
        if (originalUi(canvas, name, bounds, "normal"))
            return;
        String atlas = uiAtlas(name);
        JSONArray rect = catalog.getJSONObject("atlases").getJSONObject(atlas).getJSONArray(name);
        int x = rect.getInt(0), y = rect.getInt(1), w = rect.getInt(2), h = rect.getInt(3);
        // These two sprites include a nine-pixel drop shadow. Window bounds
        // describe the opaque panel, not that shadow: stretching the whole
        // sprite puts the title and controls over a transparent, inset edge.
        boolean title = name.equals("form_title.png");
        if (title || name.equals("form_back.png")) {
            x += 9;
            y += 9;
            w -= 18;
            h = title ? 23 : h - 18;
            border = title ? 2 : 1;
        }
        int edge = Math.min(border, Math.min(w, h) / 2);
        float horizontalEdge = Math.min(edge, bounds.width() / 2);
        float verticalEdge = Math.min(edge, bounds.height() / 2);
        int[] xs = {x, x + edge, x + w - edge, x + w};
        int[] ys = {y, y + edge, y + h - edge, y + h};
        float[] dx = {bounds.left, bounds.left + horizontalEdge, bounds.right - horizontalEdge, bounds.right};
        float[] dy = {bounds.top, bounds.top + verticalEdge, bounds.bottom - verticalEdge, bounds.bottom};
        paint.setAlpha(255);
        for (int row = 0; row < 3; row++)
            for (int col = 0; col < 3; col++) {
                source.set(xs[col], ys[row], xs[col + 1], ys[row + 1]);
                destination.set(dx[col], dy[row], dx[col + 1], dy[row + 1]);
                canvas.drawBitmap(bitmap(atlas), source, destination, paint);
            }
        if (title && bounds.width() >= 160 && bounds.height() >= 20) {
            uiNatural(canvas, "common_pattern.png", bounds.left + 27, bounds.top + (bounds.height() - 12) / 2);
            uiNatural(canvas, "common_pattern.png", bounds.right - 38, bounds.top + (bounds.height() - 12) / 2);
        }
    }

    float textWidth(String font, String text) { return typography.layout(font, text, 0)[0]; }

    float[] textLayout(String font, String text, float width) { return typography.layout(font, text, width); }

    void text(Canvas canvas, String font, String text, float x, float y, int color) throws IOException {
        text(canvas, typography.layout(font, text, 0), x, y, color);
    }

    void text(Canvas canvas, float[] layout, float x, float y, int color) throws IOException {
        paint.setColorFilter(new PorterDuffColorFilter(color, PorterDuff.Mode.MULTIPLY));
        paint.setColor(color);
        paint.setAlpha(255);
        try {
            for (int i = 2; i < layout.length; i += 8) {
                int font = (int)layout[i];
                float px = x + layout[i + 6], py = y + layout[i + 7];
                if (font < 0) {
                    char code = (char)layout[i + 1];
                    missing("font:" + code);
                    paint.setTextSize(14);
                    canvas.drawText(Character.toString(code), px, py + 14, paint);
                    continue;
                }
                int gx = (int)layout[i + 2], gy = (int)layout[i + 3];
                int w = (int)layout[i + 4], h = (int)layout[i + 5];
                source.set(gx, gy, gx + w, gy + h);
                destination.set(px, py, px + w, py + h);
                canvas.drawBitmap(bitmap(typography.names[font]), source, destination, paint);
            }
        } finally {
            paint.setColorFilter(null);
        }
    }

    void coast(Canvas canvas, int width) throws JSONException, IOException {
        paint.setAntiAlias(false);
        JSONObject map = catalog.getJSONObject("maps").getJSONObject(Integer.toString(width));
        int columns = map.getInt("columns"), rows = (map.getInt("height") + 61) / 62;
        JSONArray indices = map.getJSONArray("indices");
        Rect clip = canvas.getClipBounds();
        for (int row = Math.max(0, clip.top / 62); row < Math.min(rows, clip.bottom / 62 + 1); row++) {
            for (int col = Math.max(0, clip.left / 62); col < Math.min(columns, clip.right / 62 + 1); col++) {
                int id = indices.getInt(row * columns + col);
                if (id < 0)
                    continue;
                int x = (id % 4) * 64 + 1, y = ((id % 16) / 4) * 64 + 1;
                source.set(x, y, x + 62, y + 62);
                destination.set(col * 62, row * 62, (col + 1) * 62, (row + 1) * 62);
                paint.setAlpha(255);
                canvas.drawBitmap(bitmap("map" + map.getInt("id") + "_" + (id / 16 + 1)), source, destination,
                                  paint);
            }
        }
        paint.setAntiAlias(true);
    }

    boolean sprite(Canvas canvas, String atlas, String name, float x, float y) throws JSONException, IOException {
        JSONArray rect = catalog.getJSONObject("atlases").getJSONObject(atlas).optJSONArray(name);
        if (rect == null) {
            missing(atlas + ":" + name);
            return false;
        }
        return sprite(canvas, atlas, rect, x - (float)rect.getDouble(4), y - (float)rect.getDouble(5), 1);
    }

    private boolean sprite(Canvas canvas, String atlas, JSONArray rect, float x, float y, float alpha)
        throws JSONException, IOException {
        int left = rect.getInt(0), top = rect.getInt(1), width = rect.getInt(2), height = rect.getInt(3);
        source.set(left, top, left + width, top + height);
        destination.set(x, y, x + width, y + height);
        paint.setAlpha(Math.max(0, Math.min(255, (int)(alpha * 255))));
        canvas.drawBitmap(bitmap(atlas), source, destination, paint);
        return true;
    }

    private void missing(String key) {
        if (reported.add(key))
            Log.w("EW4Art", "Unresolved original presentation: " + key);
    }

    void terrain(Canvas canvas, int id, int width) throws JSONException, IOException {
        JSONArray cell = catalog.getJSONObject("maps")
                             .getJSONObject(Integer.toString(width))
                             .getJSONArray("cells")
                             .getJSONArray(id);
        JSONArray types = catalog.getJSONArray("terrain");
        for (int offset : new int[] {0, 4}) {
            int type = cell.getInt(offset), variant = cell.getInt(offset + 1);
            if (type <= 1 || type == 11)
                continue;
            // Visual offsets are signed bytes in the frozen twelve-byte world cell.
            float x = (byte)cell.getInt(offset + 2), y = (byte)cell.getInt(offset + 3);
            sprite(canvas, "tiles", types.getJSONArray(type).getString(variant), x, y);
        }
    }

    void building(Canvas canvas, int[] tile, String session) throws JSONException, IOException {
        if (tile[9] < 0)
            return;
        String slot = tile[21] >= 0 ? "capital/" + tile[10] : "building/" + tile[9] + "/" + tile[10];
        String original = originalBinding(slot);
        if (original != null) {
            originalArt.draw(canvas, original, "still", 0, 0, 0, 1, false);
            return;
        }
        int end = session.indexOf(".btl");
        JSONObject styles =
            end < 0 ? null : catalog.getJSONObject("buildingStyles").optJSONObject(session.substring(0, end + 4));
        int style = styles == null ? 1 : styles.optInt(Integer.toString(tile[0]), 1);
        String name;
        if (tile[21] >= 0)
            name = catalog.getJSONObject("capitals").getString(Integer.toString(tile[21]));
        else if (tile[9] == 3)
            name = "port_" + style + ".png";
        else if (tile[9] == 4)
            name = "farm_" + style + "_lv" + tile[10] + ".png";
        else
            name = new String[] {"city", "factory", "stable"}[tile[9]] + (style == 1 ? "_west_lv" : "_east_lv") +
                   tile[10] + ".png";
        sprite(canvas, "buildings", name, 0, 0);
    }

    private JSONObject unitDefinition(int[] tile, String country) throws JSONException {
        String type = catalog.getJSONArray("armyNames").getString(tile[17]);
        JSONObject all = catalog.getJSONObject("motions");
        for (String key :
             new String[] {type + " " + country + " " + (tile[18] + 1), type + " " + (tile[18] + 1), type}) {
            JSONObject found = all.optJSONObject(key);
            if (found != null)
                return found;
        }
        missing("motion:" + type + ":" + country);
        return null;
    }
    private JSONObject motion(JSONObject unit, int[] tile, String kind) throws JSONException {
        JSONArray motions = unit.getJSONArray("motions");
        for (int i = 0; i < motions.length(); i++) {
            JSONObject candidate = motions.getJSONObject(i);
            String direction = candidate.optString("dir", "all");
            if (candidate.getString("type").equals(kind) &&
                (direction.equals("all") || direction.equals(tile[19] != 0 ? "right" : "left")))
                return candidate;
        }
        return null;
    }
    JSONArray soundFiles() throws JSONException { return catalog.getJSONArray("sounds"); }
    JSONArray particles(String name) throws JSONException {
        return catalog.getJSONObject("particles").getJSONArray(name);
    }
    JSONArray effectTimeline(int[] tile, String country) throws JSONException {
        if (tile.length == 0 || tile[20] != 0)
            return new JSONArray();
        JSONObject unit = unitDefinition(tile, country);
        JSONObject clip = unit == null ? null : motion(unit, tile, "attack");
        if (clip == null || !clip.has("effect"))
            return new JSONArray();
        String name = clip.getString("effect") + (tile[19] != 0 ? " right" : " left");
        return catalog.getJSONObject("effectTimelines").getJSONArray(name);
    }
    float[] effectAnchor(int[] tile, String country) throws JSONException {
        JSONObject unit = unitDefinition(tile, country);
        if (unit == null)
            return new float[] {0, 0};
        JSONObject clip = motion(unit, tile, "attack");
        boolean mirror = clip != null && clip.optString("dir", "all").equals("all") && tile[19] == 0;
        return new float[] {(float)unit.getDouble("x") * (mirror ? -1 : 1), (float)unit.getDouble("y")};
    }
    void particle(Canvas canvas, String name, float width, float height, int color, boolean add)
        throws JSONException, IOException {
        JSONArray rect = catalog.getJSONObject("atlases").getJSONObject("eff").getJSONArray(name);
        int left = rect.getInt(0), top = rect.getInt(1), w = rect.getInt(2), h = rect.getInt(3);
        source.set(left, top, left + w, top + h);
        float x = -(float)rect.getDouble(4) * width / w, y = -(float)rect.getDouble(5) * height / h;
        destination.set(x, y, x + width, y + height);
        particlePaint.setAlpha(Color.alpha(color));
        particlePaint.setColorFilter(new PorterDuffColorFilter(color | 0xff000000, PorterDuff.Mode.MULTIPLY));
        particlePaint.setXfermode(add ? additive : null);
        canvas.drawBitmap(bitmap("eff"), source, destination, particlePaint);
    }
    private Animation animation(String resource) throws JSONException, IOException {
        Animation found = animations.get(resource);
        if (found == null) {
            found = new Animation(resource, json(resource + ".json"));
            animations.put(resource, found);
        }
        return found;
    }
    // Parse immutable animation definitions on the worker before publishing a
    // battle snapshot. Canvas, Paint and bitmap decoding remain UI-owned.
    void prepareAnimations(JSONObject state) throws JSONException, IOException {
        JSONArray tiles = state.getJSONArray("tiles");
        JSONObject countries = state.getJSONObject("visualCountries");
        for (int i = 0; i < tiles.length(); i++) {
            JSONArray values = tiles.getJSONArray(i);
            if (values.getInt(4) < 0 || values.getInt(20) != 0)
                continue;
            int[] tile = new int[values.length()];
            for (int j = 0; j < tile.length; j++)
                tile[j] = values.getInt(j);
            JSONObject unit = unitDefinition(tile, countries.optString(Integer.toString(tile[2]), ""));
            if (unit != null)
                animation(unit.getString("resource"));
        }
    }
    long motionDuration(int[] tile, String country, String kind) throws JSONException, IOException {
        if (tile[20] != 0)
            return 0;
        String original = originalBinding("unit/" + tile[17]);
        if (original != null)
            return originalArt.duration(original, originalMotion(kind));
        JSONObject unit = unitDefinition(tile, country);
        JSONObject clip = unit == null ? null : motion(unit, tile, kind);
        if (clip == null)
            return 0;
        Animation animation = animation(unit.getString("resource"));
        Integer index = animation.names.get(clip.getString("name"));
        if (index == null)
            throw new JSONException("Missing motion " + clip.getString("name"));
        return (long)Math.ceil(animation.lengths[index] * 1000d / animation.fps);
    }
    boolean unit(Canvas canvas, int[] tile, String country, long elapsed, float displayScale,
                 float screenX, float screenY)
        throws JSONException, IOException {
        // Keep the original component rendering when enlarged beyond its source
        // resolution. Facing and unit offsets remain outside the frame cache.
        float scale = displayScale * .5f;
        return unit(canvas, tile, country, "ready", elapsed, scale > 0 && scale <= 1 ? scale : 0,
                    screenX, screenY);
    }
    boolean unit(Canvas canvas, int[] tile, String country, String kind, long elapsed)
        throws JSONException, IOException {
        return unit(canvas, tile, country, kind, elapsed, 0, 0, 0);
    }
    private boolean unit(Canvas canvas, int[] tile, String country, String kind, long elapsed, float cachedScale,
                         float screenX, float screenY)
        throws JSONException, IOException {
        if (tile[20] != 0)
            return sprite(canvas, "buildings", "transportship" + (tile[19] != 0 ? "1" : "2") + ".png", 0, 0);
        String original = originalBinding("unit/" + tile[17]);
        if (original != null) {
            originalArt.draw(canvas, original, originalMotion(kind), elapsed, 0, 0, 1, tile[19] == 0);
            return true;
        }
        if (kind.equals("move"))
            kind = "ready";
        JSONObject unit = unitDefinition(tile, country);
        if (unit == null)
            return false;
        JSONObject clip = motion(unit, tile, kind);
        if (clip == null) {
            if (kind.equals("attack"))
                missing("attack:" + unit.getString("resource") + ":" + tile[17]);
            clip = motion(unit, tile, "ready");
        }
        if (clip == null)
            return false;
        Animation animation = animation(unit.getString("resource"));
        Integer index = animation.names.get(clip.getString("name"));
        if (index == null)
            throw new JSONException("Missing motion " + clip.getString("name"));
        float frame = elapsed * animation.fps / 1000f;
        if (!kind.equals("ready"))
            frame = Math.min(frame, animation.lengths[index] - 1);
        int saved = canvas.save();
        canvas.scale(.5f, .5f);
        boolean mirrored = clip.optString("dir", "all").equals("all") && tile[19] == 0;
        if (mirrored)
            canvas.scale(-1, 1);
        float unitX = (float)unit.getDouble("x"), unitY = (float)unit.getDouble("y");
        canvas.translate(unitX, unitY);
        // Match the source components' subpixel placement before composing.
        // A cache entry is then submitted one-to-one to screen pixels, including
        // mirrored units, rather than filtering a completed image a second time.
        float phaseX = (mirrored ? -screenX : screenX) + cachedScale * unitX;
        float phaseY = screenY + cachedScale * unitY;
        phaseX -= (float)Math.floor(phaseX);
        phaseY -= (float)Math.floor(phaseY);
        if (cachedScale <= 0 || !animation.drawCached(canvas, index, frame, cachedScale, phaseX, phaseY))
            animation.draw(canvas, index, frame, 1, 0);
        canvas.restoreToCount(saved);
        return true;
    }
    void unitStatus(Canvas canvas, int[] tile, int playerCountry, int playerGroup, boolean selected)
        throws JSONException, IOException {
        String color = tile[2] == playerCountry ? "blue" : tile[3] == playerGroup ? "green" : "red";
        sprite(canvas, "buildings", "hpbar_" + color + ".png", -20, 15);
        health.setColor(0xff68d936);
        health.setStyle(Paint.Style.STROKE);
        health.setStrokeWidth(2.5f);
        float portion = tile[6] <= 0 ? 0 : Math.max(0, Math.min(1, tile[5] / (float)tile[6]));
        canvas.drawArc(-29, 6, -11, 24, -90, 360 * portion, false, health);
        sprite(canvas, "buildings", "mark_unit_" + (tile[20] != 0 ? 18 : tile[17]) + ".png", -20, 15);
        if (selected) {
            String strength = Integer.toString(tile[5]);
            text(canvas, "font_char_3", strength, -textWidth("font_char_3", strength) / 2, 17, Color.WHITE);
        }
        if (tile[11] >= 0)
            commanderMark(canvas, tile[11], 16, -16);
    }

    private final class Animation {
        final String resource;
        final float fps;
        final HashMap<String, Integer> names = new HashMap<>();
        final Element[] elements;
        final Key[][][] layers;
        final int[] lengths;
        final float[] originsX, originsY;
        final String[] spriteNames;
        final JSONArray[] spriteRects;

        final class Element {
            final Matrix matrix = new Matrix();
            final float alpha;
            final int start, mode;
            Element(JSONArray data) throws JSONException {
                matrix.setValues(new float[] {(float)data.getDouble(0), (float)data.getDouble(2),
                    (float)data.getDouble(4), (float)data.getDouble(1), (float)data.getDouble(3),
                    (float)data.getDouble(5), 0, 0, 1});
                alpha = (float)data.getDouble(6);
                start = data.getInt(7);
                mode = data.getInt(8);
            }
        }
        final class Reference {
            final Element element;
            final int child;
            Reference(JSONArray data) throws JSONException {
                element = elements[data.getInt(0)];
                child = data.getInt(1);
            }
        }
        final class Key {
            final int frame;
            final Reference[] references;
            Key(JSONArray data) throws JSONException {
                frame = data.getInt(0);
                JSONArray values = data.getJSONArray(1);
                references = new Reference[values.length()];
                for (int i = 0; i < references.length; ++i)
                    references[i] = new Reference(values.getJSONArray(i));
            }
        }
        Animation(String resource, JSONObject data) throws JSONException {
            this.resource = resource;
            JSONArray items = data.getJSONArray("items");
            fps = (float)data.getDouble("fps");
            JSONArray transforms = data.getJSONArray("elements");
            elements = new Element[transforms.length()];
            for (int i = 0; i < elements.length; ++i)
                elements[i] = new Element(transforms.getJSONArray(i));
            int count = items.length();
            layers = new Key[count][][];
            lengths = new int[count];
            originsX = new float[count];
            originsY = new float[count];
            spriteNames = new String[count];
            spriteRects = new JSONArray[count];
            JSONObject atlas = catalog.getJSONObject("atlases").getJSONObject(resource);
            for (int i = 0; i < count; ++i) {
                JSONArray item = items.getJSONArray(i);
                String name = item.getString(0);
                names.put(name, i);
                lengths[i] = item.getInt(4);
                originsX[i] = -(float)item.getDouble(1);
                originsY[i] = -(float)item.getDouble(2);
                spriteNames[i] = name + ".png";
                spriteRects[i] = atlas.optJSONArray(spriteNames[i]);
                JSONArray rows = item.getJSONArray(5);
                layers[i] = new Key[rows.length()][];
                for (int l = 0; l < rows.length(); ++l) {
                    JSONArray keys = rows.getJSONArray(l);
                    layers[i][l] = new Key[keys.length()];
                    for (int k = 0; k < keys.length(); ++k)
                        layers[i][l][k] = new Key(keys.getJSONArray(k));
                }
            }
        }

        boolean drawCached(Canvas canvas, int index, float time, float scale, float phaseX, float phaseY)
            throws JSONException, IOException {
            int frame = Math.max(0, (int)time % Math.max(1, lengths[index]));
            String key = resource + ":" + index + ":" + frame + ":" + Float.floatToIntBits(scale) +
                ":" + Float.floatToIntBits(phaseX) + ":" + Float.floatToIntBits(phaseY);
            UnitFrame cached = unitFrames.get(key);
            if (cached == null) {
                RectF bounds = new RectF();
                measure(index, frame, new Matrix(), bounds, 0);
                if (bounds.isEmpty())
                    return false;
                // Compose at display resolution so fine parts undergo their
                // original minification once. Two display pixels retain edge coverage. Oversized
                // definitions use the original path rather than allocating an
                // unbounded frame or clipping their artwork.
                int left = (int)Math.floor(bounds.left * scale + phaseX) - 2;
                int top = (int)Math.floor(bounds.top * scale + phaseY) - 2;
                int width = (int)Math.ceil(bounds.right * scale + phaseX) + 2 - left;
                int height = (int)Math.ceil(bounds.bottom * scale + phaseY) + 2 - top;
                if (width <= 0 || height <= 0 || width > 1024 || height > 1024)
                    return false;
                Bitmap bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
                bitmap.setDensity(Bitmap.DENSITY_NONE);
                Canvas composed = new Canvas(bitmap);
                composed.translate(phaseX - left, phaseY - top);
                composed.scale(scale, scale);
                draw(composed, index, frame, 1, 0);
                cached = new UnitFrame(bitmap, new RectF((left - phaseX) / scale, (top - phaseY) / scale,
                    (left + width - phaseX) / scale, (top + height - phaseY) / scale));
                unitFrames.put(key, cached);
            }
            canvas.drawBitmap(cached.bitmap, null, cached.bounds, unitFramePaint);
            return true;
        }

        private void measure(int index, float time, Matrix parent, RectF bounds, int depth)
            throws JSONException, IOException {
            if (depth > 32)
                throw new IOException("Animation recursion: " + resource);
            int frame = Math.max(0, (int)time % Math.max(1, lengths[index]));
            Key[][] rows = layers[index];
            for (int l = rows.length - 1; l >= 0; --l) {
                Key chosen = null;
                for (Key key : rows[l]) {
                    if (key.frame <= frame)
                        chosen = key;
                    else
                        break;
                }
                if (chosen == null)
                    continue;
                for (Reference reference : chosen.references) {
                    Element element = reference.element;
                    Matrix transform = new Matrix(parent);
                    transform.preConcat(element.matrix);
                    int child = reference.child;
                    if (child == -1) {
                        JSONArray rect = spriteRects[index];
                        if (rect != null) {
                            RectF part = new RectF(originsX[index], originsY[index],
                                originsX[index] + rect.getInt(2), originsY[index] + rect.getInt(3));
                            transform.mapRect(part);
                            bounds.union(part);
                        }
                    } else {
                        float childTime = element.mode == 2 ? element.start : frame - chosen.frame + element.start;
                        if (element.mode == 1)
                            childTime = Math.min(childTime, lengths[child] - 1);
                        measure(child, childTime, transform, bounds, depth + 1);
                    }
                }
            }
        }

        // Definitions and transform matrices are immutable. Decode them once
        // on the loading worker instead of allocating a Matrix and float array
        // for every part of every visible unit on every rendered frame.
        void draw(Canvas canvas, int index, float time, float alpha, int depth) throws JSONException, IOException {
            if (depth > 32)
                throw new IOException("Animation recursion: " + resource);
            int length = Math.max(1, lengths[index]);
            int frame = Math.max(0, (int)time % length);
            Key[][] rows = layers[index];
            for (int l = rows.length - 1; l >= 0; --l) {
                Key chosen = null;
                for (Key key : rows[l]) {
                    if (key.frame <= frame)
                        chosen = key;
                    else
                        break;
                }
                if (chosen == null)
                    continue;
                for (Reference reference : chosen.references) {
                    Element element = reference.element;
                    int child = reference.child, saved = canvas.save();
                    canvas.concat(element.matrix);
                    float childAlpha = alpha * element.alpha;
                    if (child == -1) {
                        JSONArray rect = spriteRects[index];
                        if (rect != null)
                            sprite(canvas, resource, rect, originsX[index], originsY[index], childAlpha);
                        else
                            missing(resource + ":" + spriteNames[index]);
                    } else {
                        float childTime = element.mode == 2 ? element.start : frame - chosen.frame + element.start;
                        if (element.mode == 1)
                            childTime = Math.min(childTime, lengths[child] - 1);
                        draw(canvas, child, childTime, childAlpha, depth + 1);
                    }
                    canvas.restoreToCount(saved);
                }
            }
        }
    }
}
