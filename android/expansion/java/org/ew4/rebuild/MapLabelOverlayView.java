package org.ew4.rebuild;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.os.SystemClock;
import android.view.View;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * Renders original EW4 animated units, buildings, national flags, commander marks,
 * HP bars, ready-AP indicators, attack reticles, combat explosions (BattleEffects),
 * and floating damage numbers synchronized 1:1 with GLES3 terrain & borders.
 */
public final class MapLabelOverlayView extends View {
    private static final class LabelItem {
        float sx;
        float sy;
        float ax;
        float ay;
        float spx;
        float hpx;
        int kind; // 0=country banner, 1=city/hub, 2=corps/unit, 3=strait, 4=abatis
        int refId;
        int countryId;
        int hp;
        int maxHp;
        int unitCount;
        int commanderId;
        int hubLevel;
        int hubKind;
        int army;
        int grade;
        int morale;
        int ap;
        int maxAp;
        boolean facingRight;
        boolean attackable;
        int ordIdx;
        int consIdx;
        int cohesion;
        int supSt;
        int flags;
        String tag;
        String text;
        String subtext;
        int r;
        int g;
        int b;
    }

    private static final class ActiveCombatFx {
        long startMs;
        long seq;
        float atkSx;
        float atkSy;
        float tgtSx;
        float tgtSy;
        int armyType;
        int defLoss;
        int atkLoss;
        boolean assault;
        boolean captured;
        BattleEffects ew4Fx;
    }

    private static final Map<String, String> TAG_TO_MOTION_COUNTRY = new HashMap<String, String>();
    private static final Map<String, String> TAG_TO_FLAG_CODE = new HashMap<String, String>();
    private static final Map<String, Integer> TAG_TO_CAPITAL_ID = new HashMap<String, Integer>();

    static {
        // Map all 33 global powers to authentic EW4 country-specific unit skins (877 motions in catalog.json)
        TAG_TO_MOTION_COUNTRY.put("fra", "fra");
        TAG_TO_MOTION_COUNTRY.put("uk", "gbr");
        TAG_TO_MOTION_COUNTRY.put("aus", "aus");
        TAG_TO_MOTION_COUNTRY.put("rus", "rus");
        TAG_TO_MOTION_COUNTRY.put("pru", "pru");
        TAG_TO_MOTION_COUNTRY.put("spa", "spa");
        TAG_TO_MOTION_COUNTRY.put("mex", "spa");
        TAG_TO_MOTION_COUNTRY.put("tur", "tur");
        TAG_TO_MOTION_COUNTRY.put("usa", "usa");
        TAG_TO_MOTION_COUNTRY.put("mar", "mar");
        TAG_TO_MOTION_COUNTRY.put("sik", "ind");
        TAG_TO_MOTION_COUNTRY.put("ind", "ind");
        TAG_TO_MOTION_COUNTRY.put("bav", "bav");
        TAG_TO_MOTION_COUNTRY.put("sax", "sax");
        TAG_TO_MOTION_COUNTRY.put("rhc", "rhc");
        TAG_TO_MOTION_COUNTRY.put("hol", "fra");
        TAG_TO_MOTION_COUNTRY.put("ita", "fra");
        TAG_TO_MOTION_COUNTRY.put("pol", "fra");
        TAG_TO_MOTION_COUNTRY.put("pie", "aus");
        TAG_TO_MOTION_COUNTRY.put("nap", "spa");
        TAG_TO_MOTION_COUNTRY.put("por", "gbr");
        TAG_TO_MOTION_COUNTRY.put("swe", "pru");
        TAG_TO_MOTION_COUNTRY.put("den", "gbr");
        TAG_TO_MOTION_COUNTRY.put("swi", "aus");
        TAG_TO_MOTION_COUNTRY.put("egy", "egy");
        TAG_TO_MOTION_COUNTRY.put("alg", "alg");
        TAG_TO_MOTION_COUNTRY.put("mor", "alg");
        TAG_TO_MOTION_COUNTRY.put("per", "per");
        TAG_TO_MOTION_COUNTRY.put("chi", "mar");
        TAG_TO_MOTION_COUNTRY.put("jap", "tur");
        TAG_TO_MOTION_COUNTRY.put("kor", "mar");
        TAG_TO_MOTION_COUNTRY.put("sia", "ind");
        TAG_TO_MOTION_COUNTRY.put("vnm", "mar");

        // Map to native EW4 flag prefixes in buildings & image_flag_hd atlases
        TAG_TO_FLAG_CODE.put("fra", "fra");
        TAG_TO_FLAG_CODE.put("uk", "gbr");
        TAG_TO_FLAG_CODE.put("aus", "aus");
        TAG_TO_FLAG_CODE.put("rus", "rus");
        TAG_TO_FLAG_CODE.put("pru", "pru");
        TAG_TO_FLAG_CODE.put("spa", "spa");
        TAG_TO_FLAG_CODE.put("mex", "spa");
        TAG_TO_FLAG_CODE.put("tur", "tur");
        TAG_TO_FLAG_CODE.put("usa", "usa");
        TAG_TO_FLAG_CODE.put("hol", "ned");
        TAG_TO_FLAG_CODE.put("por", "por");
        TAG_TO_FLAG_CODE.put("ita", "koi");
        TAG_TO_FLAG_CODE.put("swe", "swe");
        TAG_TO_FLAG_CODE.put("den", "den");
        TAG_TO_FLAG_CODE.put("bav", "bav");
        TAG_TO_FLAG_CODE.put("sax", "sax");
        TAG_TO_FLAG_CODE.put("rhc", "rhc");
        TAG_TO_FLAG_CODE.put("pie", "pie");
        TAG_TO_FLAG_CODE.put("nap", "nap");
        TAG_TO_FLAG_CODE.put("swi", "che");
        TAG_TO_FLAG_CODE.put("mar", "mar");
        TAG_TO_FLAG_CODE.put("sik", "ind");
        TAG_TO_FLAG_CODE.put("ind", "ind");
        TAG_TO_FLAG_CODE.put("per", "per");
        TAG_TO_FLAG_CODE.put("egy", "egy");
        TAG_TO_FLAG_CODE.put("alg", "alg");
        TAG_TO_FLAG_CODE.put("mor", "tun");
        TAG_TO_FLAG_CODE.put("pol", "pol");

        TAG_TO_CAPITAL_ID.put("aus", 0);
        TAG_TO_CAPITAL_ID.put("can", 1);
        TAG_TO_CAPITAL_ID.put("egy", 3);
        TAG_TO_CAPITAL_ID.put("spa", 4);
        TAG_TO_CAPITAL_ID.put("fra", 5);
        TAG_TO_CAPITAL_ID.put("uk", 6);
        TAG_TO_CAPITAL_ID.put("nap", 7);
        TAG_TO_CAPITAL_ID.put("pru", 8);
        TAG_TO_CAPITAL_ID.put("rus", 9);
        TAG_TO_CAPITAL_ID.put("tur", 10);
        TAG_TO_CAPITAL_ID.put("usa", 11);
    }

