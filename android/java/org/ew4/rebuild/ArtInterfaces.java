package org.ew4.rebuild;

import android.content.res.AssetManager;
import android.graphics.Color;
import android.graphics.ColorMatrix;
import android.graphics.ColorMatrixColorFilter;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Iterator;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/**
 * Runtime consumer for all 6 V2.5 standardized art interfaces loaded from
 * assets/visual/art-interfaces.json with zero hardcoded switch branches.
 */
final class ArtInterfaces {

    static final class CustomStandardSpec {
        final String shape;
        final int fieldColor;
        final int secondaryColor;
        final String motif;
        final String symbol;

        CustomStandardSpec(JSONObject json) throws JSONException {
            shape = json.getString("shape");
            fieldColor = Color.parseColor(json.getString("field"));
            secondaryColor = Color.parseColor(json.getString("secondary"));
            motif = json.getString("motif");
            symbol = json.optString("symbol", "");
        }
    }

    static final class NationSpec {
        final int id;
        final String tag;
        final String name;
        final String cultureCircle;
        final int territoryColor;
        final int primaryColor;
        final int secondaryColor;
        final float uniformTintStrength;
        final String headgear;
        final String flagAtlas;
        final CustomStandardSpec customStandard;
        final ColorMatrixColorFilter uniformFilter;

        NationSpec(JSONObject json) throws JSONException {
            id = json.getInt("id");
            tag = json.getString("tag");
            name = json.getString("name");
            cultureCircle = json.getString("culture_circle");
            territoryColor = Color.parseColor(json.getString("territory_color"));
            primaryColor = Color.parseColor(json.getString("primary_color"));
            secondaryColor = Color.parseColor(json.getString("secondary_color"));
            uniformTintStrength = (float) json.optDouble("uniform_tint_strength", 0.22);
            headgear = json.optString("headgear", "shako");
            flagAtlas = json.optString("flag_atlas", "flag_" + tag);
            JSONObject cs = json.optJSONObject("custom_standard");
            customStandard = cs == null ? null : new CustomStandardSpec(cs);

            float s = Math.max(0f, Math.min(0.45f, uniformTintStrength));
            float k = 1f - s;
            float rOff = Color.red(primaryColor) * s;
            float gOff = Color.green(primaryColor) * s;
            float bOff = Color.blue(primaryColor) * s;
            ColorMatrix cm = new ColorMatrix(new float[] {
                k, 0f, 0f, 0f, rOff,
                0f, k, 0f, 0f, gOff,
                0f, 0f, k, 0f, bOff,
                0f, 0f, 0f, 1f, 0f
            });
            uniformFilter = new ColorMatrixColorFilter(cm);
        }
    }

    static final class CultureSpec {
        final String id;
        final int plinthCell;
        final int housingPlate;
        final String harborQuayType;
        final int tierSprite;

        CultureSpec(String id, JSONObject json, HashMap<String, Integer> plinthCells) throws JSONException {
            this.id = id;
            String plinthName = json.getString("plinth");
            Integer cell = plinthCells.get(plinthName);
            this.plinthCell = cell == null ? 3 : cell.intValue();
            this.housingPlate = json.getInt("housing_plate");
            this.harborQuayType = json.getString("harbor_quay_type");
            this.tierSprite = json.getInt("tier_sprite");
        }
    }

    final float maxBodyWidth;
    final float maxBodyHeight;
    final float maxPierReach;
    final float shadowOffsetX;
    final float shadowOffsetY;
    final int shadowAlpha;
    final int foundationDarkeningAlpha;
    final int vegetationExclusionPx;
    final int neutralColor;

    final int[] edgeMx = new int[6];
    final int[] edgeMy = new int[6];
    final int trenchBermColor;
    final int trenchShadowColor;
    final int trenchFloorColor;
    final int trenchDuckboardColor;
    final float trenchBermWidth;
    final float trenchCutWidth;
    final float trenchDuckWidth;

    final float targetUnitMinHeight;
    final float targetUnitMaxHeight;

    private final HashMap<String, NationSpec> nationsByTag = new HashMap<>();
    private final HashMap<Integer, NationSpec> nationsById = new HashMap<>();
    private final HashMap<String, CultureSpec> cultures = new HashMap<>();
    private final HashMap<String, Integer> spriteHousingGroups = new HashMap<>();
    private final HashMap<String, Integer> landmarkOverrides = new HashMap<>();
    private final HashMap<Integer, Integer> capitalRemaps = new HashMap<>();
    private final HashSet<String> tropicalKeywords = new HashSet<>();
    private final HashMap<String, Integer> decalCells = new HashMap<>();
    private final int[][] trenchTierCells = new int[3][4]; // [tier][0=sandbag,1=stake,2=gunpit,3=alpha]
    private final int[][] settlementDamageCells = new int[3][3]; // [tier][damage,smoke,rubble]
    private final float[] prosperityBrightness = new float[3];
    private final int[] prosperityAlpha = new int[3];
    private final int[] prosperityAtlasCell = new int[3];

