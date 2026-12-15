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
    static int forceCountry(int[] tile) {
        return tile.length > 28 ? tile[28] : tile[2];
    }

    static int side(int[] tile, boolean formation, int player, int group) {
        int slot = formation ? 29 : 30;
        if (tile.length > slot && tile[slot] >= 0) return tile[slot];
        if (tile[2] == player) return 0;
        if (tile[2] < 0 || tile[3] == 4 || tile[3] == 5) return 3;
        return tile[3] == group ? 1 : 2;
    }

    private final SettlementLandscape settlements;
    final FieldFurniture furniture = new FieldFurniture();
    private final AssetManager assets;
    private final JSONObject catalog;
    private final JSONObject atlasDensity;
    private final RectF capBox = new RectF();
    private final Path capPath = new Path();
    private final Paint capInk = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final HashMap<String,CampaignInfantry> infantry = new HashMap<>();
    private final HashMap<String,CampaignForces> serviceModels = new HashMap<>();
    CampaignForces forces(String country,boolean world) throws JSONException {
        if (!world || country.isEmpty()) return null;
        JSONObject models=catalog.optJSONObject("campaignForces");
        if (models==null || !models.getJSONObject("regions").has(country)) return null;
        CampaignForces force=serviceModels.get(country);
        if (force==null) {
            force=new CampaignForces(this,models,country);
            serviceModels.put(country,force);
        }
        return force;
    }
    CampaignInfantry infantryFigure(String country,int type,boolean world) throws JSONException,IOException {
        if (!world || type<0 || type>2) return null;
        JSONObject rosters=catalog.optJSONObject("campaignInfantry");
        JSONObject layout=rosters==null ? null : rosters.optJSONObject(country);
        if (layout==null || (layout.getBoolean("lineOnly") && type!=1)) return null;
        CampaignInfantry figure=infantry.get(country);
        if (figure==null) {
            figure=new CampaignInfantry(rimmedBitmap("infantry-"+country),layout);
            infantry.put(country,figure);
        }
        return figure;
    }
    private final FieldTypography letters = new FieldTypography();
    final FieldChrome chrome;
    final ImperialUiKit imperialUi = new ImperialUiKit();
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    static final float WORLD_FORMATION_SCALE = .90f;
    private final Paint health = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint particlePaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Paint unitFramePaint = new Paint(Paint.FILTER_BITMAP_FLAG);
    private final PorterDuffXfermode additive = new PorterDuffXfermode(PorterDuff.Mode.ADD);
    private final Rect source = new Rect();
    private final RectF destination = new RectF();
    private final java.util.concurrent.ConcurrentHashMap<String, Animation> animations =
        new java.util.concurrent.ConcurrentHashMap<>();
    private volatile boolean prewarmActive = false;
    private final Set<String> reported = java.util.concurrent.ConcurrentHashMap.newKeySet();
    private final LruCache<String, Bitmap> bitmaps = new LruCache<String, Bitmap>(88 * 1024 * 1024) {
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
    private final BitmapText typography;
    private final OriginalArt originalArt;
    private final FieldIllustrations illustrations;
    final ArtInterfaces interfaces;
    final UniversalDecals decals;
    final TrenchRenderer trenches;
    final CampaignPrint campaignPrint;
    private final UnitInsignia insignia = new UnitInsignia();
    private final HistoricalSettlementArt settlementArt, theaterSettlementArt;
    private boolean originalEnabled;

    BattlefieldArt(android.content.Context context) throws IOException, JSONException {
        this.assets = context.getAssets();
        catalog = json("catalog.json");
        atlasDensity = catalog.getJSONObject("atlasDensity");
        interfaces = new ArtInterfaces(assets);
        decals = new UniversalDecals(bitmap("v25-decals"), bitmap("v25-settlement-tiers"), interfaces);
        trenches = new TrenchRenderer(bitmap("v25-trenches"), interfaces);
        standards.setInterfaces(interfaces);
        settlements = new SettlementLandscape(bitmap("outskirts"), interfaces);
        chrome=new FieldChrome(bitmap("field-commands"));
        illustrations = new FieldIllustrations(bitmap("field-plates"),bitmap("landmarks"),bitmap("field-capitals"),bitmap("field-woods"),bitmap("city-stages"));
        illustrations.setInterfaces(interfaces);
        typography = new BitmapText(assets);
        campaignPrint = new CampaignPrint(assets);
        JSONObject artSites = catalog.getJSONObject("settlementArt").optJSONObject(WorldConquestMenu.SCENARIO);
        settlementArt = new HistoricalSettlementArt(context,artSites == null ? new JSONObject() : artSites);
        settlementArt.setInterfaces(interfaces);
        JSONObject theaterSites = catalog.getJSONObject("settlementArt").optJSONObject(WorldConquestMenu.THEATER);
        theaterSettlementArt = theaterSites == null ? null : new HistoricalSettlementArt(context, theaterSites);
        if (theaterSettlementArt != null) theaterSettlementArt.setInterfaces(interfaces);
        try {
            originalArt = OriginalArt.optional(assets);
        } catch (Exception failure) {
            throw new IOException("Original artwork package failed: " + failure.getMessage(), failure);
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

    /** Mitchell/Gooch NPAR 2007 baked NW 315-degree warm rim highlight & SE cool depth edge (zero runtime draw cost). */
    static Bitmap applyIllustrativeRim(Bitmap src) {
        if (src == null || src.getWidth() < 3 || src.getHeight() < 3) return src;
        Bitmap out = src.copy(Bitmap.Config.ARGB_8888, true);
        int w = out.getWidth(), h = out.getHeight();
        int[] px = new int[w * h];
        out.getPixels(px, 0, w, 0, 0, w, h);
        int[] dst = px.clone();
        for (int y = 1; y < h - 1; ++y) {
            int row = y * w;
            for (int x = 1; x < w - 1; ++x) {
                int idx = row + x;
                int c = px[idx];
                int a = (c >>> 24) & 0xff;
                if (a < 150) continue;
                int nwA = (px[idx - w - 1] >>> 24) & 0xff;
                int nA = (px[idx - w] >>> 24) & 0xff;
                int wA = (px[idx - 1] >>> 24) & 0xff;
                int r = (c >> 16) & 0xff;
                int g = (c >> 8) & 0xff;
                int b = c & 0xff;
                if (nwA < 80 || nA < 64 || wA < 64) {
                    r = Math.min(255, r + ((255 - r) * 32) / 100);
                    g = Math.min(255, g + ((244 - g) * 29) / 100);
                    b = Math.min(255, b + ((210 - b) * 22) / 100);
                    dst[idx] = (a << 24) | (r << 16) | (g << 8) | b;
                } else if (((px[idx + w + 1] >>> 24) & 0xff) < 80) {
                    r = (r * 87) / 100;
                    g = (g * 86) / 100;
                    b = (b * 88) / 100;
                    dst[idx] = (a << 24) | (r << 16) | (g << 8) | b;
                }
            }
        }
        out.setPixels(dst, 0, w, 0, 0, w, h);
        return out;
    }

    Bitmap rimmedBitmap(String name) throws IOException {
        String key = name + "#rim";
        Bitmap result = bitmaps.get(key);
        if (result == null) {
            result = applyIllustrativeRim(bitmap(name));
            bitmaps.put(key, result);
        }
        return result;
    }

    Bitmap figureCutout(String key,String sheet,Rect source) throws IOException {
        Bitmap piece=bitmaps.get(key);
        if (piece==null) {
            Bitmap raw=Bitmap.createBitmap(bitmap(sheet),source.left,source.top,source.width(),source.height());
            piece=applyIllustrativeRim(raw);
            if (piece != raw) raw.recycle();
            bitmaps.put(key,piece);
        }
        return piece;
    }
    Bitmap bitmap(String name) throws IOException {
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
    private static final int[] EDGE_X = {32,32,0,-32,-32,0,32};
    private static final int[] EDGE_Y = {-18,18,36,18,-18,-36,-18};
    void drawCrossings(Canvas canvas,int width,String session) throws JSONException, IOException {
        JSONObject map = mapRecord(width, theaterSession(session));
        VisualGrid cells = grid(map);
        JSONObject crossings=catalog.getJSONObject("scenarioBridges").optJSONObject(scenario(session));
        Rect clip=canvas.getClipBounds();
        int firstRow=Math.max(0,Math.floorDiv(clip.top,54)-1);
        int lastRow=Math.min(cells.length()/width-1,Math.floorDiv(clip.bottom,54)+3);
        int firstCol=Math.max(0,Math.floorDiv(clip.left,64)-1);
        int lastCol=Math.min(width-1,Math.floorDiv(clip.right,64)+2);
        for (int row=firstRow; row<=lastRow; row++) {
            for (int col=firstCol; col<=lastCol; col++) {
                int tile=row*width+col;
                int bits=crossings==null ? cells.get(tile, 9) : crossings.optInt(String.valueOf(tile));
                for (int edge=0;edge<6;edge++) {
                    if ((bits & (1<<edge))==0) continue;
                    float x=worldX(tile,width), y=worldY(tile,width);
                    if (edge>=3) {
                        int adjacentCol=col+(edge==3?-1:edge==4?(row%2)-1:row%2);
                        int adjacentRow=row+(edge==3?0:-1);
                        if(adjacentRow>=0 && adjacentCol>=0 && adjacentCol<width) {
                            int other=adjacentRow*width+adjacentCol;
                            int otherBits=crossings==null?cells.get(other, 9):crossings.optInt(String.valueOf(other));
                            if((otherBits & (1<<(edge-3)))!=0)continue;
                        }
                    }
                    float midX=x+(EDGE_X[edge]+EDGE_X[edge+1])*.5f;
                    float midY=y+(EDGE_Y[edge]+EDGE_Y[edge+1])*.5f;
                    JSONArray mainz=map.optJSONArray("mainzBridge");
                    boolean pontoon=mainz!=null && tile==mainz.getInt(0) && edge==mainz.getInt(1);
                    illustrations.bridge(canvas,midX,midY,edge%3,pontoon);
                }
            }
        }
    }

    private BoardReliefTiles physicalMap;

    private boolean theater;
    void selectBoard(String session) {
        boolean next = theaterSession(session);
        if (next != theater) physicalMap = null;
        theater = next;
    }
    private static boolean theaterSession(String session) {
        return session.startsWith(WorldConquestMenu.THEATER + "-");
    }

    private JSONObject mapRecord(int width, boolean useTheater) throws JSONException {
        return catalog.getJSONObject("maps").getJSONObject(useTheater ? WorldConquestMenu.THEATER : Integer.toString(width));
    }

    private JSONObject mapRecord(int width) throws JSONException {
        return mapRecord(width, theater);
    }

    // Both 1805 boards have the same dimensions. Catalog records are immutable
    // and unique within this AssetManager. Preloading must not switch the UI map.
    private final Map<JSONObject, VisualGrid> grids = new IdentityHashMap<>();
    private VisualGrid grid(JSONObject record) throws JSONException, IOException {
        synchronized (grids) {
            VisualGrid result = grids.get(record);
            if (result == null) {
                result = readGrid(record);
                grids.put(record, result);
            }
            return result;
        }
    }

    private VisualGrid readGrid(JSONObject record) throws JSONException, IOException {
        if (record.has("cellTable")) {
            if (record.has("cells")) throw new IOException("Ambiguous visual cell table");
            int id = record.getInt("id");
            JSONObject table = record.getJSONObject("cellTable");
            try (InputStream in = assets.open("visual/grid-" + id + ".bin")) {
                return VisualGrid.read(in, id, table.getInt("count"), table.getLong("crc32"));
            }
        }
        // Development packages with the original inline catalog.
        JSONArray rows = record.getJSONArray("cells");
        byte[] data = new byte[VisualGrid.byteCount(rows.length())];
        for (int i = 0; i < rows.length(); i++) {
            JSONArray row = rows.getJSONArray(i);
            if (row.length() != VisualGrid.FIELDS) throw new IOException("Incomplete visual cell");
            for (int field = 0; field < VisualGrid.FIELDS; field++) {
                int value = row.getInt(field);
                if (value < 0 || value > 255) throw new IOException("Invalid visual cell");
                data[i * VisualGrid.FIELDS + field] = (byte) value;
            }
        }
        return VisualGrid.legacy(data);
    }

    JSONObject scenarioBridges(String session) throws JSONException {
        return catalog.getJSONObject("scenarioBridges").optJSONObject(scenario(session));
    }
    private int reliefColumns;
    void drawLandscape(Canvas canvas,int columns) throws IOException {
        if (physicalMap == null || columns != reliefColumns) {
            physicalMap = new BoardReliefTiles(assets,columns,theater);
            reliefColumns=columns;
        }
        physicalMap.draw(canvas);
    }

    boolean tacticalOcean(int width) throws JSONException {
        int id = mapRecord(width).getInt("id");
        return id == 1805 || id == 3205;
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

    private PoliticalMap currentPolitics;
    private String politicalScenario="";
    PoliticalMap politics(String session) throws JSONException {
        String scenario=scenario(session);
        if(!scenario.equals(politicalScenario) || currentPolitics==null) {
            JSONObject names=new JSONObject(catalog.getJSONObject("politicalNames").toString());
            if(WorldConquestMenu.isWorld(session)) names=catalog.getJSONObject("worldPoliticalNames");
            currentPolitics=new PoliticalMap(catalog.getJSONObject("countryFlags").getJSONArray(scenario),
                catalog.getJSONObject("countryColors").getJSONArray(scenario),names,interfaces);
            politicalScenario=scenario;
        }
        return currentPolitics;
    }
    void clipToLand(Canvas c,Paint mask) throws IOException { physicalMap.mask(c,mask); }

    JSONArray structureAnchor(int tile) throws IOException { return physicalMap.structureAnchor(tile); }

    void terrain(Canvas canvas, int id, int width) throws JSONException,IOException {
        terrain(canvas, id, width, false);
    }

    void terrain(Canvas canvas, int id, int width, boolean suppressVegetation) throws JSONException,IOException {
        if (suppressVegetation) return;
        VisualGrid cells = grid(mapRecord(width));
        // Preserve the distinctive original cactus in arid terrain. Other vegetation
        // and ridges are printed with the coast mask from these same two map records.
        for (int slot=0;slot<=4;slot+=4) {
            if (cells.get(id, slot) != 2) continue;
            String name=catalog.getJSONArray("terrain").getJSONArray(2).getString(cells.get(id, slot + 1));
            sprite(canvas,"tiles",name,(byte) cells.get(id, slot + 2), (byte) cells.get(id, slot + 3));
        }
    }

    void installation(Canvas canvas,int kind,float wx,float wy) throws JSONException,IOException {
        int layer=settlements.begin(canvas,physicalMap.soil(wx,wy));
        settlements.obstacle(canvas,kind,false);
        illustrations.installation(canvas,kind);
        settlements.obstacle(canvas,kind,true);
        canvas.restoreToCount(layer);
    }

    void washTerritory(Canvas c,Iterable<int[]> visible,int width,Rect clip,PoliticalMap countries) throws IOException {
        countries.wash(c,visible,width,clip,physicalMap);
    }
    String countryFlag(String session, int country, String fallback) throws JSONException {
        JSONArray flags = catalog.getJSONObject("countryFlags").optJSONArray(scenario(session));
        return flags == null ? fallback : flags.optString(country, fallback);
    }

    private final Path cameoClip = new Path();
    private final RectF cameoPortraitRect = new RectF();
    private final RectF cameoRimRect = new RectF(-9.2f, -31.2f, 9.2f, -12.8f);

    void commanderMark(Canvas canvas, int id, float x, float y) throws JSONException, IOException {
        illustrations.commanderFrame(canvas, x, y);
        int saved = canvas.save();
        cameoClip.rewind();
        cameoClip.addCircle(x, y - 22.0f, 8.4f, Path.Direction.CW);
        canvas.clipPath(cameoClip);
        cameoPortraitRect.set(x - 9.2f, y - 31.2f, x + 9.2f, y - 12.8f);
        portrait(canvas, id, cameoPortraitRect);
        canvas.restoreToCount(saved);
        int frameSave = canvas.save();
        canvas.translate(x, y);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(.8f);
        paint.setColor(0xfffae5b5);
        canvas.drawArc(cameoRimRect, 192f, 118f, false, paint);
        paint.setStyle(Paint.Style.FILL);
        canvas.restoreToCount(frameSave);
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

    void texture(Canvas canvas, String name, Rect region, RectF bounds) throws IOException {
        paint.setAlpha(255);
        if(region==null){canvas.drawBitmap(bitmap(name),null,bounds,paint);return;}
        crop(name,region.left,region.top,region.right,region.bottom);
        canvas.drawBitmap(bitmap(name),source,bounds,paint);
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
        Bitmap image=bitmap(name);
        int density=atlasDensity.optInt(name,1);
        destination.set(x,y,x+image.getWidth()/(float)density,y+image.getHeight()/(float)density);
        canvas.drawBitmap(image,null,destination,paint);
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

    private final ScenarioStandards standards=new ScenarioStandards();
    void fieldStandard(Canvas canvas,String tag) throws JSONException,IOException {
        standardBounds.set(0,-43,31,-24);
        if(!standards.draw(canvas,tag,standardBounds))sprite(canvas,"buildings",tag+"1.png",0,-20);
    }
    private final RectF standardBounds=new RectF();
    void flag(Canvas canvas, String name, RectF bounds) throws JSONException, IOException {
        if(standards.draw(canvas,name,bounds))return;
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

    private void crop(String atlas,int left,int top,int right,int bottom) {
        int density = atlasDensity.optInt(atlas,1);
        source.set(left*density,top*density,right*density,bottom*density);
    }
    private void drawRegion(Canvas canvas, String atlas, JSONArray rect, RectF bounds)
        throws JSONException, IOException {
        int x = rect.getInt(0), y = rect.getInt(1);
        crop(atlas,x,y,x+rect.getInt(2),y+rect.getInt(3));
        paint.setAlpha(255);
        canvas.drawBitmap(bitmap(atlas), source, bounds, paint);
    }

    void uiImage(Canvas canvas, String name, RectF bounds) throws JSONException, IOException {
        if (originalUi(canvas, name, bounds, "normal"))
            return;
        if (chrome.image(canvas, name, bounds)) return;
        if (imperialUi.drawImage(canvas, name, bounds)) return;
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
        if (chrome.image(canvas, name, bounds)) return;
        if (name.equals("form_back.png")) {
            campaignPrint.paper(canvas, bounds);
            imperialUi.drawInnerDialogTrim(canvas, bounds, false);
            return;
        }
        if (name.equals("form_title.png") || name.equals("board_resources.png") || name.equals("board_terrain_info.png") || name.equals("board_buttons.png")) {
            campaignPrint.cover(canvas, bounds);
            imperialUi.drawInnerDialogTrim(canvas, bounds, true);
            return;
        }
        if (imperialUi.drawBox(canvas, name, bounds)) return;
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
                crop(atlas,xs[col],ys[row],xs[col+1],ys[row+1]);
                destination.set(dx[col], dy[row], dx[col + 1], dy[row + 1]);
                canvas.drawBitmap(bitmap(atlas), source, destination, paint);
            }
        if (title && bounds.width() >= 160 && bounds.height() >= 20) {
            uiNatural(canvas, "common_pattern.png", bounds.left + 27, bounds.top + (bounds.height() - 12) / 2);
            uiNatural(canvas, "common_pattern.png", bounds.right - 38, bounds.top + (bounds.height() - 12) / 2);
        }
    }

    float textWidth(String font, String text) {
        return originalEnabled ? typography.layout(font, text, 0)[0] : letters.measureWidth(font, text);
    }

    float[] textLayout(String font, String text, float width) {
        return originalEnabled ? typography.layout(font, text, width) : letters.layout(font, text, width);
    }

    void text(Canvas canvas, String font, String text, float x, float y, int color) throws IOException {
        if (originalEnabled) {
            text(canvas, typography.layout(font, text, 0), x, y, color);
        } else {
            letters.drawString(canvas, font, text, x, y, color);
        }
    }

    void text(Canvas canvas, float[] layout, float x, float y, int color) throws IOException {
        if (originalEnabled || layout == null || layout.length < 4 || layout[2] != -7777f) {
            // Preserve BitmapText legacy path only for original art layouts if ever requested.
            letters.drawLayout(canvas, layout, x, y, color);
        } else {
            letters.drawLayout(canvas, layout, x, y, color);
        }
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
        crop(atlas,left,top,left+width,top+height);
        destination.set(x, y, x + width, y + height);
        paint.setAlpha(Math.max(0, Math.min(255, (int)(alpha * 255))));
        canvas.drawBitmap(bitmap(atlas), source, destination, paint);
        return true;
    }

    boolean spriteCentered(Canvas canvas, String atlas, String name, RectF dst)
        throws JSONException, IOException {
        JSONArray rect = catalog.getJSONObject("atlases").getJSONObject(atlas).optJSONArray(name);
        if (rect == null) {
            return false;
        }
        int left = rect.getInt(0), top = rect.getInt(1), width = rect.getInt(2), height = rect.getInt(3);
        if (width <= 0 || height <= 0) {
            return false;
        }
        float fit = Math.min(dst.width() / width, dst.height() / height);
        float dw = width * fit;
        float dh = height * fit;
        float cx = dst.centerX();
        float cy = dst.centerY();
        crop(atlas,left,top,left+width,top+height);
        destination.set(cx - dw * 0.5f, cy - dh * 0.5f, cx + dw * 0.5f, cy + dh * 0.5f);
        paint.setAlpha(255);
        canvas.drawBitmap(bitmap(atlas), source, destination, paint);
        return true;
    }

    private void missing(String key) {
        if (reported.add(key))
            Log.w("EW4Art", "Unresolved original presentation: " + key);
    }

    int soilColor(float wx, float wy) throws IOException {
        return physicalMap.soil(wx, wy);
    }

    void settlementFoundationL2(Canvas canvas, float scale) {
        decals.drawFoundationDarkening(canvas, 56f * scale);
    }

    void settlement(Canvas canvas, int[] tile, String session, int width, float wx, float wy, float scale,
                    int shoreX, int shoreY) throws JSONException, IOException {
        settlementL4(canvas, tile, session, width, wx, wy, scale, shoreX, shoreY, 0, 0, null);
    }

    void settlementL4(Canvas canvas, int[] tile, String session, int width, float wx, float wy, float scale,
                      int shoreX, int shoreY, int nxMilli, int nyMilli, JSONObject visualCountries)
            throws JSONException, IOException {
        String style = "";
        if (tacticalOcean(width)) {
            JSONObject sites = catalog.getJSONObject("settlementArt").optJSONObject(scenario(session));
            if (sites != null) style = sites.optString(Integer.toString(tile[0]));
        } else {
            JSONObject styles = catalog.getJSONObject("buildingStyles").optJSONObject(scenario(session));
            if (styles != null && styles.optInt(Integer.toString(tile[0]), 1) != 1) style = "regional";
        }
        String fallbackTag = visualCountries != null ? visualCountries.optString(Integer.toString(tile[2]), "") : "";
        String nationTag = countryFlag(session, tile[2], fallbackTag);
        ArtInterfaces.CultureSpec culture = interfaces.cultureForNation(nationTag);
        int prosperityTier = tile.length > 31 && tile[31] >= 0 ? Math.max(0, Math.min(2, tile[31]))
                : (FieldFurniture.tier(tile) >= 3 ? 2 : 1);

        // Shore-normal aligned pier (pier reach <= 19px / 30% sea hex), drawn on L4 waterfront before plinth.
        if (tile[9] == 3) {
            float nx = nxMilli / 1000f, ny = nyMilli / 1000f;
            if (nx == 0f && ny == 0f && (shoreX != 0 || shoreY != 0)) {
                float len = (float) Math.hypot(shoreX, shoreY);
                nx = -shoreX / len;
                ny = -shoreY / len;
            }
            if (nx != 0f || ny != 0f) {
                boolean timber = "timber_jetty".equals(culture.harborQuayType) || "timber_quay".equals(culture.harborQuayType);
                decals.drawShorePierL4(canvas, nx, ny, timber, 17f);
            }
        }

        int saved = canvas.save();
        canvas.scale(scale, scale);
        int soil = physicalMap.soil(wx, wy);
        settlements.courtyard(canvas, physicalMap, wx, wy, scale, soil, tile[9]);
        if (tile[9] == 0 || tile[9] == 3) {
            decals.drawPlinthL4(canvas, culture, 1.0f);
        }
        decals.drawContactShadow(canvas, 0f, 6f, 40f, 16f, interfaces.shadowAlpha);
        if (tile[9] == 0) {
            decals.drawProsperityOutskirtsL4(canvas, prosperityTier, 1.0f);
        }
        int layer = settlements.begin(canvas, soil);
        settlements.behind(canvas, physicalMap, tile, wx, wy, scale, style, width == 55, shoreX, shoreY);
        furniture.contact(canvas, 3.0f, 9.5f, 20f, 4.5f);
        building(canvas, tile, session, nationTag);
        settlements.foreground(canvas, physicalMap, tile, wx, wy, scale);
        canvas.restoreToCount(layer);
        canvas.restoreToCount(saved);
    }

    void settlementDamageL5(Canvas canvas, int[] tile, float scale) {
        int durTier = tile.length > 32 ? ArtInterfaces.durabilityTier(tile[32]) : 2;
        boolean onFire = tile[14] > 0;
        if (durTier >= 2 && !onFire) return;
        int saved = canvas.save();
        canvas.scale(scale, scale);
        decals.drawBuildingDamageL5(canvas, durTier, onFire);
        canvas.restoreToCount(saved);
    }

    void drawSettlementStatusL7(Canvas canvas, int[] tile, String session, PoliticalMap countries,
                                JSONObject visualCountries, float zoom, int width)
            throws JSONException, IOException {
        if (tile[9] < 0) return;
        float px = worldX(tile[0], width), py = worldY(tile[0], width);
        JSONArray shore = structureAnchor(tile[0]);
        int dx = shore == null ? 0 : shore.getInt(0);
        int dy = shore == null ? 0 : shore.getInt(1);
        int tier = FieldFurniture.tier(tile);
        float scale = tier == 3 ? .94f : tier == 2 ? .87f : .76f;
        if (tile[9] != 0 && tile[9] != 3) scale = .86f;

        String nation = countryFlag(session, tile[2], visualCountries.optString(Integer.toString(tile[2]), ""));
        if (!nation.isEmpty() && tile[2] >= 0) {
            int save = canvas.save();
            canvas.translate(px + dx, py + dy);
            if (tier == 1 || (tier == 2 && zoom < .82f)) {
                if (tile[9] == 0 || tile[9] == 3) {
                    furniture.ownershipSeal(canvas, countries.nation(tile[2]).color);
                }
            } else {
                canvas.translate((tile[4] >= 0 ? -29f : (tier == 3 ? -27f : -22f)) * scale,
                                 (tile[4] >= 0 ? -3f : 2f) * scale);
                float flagScale = tier == 3 ? .60f : .44f;
                canvas.scale(flagScale, flagScale);
                sprite(canvas, "buildings", "flagpole.png", 0, -20);
                fieldStandard(canvas, nation);
            }
            canvas.restoreToCount(save);
        }
        // Subtle status pip for damaged/ruined or booming cities in L7 (above buildings & garrisons).
        if (tile.length > 32 && (tile[32] < 70 || (tile.length > 31 && tile[31] == 2))) {
            int durTier = ArtInterfaces.durabilityTier(tile[32]);
            health.setStyle(Paint.Style.FILL);
            if (durTier < 2) {
                health.setColor(durTier == 0 ? 0xffc83b2b : 0xffe09634);
                canvas.drawCircle(px + dx + 15f, py + dy - 16f, 2.8f, health);
            } else if (tile.length > 31 && tile[31] == 2) {
                health.setColor(0xffeed16b);
                canvas.drawCircle(px + dx + 15f, py + dy - 16f, 2.4f, health);
            }
        }
    }

    private void building(Canvas canvas, int[] tile, String session, String nationTag) throws JSONException, IOException {
        if (tile[9] < 0)
            return;
        if (tile[21] < 0 && illustrations.facility(canvas,tile[9],tile[10])) return;
        String slot = tile[21] >= 0 ? "capital/" + tile[10] : "building/" + tile[9] + "/" + tile[10];
        String original = originalBinding(slot);
        if (original != null) {
            originalArt.draw(canvas, original, "still", 0, 0, 0, 1, false);
            return;
        }
        String site = areaNames(session).optString(Integer.toString(tile[0]));
        if (illustrations.landmark(canvas,site,tile[9],tile[10])) return;
        if (tile[9]==3) illustrations.harborTrees(canvas,site,tile[0]);
        if (WorldConquestMenu.isWorld(session)
                && (theater ? theaterSettlementArt : settlementArt).draw(canvas,tile,nationTag)) return;
        if (tile[21]>=0) {
            illustrations.capital(canvas,tile[21]);
            return;
        }
        int end = session.indexOf(".btl");
        JSONObject styles =
            end < 0 ? null : catalog.getJSONObject("buildingStyles").optJSONObject(session.substring(0, end + 4));
        int style = styles == null ? 1 : styles.optInt(Integer.toString(tile[0]), 1);
        if (style==1) {
            illustrations.town(canvas,tile[9],tile[10]);
        } else settlementArt.classicVariant(canvas,tile);
    }

    private JSONObject unitDefinition(int[] tile, String country) throws JSONException {
        return unitDefinition(tile[17], tile[18], country);
    }
    private JSONObject unitDefinition(int army, int grade, String country) throws JSONException {
        String type = catalog.getJSONArray("armyNames").getString(army);
        JSONObject all = catalog.getJSONObject("motions");
        for (String key :
             new String[] {type + " " + country + " " + (grade + 1), type + " " + (grade + 1), type}) {
            JSONObject found = all.optJSONObject(key);
            if (found != null)
                return found;
        }
        missing("motion:" + type + ":" + country);
        return null;
    }
    private JSONObject motion(JSONObject unit, int[] tile, String kind) throws JSONException {
        return motion(unit,tile[19]!=0,kind);
    }

    private JSONObject motion(JSONObject unit, boolean right, String kind) throws JSONException {
        JSONArray motions = unit.getJSONArray("motions");
        for (int i = 0; i < motions.length(); i++) {
            JSONObject candidate = motions.getJSONObject(i);
            String direction = candidate.optString("dir", "all");
            if (candidate.getString("type").equals(kind) &&
                (direction.equals("all") || direction.equals(right ? "right" : "left")))
                return candidate;
        }
        return null;
    }
    private final HashMap<String,RectF> portraitBounds=new HashMap<>();
    void formationPortrait(Canvas canvas, int army, int grade, String nation, RectF box,boolean world) throws JSONException,IOException {
        CampaignInfantry figure=infantryFigure(nation,army,world);
        if (figure!=null) { figure.portrait(canvas,army,grade,box); return; }
        CampaignForces force=forces(nation,world);
        if (force!=null) { force.portrait(canvas,army,grade,box); return; }
        JSONObject unit=unitDefinition(army,grade,nation);
        if (unit==null) throw new IOException("缺少编队模型 "+army+"/"+grade+"/"+nation);
        JSONObject clip=motion(unit,true,"ready");
        if (clip==null) throw new IOException("缺少编队待机动作 "+army+"/"+grade+"/"+nation);
        Animation sheet=animation(unit.getString("resource"));
        String name=clip.getString("name");
        int index=sheet.names.get(name);
        CampaignUniform kit=CampaignUniform.forArmy(interfaces,nation,army);
        String key=sheet.resource+"/"+name+"/"+kit;
        RectF bounds=portraitBounds.get(key);
        if (bounds==null) {
            bounds=new RectF();
            sheet.measure(index,0,new Matrix(),bounds,0,kit);
            if (bounds.isEmpty()) throw new IOException("编队图像为空 "+name);
            portraitBounds.put(key,bounds);
        }
        float fit=Math.min(box.width()/bounds.width(),box.height()/bounds.height());
        int saved=canvas.save();
        canvas.translate(box.centerX(),box.centerY());
        canvas.scale(fit,fit);
        canvas.translate(-bounds.centerX(),-bounds.centerY());
        sheet.draw(canvas,index,0,1,0,kit);
        canvas.restoreToCount(saved);
    }

    static boolean embarked(int[] tile) {
        return tile[1] == 1 && tile[20] != 0;
    }
    JSONArray soundFiles() throws JSONException { return catalog.getJSONArray("sounds"); }
    JSONArray particles(String name) throws JSONException {
        return catalog.getJSONObject("particles").getJSONArray(name);
    }
    JSONArray effectTimeline(int[] tile, String country) throws JSONException {
        if (tile.length == 0 || embarked(tile))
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
        crop("eff",left,top,left+w,top+h);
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
            Animation created = new Animation(resource, json(resource + ".json"));
            Animation existing = animations.putIfAbsent(resource, created);
            found = existing != null ? existing : created;
        }
        return found;
    }

    /**
     * Parses immutable animation definitions off the main UI thread so first-frame map rendering
     * never blocks the main looper waiting on JSON decoding.
     */
    void prewarmAllAnimationsAsync() {
        JSONObject units = catalog.optJSONObject("units");
        if (units == null) {
            return;
        }
        final ArrayList<String> resources = new ArrayList<>();
        HashSet<String> seen = new HashSet<>();
        Iterator<String> keys = units.keys();
        while (keys.hasNext()) {
            JSONObject u = units.optJSONObject(keys.next());
            if (u != null) {
                String res = u.optString("resource", "");
                if (!res.isEmpty() && animations.get(res) == null && seen.add(res)) {
                    resources.add(res);
                }
            }
        }
        if (resources.isEmpty()) {
            return;
        }
        prewarmActive = true;
        final int workers = Math.min(2, resources.size());
        final java.util.concurrent.atomic.AtomicInteger remaining = new java.util.concurrent.atomic.AtomicInteger(workers);
        for (int w = 0; w < workers; ++w) {
            final int startIdx = w;
            Thread t = new Thread(new Runnable() {
                @Override
                public void run() {
                    try {
                        for (int i = startIdx; i < resources.size(); i += workers) {
                            try {
                                animation(resources.get(i));
                            } catch (Throwable ignored) {
                            }
                        }
                    } finally {
                        if (remaining.decrementAndGet() <= 0) {
                            prewarmActive = false;
                        }
                    }
                }
            }, "ew4-anim-prewarm-" + w);
            t.setDaemon(true);
            t.start();
        }
    }
    // Parse immutable animation definitions on the worker before publishing a
    // battle snapshot. Canvas, Paint and bitmap decoding remain UI-owned.
    void prepareAnimations(JSONObject state) throws JSONException, IOException {
        grid(mapRecord(state.getInt("width"), theaterSession(state.getString("session"))));
        JSONArray tiles = state.getJSONArray("tiles");
        JSONObject countries = state.getJSONObject("visualCountries");
        for (int i = 0; i < tiles.length(); i++) {
            JSONArray values = tiles.getJSONArray(i);
            if (values.getInt(4) < 0 || values.getInt(20) != 0)
                continue;
            int[] tile = new int[values.length()];
            for (int j = 0; j < tile.length; j++)
                tile[j] = values.getInt(j);
            JSONObject unit = unitDefinition(tile, countries.optString(Integer.toString(forceCountry(tile)), ""));
            if (unit != null)
                animation(unit.getString("resource"));
        }
    }
    long motionDuration(int[] tile, String country, String kind) throws JSONException, IOException {
        if (embarked(tile))
            return 0;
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
                 float screenX, float screenY, boolean world)
        throws JSONException, IOException {
        // Compose enlarged formations at source resolution. Camera translation
        // must not generate a different cache entry for each fractional pixel.
        float scale = displayScale * .5f;
        return unit(canvas, tile, country, "ready", elapsed, Math.min(2,scale),
                    screenX, screenY, world);
    }
    boolean unit(Canvas canvas, int[] tile, String country, String kind, long elapsed)
        throws JSONException, IOException {
        return unit(canvas, tile, country, kind, elapsed, 0, 0, 0, false);
    }
    boolean unit(Canvas canvas,int[] tile,String country,String kind,long elapsed,boolean world) throws JSONException,IOException {
        return unit(canvas,tile,country,kind,elapsed,0,0,0,world);
    }
    private boolean unit(Canvas canvas, int[] tile, String country, String kind, long elapsed, float cachedScale,
                         float screenX, float screenY,boolean world)
        throws JSONException, IOException {
        return unit(canvas,tile,country,kind,elapsed,cachedScale,screenX,screenY,world,null);
    }
    boolean unit(Canvas canvas, int[] tile, String country, String kind, long elapsed, float cachedScale,
                 float screenX, float screenY,boolean world,FieldMotion.Files spacing)
        throws JSONException, IOException {
        boolean transport=embarked(tile);
        CampaignForces force=forces(country,world);
        if (transport && tile.length>27 && tile[27]!=0 && force!=null) {
            furniture.grounding(canvas,tile,true);
            force.lakeFerry(canvas,tile[17],tile[19]!=0);
            return true;
        }
        CampaignInfantry figure=transport ? null : infantryFigure(country,tile[17],world);
        furniture.grounding(canvas,tile,(figure!=null || (force!=null && (tile[17]<14 || tile[17]>=18))) && decals!=null);
        int type=transport ? CampaignForces.TRANSPORT : tile[17];
        int files=CampaignForces.visibleCount(type,tile[18],tile[5],tile[6]);
        int strengthTier = ArtInterfaces.strengthTier(tile[5], tile[6]);
        if (figure!=null) {
            figure.draw(canvas,type,files,tile[19]!=0,kind,elapsed,
                        kind.equals("attack") ? effectTimeline(tile,country) : null,spacing,decals,strengthTier);
            return true;
        }
        if (force!=null) {
            force.draw(canvas,type,tile[18],files,tile[19]!=0,kind,elapsed,spacing,strengthTier);
            return true;
        }
        if (transport)
            return sprite(canvas,"buildings","transportship"+(tile[19]!=0 ? "1" : "2")+".png",0,0);
        boolean fixedFort=tile[17]>=18 && tile[17]<=21;
        if (fixedFort) illustrations.emplacement(canvas,tile[17],false);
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
        String animRes = unit.getString("resource");
        if (prewarmActive && animations.get(animRes) == null) {
            return false;
        }
        Animation animation = animation(animRes);
        Integer index = animation.names.get(clip.getString("name"));
        if (index == null)
            throw new JSONException("Missing motion " + clip.getString("name"));
        float frame = elapsed * animation.fps / 1000f;
        if (!kind.equals("ready"))
            frame = Math.min(frame, animation.lengths[index] - 1);
        CampaignUniform kit=CampaignUniform.forArmy(interfaces,country,tile[17]);
        int fortLayer=fixedFort ? settlements.beginFort(canvas) : -1;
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
        if (cachedScale==1) {phaseX=0;phaseY=0;}
        if(cachedScale>0 && android.os.Build.VERSION.SDK_INT>=29 && canvas.isHardwareAccelerated()) {
            animation.drawReadyNode(canvas,index,frame,kit);
        } else if(cachedScale<=0 || !animation.drawCached(canvas,index,frame,cachedScale,phaseX,phaseY,kit)) {
            animation.draw(canvas,index,frame,1,0,kit);
        }
        canvas.restoreToCount(saved);
        if (fixedFort) {
            canvas.restoreToCount(fortLayer);
            illustrations.emplacement(canvas,tile[17],true);
        }
        return true;
    }
    void unitStatus(Canvas canvas, int[] tile, int playerCountry, int playerGroup, boolean selected, boolean world, String nation)
            throws JSONException, IOException {
        try {
            insignia.drawMedallion(canvas, tile, playerCountry, playerGroup, selected, world, nation, this);
        } finally {
            if (world) paint.setColorFilter(null);
        }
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
        final boolean[] headgear;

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
            headgear = new boolean[count];
            spriteRects = new JSONArray[count];
            JSONObject atlas = catalog.getJSONObject("atlases").getJSONObject(resource);
            for (int i = 0; i < count; ++i) {
                JSONArray item = items.getJSONArray(i);
                String name = item.getString(0);
                names.put(name, i);
                lengths[i] = item.getInt(4);
                // BILE stores the upper-left of the cropped leaf in its local coordinates.
                // A negative x places the near gun wheel to the left of its attachment.
                originsX[i] = (float)item.getDouble(1);
                originsY[i] = (float)item.getDouble(2);
                spriteNames[i] = name + ".png";
                headgear[i] = CampaignUniform.headgear(name);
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

        private final EnumMap<CampaignUniform,RenderNode[][]> readyKits = new EnumMap<>(CampaignUniform.class);
        @android.annotation.TargetApi(29)
        void drawReadyNode(Canvas canvas,int index,float time,CampaignUniform kit) throws JSONException,IOException {
            int count=Math.max(1,lengths[index]);
            int frame=Math.max(0,(int)time%count);
            RenderNode[][] readyNodes=readyKits.computeIfAbsent(kit,k -> new RenderNode[lengths.length][]);
            if(readyNodes[index]==null)readyNodes[index]=new RenderNode[count];
            RenderNode node=readyNodes[index][frame];
            if(node==null || !node.hasDisplayList()){
                node=new RenderNode(resource);
                node.setPosition(-256,-256,256,256);
                node.setClipToBounds(false);
                RecordingCanvas recording=node.beginRecording();
                try {
                    recording.translate(256,256);
                    draw(recording,index,frame,1,0,kit);
                } finally {node.endRecording();}
                readyNodes[index][frame]=node;
            }
            canvas.drawRenderNode(node);
        }
        boolean drawCached(Canvas canvas, int index, float time, float scale, float phaseX, float phaseY, CampaignUniform kit)
            throws JSONException, IOException {
            int frame = Math.max(0, (int)time % Math.max(1, lengths[index]));
            String key = resource + ":" + kit + ":" + index + ":" + frame + ":" + Float.floatToIntBits(scale) +
                ":" + Float.floatToIntBits(phaseX) + ":" + Float.floatToIntBits(phaseY);
            UnitFrame cached = unitFrames.get(key);
            if (cached == null) {
                RectF bounds = new RectF();
                measure(index, frame, new Matrix(), bounds, 0, kit);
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
                draw(composed, index, frame, 1, 0, kit);
                cached = new UnitFrame(bitmap, new RectF((left - phaseX) / scale, (top - phaseY) / scale,
                    (left + width - phaseX) / scale, (top + height - phaseY) / scale));
                unitFrames.put(key, cached);
            }
            canvas.drawBitmap(cached.bitmap, null, cached.bounds, unitFramePaint);
            return true;
        }

        private void measure(int index, float time, Matrix parent, RectF bounds, int depth, CampaignUniform kit)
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
                            if (kit!=CampaignUniform.STOCK && headgear[index]) kit.headBounds(part);
                            transform.mapRect(part);
                            bounds.union(part);
                        }
                    } else {
                        float childTime = element.mode == 2 ? element.start : frame - chosen.frame + element.start;
                        if (element.mode == 1)
                            childTime = Math.min(childTime, lengths[child] - 1);
                        measure(child, childTime, transform, bounds, depth + 1, kit);
                    }
                }
            }
        }

        // Definitions and transform matrices are immutable. Decode them once
        // on the loading worker instead of allocating a Matrix and float array
        // for every part of every visible unit on every rendered frame.
        void draw(Canvas canvas, int index, float time, float alpha, int depth, CampaignUniform kit) throws JSONException, IOException {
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
                        if (rect != null && kit!=CampaignUniform.STOCK && headgear[index]) {
                            float x=originsX[index], y=originsY[index];
                            capBox.set(x,y,x+rect.getInt(2),y+rect.getInt(3));
                            kit.headBounds(capBox);
                            int layer=childAlpha<1 ? canvas.saveLayerAlpha(capBox,(int)(255*childAlpha)) : -1;
                            kit.drawCap(canvas,capBox,capInk,capPath);
                            if (layer>=0) canvas.restoreToCount(layer);
                        } else if (rect != null)
                            sprite(canvas, resource, rect, originsX[index], originsY[index], childAlpha);
                        else
                            missing(resource + ":" + spriteNames[index]);
                    } else {
                        float childTime = element.mode == 2 ? element.start : frame - chosen.frame + element.start;
                        if (element.mode == 1)
                            childTime = Math.min(childTime, lengths[child] - 1);
                        draw(canvas, child, childTime, childAlpha, depth + 1, kit);
                    }
                    canvas.restoreToCount(saved);
                }
            }
        }
    }
}