    private final List<LabelItem> items = new ArrayList<LabelItem>();
    private final List<ActiveCombatFx> combatEffects = new ArrayList<ActiveCombatFx>();
    private final int[] tmpTile = new int[24];
    private float overlayHexPx = 32.0f;
    private boolean hasSelXY = false;
    private float selSx = 0.0f;
    private float selSy = 0.0f;
    private float[] reachPts = new float[0];
    private float[] terrPts = new float[0];

    private static boolean isEastTag(String tag) {
        return "chi".equals(tag) || "kor".equals(tag) || "jap".equals(tag) || "sia".equals(tag) ||
               "vnm".equals(tag) || "mar".equals(tag) || "sik".equals(tag) || "per".equals(tag) ||
               "tur".equals(tag) || "egy".equals(tag) || "alg".equals(tag) || "mor".equals(tag);
    }

    private final Paint bannerPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint bannerStrokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint rulePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint plateBgPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint plateBorderPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint plateTextPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint hpOutlinePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint hpFillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint hpTrackPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint pipPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint starPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint dmgPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint dmgStrokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF rectTmp = new RectF();
    private final Rect srcRectTmp = new Rect();
    private final Path pathTmp = new Path();

    private BattlefieldArt art = null;
    private BattleAudio audio = null;
    private Bitmap itemAtlas = null;
    private float density = 2.0f;
    private final long createTimeMs = SystemClock.uptimeMillis();
    private long nextFxSeq = 1L;
    private final Runnable idleTicker = new Runnable() {
        @Override
        public void run() {
            invalidate();
        }
    };

    public MapLabelOverlayView(Context context) {
        super(context);
        density = context.getResources().getDisplayMetrics().density;

        Typeface serifBold = Typeface.create(Typeface.SERIF, Typeface.BOLD);
        Typeface sansBold = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD);

        bannerPaint.setTypeface(serifBold);
        bannerPaint.setTextAlign(Paint.Align.CENTER);
        bannerPaint.setTextSize(13.0f * density);
        bannerPaint.setLetterSpacing(0.10f);
        bannerPaint.setColor(0xFFF6EAD0);

        bannerStrokePaint.setTypeface(serifBold);
        bannerStrokePaint.setTextAlign(Paint.Align.CENTER);
        bannerStrokePaint.setTextSize(13.0f * density);
        bannerStrokePaint.setLetterSpacing(0.10f);
        bannerStrokePaint.setStyle(Paint.Style.STROKE);
        bannerStrokePaint.setStrokeWidth(3.0f * density);
        bannerStrokePaint.setColor(0xD80A121C);

        rulePaint.setStyle(Paint.Style.STROKE);
        rulePaint.setStrokeWidth(1.5f * density);

        plateBgPaint.setStyle(Paint.Style.FILL);
        plateBorderPaint.setStyle(Paint.Style.STROKE);

        plateTextPaint.setTypeface(sansBold);
        plateTextPaint.setTextAlign(Paint.Align.CENTER);
        plateTextPaint.setTextSize(10.5f * density);

        hpOutlinePaint.setTypeface(sansBold);
        hpOutlinePaint.setTextAlign(Paint.Align.CENTER);
        hpOutlinePaint.setTextSize(9.0f * density);
        hpOutlinePaint.setStyle(Paint.Style.STROKE);
        hpOutlinePaint.setStrokeWidth(2.6f * density);
        hpOutlinePaint.setColor(0xFF0A0E14);

        hpTrackPaint.setStyle(Paint.Style.FILL);
        hpTrackPaint.setColor(0xCC0A111A);

        hpFillPaint.setStyle(Paint.Style.FILL);
        pipPaint.setStyle(Paint.Style.FILL);
        starPaint.setStyle(Paint.Style.FILL);

        dmgPaint.setTypeface(sansBold);
        dmgPaint.setTextAlign(Paint.Align.CENTER);
        dmgPaint.setTextSize(15.0f * density);