    private final float[][][][] formationSlots = new float[2][][][]; // [0=inf,1=cav][tier][slot][xy]
    private final float[] categoryTargetHeight = new float[4]; // 0=inf,1=cav,2=art,3=navy
    private final float[] categoryShadowRx = new float[4];
    private final float[] categoryShadowRy = new float[4];
    private final int[] artCrew = new int[4];
    private final float[] artTilt = new float[4];
    private final int[] artSmoke = new int[4];
    private final float[] navyHeel = new float[4];
    private final int[] navySailPatch = new int[4];
    private final int[] navySmoke = new int[4];

    ArtInterfaces(AssetManager assets) throws IOException, JSONException {
        JSONObject root = readJson(assets, "visual/art-interfaces.json");

        JSONObject ts = root.getJSONObject("terrain_surface");
        vegetationExclusionPx = ts.getJSONObject("vegetation_exclusion").getInt("settlement_radius_px");

        JSONObject sa = root.getJSONObject("settlement_architecture");
        JSONObject metrics = sa.getJSONObject("metrics");
        maxBodyWidth = (float) metrics.getDouble("max_body_width_px");
        maxBodyHeight = (float) metrics.getDouble("max_body_height_px");
        maxPierReach = (float) metrics.getDouble("max_pier_reach_px");
        JSONArray sOff = metrics.getJSONArray("contact_shadow_offset_px");
        shadowOffsetX = (float) sOff.getDouble(0);
        shadowOffsetY = (float) sOff.getDouble(1);
        shadowAlpha = metrics.getInt("contact_shadow_alpha");
        foundationDarkeningAlpha = metrics.getInt("foundation_darkening_alpha");

        HashMap<String, Integer> plinthCells = new HashMap<>();
        plinthCells.put("plinth_euro_stone", 3);
        plinthCells.put("plinth_eastern_timber", 4);
        plinthCells.put("plinth_med_limestone", 5);
        plinthCells.put("plinth_nordic_granite", 4);
        plinthCells.put("plinth_east_asia_terrace", 6);
        plinthCells.put("plinth_tropic_laterite", 7);

        JSONObject ccObj = sa.getJSONObject("culture_circles");
        for (Iterator<String> it = ccObj.keys(); it.hasNext(); ) {
            String k = it.next();
            cultures.put(k, new CultureSpec(k, ccObj.getJSONObject(k), plinthCells));
        }
        JSONObject sgObj = sa.getJSONObject("sprite_housing_groups");
        for (Iterator<String> it = sgObj.keys(); it.hasNext(); ) {
            String k = it.next();
            spriteHousingGroups.put(k, sgObj.getInt(k));
        }
        JSONObject loObj = sa.getJSONObject("landmark_overrides");
        for (Iterator<String> it = loObj.keys(); it.hasNext(); ) {
            String k = it.next();
            landmarkOverrides.put(k, loObj.getInt(k));
        }
        JSONObject crObj = sa.getJSONObject("capital_landmark_remaps");
        for (Iterator<String> it = crObj.keys(); it.hasNext(); ) {
            String k = it.next();
            capitalRemaps.put(Integer.parseInt(k), crObj.getInt(k));
        }
        JSONArray tkArr = sa.getJSONArray("tropical_harbor_keywords");
        for (int i = 0; i < tkArr.length(); i++) {
            tropicalKeywords.add(tkArr.getString(i));
        }
        JSONObject ptObj = sa.getJSONObject("prosperity_tiers");
        for (int i = 0; i < 3; i++) {
            JSONObject pt = ptObj.getJSONObject(Integer.toString(i));
            prosperityBrightness[i] = (float) pt.getDouble("body_brightness");
            prosperityAlpha[i] = pt.getInt("outskirts_alpha");
            prosperityAtlasCell[i] = pt.getInt("atlas_cell");
        }
        JSONObject dtObj = sa.getJSONObject("durability_tiers");
        for (int i = 0; i < 3; i++) {
            JSONObject dt = dtObj.getJSONObject(Integer.toString(i));
            settlementDamageCells[i][0] = dt.getInt("damage_cell");
            settlementDamageCells[i][1] = dt.getInt("smoke_cell");
            settlementDamageCells[i][2] = dt.getInt("rubble_cell");
        }

        JSONObject ft = root.getJSONObject("fortification_trench");
        JSONArray dirs = ft.getJSONArray("bitmask_directions");
        for (int i = 0; i < 6; i++) {
            JSONObject d = dirs.getJSONObject(i);
            int bit = d.getInt("bit");
            edgeMx[bit] = d.getInt("mx");
            edgeMy[bit] = d.getInt("my");
        }
        JSONObject l3 = ft.getJSONObject("l3_channel");
        trenchBermWidth = (float) l3.getDouble("outer_berm_width_px");
        trenchCutWidth = (float) l3.getDouble("trench_cut_width_px");
        trenchDuckWidth = (float) l3.getDouble("duckboard_width_px");
        trenchBermColor = Color.parseColor(l3.getString("berm_color"));
        trenchShadowColor = Color.parseColor(l3.getString("cut_shadow_color"));
        trenchFloorColor = Color.parseColor(l3.getString("floor_color"));
        trenchDuckboardColor = Color.parseColor(l3.getString("duckboard_color"));

        JSONObject tdt = ft.getJSONObject("durability_tiers");
        for (int i = 0; i < 3; i++) {
            JSONObject td = tdt.getJSONObject(Integer.toString(i));
            trenchTierCells[i][0] = td.getInt("sandbag_cell");
            trenchTierCells[i][1] = td.getInt("stake_cell");
            trenchTierCells[i][2] = td.getInt("gunpit_cell");
            trenchTierCells[i][3] = td.getInt("alpha");
        }

        JSONObject ud = root.getJSONObject("universal_decals").getJSONObject("cells");
        for (Iterator<String> it = ud.keys(); it.hasNext(); ) {
            String k = it.next();
            decalCells.put(k, ud.getInt(k));
        }

        JSONObject uf = root.getJSONObject("unit_formation");
        JSONObject sr = uf.getJSONObject("scale_rules");
        targetUnitMinHeight = (float) sr.getDouble("target_height_min_px");
        targetUnitMaxHeight = (float) sr.getDouble("target_height_max_px");
        JSONObject cats = uf.getJSONObject("categories");
        String[] catNames = {"infantry", "cavalry", "artillery", "navy"};
        for (int c = 0; c < 4; c++) {
            JSONObject cat = cats.getJSONObject(catNames[c]);
            categoryTargetHeight[c] = (float) cat.getDouble("target_height_px");
            categoryShadowRx[c] = (float) cat.getDouble("shadow_rx");
            categoryShadowRy[c] = (float) cat.getDouble("shadow_ry");
            if (c < 2) {
                formationSlots[c] = new float[4][][];
                JSONObject tsObj = cat.getJSONObject("tier_slots");
                for (int t = 0; t < 4; t++) {
                    JSONArray arr = tsObj.getJSONArray(Integer.toString(t));
                    formationSlots[c][t] = new float[arr.length()][2];
                    for (int s = 0; s < arr.length(); s++) {
                        JSONArray pt = arr.getJSONArray(s);
                        formationSlots[c][t][s][0] = (float) pt.getDouble(0);
                        formationSlots[c][t][s][1] = (float) pt.getDouble(1);
                    }
                }
            } else if (c == 2) {
                JSONObject tcObj = cat.getJSONObject("tier_configs");
                for (int t = 0; t < 4; t++) {
                    JSONObject tc = tcObj.getJSONObject(Integer.toString(t));
                    artCrew[t] = tc.getInt("crew");
                    artTilt[t] = (float) tc.getDouble("gun_tilt_deg");
                    artSmoke[t] = tc.getInt("smoke_cell");
                }
            } else {
                JSONObject tcObj = cat.getJSONObject("tier_configs");
                for (int t = 0; t < 4; t++) {
                    JSONObject tc = tcObj.getJSONObject(Integer.toString(t));
                    navyHeel[t] = (float) tc.getDouble("heel_deg");
                    navySailPatch[t] = tc.getInt("sail_patch");
                    navySmoke[t] = tc.getInt("smoke_cell");
                }
            }
        }

        JSONObject nv = root.getJSONObject("nation_visuals");
        neutralColor = Color.parseColor(nv.getString("neutral_color"));
        JSONObject ns = nv.getJSONObject("nations");
        for (Iterator<String> it = ns.keys(); it.hasNext(); ) {
            String key = it.next();
            NationSpec spec = new NationSpec(ns.getJSONObject(key));
            nationsByTag.put(spec.tag, spec);
            nationsById.put(spec.id, spec);
        }
        JSONObject aliases = nv.getJSONObject("aliases");
        for (Iterator<String> it = aliases.keys(); it.hasNext(); ) {
            String alias = it.next();
            NationSpec target = nationsByTag.get(aliases.getString(alias));
            if (target != null) nationsByTag.put(alias, target);
        }
    }