        dmgStrokePaint.setTypeface(sansBold);
        dmgStrokePaint.setTextAlign(Paint.Align.CENTER);
        dmgStrokePaint.setTextSize(15.0f * density);
        dmgStrokePaint.setStyle(Paint.Style.STROKE);
        dmgStrokePaint.setStrokeWidth(3.5f * density);
        dmgStrokePaint.setColor(0xEE180808);
    }

    public void setEw4Presentation(BattlefieldArt battlefieldArt, BattleAudio battleAudio) {
        this.art = battlefieldArt;
        this.audio = battleAudio;
        invalidate();
    }

    public void setItemAtlas(Bitmap bmp) {
        this.itemAtlas = bmp;
        invalidate();
    }

    public void triggerCombatFx(JSONObject combat) {
        if (combat == null || !combat.optBoolean("executed", false)) {
            return;
        }
        ActiveCombatFx fx = new ActiveCombatFx();
        fx.startMs = SystemClock.uptimeMillis();
        fx.seq = nextFxSeq++;
        fx.atkSx = (float) combat.optDouble("atk_sx", getWidth() * 0.5);
        fx.atkSy = (float) combat.optDouble("atk_sy", getHeight() * 0.5);
        fx.tgtSx = (float) combat.optDouble("tgt_sx", fx.atkSx);
        fx.tgtSy = (float) combat.optDouble("tgt_sy", fx.atkSy);
        fx.armyType = combat.optInt("army_type", 1);
        fx.defLoss = combat.optInt("def_loss", 0);
        fx.atkLoss = combat.optInt("atk_loss", 0);
        fx.assault = combat.optBoolean("assault", false);
        fx.captured = combat.optBoolean("captured", false);
        if (art != null && audio != null) {
            try {
                fx.ew4Fx = new BattleEffects(art, audio, fx.seq);
                int[] u = new int[24];
                u[0] = 0;
                u[17] = Math.max(0, Math.min(17, fx.armyType));
                u[18] = 1;
                u[19] = fx.tgtSx >= fx.atkSx ? 1 : 0;
                fx.ew4Fx.add(u, "fra", 1, 0L);
            } catch (Throwable ignored) {
                fx.ew4Fx = null;
            }
        }
        combatEffects.add(fx);
        invalidate();
    }

    public void updateState(JSONObject st) {
        if (st == null) {
            return;
        }
        JSONObject cam = st.optJSONObject("cam");
        if (cam != null) {
            overlayHexPx = (float) cam.optDouble("hpx", overlayHexPx);
        }
        JSONArray sel = st.optJSONArray("sel_xy");
        if (sel != null && sel.length() >= 2) {
            hasSelXY = true;
            selSx = (float) sel.optDouble(0, 0.0);
            selSy = (float) sel.optDouble(1, 0.0);
        } else {
            hasSelXY = false;
        }
        JSONArray rp = st.optJSONArray("reach_pts");
        if (rp != null && rp.length() >= 2) {
            int n = (rp.length() / 2) * 2;
            reachPts = new float[n];
            for (int i = 0; i < n; ++i) {
                reachPts[i] = (float) rp.optDouble(i, 0.0);
            }
        } else {
            reachPts = new float[0];
        }
        JSONArray tp = st.optJSONArray("terr_pts");
        if (tp != null && tp.length() >= 4) {
            int n = (tp.length() / 4) * 4;
            terrPts = new float[n];
            for (int i = 0; i < n; ++i) {
                terrPts[i] = (float) tp.optDouble(i, 0.0);
            }
        } else {
            terrPts = new float[0];
        }
        parseLabels(st.optJSONArray("labels"));
        invalidate();
    }

    public void updateLabels(JSONArray arr) {
        hasSelXY = false;
        reachPts = new float[0];
        terrPts = new float[0];
        parseLabels(arr);
        invalidate();
    }

    private void parseLabels(JSONArray arr) {
        items.clear();
        if (arr != null) {
            for (int i = 0; i < arr.length(); ++i) {
                JSONObject o = arr.optJSONObject(i);
                if (o == null) {
                    continue;
                }
                LabelItem it = new LabelItem();
                it.sx = (float) o.optDouble("sx", 0.0);
                it.sy = (float) o.optDouble("sy", 0.0);
                it.ax = (float) o.optDouble("ax", it.sx);
                it.ay = (float) o.optDouble("ay", it.sy);
                it.spx = (float) o.optDouble("spx", 36.0 * density);
                it.hpx = (float) o.optDouble("hpx", overlayHexPx);
                it.kind = o.optInt("kind", 0);
                it.refId = o.optInt("ref_id", 0);
                it.countryId = o.optInt("country_id", -1);
                it.hp = o.optInt("hp", 0);
                it.maxHp = o.optInt("max_hp", 0);
                it.unitCount = o.optInt("unit_count", 1);
                it.commanderId = o.optInt("commander_id", -1);
                it.hubLevel = o.optInt("hub_level", 1);
                it.hubKind = o.optInt("hk", 0);
                it.army = o.optInt("army", 1);
                it.grade = o.optInt("grade", 0);
                it.morale = o.optInt("morale", 0);
                it.ap = o.optInt("ap", 0);
                it.maxAp = o.optInt("max_ap", 4);
                it.facingRight = o.optInt("fr", 1) != 0;
                it.attackable = o.optInt("atk", 0) != 0;
                it.ordIdx = o.optInt("ord_idx", -1);
                it.consIdx = o.optInt("cons_idx", -1);
                it.cohesion = o.optInt("cohesion", 100);
                it.supSt = o.optInt("sup_st", 0);
                it.flags = o.optInt("flags", 0);
                it.tag = o.optString("tag", "");
                it.text = o.optString("text", "");
                it.subtext = o.optString("subtext", "");
                JSONArray rgb = o.optJSONArray("rgb");
                if (rgb != null && rgb.length() >= 3) {
                    it.r = rgb.optInt(0, 210);
                    it.g = rgb.optInt(1, 180);
                    it.b = rgb.optInt(2, 110);
                } else {
                    it.r = 210;
                    it.g = 180;
                    it.b = 110;
                }
                items.add(it);
            }
        }
        invalidate();
    }

    @Override
    protected void onDetachedFromWindow() {
        removeCallbacks(idleTicker);
        super.onDetachedFromWindow();
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        long nowMs = SystemClock.uptimeMillis();
        long elapsed = nowMs - createTimeMs;

        // Pass 0: EW4 Terrain Relief Decorations (waves, pines, hills, mountains, desert) + Reachable move markers
        drawTerrainSprites(canvas);
        drawMoveMarkers(canvas);
        drawSelectionHex(canvas);

        // Pass 1: Buildings / Cities / Ports / Stables / Farms / Fortresses (at true 1-hex proportion)
        for (int i = 0; i < items.size(); ++i) {
            LabelItem it = items.get(i);
            if (it.kind == 1) {
                drawHubSpriteAndFlag(canvas, it, elapsed);
            } else if (it.kind == 4) {
                drawAbatisMarker(canvas, it);
            }
        }

        // Pass 2: Animated EW4 Single-Hex Units & Commander Portraits
        for (int i = 0; i < items.size(); ++i) {
            LabelItem it = items.get(i);
            if (it.kind == 2) {
                drawUnitSpriteAndHud(canvas, it, elapsed, nowMs);
            }
        }

        // Pass 3: City Nameplates (only Primary Cities, Capitals, or Selected Facility — matching original EW4!), Strait Labels & Banners
        for (int i = 0; i < items.size(); ++i) {
            LabelItem it = items.get(i);
            if (it.kind == 1 && (it.flags & 64) != 0) {
                boolean isCap = (it.flags & 1) != 0;
                boolean isSel = (it.flags & 2) != 0;
                if (it.hubKind == 0 || isCap || isSel) {
                    drawCityPlate(canvas, it);
                }
            } else if (it.kind == 0) {
                drawCountryBanner(canvas, it);
            } else if (it.kind == 3) {
                drawStraitPlate(canvas, it);
            }
        }

        // Pass 4: Combat Explosions (BattleEffects) & Floating Damage Numbers
        boolean hasActiveCombat = false;
        for (int i = combatEffects.size() - 1; i >= 0; --i) {
            ActiveCombatFx fx = combatEffects.get(i);
            long age = nowMs - fx.startMs;
            if (age > 1200L) {
                combatEffects.remove(i);
                continue;
            }
            hasActiveCombat = true;
            drawActiveCombatFx(canvas, fx, age);
        }

        removeCallbacks(idleTicker);
        if (hasActiveCombat) {
            postInvalidateOnAnimation();
        } else if (art != null && !items.isEmpty()) {
            // Smooth 4Hz animated idle cadence keeps flags fluttering while leaving Choreographer idle-friendly
            postDelayed(idleTicker, 240L);
        }
    }

    private void drawTerrainSprites(Canvas canvas) {
        if (art == null || terrPts.length < 4) {
            return;
        }
        float scale = Math.max(0.45f, Math.min(4.20f, overlayHexPx / 62.0f));
        for (int i = 0; i + 3 < terrPts.length; i += 4) {
            float tx = terrPts[i];
            float ty = terrPts[i + 1];
            int kind = (int) terrPts[i + 2];
            int var = Math.max(0, (int) terrPts[i + 3]);
            int saved = canvas.save();
            canvas.translate(tx, ty);
            try {
                switch (kind) {
                    case 0: {
                        canvas.scale(scale * 0.55f, scale * 0.55f);
                        art.sprite(canvas, "tiles", "wave_" + ((var % 7) + 1) + ".png", 0, 0);
                        break;
                    }
                    case 1: {
                        // Temperate pine forest cluster (2-component pair like BattlefieldArt.terrain)
                        canvas.scale(scale * 0.96f, scale * 0.96f);
                        art.sprite(canvas, "tiles", "pine_" + ((var % 6) + 1) + ".png", -9.0f, -4.0f);
                        art.sprite(canvas, "tiles", "pine_" + (((var + 2) % 6) + 1) + ".png", 9.0f, 5.0f);
                        break;
                    }
                    case 2: {
                        // Rolling hills pair
                        canvas.scale(scale * 0.98f, scale * 0.98f);
                        art.sprite(canvas, "tiles", "hill_" + ((var % 6) + 1) + ".png", -8.0f, -3.0f);
                        if ((var & 1) == 0) {
                            art.sprite(canvas, "tiles", "hill_" + (((var + 3) % 6) + 1) + ".png", 10.0f, 5.0f);
                        }
                        break;
                    }
                    case 3: {
                        // High 3D mountain peak + alpine snow cedar (exact look of final_battle_classic.png!)
                        canvas.scale(scale * 1.06f, scale * 1.06f);
                        art.sprite(canvas, "tiles", "mountain_" + ((var % 6) + 1) + ".png", 0.0f, 0.0f);
                        if ((var % 2) == 0) {
                            art.sprite(canvas, "tiles", "cedar_" + (((var + 1) % 6) + 1) + ".png", 14.0f, 7.0f);
                        } else {
                            art.sprite(canvas, "tiles", "pine_" + (((var + 2) % 6) + 1) + ".png", -14.0f, 7.0f);
                        }
                        break;
                    }
                    case 4: {
                        // Desert sand dune
                        canvas.scale(scale * 0.96f, scale * 0.96f);
                        art.sprite(canvas, "tiles", "desert_" + ((var % 9) + 1) + ".png", 0.0f, 0.0f);
                        break;
                    }
                    case 5: {
                        // Boreal / Alpine snow cedar cluster
                        canvas.scale(scale * 0.95f, scale * 0.95f);
                        art.sprite(canvas, "tiles", "cedar_" + ((var % 6) + 1) + ".png", -8.0f, -4.0f);
                        art.sprite(canvas, "tiles", "cedar_" + (((var + 3) % 6) + 1) + ".png", 9.0f, 5.0f);
                        break;
                    }
                    case 6: {
                        // Mediterranean / Jiangnan broadleaf cypress cluster
                        canvas.scale(scale * 0.95f, scale * 0.95f);
                        art.sprite(canvas, "tiles", "cypress_" + ((var % 6) + 1) + ".png", -8.0f, -4.0f);
                        art.sprite(canvas, "tiles", "cypress_" + (((var + 2) % 6) + 1) + ".png", 9.0f, 5.0f);
                        break;
                    }
                    case 7: {
                        // Tropical palm cluster (Nile, India, SE Asia, Caribbean, Brazil)
                        canvas.scale(scale * 0.95f, scale * 0.95f);
                        art.sprite(canvas, "tiles", "palm_" + ((var % 6) + 1) + ".png", -8.0f, -4.0f);
                        art.sprite(canvas, "tiles", "palm_" + (((var + 2) % 6) + 1) + ".png", 9.0f, 5.0f);
                        break;
                    }
                    default: {
                        // Arid cactus scrubland (Mexico, Texas, dry steppes)
                        canvas.scale(scale * 0.92f, scale * 0.92f);
                        art.sprite(canvas, "tiles", "cactus_" + ((var % 6) + 1) + ".png", -7.0f, -3.0f);
                        art.sprite(canvas, "tiles", "cactus_" + (((var + 3) % 6) + 1) + ".png", 8.0f, 4.0f);
                        break;
                    }
                }
            } catch (Throwable ignored) {
            }
            canvas.restoreToCount(saved);
        }
    }

    private void drawMoveMarkers(Canvas canvas) {
        if (art == null || reachPts.length < 2) {
            return;
        }
        float scale = Math.max(0.42f, Math.min(4.20f, overlayHexPx / 64.0f));
        for (int i = 0; i + 1 < reachPts.length; i += 2) {
            int saved = canvas.save();
            canvas.translate(reachPts[i], reachPts[i + 1]);
            canvas.scale(scale, scale);
            try {
                art.sprite(canvas, "buildings", "move.png", 0, 0);
            } catch (Throwable ignored) {
            }
            canvas.restoreToCount(saved);
        }
    }

    private void drawSelectionHex(Canvas canvas) {
        if (!hasSelXY) {
            return;
        }
        float r = Math.max(14.0f, overlayHexPx * 0.56f);
        pathTmp.reset();
        for (int k = 0; k < 6; ++k) {
            double ang = Math.PI / 6.0 + k * (Math.PI / 3.0);
            float vx = selSx + (float) Math.cos(ang) * r;
            float vy = selSy + (float) Math.sin(ang) * r * 0.88f;
            if (k == 0) {
                pathTmp.moveTo(vx, vy);
            } else {
                pathTmp.lineTo(vx, vy);
            }
        }
        pathTmp.close();
        plateBorderPaint.setColor(0xFFF6D44C);
        plateBorderPaint.setStrokeWidth(Math.max(1.8f, 1.35f * density));
        canvas.drawPath(pathTmp, plateBorderPaint);
    }

    private void drawHubSpriteAndFlag(Canvas canvas, LabelItem it, long elapsed) {
        float hexPx = it.hpx > 4.0f ? it.hpx : overlayHexPx;
        float scale = Math.max(0.42f, Math.min(4.20f, hexPx / 64.0f));
        boolean isCap = (it.flags & 1) != 0;
        boolean east = isEastTag(it.tag);
        boolean drawn = false;

        if (art != null) {
            int saved = canvas.save();
            canvas.translate(it.ax, it.ay);
            float cityBoost = (isCap || it.hubKind == 0) ? 1.16f : 0.96f;
            canvas.scale(scale * cityBoost, scale * cityBoost);
            try {
                // San10-style stone foundation shadow under walled cities & fortresses
                if (isCap || it.hubKind == 0 || it.hubKind == 2) {
                    rectTmp.set(-22.0f, -6.0f, 22.0f, 15.0f);
                    plateBgPaint.setColor(0x55101418);
                    canvas.drawOval(rectTmp, plateBgPaint);
                }
                int lv = Math.max(1, it.hubLevel);
                if (isCap) {
                    // Always draw the sprawling walled Level-7 City base first, then crown it with the National Capital Monument!
                    String baseCity = "city_" + (east ? "east_lv7.png" : "west_lv7.png");
                    drawn = art.sprite(canvas, "buildings", baseCity, 0.0f, 3.0f);
                    Integer capId = TAG_TO_CAPITAL_ID.get(it.tag);
                    if (capId != null) {
                        canvas.save();
                        canvas.translate(0.0f, -6.0f);
                        for (int k = 0; k < tmpTile.length; ++k) tmpTile[k] = 0;
                        tmpTile[0] = Math.abs(it.refId);
                        tmpTile[10] = Math.min(7, lv);
                        tmpTile[21] = capId;
                        art.building(canvas, tmpTile, "");
                        canvas.restore();
                        drawn = true;
                    }
                }
                if (!drawn) {
                    if (it.hubKind == 2) {
                        int fLv = Math.max(0, Math.min(3, it.hubLevel));
                        rectTmp.set(-34.0f, -24.0f, 34.0f, 22.0f);
                        drawn = art.spriteCentered(canvas, "army_fort", "fortress_lv" + fLv + ".png", rectTmp);
                    } else if (it.hubKind == 1) {
                        String sprite = "factory_" + (east ? "east_lv" : "west_lv") + Math.min(4, Math.max(1, lv)) + ".png";
                        drawn = art.sprite(canvas, "buildings", sprite, 0, 0);
                    } else if (it.hubKind == 6) {
                        String sprite = "stable_" + (east ? "east_lv" : "west_lv") + Math.min(3, Math.max(1, lv)) + ".png";
                        drawn = art.sprite(canvas, "buildings", sprite, 0, 0);
                    } else if (it.hubKind == 3) {
                        drawn = art.sprite(canvas, "buildings", "port_" + (east ? "2" : "1") + ".png", 0, 0);
                    } else if (it.hubKind == 4) {
                        drawn = art.sprite(canvas, "buildings", "farm_" + (east ? "2" : "1") + "_lv" + Math.min(3, Math.max(1, lv)) + ".png", 0, 0);
                    } else {
                        String sprite = "city_" + (east ? "east_lv" : "west_lv") + Math.min(7, Math.max(1, lv)) + ".png";
                        drawn = art.sprite(canvas, "buildings", sprite, 0, 0);
                        if (it.hubKind == 5) {
                            art.sprite(canvas, "buildings", "marker_trade.png", 16.0f, 10.0f);
                        }
                    }
                }

                // Native EW4 flagpole + flying national flag + tier pip
                art.sprite(canvas, "buildings", "flagpole.png", -18.0f, -12.0f);
                drawEw4FlagAt(canvas, it.tag, it.r, it.g, it.b, -18.0f, -22.0f, elapsed);
                int lvBadge = Math.max(1, Math.min(7, it.hubLevel));
                art.sprite(canvas, "buildings", "buildinglevel_" + lvBadge + ".png", 16.0f, 16.0f);

                if (it.attackable) {
                    float bob = (float) Math.sin(elapsed * 0.008) * 3.0f;
                    art.sprite(canvas, "buildings", "attack.png", 0, -24.0f + bob);
                }
            } catch (Throwable ignored) {
            }
            canvas.restoreToCount(saved);
        }

        if (!drawn) {
            float rad = 6.0f * density;
            plateBgPaint.setColor(Color.rgb(it.r, it.g, it.b));
            canvas.drawCircle(it.ax, it.ay, rad, plateBgPaint);
        }
    }

    private void drawUnitSpriteAndHud(Canvas canvas, LabelItem it, long elapsed, long nowMs) {
        float hexPx = it.hpx > 4.0f ? it.hpx : overlayHexPx;
        float scale = Math.max(0.46f, Math.min(4.20f, hexPx / 62.0f));
        boolean isSel = (it.flags & 2) != 0;
        boolean isPlayer = (it.flags & 4) != 0;
        boolean isEnemy = (it.flags & 8) != 0;

        // Subtle lunge toward enemy target during the first 300ms of combat exchange
        float dx = 0.0f;
        float dy = 0.0f;
        String motion = "ready";
        long animElapsed = elapsed + (it.refId * 137L);
        for (int i = 0; i < combatEffects.size(); ++i) {
            ActiveCombatFx fx = combatEffects.get(i);
            long age = nowMs - fx.startMs;
            if (age < 420L && Math.hypot(fx.atkSx - it.ax, fx.atkSy - it.ay) < 18.0 * density) {
                motion = "attack";
                animElapsed = age;
                float t = (float) Math.sin((age / 420.0) * Math.PI);
                float len = (float) Math.hypot(fx.tgtSx - fx.atkSx, fx.tgtSy - fx.atkSy);
                if (len > 1.0f) {
                    dx = ((fx.tgtSx - fx.atkSx) / len) * (9.0f * density * t);
                    dy = ((fx.tgtSy - fx.atkSy) / len) * (9.0f * density * t);
                }
                break;
            }
        }

        if (isSel) {
            float pulseR = (18.0f + 2.0f * (float) Math.sin(elapsed * 0.006)) * scale;
            plateBorderPaint.setColor(0xD8F8DB78);
            plateBorderPaint.setStrokeWidth(Math.max(1.8f, 1.4f * scale));
            canvas.drawCircle(it.ax + dx, it.ay + dy + 6.0f * scale, pulseR, plateBorderPaint);
        }

        if (art != null) {
            int saved = canvas.save();
            canvas.translate(it.ax + dx, it.ay + dy);
            canvas.scale(scale, scale);
            try {
                for (int k = 0; k < tmpTile.length; ++k) {
                    tmpTile[k] = 0;
                }
                int cId = Math.max(0, it.countryId);
                tmpTile[0] = Math.abs(it.refId);
                tmpTile[2] = cId;
                tmpTile[3] = isPlayer ? 1 : (isEnemy ? 2 : 1);
                tmpTile[5] = it.hp;
                tmpTile[6] = Math.max(1, it.maxHp);
                tmpTile[11] = it.commanderId > 0 ? it.commanderId : -1;
                tmpTile[17] = Math.max(0, Math.min(17, it.army));
                int maxMotionGrade = (tmpTile[17] <= 4) ? 2 : 1;
                tmpTile[18] = Math.max(0, Math.min(maxMotionGrade, it.grade));
                tmpTile[19] = it.facingRight ? 1 : 0;
                tmpTile[20] = 0;

                String mCountry = TAG_TO_MOTION_COUNTRY.get(it.tag);
                if (mCountry == null) {
                    mCountry = "";
                }
                // Hardware-accelerated vector draw (zero Bitmap.createBitmap churn on pan/zoom)
                art.unit(canvas, tmpTile, mCountry, motion, animElapsed);

                // Authentic EW4 hpbar + radial fill arc + mark_unit + commanderMark + selected font_char_3 strength
                art.unitStatus(canvas, tmpTile, isPlayer ? cId : -999, 1, isSel);

                // EW4 morale warning indicator for lowered morale / cutoff (-1) & ready-AP golden dot
                if (it.morale < 0 || it.supSt >= 2) {
                    art.sprite(canvas, "buildings", "morale_down1.png", 16.0f, 4.0f);
                }
                if (isPlayer && it.ap > 0) {
                    pipPaint.setColor(0xFFFAD84C);
                    canvas.drawCircle(-20.0f, 2.0f, 3.6f, pipPaint);
                    plateBorderPaint.setColor(0xFF3A2405);
                    plateBorderPaint.setStrokeWidth(1.1f);
                    canvas.drawCircle(-20.0f, 2.0f, 3.6f, plateBorderPaint);
                }

                // Attackable pulsing crimson target reticle
                if (it.attackable) {
                    float bob = (float) Math.sin(elapsed * 0.008) * 3.0f;
                    art.sprite(canvas, "buildings", "attack.png", 0, -26.0f + bob);
                }
            } catch (Throwable ignored) {
            }
            canvas.restoreToCount(saved);
        }

        // Item / treasure micro-chip beside the unit when uncrowded
        if (itemAtlas != null && (it.flags & 64) != 0 && (it.ordIdx >= 0 || it.consIdx >= 0)) {
            float chipSz = 12.0f * density;
            float cx = it.ax + 15.0f * density;
            float cy = it.ay + 2.0f * density;
            if (it.ordIdx >= 0) {
                drawMiniIconChip(canvas, it.ordIdx, cx, cy, chipSz, 0xFFC8A252);
            } else if (it.consIdx >= 0) {
                drawMiniIconChip(canvas, it.consIdx, cx, cy, chipSz, 0xFF69B8D8);
            }
        }
    }

    private void drawEw4FlagAt(Canvas canvas, String tag, int r, int g, int b, float x, float y, long elapsed) {
        String code = TAG_TO_FLAG_CODE.get(tag);
        int frame = (int) ((elapsed / 250L) % 4L) + 1;
        if (art != null && code != null) {
            try {
                if (art.sprite(canvas, "buildings", code + frame + ".png", x, y)) {
                    return;
                }
            } catch (Throwable ignored) {
            }
        }
        // Authentic East Asian flags (Qing Yellow Dragon, Tokugawa Hinomaru, Joseon, Siam, Dai Viet)
        rectTmp.set(x - 7.5f, y - 5.0f, x + 7.5f, y + 4.5f);
        if ("chi".equals(tag)) {
            plateBgPaint.setColor(0xFFF2BE24);
            canvas.drawRect(rectTmp, plateBgPaint);
            pipPaint.setColor(0xFFD62828);
            canvas.drawCircle(x - 2.5f, y - 0.5f, 2.0f, pipPaint);
            pipPaint.setColor(0xFF1D4E89);
            canvas.drawCircle(x + 2.2f, y - 0.2f, 2.4f, pipPaint);
        } else if ("jap".equals(tag)) {
            plateBgPaint.setColor(0xFFF7F4EA);
            canvas.drawRect(rectTmp, plateBgPaint);
            pipPaint.setColor(0xFFC81D25);
            canvas.drawCircle(x, y - 0.2f, 2.8f, pipPaint);
        } else if ("kor".equals(tag)) {
            plateBgPaint.setColor(0xFFF4EFE6);
            canvas.drawRect(rectTmp, plateBgPaint);
            pipPaint.setColor(0xFFC81D25);
            canvas.drawCircle(x, y - 1.0f, 2.4f, pipPaint);
            pipPaint.setColor(0xFF1D4E89);
            canvas.drawCircle(x, y + 0.8f, 2.0f, pipPaint);
        } else {
            plateBgPaint.setColor(Color.rgb(r, g, b));
            canvas.drawRect(rectTmp, plateBgPaint);
            pipPaint.setColor(0xFFFFE57F);
            canvas.drawCircle(x, y - 0.2f, 2.2f, pipPaint);
        }
        plateBorderPaint.setColor(0xFFE6C872);
        plateBorderPaint.setStrokeWidth(1.0f);
        canvas.drawRect(rectTmp, plateBorderPaint);
    }

    private void drawActiveCombatFx(Canvas canvas, ActiveCombatFx fx, long ageMs) {
        if (fx.ew4Fx != null) {
            int saved = canvas.save();
            float fxScale = 0.85f * (density / 2.0f);
            canvas.translate(
                    fx.tgtSx - BattlefieldArt.worldX(0, 1) * fxScale,
                    fx.tgtSy - BattlefieldArt.worldY(0, 1) * fxScale);
            canvas.scale(fxScale, fxScale);
            try {
                fx.ew4Fx.draw(canvas, ageMs);
            } catch (Throwable ignored) {
            }
            canvas.restoreToCount(saved);
        }

        // Flash impact ring in the first 350ms
        if (ageMs < 350L) {
            float p = ageMs / 350.0f;
            int alpha = (int) ((1.0f - p) * 200);
            plateBorderPaint.setColor(Color.argb(alpha, 255, 215, 110));
            plateBorderPaint.setStrokeWidth((3.0f - 2.0f * p) * density);
            canvas.drawCircle(fx.tgtSx, fx.tgtSy, (8.0f + 22.0f * p) * density, plateBorderPaint);
        }

        // Floating EW4 "-XX" damage number rising smoothly
        float prog = Math.min(1.0f, ageMs / 1100.0f);
        int textAlpha = prog < 0.7f ? 255 : (int) (((1.0f - prog) / 0.3f) * 255);
        float riseY = fx.tgtSy - (12.0f + 26.0f * prog) * density;
        String dmgTxt = "-" + fx.defLoss;
        if (fx.assault) {
            dmgTxt += " 连击!";
        } else if (fx.captured) {
            dmgTxt += " 占领!";
        }
        dmgStrokePaint.setAlpha(textAlpha);
        dmgPaint.setColor(fx.assault ? 0xFFFFDF5C : 0xFFFF5248);
        dmgPaint.setAlpha(textAlpha);
        canvas.drawText(dmgTxt, fx.tgtSx, riseY, dmgStrokePaint);
        canvas.drawText(dmgTxt, fx.tgtSx, riseY, dmgPaint);

        if (fx.atkLoss > 0) {
            float cRiseY = fx.atkSy - (10.0f + 20.0f * prog) * density;
            dmgStrokePaint.setTextSize(11.5f * density);
            dmgPaint.setTextSize(11.5f * density);
            dmgPaint.setColor(0xFFFFB27D);
            dmgPaint.setAlpha(textAlpha);
            canvas.drawText("-" + fx.atkLoss, fx.atkSx, cRiseY, dmgStrokePaint);
            canvas.drawText("-" + fx.atkLoss, fx.atkSx, cRiseY, dmgPaint);
            dmgStrokePaint.setTextSize(15.0f * density);
            dmgPaint.setTextSize(15.0f * density);
        }
    }

    private void drawCountryBanner(Canvas canvas, LabelItem it) {
        if (it.text.isEmpty()) {
            return;
        }
        boolean isPlayer = (it.flags & 4) != 0;
        bannerPaint.setTextSize((isPlayer ? 13.5f : 11.5f) * density);
        bannerStrokePaint.setTextSize((isPlayer ? 13.5f : 11.5f) * density);
        bannerPaint.setColor(isPlayer ? 0xFFFFEAB0 : 0xFFF2E6C8);

        canvas.drawText(it.text, it.sx, it.sy, bannerStrokePaint);
        canvas.drawText(it.text, it.sx, it.sy, bannerPaint);

        float tw = bannerPaint.measureText(it.text);
        rulePaint.setColor(Color.argb(180, Math.min(255, it.r + 30), Math.min(255, it.g + 30), Math.min(255, it.b + 30)));
        canvas.drawLine(it.sx - tw * 0.42f, it.sy + 3.5f * density, it.sx + tw * 0.42f, it.sy + 3.5f * density, rulePaint);
    }

    private void drawCityPlate(Canvas canvas, LabelItem it) {
        if (it.text.isEmpty()) {
            return;
        }
        boolean isCap = (it.flags & 1) != 0;
        boolean isSel = (it.flags & 2) != 0;
        boolean blockaded = (it.flags & 16) != 0;

        float sz = (isCap ? 10.6f : 9.4f) * density;
        plateTextPaint.setTextSize(sz);
        hpOutlinePaint.setTextSize(sz);
        hpOutlinePaint.setStrokeWidth((isCap ? 3.2f : 2.6f) * density);
        hpOutlinePaint.setColor(0xEE10161C);

        Paint.FontMetrics fm = plateTextPaint.getFontMetrics();
        float baseline = it.sy - (fm.ascent + fm.descent) * 0.5f;
        float textX = it.sx + (isCap ? 4.0f * density : 0.0f);

        if (isCap) {
            float tw = plateTextPaint.measureText(it.text);
            drawStar(canvas, textX - tw * 0.5f - 6.0f * density, it.sy, 3.0f * density, 0xFFFFD864);
        }

        plateTextPaint.setColor(isSel ? 0xFFFFE57F : (blockaded ? 0xFFFFB2A8 : (isCap ? 0xFFFFF4C8 : 0xFFF8F6EC)));
        canvas.drawText(it.text, textX, baseline, hpOutlinePaint);
        canvas.drawText(it.text, textX, baseline, plateTextPaint);
    }

    private void drawAbatisMarker(Canvas canvas, LabelItem it) {
        if (art != null) {
            try {
                float scale = Math.max(0.55f, Math.min(1.1f, it.spx / 54.0f));
                int saved = canvas.save();
                canvas.translate(it.ax, it.ay);
                canvas.scale(scale, scale);
                boolean drawn = art.sprite(canvas, "image_recruit3", "build_fences.png", 0, 0);
                canvas.restoreToCount(saved);
                if (drawn) {
                    return;
                }
            } catch (Throwable ignored) {
            }
        }
        float box = 16.0f * density;
        float l = it.ax - box * 0.5f;
        float t = it.ay - box * 0.5f;
        rectTmp.set(l, t, l + box, t + box);
        plateBgPaint.setColor(0xD8121B26);
        canvas.drawRoundRect(rectTmp, 3.5f * density, 3.5f * density, plateBgPaint);
        plateBorderPaint.setColor(0xFFD1A44E);
        plateBorderPaint.setStrokeWidth(1.1f * density);
        canvas.drawRoundRect(rectTmp, 3.5f * density, 3.5f * density, plateBorderPaint);
        int idx = it.consIdx >= 0 ? it.consIdx : 17;
        drawAtlasIcon(canvas, idx, l + 1.5f * density, t + 1.5f * density, box - 3.0f * density);
    }

    private void drawMiniIconChip(Canvas canvas, int idx, float l, float t, float size, int borderCol) {
        rectTmp.set(l, t, l + size, t + size);
        plateBgPaint.setColor(0xDD101924);
        canvas.drawRoundRect(rectTmp, 2.2f * density, 2.2f * density, plateBgPaint);
        plateBorderPaint.setColor(borderCol);
        plateBorderPaint.setStrokeWidth(0.75f * density);
        canvas.drawRoundRect(rectTmp, 2.2f * density, 2.2f * density, plateBorderPaint);
        drawAtlasIcon(canvas, idx, l + 1.0f * density, t + 1.0f * density, size - 2.0f * density);
    }

    private void drawAtlasIcon(Canvas canvas, int idx, float dstL, float dstT, float sizePx) {
        if (itemAtlas == null || idx < 0 || idx >= 18) {
            return;
        }
        int col = idx % 6;
        int row = idx / 6;
        int cellW = itemAtlas.getWidth() / 6;
        int cellH = itemAtlas.getHeight() / 3;
        srcRectTmp.set(col * cellW, row * cellH, (col + 1) * cellW, (row + 1) * cellH);
        rectTmp.set(dstL, dstT, dstL + sizePx, dstT + sizePx);
        canvas.drawBitmap(itemAtlas, srcRectTmp, rectTmp, null);
    }

    private void drawStraitPlate(Canvas canvas, LabelItem it) {
        if (it.text.isEmpty()) {
            return;
        }
        plateTextPaint.setTextSize(9.2f * density);
        plateTextPaint.setColor(0xFFDCC38A);
        canvas.drawText("◆ " + it.text, it.sx, it.sy, plateTextPaint);
    }

    private void drawStar(Canvas canvas, float cx, float cy, float r, int color) {
        pathTmp.reset();
        for (int k = 0; k < 10; ++k) {
            double ang = -Math.PI / 2.0 + k * (Math.PI / 5.0);
            float rad = (k % 2 == 0) ? r : r * 0.44f;
            float x = cx + (float) Math.cos(ang) * rad;
            float y = cy + (float) Math.sin(ang) * rad;
            if (k == 0) {
                pathTmp.moveTo(x, y);
            } else {
                pathTmp.lineTo(x, y);
            }
        }
        pathTmp.close();
        starPaint.setColor(color);
        canvas.drawPath(pathTmp, starPaint);
    }
}