    private static JSONObject readJson(AssetManager assets, String path) throws IOException, JSONException {
        try (InputStream input = assets.open(path);
             ByteArrayOutputStream output = new ByteArrayOutputStream()) {
            byte[] buf = new byte[8192];
            for (int n; (n = input.read(buf)) != -1; ) output.write(buf, 0, n);
            return new JSONObject(new String(output.toByteArray(), "UTF-8"));
        }
    }

    NationSpec nationByTag(String tag) {
        return tag == null ? null : nationsByTag.get(tag);
    }

    NationSpec nationById(int id) {
        return nationsById.get(id);
    }

    CultureSpec cultureForNation(String tag) {
        NationSpec n = nationByTag(tag);
        CultureSpec c = n == null ? null : cultures.get(n.cultureCircle);
        return c != null ? c : cultures.get("western_europe");
    }

    int housingGroup(String style, boolean america) {
        Integer found = style == null ? null : spriteHousingGroups.get(style);
        if (found != null) return found.intValue();
        if (style == null || style.isEmpty()) return america ? 2 : 0;
        return -1;
    }

    int landmarkPlate(String site) {
        Integer p = site == null ? null : landmarkOverrides.get(site);
        return p == null ? -1 : p.intValue();
    }

    int capitalLandmarkRemap(int capitalId) {
        Integer p = capitalRemaps.get(capitalId);
        return p == null ? -1 : p.intValue();
    }

    boolean isTropicalHarbor(String site) {
        if (site == null) return false;
        for (String kw : tropicalKeywords) {
            if (site.contains(kw)) return true;
        }
        return false;
    }

    int decalCell(String name) {
        Integer c = decalCells.get(name);
        return c == null ? 0 : c.intValue();
    }

    int[] settlementDamage(int tier) { return settlementDamageCells[Math.max(0, Math.min(2, tier))]; }
    float prosperityBrightness(int tier) { return prosperityBrightness[Math.max(0, Math.min(2, tier))]; }
    int prosperityOutskirtsAlpha(int tier) { return prosperityAlpha[Math.max(0, Math.min(2, tier))]; }
    int prosperityCell(int tier) { return prosperityAtlasCell[Math.max(0, Math.min(2, tier))]; }

    int trenchCell(int durabilityTier, int kindIndex) {
        return trenchTierCells[Math.max(0, Math.min(2, durabilityTier))][kindIndex];
    }
    int trenchAlpha(int durabilityTier) {
        return trenchTierCells[Math.max(0, Math.min(2, durabilityTier))][3];
    }

    static int strengthTier(int strength, int maxStrength) {
        if (maxStrength <= 0) return 3;
        int pct = (strength * 100) / maxStrength;
        if (pct >= 75) return 3;
        if (pct >= 50) return 2;
        if (pct >= 25) return 1;
        return 0;
    }

    static int durabilityTier(int durabilityPct) {
        if (durabilityPct >= 70) return 2;
        if (durabilityPct >= 30) return 1;
        return 0;
    }

    float[][] unitSlots(int categoryIndex, int strengthTier) {
        return formationSlots[Math.max(0, Math.min(1, categoryIndex))][Math.max(0, Math.min(3, strengthTier))];
    }
    float targetHeight(int categoryIndex) { return categoryTargetHeight[Math.max(0, Math.min(3, categoryIndex))]; }
    float shadowRx(int categoryIndex) { return categoryShadowRx[Math.max(0, Math.min(3, categoryIndex))]; }
    float shadowRy(int categoryIndex) { return categoryShadowRy[Math.max(0, Math.min(3, categoryIndex))]; }
    int artilleryCrew(int strengthTier) { return artCrew[Math.max(0, Math.min(3, strengthTier))]; }
    float artilleryTilt(int strengthTier) { return artTilt[Math.max(0, Math.min(3, strengthTier))]; }
    int artillerySmokeCell(int strengthTier) { return artSmoke[Math.max(0, Math.min(3, strengthTier))]; }
    float navyHeelDeg(int strengthTier) { return navyHeel[Math.max(0, Math.min(3, strengthTier))]; }
    int navySailPatchCell(int strengthTier) { return navySailPatch[Math.max(0, Math.min(3, strengthTier))]; }
    int navySmokeCell(int strengthTier) { return navySmoke[Math.max(0, Math.min(3, strengthTier))]; }
}
