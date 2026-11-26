package org.ew4.rebuild;

import android.app.Activity;
import android.app.Dialog;
import android.graphics.*;
import android.view.*;
import android.widget.*;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Iterator;
import java.util.List;
import java.util.Map;
import java.util.function.IntConsumer;
import org.json.*;

/**
 * Live Imperial General Staff Strategic Situation Sandtable (形势沙盘):
 * Renders live coastline-clipped coalition control shading (形势图), active frontline contact curves
 * (交战前线), spiked fortified defense lines (筑城防线), theater sector boundaries & plaques (战区),
 * sweeping curved General Staff offensive arrows (进攻方向), and historical Corps designations (军团).
 */
final class BattleAtlas {
    private static final float DESIGN_W = 560f;
    private static final float DESIGN_H = 316f;
    private static final float[][] CALLOUT_OFFSETS = {
            {12f, -9f}, {-12f, -9f}, {12f, 10f}, {-12f, 10f},
            {0f, -20f}, {0f, 16f}, {24f, -19f}, {-24f, -19f},
            {24f, 18f}, {-24f, 18f}, {34f, -4f}, {-34f, -4f},
            {15f, -32f}, {-15f, -32f}, {15f, 30f}, {-15f, 30f},
            {42f, -23f}, {-42f, -23f}, {42f, 23f}, {-42f, 23f},
            {52f, -6f}, {-52f, -6f}
    };

    private static final class SectorSpec {
        final float[][][] dividers;
        final String[] names;
        final float[][] labelLonLat;

        SectorSpec(float[][][] dividers, String[] names, float[][] labelLonLat) {
            this.dividers = dividers;
            this.names = names;
            this.labelLonLat = labelLonLat;
        }
    }

    private static final HashMap<String, SectorSpec> SECTOR_SPECS = new HashMap<>();
    static {
        SECTOR_SPECS.put("danube", new SectorSpec(
                new float[][][]{
                        {{5f, 55f}, {5.8f, 51f}, {6.1f, 48f}, {4.7f, 44f}},
                        {{13.3f, 54f}, {13.1f, 51f}, {13.5f, 47.8f}, {15.4f, 44f}}
                },
                new String[]{"法兰西后方", "莱茵正面", "多瑙防区"},
                new float[][]{{1.7f, 50.5f}, {9.2f, 51.1f}, {18.5f, 51.1f}}));
        SECTOR_SPECS.put("atlantic", new SectorSpec(
                new float[][][]{{{-11f, 43f}, {-9.8f, 39f}, {-8.5f, 35f}, {-7.7f, 32f}}},
                new String[]{"大西洋巡弋区", "伊比利亚防区"},
                new float[][]{{-12.7f, 39.7f}, {-3.7f, 40.6f}}));
        SECTOR_SPECS.put("east", new SectorSpec(
                new float[][][]{{{24f, 62f}, {26f, 57f}, {25.4f, 52f}, {25f, 46f}}},
                new String[]{"中欧接应区", "俄国本土"},
                new float[][]{{17.7f, 56.5f}, {34.7f, 57.3f}}));
        SECTOR_SPECS.put("caribbean", new SectorSpec(
                new float[][][]{
                        {{-88f, 32f}, {-88.5f, 26f}, {-87f, 21f}, {-85f, 14f}},
                        {{-77f, 30f}, {-77f, 24f}, {-75f, 18f}, {-73f, 12f}}
                },
                new String[]{"新西班牙", "古巴海域", "安的列斯"},
                new float[][]{{-98f, 25f}, {-83f, 26f}, {-73.5f, 21f}}));
        SECTOR_SPECS.put("java", new SectorSpec(
                new float[][][]{{{101.5f, 8f}, {102.5f, 3f}, {104f, -1f}, {104f, -10f}}},
                new String[]{"马六甲海峡", "爪哇海防区"},
                new float[][]{{100.2f, 3.2f}, {110.4f, -2.8f}}));
        SECTOR_SPECS.put("india", new SectorSpec(
                new float[][][]{{{43f, -9f}, {67f, -7f}, {83f, -5f}, {105f, -8f}}},
                new String[]{"印度沿岸", "西南印度洋"},
                new float[][]{{73f, 10f}, {59f, -15f}}));
        SECTOR_SPECS.put("baltic", new SectorSpec(new float[0][][], new String[]{"波罗的海战区"}, new float[][]{{18.6f, 56.1f}}));
        SECTOR_SPECS.put("levant", new SectorSpec(new float[0][][], new String[]{"黑海防区", "博斯普鲁斯"}, new float[][]{{33f, 43f}, {29.1f, 41.1f}}));
        SECTOR_SPECS.put("china", new SectorSpec(new float[0][][], new String[]{"珠江口防区", "长江口防区"}, new float[][]{{113.7f, 22.2f}, {121.8f, 31.3f}}));
    }

    private static final class LiveCorps {
        final String name;
        final int leadTile;
        final float px, py;
        final int side;
        final int unitCount;
        final int strengthSum;
        final int targetTile;
        final boolean naval;
        final boolean fullCorps;

        LiveCorps(String name, int leadTile, float px, float py, int side,
                  int unitCount, int strengthSum, int targetTile, boolean naval, boolean fullCorps) {
            this.name = name;
            this.leadTile = leadTile;
            this.px = px;
            this.py = py;
            this.side = side;
            this.unitCount = unitCount;
            this.strengthSum = strengthSum;
            this.targetTile = targetTile;
            this.naval = naval;
            this.fullCorps = fullCorps;
        }
    }

    private final Activity host;
    private final BattlefieldArt art;
    private final JSONObject book, commanders, snapshot, areaNames;
    private final JSONArray orders;
    private final JSONArray catalogForces;
    private final Map<Integer, int[]> tiles;
    private final HashMap<String, Integer> cityTileByName = new HashMap<>();
    private final HashMap<String, Integer> tagToCountryId = new HashMap<>();
    private final HashMap<Integer, Integer> countryWarSide = new HashMap<>();
    private final int player, group, boardWidth;
    private final IntConsumer focus;
    private final Dialog dialog;
    private final FrameLayout root;
    private final FieldChrome chrome = new FieldChrome();
    private final Chart chart;
    private JSONObject region;
    private final String directory;
    private Bitmap paper;
    private Bitmap situationOverlay;
    private final ArrayList<LiveCorps> regionCorps = new ArrayList<>();
    private final HashSet<Integer> corpsLeadTiles = new HashSet<>();
    private final float[] lon, lat;
    private final float uiScale;
    private CommandPill regionsPill;

    BattleAtlas(Activity host, String directory, JSONObject book, JSONObject commanders, Map<Integer, int[]> tiles,
                int player, int group, JSONArray orders, JSONObject areaNames, JSONObject snapshot,
                BattlefieldArt art, float hudScale, IntConsumer focus, IntConsumer priority) throws Exception {
        this.directory = directory;
        this.host = host;
        this.art = art;
        this.book = book;
        this.commanders = commanders;
        this.orders = orders;
        this.areaNames = areaNames;
        this.snapshot = snapshot;
        this.tiles = tiles;
        this.player = player;
        this.group = group;
        this.focus = focus;
        this.boardWidth = snapshot != null ? snapshot.optInt("width", "theater".equals(directory) ? 216 : 180)
                : ("theater".equals(directory) ? 216 : 180);

        this.catalogForces = loadCatalogForces(host, directory);
        indexCityNames(areaNames, book);
        indexCountryTags(snapshot);

        JSONArray positions = book.getJSONArray("locations");
        lon = new float[positions.length()];
        lat = new float[positions.length()];
        for (int i = 0; i < lon.length; i++) {
            JSONArray p = positions.getJSONArray(i);
            lon[i] = (float) p.getDouble(0);
            lat[i] = (float) p.getDouble(1);
        }

        View screen = host.getWindow().getDecorView();
        int sw = Math.max(640, screen.getWidth());
        int sh = Math.max(360, screen.getHeight());
        float fitW = (sw * 0.90f) / DESIGN_W;
        float fitH = (sh * 0.85f) / DESIGN_H;
        uiScale = Math.min(fitW, fitH);
        int winW = Math.round(DESIGN_W * uiScale);
        int winH = Math.round(DESIGN_H * uiScale);

        dialog = new Dialog(host);
        dialog.requestWindowFeature(Window.FEATURE_NO_TITLE);

        root = new FrameLayout(host) {
            private final RectF shellHeader = new RectF(0, 0, DESIGN_W, 31f);
            private final RectF shellBody = new RectF(0, 30f, DESIGN_W, DESIGN_H);
            private final RectF outerShadow = new RectF(1.5f, 2.5f, DESIGN_W - 0.5f, DESIGN_H - 0.5f);
            private final Paint titlePaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG | Paint.LINEAR_TEXT_FLAG);
            private final Paint shdPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
            {
                setWillNotDraw(false);
                titlePaint.setTypeface(FieldTypography.SANS_BOLD);
            }

            @Override
            protected void onDraw(Canvas canvas) {
                int saved = canvas.save();
                canvas.scale(uiScale, uiScale);
                try {
                    shdPaint.setStyle(Paint.Style.FILL);
                    shdPaint.setColor(0x58060a0e);
                    canvas.drawRoundRect(outerShadow, 4f, 4f, shdPaint);
                    art.uiBox(canvas, "form_back.png", shellBody, 8);
                    art.uiBox(canvas, "form_title.png", shellHeader, 8);
                    chrome.symbol(canvas, "operations", 10f, 6.5f, 17.5f, FieldChrome.BRASS);
                    titlePaint.setTextSize(11.6f);
                    titlePaint.setColor(0xfffff3d6);
                    canvas.drawText("参谋部形势沙盘", 31f, 19.6f, titlePaint);
                } catch (Exception ignored) {
                } finally {
                    canvas.restoreToCount(saved);
                }
            }
        };

        boolean hasReport = snapshot != null && snapshot.optBoolean("cityIndustry");
        boolean hasOrders = orders != null && orders.length() > 0;
        int btnCount = 4 + (hasReport ? 1 : 0) + (hasOrders ? 1 : 0);
        float availRight = DESIGN_W - 8f;
        float gap = 4.5f;
        float pillW = btnCount >= 6 ? 67f : (btnCount == 5 ? 76f : 84f);
        float regionW = btnCount >= 6 ? 78f : 88f;
        float totalRowW = regionW + (btnCount - 1) * pillW + (btnCount - 1) * gap;
        float cursorX = availRight - totalRowW;

        regionsPill = addCommandPill(cursorX, 4.5f, regionW, 22f, "切换战区", "切换战区", "btn_common_green.png", v -> choose());
        cursorX += regionW + gap;

        if (hasReport) {
            addCommandPill(cursorX, 4.5f, pillW, 22f, "战报与荣誉", "战报与荣誉", "btn_common_blue.png",
                    v -> GameDialog.message(host, art, hudScale, "战区战报与国家荣誉",
                            formatPublicReport(snapshot, areaNames), "返回", null, null));
            cursorX += pillW + gap;
        }

        if (hasOrders) {
            final View[] anchorRef = new View[1];
            CommandPill intelPill = addCommandPill(cursorX, 4.5f, pillW, 22f, "战区军情", "战区军情", "btn_common_blue.png", v -> {
                PopupMenu list = new PopupMenu(host, anchorRef[0]);
                String[] missions = {"进军", "防守", "休整", "疏通补给"};
                for (int i = 0; i < orders.length(); ++i) {
                    JSONArray row = orders.optJSONArray(i);
                    int target = row.optInt(2);
                    String area = resolveTargetAreaName(target, areaNames);
                    String sector = book.optJSONArray("regions").optJSONObject(row.optInt(3)).optString("name");
                    String hostileFleet = row.optString(9);
                    String objective = hostileFleet.isEmpty() ? missions[row.optInt(1)] + " " + area : "追击" + hostileFleet;
                    String label = row.optString(0) + " · " + sector + " · " + objective + " · 第 " + row.optInt(4) + " 回合下令";
                    focusItem(list, label, target);
                    int reserveCity = row.optInt(5, -1);
                    if (reserveCity >= 0) {
                        String city = resolveTargetAreaName(reserveCity, areaNames);
                        String action = row.optInt(6) == reserveCity ? "预备队驻守 " : "预备队增援 ";
                        focusItem(list, row.optString(0) + " · " + action + city, reserveCity);
                    }
                    int transport = row.optInt(7, -1), ship = row.optInt(8, -1);
                    if (transport >= 0) focusItem(list, row.optString(0) + " · 登陆部队前往 " + area, transport);
                    if (ship >= 0) {
                        String task = hostileFleet.isEmpty() ? "远征舰队前往 " + area : "舰队追击" + hostileFleet;
                        focusItem(list, row.optString(0) + " · " + task, ship);
                    }
                }
                list.show();
            });
            anchorRef[0] = intelPill;
            cursorX += pillW + gap;
        }

        final View[] trackAnchor = new View[1];
        JSONArray localGoals = book.getJSONArray("goals").getJSONArray(player);
        CommandPill trackPill = addCommandPill(cursorX, 4.5f, pillW, 22f, "更换重点", "更换重点", "btn_common_blue.png", v -> {
            PopupMenu choices = new PopupMenu(host, trackAnchor[0]);
            for (int i = 0; i < localGoals.length(); i++) {
                JSONObject goal = localGoals.optJSONObject(i);
                choices.getMenu().add(0, i + 1, i, goal.optString("name"));
            }
            choices.getMenu().add(0, 0, localGoals.length(), "取消关注");
            choices.setOnMenuItemClickListener(item -> {
                int index = item.getItemId() - 1;
                dialog.dismiss();
                priority.accept(index < 0 ? -1 : localGoals.optJSONObject(index).optInt("tile", -1));
                return true;
            });
            choices.show();
        });
        trackAnchor[0] = trackPill;
        cursorX += pillW + gap;

        addCommandPill(cursorX, 4.5f, pillW, 22f, "定位战区", "定位战区", "btn_common_blue.png", v -> {
            dialog.dismiss();
            focus.accept(nearest(470, 222));
        });
        cursorX += pillW + gap;

        addCommandPill(cursorX, 4.5f, pillW, 22f, "返回战场", "返回战场", "btn_common_red.png", v -> dialog.dismiss());

        chart = new Chart();
        chart.setContentDescription("战区态势图，轻点定位");
        place(chart, 9f, 36f, 542f, 238f);

        makeGoals();

        dialog.setContentView(root);
        JSONArray all = book.getJSONArray("regions");
        String home = book.getJSONArray("home").getString(player);
        for (int i = 0; i < all.length(); i++) {
            if (all.getJSONObject(i).getString("key").equals(home)) {
                select(all.getJSONObject(i));
            }
        }
        dialog.getWindow().setBackgroundDrawableResource(android.R.color.transparent);
        dialog.getWindow().getDecorView().setSystemUiVisibility(host.getWindow().getDecorView().getSystemUiVisibility());
        dialog.show();
        dialog.getWindow().setLayout(winW, winH);
    }

    private static JSONArray loadCatalogForces(Activity host, String directory) {
        try (InputStream in = host.getAssets().open(directory + "/operations/index.json")) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            int r;
            while ((r = in.read(buf)) >= 0) out.write(buf, 0, r);
            JSONObject root = new JSONObject(new String(out.toByteArray(), StandardCharsets.UTF_8));
            JSONArray f = root.optJSONArray("forces");
            return f != null ? f : new JSONArray();
        } catch (Exception ignored) {
            return new JSONArray();
        }
    }

    private void indexCityNames(JSONObject names, JSONObject atlasBook) {
        if (names != null) {
            for (Iterator<String> it = names.keys(); it.hasNext(); ) {
                String k = it.next();
                String v = names.optString(k);
                if (!v.isEmpty()) {
                    try {
                        cityTileByName.put(v, Integer.parseInt(k));
                    } catch (NumberFormatException ignored) {
                    }
                }
            }
        }
        JSONArray allGoals = atlasBook.optJSONArray("goals");
        for (int c = 0; allGoals != null && c < allGoals.length(); c++) {
            JSONArray list = allGoals.optJSONArray(c);
            for (int i = 0; list != null && i < list.length(); i++) {
                JSONObject g = list.optJSONObject(i);
                if (g != null && !g.optString("name").isEmpty()) {
                    cityTileByName.put(g.optString("name"), g.optInt("tile", -1));
                }
            }
        }
    }

    private String resolveTargetAreaName(int target, JSONObject names) {
        if (target < 0) return "本区";
        if (names != null) {
            String direct = names.optString(Integer.toString(target), "");
            if (!direct.isEmpty()) return direct;
        }
        int[] cell = tiles.get(target);
        boolean isSea = cell != null && cell[1] == 1;
        int w = Math.max(1, boardWidth);
        int r0 = target / w, c0 = target % w;
        String bestCity = "";
        int bestDist2 = Integer.MAX_VALUE;
        for (Map.Entry<String, Integer> entry : cityTileByName.entrySet()) {
            int ct = entry.getValue() != null ? entry.getValue().intValue() : -1;
            if (ct < 0 || entry.getKey().isEmpty()) continue;
            int r1 = ct / w, c1 = ct % w;
            int dc = Math.abs(c0 - c1);
            if (w >= 180) dc = Math.min(dc, w - dc);
            int dr = Math.abs(r0 - r1);
            int d2 = dc * dc + dr * dr;
            if (d2 < bestDist2) {
                bestDist2 = d2;
                bestCity = entry.getKey();
            }
        }
        if (!bestCity.isEmpty()) {
            if (isSea) return bestDist2 > 144 ? bestCity + "外海" : bestCity + "近海";
            return bestCity + "近郊";
        }
        return isSea ? "远洋海域" : "前沿阵地";
    }

    private void indexCountryTags(JSONObject snap) {
        countryWarSide.put(player, 0);
        if (snap == null) return;
        JSONObject vc = snap.optJSONObject("visualCountries");
        if (vc != null) {
            for (Iterator<String> it = vc.keys(); it.hasNext(); ) {
                String cidStr = it.next();
                String tag = vc.optString(cidStr);
                if (!tag.isEmpty()) {
                    try {
                        int cid = Integer.parseInt(cidStr);
                        if (!tagToCountryId.containsKey(tag)) {
                            tagToCountryId.put(tag, cid);
                        }
                    } catch (NumberFormatException ignored) {
                    }
                }
            }
        }
        JSONArray diplo = snap.optJSONArray("diplomacySummary");
        if (diplo != null) {
            for (int i = 0; i < diplo.length(); i++) {
                JSONObject rel = diplo.optJSONObject(i);
                if (rel == null) continue;
                int cid = rel.optInt("country", -1);
                if (cid < 0 || cid == player) continue;
                String st = rel.optString("status", "");
                if ("allied".equals(st)) countryWarSide.put(cid, 1);
                else if ("war".equals(st)) countryWarSide.put(cid, 2);
                else countryWarSide.put(cid, 3);
            }
        }
    }

    private int strategicSide(int[] tile, boolean unitOwner) {
        if (tile == null) return 3;
        int cid = unitOwner && tile[4] >= 0 ? BattlefieldArt.forceCountry(tile) : tile[2];
        if (cid < 0) return 3;
        if (cid == player) return 0;
        Integer mapped = countryWarSide.get(cid);
        if (mapped != null) return mapped;
        return BattlefieldArt.side(tile, unitOwner, player, group);
    }

    private void place(View child, float x, float y, float w, float h) {
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                Math.max(1, Math.round(w * uiScale)), Math.max(1, Math.round(h * uiScale)));
        lp.leftMargin = Math.round(x * uiScale);
        lp.topMargin = Math.round(y * uiScale);
        root.addView(child, lp);
    }

    private CommandPill addCommandPill(float x, float y, float w, float h,
                                       String text, String desc, String boxStyle, View.OnClickListener onClick) {
        CommandPill pill = new CommandPill(text, desc, boxStyle);
        pill.setOnClickListener(onClick);
        place(pill, x, y, w, h);
        return pill;
    }

    private final class CommandPill extends View {
        String label;
        final String boxStyle;
        private final RectF box = new RectF();
        private final Paint tp = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG | Paint.LINEAR_TEXT_FLAG);
        private final Paint.FontMetrics fm = new Paint.FontMetrics();

        CommandPill(String label, String desc, String boxStyle) {
            super(host);
            this.label = label;
            this.boxStyle = boxStyle;
            setContentDescription(desc);
            setClickable(true);
            setFocusable(true);
            tp.setTypeface(FieldTypography.SANS_BOLD);
            tp.setTextAlign(Paint.Align.CENTER);
        }

        @Override
        public CharSequence getAccessibilityClassName() {
            return "android.widget.Button";
        }

        @Override
        protected void drawableStateChanged() {
            super.drawableStateChanged();
            invalidate();
        }

        @Override
        protected void onDraw(Canvas canvas) {
            int save = canvas.save();
            canvas.scale(uiScale, uiScale);
            float w = getWidth() / uiScale;
            float h = getHeight() / uiScale;
            if (isPressed()) canvas.translate(0f, 0.7f);
            box.set(0.4f, 0.4f, w - 0.4f, h - 0.4f);
            try {
                art.uiBox(canvas, boxStyle, box, 4);
                tp.setTextSize(9.4f);
                tp.getFontMetrics(fm);
                tp.setColor(isPressed() ? 0xffffe6a8 : 0xfffff4db);
                canvas.drawText(label, w * 0.5f, h * 0.5f - (fm.ascent + fm.descent) * 0.5f, tp);
            } catch (Exception ignored) {
            } finally {
                canvas.restoreToCount(save);
            }
        }
    }

    private final class GoalPlaque extends View {
        final String cityName;
        final String controlLabel;
        final boolean defend;
        final int sideCode;
        private final RectF box = new RectF();
        private final RectF statusPill = new RectF();
        private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint tp = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG | Paint.LINEAR_TEXT_FLAG);
        private final Paint.FontMetrics fm = new Paint.FontMetrics();

        GoalPlaque(String cityName, String controlLabel, boolean defend, int sideCode) {
            super(host);
            this.cityName = cityName;
            this.controlLabel = controlLabel;
            this.defend = defend;
            this.sideCode = sideCode;
            setContentDescription(cityName + " · " + controlLabel);
            setClickable(true);
            setFocusable(true);
            stroke.setStyle(Paint.Style.STROKE);
            tp.setTypeface(FieldTypography.SANS_BOLD);
        }

        @Override
        public CharSequence getAccessibilityClassName() {
            return "android.widget.Button";
        }

        @Override
        protected void drawableStateChanged() {
            super.drawableStateChanged();
            invalidate();
        }

        @Override
        protected void onDraw(Canvas canvas) {
            int save = canvas.save();
            canvas.scale(uiScale, uiScale);
            float w = getWidth() / uiScale;
            float h = getHeight() / uiScale;
            if (isPressed()) canvas.translate(0f, 0.6f);
            box.set(0.5f, 0.5f, w - 0.5f, h - 0.5f);

            fill.setColor(isPressed() ? 0xff1d3147 : 0xff152434);
            canvas.drawRoundRect(box, 3.5f, 3.5f, fill);
            stroke.setStrokeWidth(1.05f);
            stroke.setColor(0xffcea85f);
            canvas.drawRoundRect(box, 3.5f, 3.5f, stroke);

            float badgeCx = 12.5f, badgeCy = h * 0.5f;
            fill.setColor(defend ? 0xff1e583b : 0xff7c261f);
            canvas.drawCircle(badgeCx, badgeCy, 7.6f, fill);
            stroke.setStrokeWidth(0.8f);
            stroke.setColor(defend ? 0xff82e2a4 : 0xffff9b8a);
            canvas.drawCircle(badgeCx, badgeCy, 7.6f, stroke);

            tp.setTextAlign(Paint.Align.CENTER);
            tp.setTextSize(7.8f);
            tp.getFontMetrics(fm);
            tp.setColor(0xfffff4dc);
            canvas.drawText(defend ? "守" : "夺", badgeCx, badgeCy - (fm.ascent + fm.descent) * 0.5f, tp);

            tp.setTextSize(7.6f);
            float stW = tp.measureText(controlLabel) + 8.5f;
            statusPill.set(w - stW - 5.0f, badgeCy - 6.4f, w - 5.0f, badgeCy + 6.4f);
            int stBg = sideCode == 0 ? 0xff1a4b33 : sideCode == 1 ? 0xff1f4748 : sideCode == 2 ? 0xff67201b : 0xff3b372f;
            int stFg = sideCode == 0 ? 0xff85eba6 : sideCode == 1 ? 0xff8ee0d0 : sideCode == 2 ? 0xffff9b8a : 0xffdfd4bc;
            fill.setColor(stBg);
            canvas.drawRoundRect(statusPill, 2.6f, 2.6f, fill);
            tp.getFontMetrics(fm);
            tp.setColor(stFg);
            canvas.drawText(controlLabel, statusPill.centerX(), badgeCy - (fm.ascent + fm.descent) * 0.5f, tp);

            tp.setTextAlign(Paint.Align.LEFT);
            tp.setTextSize(9.4f);
            tp.getFontMetrics(fm);
            tp.setColor(0xfffff2d4);
            int clipSave = canvas.save();
            canvas.clipRect(23f, 2f, statusPill.left - 3f, h - 2f);
            canvas.drawText(cityName, 23.5f, badgeCy - (fm.ascent + fm.descent) * 0.5f, tp);
            canvas.restoreToCount(clipSave);

            canvas.restoreToCount(save);
        }
    }

    private String formatPublicReport(JSONObject snapshot, JSONObject areaNames) {
        StringBuilder sb = new StringBuilder();
        sb.append("【作战目标与模式】\n");
        String entryMode = snapshot.optString("entryMode", "classic");
        if ("hegemony".equals(entryMode)) {
            JSONObject h = snapshot.optJSONObject("hegemony");
            if (h != null) {
                if (h.optBoolean("continuing")) {
                    sb.append("• 模式：霸权已达成（第 ").append(h.optInt("achievedRound"))
                      .append(" 回合），当前继续全球征服。\n");
                } else {
                    sb.append("• 模式：霸权目标 · 战略要地 ")
                      .append(h.optInt("controlled")).append("/").append(h.optInt("total"))
                      .append(" · 连续控制 ").append(h.optInt("holdCurrent")).append("/")
                      .append(h.optInt("holdRequired")).append(" 回合\n");
                }
            }
        } else if ("global_conquest".equals(entryMode)) {
            sb.append("• 模式：全球征服（统一各国领土）\n");
        }

        JSONArray directives = snapshot.optJSONArray("friendlyDirectives");
        if (directives != null && directives.length() > 0) {
            sb.append("\n【友方战区协同与国家支援】\n");
            String[] missions = {"进军", "防守", "休整", "疏通补给"};
            List<JSONObject> orderList = new ArrayList<>();
            for (int i = 0; i < directives.length(); ++i) {
                JSONObject d = directives.optJSONObject(i);
                if (d != null) orderList.add(d);
            }
            orderList.sort((left, right) -> Boolean.compare(right.optInt("country") == player,
                                                         left.optInt("country") == player));
            for (JSONObject d : orderList) {
                int mIdx = Math.max(0, Math.min(missions.length - 1, d.optInt("mission")));
                JSONArray reserves = d.optJSONArray("reserves");
                int committed = 0, moving = 0, arrived = 0, missing = 0;
                for (int j = 0; reserves != null && j < reserves.length(); j++) {
                    String status = reserves.optJSONObject(j).optString("status");
                    if ("arrived".equals(status)) arrived++;
                    else if ("in_transit".equals(status)) moving++;
                    else if ("unavailable".equals(status)) missing++;
                    else committed++;
                }
                int target = d.optInt("target", -1);
                String tName = resolveTargetAreaName(target, areaNames);
                sb.append("• ").append(d.optString("countryName")).append("：")
                  .append(missions[mIdx]).append(" ").append(tName);
                String lead = commanders.optString(Integer.toString(d.optInt("leadCommander", -1)));
                if (!lead.isEmpty()) sb.append(" · 本次任用 ").append(lead);
                if (committed + moving + arrived + missing == 0) sb.append(" · 战区任务");
                if (committed > 0) sb.append(" · 待出发 ").append(committed);
                if (moving > 0) sb.append(" · 在途 ").append(moving);
                if (arrived > 0) sb.append(" · 已到位 ").append(arrived);
                if (missing > 0) sb.append(" · 已离队 ").append(missing);
                sb.append("\n");
            }
        }
        JSONArray supports = snapshot.optJSONArray("supportSectors");
        if (supports != null && supports.length() > 0) {
            JSONArray regions = book != null ? book.optJSONArray("regions") : null;
            for (int i = 0; i < supports.length(); ++i) {
                JSONObject s = supports.optJSONObject(i);
                if (s == null) continue;
                int sectorIdx = s.optInt("sector", -1);
                int centerTile = s.optInt("centerTile", -1);
                String areaName = "";
                if (regions != null && sectorIdx >= 0 && sectorIdx < regions.length()) {
                    JSONObject secObj = regions.optJSONObject(sectorIdx);
                    if (secObj != null) areaName = secObj.optString("name", "");
                }
                if (areaName.isEmpty() && centerTile >= 0) {
                    areaName = resolveTargetAreaName(centerTile, areaNames);
                }
                sb.append("• ").append(s.optString("countryName")).append("国家重点拨付");
                if (!areaName.isEmpty()) {
                    sb.append("（").append(areaName);
                    if (!areaName.endsWith("战区") && !areaName.endsWith("防区")) {
                        sb.append("战区");
                    }
                    sb.append("）");
                }
                sb.append("：金+").append(s.optInt("money"))
                  .append(" 工+").append(s.optInt("industry")).append("\n");
            }
        }

        JSONArray diplomacy = snapshot.optJSONArray("diplomacySummary");
        JSONArray diplomacyEvents = snapshot.optJSONArray("unificationDiplomacy");
        for (int i = 0; diplomacyEvents != null && i < diplomacyEvents.length(); i++) {
            JSONObject event = diplomacyEvents.optJSONObject(i);
            sb.append("\n第 ").append(event.optInt("round")).append(" 回合，").append(event.optString("actor"))
              .append(event.optBoolean("war") ? "向" : "结束与").append(event.optString("partner"))
              .append(event.optBoolean("war") ? "宣战。" : "的军事协定。");
        }
        if (diplomacy != null && diplomacy.length() > 0) {
            sb.append("\n【外交与同盟关系】\n");
            int shown = 0;
            for (int i = 0; i < diplomacy.length(); ++i) {
                JSONObject rel = diplomacy.optJSONObject(i);
                String st = rel.optString("status");
                int aidM = rel.optInt("aidMoney"), aidI = rel.optInt("aidIndustry");
                if ("neutral".equals(st) && rel.optInt("sinceRound") <= 1 && aidM == 0 && aidI == 0) continue;
                String stZh = "war".equals(st) ? "交战" : "allied".equals(st) ? "同盟"
                            : "truce".equals(st) ? "停战至R" + rel.optInt("expiresRound") : "neutral".equals(st) ? "中立" : "通行";
                sb.append("• ").append(rel.optString("name")).append("：").append(stZh)
                  .append("（信赖 ").append(rel.optInt("trust")).append("）");
                if (aidM > 0 || aidI > 0) sb.append(" 援助 金").append(aidM).append("/工").append(aidI);
                sb.append("\n");
                if (++shown >= 10) break;
            }
        }

        sb.append("\n【国家荣誉与战功勋章】\n");
        JSONArray honors = snapshot.optJSONArray("honors");
        if (honors == null || honors.length() == 0) {
            sb.append("• 尚无授勋记录；夺取要地、解救围城或履行同盟支援可获国家授勋。");
        } else {
            for (int i = 0; i < honors.length(); ++i) {
                JSONObject h = honors.optJSONObject(i);
                String tag = "historical".equals(h.optString("provenance")) ? "[史实]" : "[原创]";
                sb.append("• ").append(tag).append(" ").append(h.optString("title"))
                  .append("（R").append(h.optInt("roundAwarded")).append(" · ")
                  .append(h.optString("countryName")).append("）\n  ")
                  .append(h.optString("factSummary")).append("\n");
            }
        }
        return sb.toString().trim();
    }

    private void focusItem(PopupMenu menu, String label, int tile) {
        menu.getMenu().add(label).setOnMenuItemClickListener(item -> {
            dialog.dismiss();
            focus.accept(tile);
            return true;
        });
    }

    private void makeGoals() throws JSONException {
        JSONArray list = book.getJSONArray("goals").getJSONArray(player);
        ArrayList<JSONObject> valid = new ArrayList<>();
        for (int i = 0; i < list.length(); i++) {
            JSONObject goal = list.getJSONObject(i);
            if (tiles.get(goal.getInt("tile")) != null) valid.add(goal);
        }
        if (valid.isEmpty()) return;
        float totalW = 542f;
        float gap = 5f;
        int n = valid.size();
        float cardW = (totalW - gap * (n - 1)) / n;
        for (int i = 0; i < n; i++) {
            JSONObject goal = valid.get(i);
            int tile = goal.getInt("tile");
            int[] t = tiles.get(tile);
            String name = goal.getString("name");
            String sideText = WorldConquestMenu.control(t, player, group);
            int sideCode = BattlefieldArt.side(t, false, player, group);
            GoalPlaque plaque = new GoalPlaque(name, sideText, goal.getBoolean("defend"), sideCode);
            plaque.setOnClickListener(v -> {
                dialog.dismiss();
                focus.accept(tile);
            });
            place(plaque, 9f + i * (cardW + gap), 279f, cardW, 30f);
        }
    }

    private void select(JSONObject r) throws Exception {
        region = r;
        try (InputStream in = host.getAssets().open(directory + "/operations/live-" + r.getString("key") + ".png")) {
            paper = BitmapFactory.decodeStream(in);
            if (paper == null) throw new java.io.IOException("战区图读取失败");
        }
        rebuildOperationalIntelligence();
        regionsPill.label = r.getString("name") + " ▾";
        regionsPill.invalidate();
        chart.invalidate();
    }

    private float projLon(float lo) {
        return (float) (470.0 + (lo - region.optDouble("cx")) * 940.0 / region.optDouble("span"));
    }

    private float projLat(float la) {
        return (float) (222.36 - (la - region.optDouble("cy")) * 940.0 / region.optDouble("span")
                / Math.cos(Math.toRadians(region.optDouble("cy"))));
    }

    /**
     * Rebuilds the live General Staff Strategic Situation layer (形势图 + 战区分界 + 交战前线 + 筑城防线)
     * and resolves live surviving Corps (军团) & offensive targets (进攻方向) for the selected region.
     */
    private void rebuildOperationalIntelligence() {
        if (paper == null || region == null) return;
        situationOverlay = Bitmap.createBitmap(940, 436, Bitmap.Config.ARGB_8888);
        Canvas oc = new Canvas(situationOverlay);
        Paint op = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);

        // 1. Coastline-clipped Territory Control Shading (形势图)
        final int gw = 235, gh = 109;
        ArrayList<int[]> landInView = new ArrayList<>(1200);
        for (int[] t : tiles.values()) {
            if (t[1] == 1 || t[2] < 0 || t[0] >= lon.length) continue;
            float tx = x(t[0]), ty = y(t[0]);
            if (tx >= -48f && tx <= 988f && ty >= -48f && ty <= 484f) {
                landInView.add(t);
            }
        }
        int nLand = landInView.size();
        float[] lx = new float[nLand];
        float[] ly = new float[nLand];
        int[] lSide = new int[nLand];
        for (int i = 0; i < nLand; i++) {
            int[] t = landInView.get(i);
            lx[i] = x(t[0]);
            ly[i] = y(t[0]);
            lSide[i] = strategicSide(t, false);
        }

        byte[] sideGrid = new byte[gw * gh];
        int pw = paper.getWidth(), ph = paper.getHeight();
        for (int gy = 0; gy < gh; gy++) {
            float cy = (gy + 0.5f) * 4f;
            int pyImg = Math.min(ph - 1, Math.max(0, (int) (cy * ph / 436f)));
            for (int gx = 0; gx < gw; gx++) {
                int idx = gy * gw + gx;
                float cx = (gx + 0.5f) * 4f;
                int pxImg = Math.min(pw - 1, Math.max(0, (int) (cx * pw / 940f)));
                int rgb = paper.getPixel(pxImg, pyImg);
                int r = (rgb >> 16) & 0xff;
                int b = rgb & 0xff;
                if (b > r + 4) {
                    sideGrid[idx] = -1; // Sea pixel: keep crisp clean ocean!
                    continue;
                }
                float bestD2 = 46f * 46f;
                byte bestS = -1;
                for (int i = 0; i < nLand; i++) {
                    float dx = lx[i] - cx;
                    if (dx > 46f || dx < -46f) continue;
                    float dy = ly[i] - cy;
                    float d2 = dx * dx + dy * dy;
                    if (d2 < bestD2) {
                        bestD2 = d2;
                        bestS = (byte) lSide[i];
                    }
                }
                sideGrid[idx] = bestS;
            }
        }

        int[] washPixels = new int[gw * gh];
        for (int gy = 0; gy < gh; gy++) {
            for (int gx = 0; gx < gw; gx++) {
                int idx = gy * gw + gx;
                byte s = sideGrid[idx];
                if (s < 0 || s > 2) continue;
                boolean border = false;
                if (gx > 0 && sideGrid[idx - 1] >= 0 && sideGrid[idx - 1] != s) border = true;
                else if (gx + 1 < gw && sideGrid[idx + 1] >= 0 && sideGrid[idx + 1] != s) border = true;
                else if (gy > 0 && sideGrid[idx - gw] >= 0 && sideGrid[idx - gw] != s) border = true;
                else if (gy + 1 < gh && sideGrid[idx + gw] >= 0 && sideGrid[idx + gw] != s) border = true;

                if (s == 0) {
                    washPixels[idx] = border ? 0x6c18508a : 0x361d5b98;
                } else if (s == 1) {
                    washPixels[idx] = border ? 0x62226844 : 0x2e2b7850;
                } else {
                    washPixels[idx] = border ? 0x6c9c2c22 : 0x34ad3a2e;
                }
            }
        }
        Bitmap washBmp = Bitmap.createBitmap(washPixels, gw, gh, Bitmap.Config.ARGB_8888);
        oc.drawBitmap(washBmp, null, new RectF(0, 0, 940, 436), op);

        // 2. Theater Sector Division Lines (战区分界线)
        SectorSpec sectorSpec = SECTOR_SPECS.get(region.optString("key"));
        if (sectorSpec != null && sectorSpec.dividers.length > 0) {
            Path secPath = new Path();
            for (float[][] chain : sectorSpec.dividers) {
                for (int i = 0; i < chain.length; i++) {
                    float sx = projLon(chain[i][0]), sy = projLat(chain[i][1]);
                    if (i == 0) secPath.moveTo(sx, sy);
                    else secPath.lineTo(sx, sy);
                }
            }
            op.setStyle(Paint.Style.STROKE);
            op.setStrokeCap(Paint.Cap.ROUND);
            op.setStrokeJoin(Paint.Join.ROUND);
            op.setPathEffect(null);
            op.setStrokeWidth(4.2f);
            op.setColor(0x98f2ead2);
            oc.drawPath(secPath, op);
            op.setPathEffect(new DashPathEffect(new float[]{11f, 4.5f, 2.5f, 4.5f}, 0f));
            op.setStrokeWidth(2.0f);
            op.setColor(0xd83d311f);
            oc.drawPath(secPath, op);
            op.setPathEffect(null);
        }

        // 3. Smooth Connected Hex-Boundary Active Frontline (交战前线: Own/Allied vs At-War Enemy ONLY)
        Path frontLine = new Path();
        for (int i = 0; i < nLand; i++) {
            if (lSide[i] > 1) continue;
            int[] a = landInView.get(i);
            int aid = a[0];
            float ax = lx[i], ay = ly[i];
            for (int dir = 0; dir < 6; dir++) {
                int bid = BattlefieldBackground.neighbor(aid, dir, boardWidth);
                if (bid < 0 || bid >= lon.length) continue;
                int[] b = tiles.get(bid);
                if (b == null || b[1] == 1 || b[2] < 0) continue;
                if (strategicSide(b, false) != 2) continue;
                float bx = x(bid), by = y(bid);
                float dist = (float) Math.hypot(bx - ax, by - ay);
                if (dist < 2f || dist > 56f) continue;

                int c1 = BattlefieldBackground.neighbor(aid, (dir + 5) % 6, boardWidth);
                int c2 = BattlefieldBackground.neighbor(aid, (dir + 1) % 6, boardWidth);
                float v1x, v1y, v2x, v2y;
                if (c1 >= 0 && c1 < lon.length && Math.hypot(x(c1) - ax, y(c1) - ay) < 56f) {
                    v1x = (ax + bx + x(c1)) / 3f;
                    v1y = (ay + by + y(c1)) / 3f;
                } else {
                    float mx = (ax + bx) * 0.5f, my = (ay + by) * 0.5f;
                    v1x = mx - (by - ay) * 0.28f;
                    v1y = my + (bx - ax) * 0.28f;
                }
                if (c2 >= 0 && c2 < lon.length && Math.hypot(x(c2) - ax, y(c2) - ay) < 56f) {
                    v2x = (ax + bx + x(c2)) / 3f;
                    v2y = (ay + by + y(c2)) / 3f;
                } else {
                    float mx = (ax + bx) * 0.5f, my = (ay + by) * 0.5f;
                    v2x = mx + (by - ay) * 0.28f;
                    v2y = my - (bx - ax) * 0.28f;
                }
                frontLine.moveTo(v1x, v1y);
                frontLine.lineTo(v2x, v2y);
            }
        }
        if (!frontLine.isEmpty()) {
            op.setStyle(Paint.Style.STROKE);
            op.setStrokeCap(Paint.Cap.ROUND);
            op.setStrokeJoin(Paint.Join.ROUND);
            op.setStrokeWidth(4.8f);
            op.setColor(0x681c0d09);
            oc.drawPath(frontLine, op);
            op.setStrokeWidth(2.8f);
            op.setColor(0xeaa82018);
            oc.drawPath(frontLine, op);
            op.setStrokeWidth(1.05f);
            op.setColor(0xf0ffe498);
            oc.drawPath(frontLine, op);
        }

        // 4. Resolve Live Surviving Corps (军团) & Operational Targets (进攻方向)
        resolveLiveCorps();

        // 5. Clean General Staff Bastion Defense Lines (筑城防线 ▲▲▲ — zero O(N^2) spiderwebs!)
        Path friendlyFortLine = new Path();
        Path enemyFortLine = new Path();
        Path friendlyTeeth = new Path();
        Path enemyTeeth = new Path();
        ArrayList<float[]> placedBastions = new ArrayList<>();

        // 5a. Exact hex-neighbor field trench chains (t[26] >= 0)
        for (int i = 0; i < nLand; i++) {
            if (lSide[i] > 2) continue;
            int[] t = landInView.get(i);
            if (t[26] < 0 || (t.length > 33 && t[33] < 25)) continue;
            float ax = lx[i], ay = ly[i];
            if (ax < 12f || ax > 928f || ay < 12f || ay > 424f) continue;

            int side = lSide[i];
            float[] norm = threatNormal(ax, ay, side, lx, ly, lSide, nLand);
            Path lineOut = side <= 1 ? friendlyFortLine : enemyFortLine;
            Path teethOut = side <= 1 ? friendlyTeeth : enemyTeeth;

            boolean connected = false;
            for (int dir = 0; dir < 3; dir++) {
                int nid = BattlefieldBackground.neighbor(t[0], dir, boardWidth);
                if (nid < 0 || nid >= lon.length) continue;
                int[] nb = tiles.get(nid);
                if (nb == null || nb[1] == 1 || nb[26] < 0 || nb[2] != t[2]) continue;
                float bx = x(nid), by = y(nid);
                float segLen = (float) Math.hypot(bx - ax, by - ay);
                if (segLen < 3f || segLen > 44f) continue;
                connected = true;
                lineOut.moveTo(ax, ay);
                lineOut.lineTo(bx, by);
                float ux = (bx - ax) / segLen, uy = (by - ay) / segLen;
                float pnx = -uy, pny = ux;
                if (pnx * norm[0] + pny * norm[1] < 0f) {
                    pnx = -pnx;
                    pny = -pny;
                }
                appendSpike(teethOut, (ax + bx) * 0.5f, (ay + by) * 0.5f, ux, uy, pnx, pny, 5.2f, 2.9f);
            }
            if (!connected) {
                appendBastionArc(lineOut, teethOut, ax, ay, norm[0], norm[1], 8.5f, 11.5f);
                placedBastions.add(new float[]{ax, ay});
            }
        }

        // 5b. Strategic Stronghold & Frontline Bastion Defense Arcs (spaced >= 56px cleanly along the front)
        ArrayList<int[]> candidates = new ArrayList<>();
        JSONArray objectives = book.optJSONArray("goals").optJSONArray(player);
        for (int i = 0; objectives != null && i < objectives.length(); i++) {
            int tid = objectives.optJSONObject(i).optInt("tile", -1);
            int[] gt = tiles.get(tid);
            if (gt != null && gt[1] != 1) candidates.add(gt);
        }
        for (int i = 0; i < nLand; i++) {
            int[] t = landInView.get(i);
            if (t[4] == 4 || (t[9] == 0 && t[10] >= 3)) {
                candidates.add(t);
            }
        }
        for (LiveCorps corps : regionCorps) {
            if (!corps.naval) {
                int[] ct = tiles.get(corps.leadTile);
                if (ct != null && ct[1] != 1) candidates.add(ct);
            }
        }

        for (int[] cand : candidates) {
            int side = strategicSide(cand, false);
            if (side > 2 || cand[0] >= lon.length) continue;
            float ax = x(cand[0]), ay = y(cand[0]);
            if (ax < 28f || ax > 912f || ay < 28f || ay > 398f) continue;

            boolean tooClose = false;
            for (float[] prev : placedBastions) {
                float dx = prev[0] - ax, dy = prev[1] - ay;
                if (dx * dx + dy * dy < 58f * 58f) {
                    tooClose = true;
                    break;
                }
            }
            if (tooClose) continue;

            // Must lie within active operational distance of an opposing war coalition
            float bestOppD2 = Float.MAX_VALUE;
            for (int j = 0; j < nLand; j++) {
                boolean opp = (side <= 1 && lSide[j] == 2) || (side == 2 && lSide[j] <= 1);
                if (!opp) continue;
                float dx = lx[j] - ax, dy = ly[j] - ay;
                float d2 = dx * dx + dy * dy;
                if (d2 < bestOppD2) bestOppD2 = d2;
            }
            if (bestOppD2 > 175f * 175f) continue;

            float[] norm = threatNormal(ax, ay, side, lx, ly, lSide, nLand);
            Path lineOut = side <= 1 ? friendlyFortLine : enemyFortLine;
            Path teethOut = side <= 1 ? friendlyTeeth : enemyTeeth;
            appendBastionArc(lineOut, teethOut, ax, ay, norm[0], norm[1], 13.5f, 17.5f);
            placedBastions.add(new float[]{ax, ay});
        }

        drawFortChain(oc, op, friendlyFortLine, friendlyTeeth, 0xff154878, 0xfff4ebd0);
        drawFortChain(oc, op, enemyFortLine, enemyTeeth, 0xff942119, 0xffffe0d6);
    }

    private static float[] threatNormal(float ax, float ay, int side,
                                        float[] lx, float[] ly, int[] lSide, int nLand) {
        float vx = 0f, vy = 0f;
        for (int j = 0; j < nLand; j++) {
            boolean opp = (side <= 1 && lSide[j] == 2) || (side == 2 && lSide[j] <= 1);
            if (!opp) continue;
            float dx = lx[j] - ax, dy = ly[j] - ay;
            float d2 = dx * dx + dy * dy;
            if (d2 > 220f * 220f || d2 < 4f) continue;
            float w = 1f / (d2 * (float) Math.sqrt(d2));
            vx += dx * w;
            vy += dy * w;
        }
        float vLen = (float) Math.hypot(vx, vy);
        if (vLen > 1e-5f) return new float[]{vx / vLen, vy / vLen};
        return new float[]{side == 2 ? -1f : 1f, 0f};
    }

    private static void appendBastionArc(Path lineOut, Path teethOut, float ax, float ay,
                                         float nx, float ny, float forwardDist, float halfSpan) {
        float tx = -ny, ty = nx;
        float cx = ax + nx * forwardDist;
        float cy = ay + ny * forwardDist;
        float p0x = cx - tx * halfSpan - nx * 4.2f;
        float p0y = cy - ty * halfSpan - ny * 4.2f;
        float ctrlX = cx + nx * 4.2f;
        float ctrlY = cy + ny * 4.2f;
        float p2x = cx + tx * halfSpan - nx * 4.2f;
        float p2y = cy + ty * halfSpan - ny * 4.2f;
        lineOut.moveTo(p0x, p0y);
        lineOut.quadTo(ctrlX, ctrlY, p2x, p2y);

        for (float t : new float[]{0.18f, 0.40f, 0.60f, 0.82f}) {
            float omt = 1f - t;
            float bx = omt * omt * p0x + 2f * omt * t * ctrlX + t * t * p2x;
            float by = omt * omt * p0y + 2f * omt * t * ctrlY + t * t * p2y;
            float dx = 2f * omt * (ctrlX - p0x) + 2f * t * (p2x - ctrlX);
            float dy = 2f * omt * (ctrlY - p0y) + 2f * t * (p2y - ctrlY);
            float dl = Math.max(0.01f, (float) Math.hypot(dx, dy));
            float ux = dx / dl, uy = dy / dl;
            float pnx = -uy, pny = ux;
            if (pnx * nx + pny * ny < 0f) {
                pnx = -pnx;
                pny = -pny;
            }
            appendSpike(teethOut, bx, by, ux, uy, pnx, pny, 5.4f, 2.9f);
        }
    }

    private static void appendSpike(Path out, float bx, float by, float ux, float uy,
                                    float nx, float ny, float height, float halfBase) {
        out.moveTo(bx - ux * halfBase, by - uy * halfBase);
        out.lineTo(bx + nx * height, by + ny * height);
        out.lineTo(bx + ux * halfBase, by + uy * halfBase);
        out.close();
    }

    private static void drawFortChain(Canvas oc, Paint op, Path line, Path teeth, int mainCol, int haloCol) {
        if (!line.isEmpty()) {
            op.setStyle(Paint.Style.STROKE);
            op.setStrokeCap(Paint.Cap.ROUND);
            op.setStrokeJoin(Paint.Join.ROUND);
            op.setStrokeWidth(4.2f);
            op.setColor(haloCol);
            op.setAlpha(185);
            oc.drawPath(line, op);
            op.setStrokeWidth(2.4f);
            op.setColor(mainCol);
            op.setAlpha(240);
            oc.drawPath(line, op);
        }
        if (!teeth.isEmpty()) {
            op.setStyle(Paint.Style.FILL);
            op.setColor(mainCol);
            op.setAlpha(240);
            oc.drawPath(teeth, op);
        }
    }

    private void resolveLiveCorps() {
        regionCorps.clear();
        corpsLeadTiles.clear();
        HashSet<Integer> claimedTiles = new HashSet<>();

        // Map live commander ID -> current tile
        HashMap<Integer, int[]> liveCmdTile = new HashMap<>();
        for (int[] t : tiles.values()) {
            if (t[4] >= 0 && t[11] >= 0 && t[0] < lon.length) {
                liveCmdTile.put(t[11], t);
            }
        }

        // Map country -> all live directives ([sector, targetTile]) so multi-theater allied directives are preserved
        HashMap<Integer, ArrayList<int[]>> liveCountryTargets = new HashMap<>();
        if (snapshot != null) {
            JSONArray dirs = snapshot.optJSONArray("friendlyDirectives");
            for (int i = 0; dirs != null && i < dirs.length(); i++) {
                JSONObject d = dirs.optJSONObject(i);
                if (d != null && d.optInt("target", -1) >= 0) {
                    int cid = d.optInt("country", -1);
                    if (cid < 0) continue;
                    ArrayList<int[]> list = liveCountryTargets.get(cid);
                    if (list == null) {
                        list = new ArrayList<>();
                        liveCountryTargets.put(cid, list);
                    }
                    list.add(new int[]{d.optInt("sector", -1), d.optInt("target", -1)});
                }
            }
        }

        // Index region key -> sector index for matching corps theater metadata
        HashMap<String, Integer> regionKeyToSector = new HashMap<>();
        JSONArray allRegions = book != null ? book.optJSONArray("regions") : null;
        for (int i = 0; allRegions != null && i < allRegions.length(); i++) {
            JSONObject reg = allRegions.optJSONObject(i);
            if (reg != null) {
                String rKey = reg.optString("key", "");
                if (!rKey.isEmpty()) regionKeyToSector.put(rKey, i);
            }
        }

        for (int i = 0; i < catalogForces.length(); i++) {
            JSONObject f = catalogForces.optJSONObject(i);
            if (f == null) continue;
            String tag = f.optString("country");
            Integer expectedCid = tagToCountryId.get(tag);
            int cmdId = f.optInt("commander", -1);

            ArrayList<int[]> members = new ArrayList<>();
            int[] lead = cmdId >= 0 ? liveCmdTile.get(cmdId) : null;
            if (lead != null) {
                members.add(lead);
            }
            JSONArray initTiles = f.optJSONArray("tiles");
            for (int k = 0; initTiles != null && k < initTiles.length(); k++) {
                int tid = initTiles.optInt(k, -1);
                int[] u = tiles.get(tid);
                if (u == null || u[4] < 0 || u[0] >= lon.length) continue;
                int uCid = BattlefieldArt.forceCountry(u);
                if (expectedCid != null && uCid != expectedCid) continue;
                if (lead == null) lead = u;
                if (u != lead) members.add(u);
            }
            if (lead == null) continue;

            float lx = x(lead[0]), ly = y(lead[0]);
            int forceCid = BattlefieldArt.forceCountry(lead);
            int unitCmdSector = lead.length > 39 ? lead[39] : -1;
            Integer fallbackSec = regionKeyToSector.get(f.optString("theatre", ""));
            int targetTile = resolveLiveDirectiveTarget(forceCid, lead[0], unitCmdSector,
                    fallbackSec != null ? fallbackSec.intValue() : -1, allRegions, liveCountryTargets);
            if (targetTile < 0 && !liveCountryTargets.containsKey(forceCid)) {
                String targetName = f.isNull("target") ? "" : f.optString("target", "");
                if (!targetName.isEmpty() && cityTileByName.containsKey(targetName)) {
                    targetTile = cityTileByName.get(targetName);
                }
            }

            boolean leadInBounds = lx >= -20f && lx <= 960f && ly >= -20f && ly <= 456f;
            boolean targetInBounds = targetTile >= 0 && targetTile < lon.length
                    && x(targetTile) >= 0f && x(targetTile) <= 940f
                    && y(targetTile) >= 0f && y(targetTile) <= 436f;
            if (!leadInBounds && !targetInBounds) continue;

            int hpSum = 0;
            for (int[] m : members) {
                claimedTiles.add(m[0]);
                hpSum += Math.max(0, m[5]);
            }
            claimedTiles.add(lead[0]);
            if (hpSum == 0) hpSum = Math.max(1, lead[5]);

            int side = strategicSide(lead, true);
            if (side > 2) continue; // Skip neutral powers' standing garrisons to keep war map crystal-clear
            String name = f.optString("name", "");
            if (name.endsWith("守备队") && members.size() <= 1 && cmdId < 0) continue;
            boolean naval = "fleet".equals(f.optString("kind")) || lead[1] == 1;
            boolean fullCorps = name.contains("主力") || name.contains("军团") || members.size() >= 3;
            regionCorps.add(new LiveCorps(name, lead[0], lx, ly, side,
                    Math.max(1, members.size()), hpSum, targetTile, naval, fullCorps));
            corpsLeadTiles.add(lead[0]);
        }

        // Also surface any newly-appointed commanded formations not in the initial OOB
        for (int[] t : tiles.values()) {
            if (t[4] < 0 || t[11] < 0 || t[0] >= lon.length || claimedTiles.contains(t[0])) continue;
            float lx = x(t[0]), ly = y(t[0]);
            if (lx < 8f || lx > 932f || ly < 8f || ly > 428f) continue;
            String cmdName = commanders.optString(Integer.toString(t[11]));
            if (cmdName.isEmpty()) continue;
            int side = strategicSide(t, true);
            if (side > 2) continue;
            int forceCid = BattlefieldArt.forceCountry(t);
            int unitCmdSector = t.length > 39 ? t[39] : -1;
            int targetTile = resolveLiveDirectiveTarget(forceCid, t[0], unitCmdSector, -1, allRegions, liveCountryTargets);
            String corpsTitle = cmdName + (t[1] == 1 ? "分舰队" : "纵队");
            regionCorps.add(new LiveCorps(corpsTitle, t[0], lx, ly, side,
                    1, Math.max(1, t[5]), targetTile, t[1] == 1, false));
            corpsLeadTiles.add(t[0]);
        }

        regionCorps.sort((a, b) -> {
            int priA = (a.name.contains("主力") ? 2 : a.fullCorps ? 1 : 0);
            int priB = (b.name.contains("主力") ? 2 : b.fullCorps ? 1 : 0);
            if (priA != priB) return Integer.compare(priB, priA);
            return Integer.compare(b.strengthSum, a.strengthSum);
        });
    }

    private int inferTileSector(int tile, JSONArray allRegions) {
        if (tile < 0 || tile >= lon.length || allRegions == null || allRegions.length() == 0) {
            return -1;
        }
        double tLon = lon[tile], tLat = lat[tile];
        int bestSector = -1;
        double bestDist2 = Double.MAX_VALUE;
        for (int i = 0; i < allRegions.length(); i++) {
            JSONObject reg = allRegions.optJSONObject(i);
            if (reg == null) continue;
            double cx = reg.optDouble("cx", Double.NaN);
            double cy = reg.optDouble("cy", Double.NaN);
            if (Double.isNaN(cx) || Double.isNaN(cy)) continue;
            double dLon = Math.abs(tLon - cx);
            if (dLon > 180.0) dLon = 360.0 - dLon;
            double cosLat = Math.cos(Math.toRadians((tLat + cy) * 0.5));
            double dx = dLon * cosLat;
            double dy = tLat - cy;
            double d2 = dx * dx + dy * dy;
            if (d2 < bestDist2) {
                bestDist2 = d2;
                bestSector = i;
            }
        }
        return bestSector;
    }

    private int tileGridDist2(int a, int b) {
        int w = Math.max(1, boardWidth);
        int r0 = a / w, c0 = a % w;
        int r1 = b / w, c1 = b % w;
        int dc = Math.abs(c0 - c1);
        if (w >= 180) dc = Math.min(dc, w - dc);
        int dr = Math.abs(r0 - r1);
        return dc * dc + dr * dr;
    }

    private int resolveLiveDirectiveTarget(int countryId, int leadTile, int commandSector, int fallbackSector,
                                           JSONArray allRegions,
                                           HashMap<Integer, ArrayList<int[]>> liveCountryTargets) {
        ArrayList<int[]> directives = liveCountryTargets.get(countryId);
        if (directives == null || directives.isEmpty()) return -1;

        int bestTarget = -1;
        int bestDist2 = Integer.MAX_VALUE;
        if (commandSector >= 0) {
            for (int[] dir : directives) {
                if (dir[0] == commandSector) {
                    int d2 = leadTile >= 0 ? tileGridDist2(leadTile, dir[1]) : 0;
                    if (d2 < bestDist2) {
                        bestDist2 = d2;
                        bestTarget = dir[1];
                    }
                }
            }
            // Authoritative commandSector owns this formation: never substitute another sector's order.
            return bestTarget;
        }
        if (directives.size() == 1) return directives.get(0)[1];
        int leadSector = inferTileSector(leadTile, allRegions);
        if (leadSector >= 0) {
            for (int[] dir : directives) {
                if (dir[0] == leadSector) {
                    int d2 = leadTile >= 0 ? tileGridDist2(leadTile, dir[1]) : 0;
                    if (d2 < bestDist2) {
                        bestDist2 = d2;
                        bestTarget = dir[1];
                    }
                }
            }
            if (bestTarget >= 0) return bestTarget;
        }
        if (fallbackSector >= 0 && fallbackSector != leadSector) {
            for (int[] dir : directives) {
                if (dir[0] == fallbackSector) {
                    int d2 = leadTile >= 0 ? tileGridDist2(leadTile, dir[1]) : 0;
                    if (d2 < bestDist2) {
                        bestDist2 = d2;
                        bestTarget = dir[1];
                    }
                }
            }
            if (bestTarget >= 0) return bestTarget;
        }
        for (int[] dir : directives) {
            int d2 = leadTile >= 0 ? tileGridDist2(leadTile, dir[1]) : 0;
            if (d2 < bestDist2) {
                bestDist2 = d2;
                bestTarget = dir[1];
            }
        }
        return bestTarget;
    }

    private void choose() {
        PopupMenu menu = new PopupMenu(host, regionsPill);
        JSONArray all = book.optJSONArray("regions");
        for (int i = 0; i < all.length(); i++) {
            menu.getMenu().add(0, i, 0, all.optJSONObject(i).optString("name"));
        }
        menu.setOnMenuItemClickListener(item -> {
            try {
                select(all.getJSONObject(item.getItemId()));
            } catch (Exception ex) {
                throw new IllegalStateException(ex);
            }
            return true;
        });
        menu.show();
    }

    private float x(int tile) {
        return (float) (470 + (lon[tile] - region.optDouble("cx")) * 940 / region.optDouble("span"));
    }

    private float y(int tile) {
        return (float) (222.36 - (lat[tile] - region.optDouble("cy")) * 940 / region.optDouble("span")
                / Math.cos(Math.toRadians(region.optDouble("cy"))));
    }

    private int nearest(float px, float py) {
        double best = Double.MAX_VALUE;
        int result = -1;
        for (int tile : tiles.keySet()) {
            double d = Math.hypot(px - x(tile), py - y(tile));
            if (d < best) {
                best = d;
                result = tile;
            }
        }
        return result;
    }

    private final class Chart extends View {
        final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG | Paint.LINEAR_TEXT_FLAG);
        final Paint.FontMetrics fm = new Paint.FontMetrics();
        final DashPathEffect marchDash = new DashPathEffect(new float[]{8f, 5f}, 0f);
        final RectF bounds = new RectF(0, 0, 940, 436);
        final RectF frameInner = new RectF(2.5f, 2.5f, 937.5f, 433.5f);
        final RectF badgeBox = new RectF();
        final RectF candBox = new RectF();
        final RectF padBox = new RectF();
        final Path arrowBody = new Path();
        final ArrayList<RectF> reserved = new ArrayList<>();

        Chart() {
            super(host);
            setClickable(true);
            textPaint.setTypeface(FieldTypography.SANS_BOLD);
        }

        @Override
        protected void onDraw(Canvas c) {
            if (paper == null) return;
            int save = c.save();
            c.scale(getWidth() / 940f, getHeight() / 436f);
            c.clipRect(bounds);

            // 1. Base copperplate relief + cached Situation / Sector / Frontline / Defense overlay
            p.setStyle(Paint.Style.FILL);
            p.setColor(Color.WHITE);
            c.drawBitmap(paper, null, bounds, p);
            if (situationOverlay != null) {
                c.drawBitmap(situationOverlay, null, bounds, p);
            }

            // Subtle graticule lines
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(0.65f);
            p.setColor(0x18564730);
            for (int gx = 156; gx < 940; gx += 156) c.drawLine(gx, 0, gx, 436, p);
            for (int gy = 109; gy < 436; gy += 109) c.drawLine(0, gy, 940, gy, p);

            reserved.clear();
            reserved.add(new RectF(6, 6, 232, 38));
            reserved.add(new RectF(442, 401, 934, 432));

            // 2. Theater Sector Plaques (战区建制铭牌)
            drawSectorPlaques(c);

            // 3. Sweeping Curved General Staff Offensive Arrows (进攻方向)
            drawOperationalArrows(c);

            // 4. Subordinate & Corps HQ NATO Counters
            for (int[] t : tiles.values()) {
                if (t[4] < 0 || t[0] >= lon.length) continue;
                float x = x(t[0]), y = y(t[0]);
                if (!bounds.contains(x, y)) continue;
                boolean isCorpsHq = corpsLeadTiles.contains(t[0]);
                int side = strategicSide(t, true);
                if (side > 2) continue;
                int fillCol = side == 0 ? 0xff1d5380 : side == 1 ? 0xff2b6d4c : 0xff9e3328;
                float hw = isCorpsHq ? 7.8f : 5.6f;
                float hh = isCorpsHq ? 5.2f : 3.8f;

                p.setStyle(Paint.Style.FILL);
                p.setColor(0xd814100c);
                c.drawRoundRect(x - hw + 0.5f, y - hh + 0.8f, x + hw + 0.9f, y + hh + 0.9f, 1.5f, 1.5f, p);
                p.setColor(isCorpsHq ? 0xffffefbe : 0xfff4ebd4);
                c.drawRoundRect(x - hw, y - hh, x + hw, y + hh, 1.5f, 1.5f, p);
                p.setColor(fillCol);
                c.drawRect(x - hw + 1.2f, y - hh + 1.1f, x + hw - 1.2f, y + hh - 1.1f, p);

                // NATO branch symbol inside counter
                p.setStyle(Paint.Style.STROKE);
                p.setColor(0xfffaf3e2);
                p.setStrokeWidth(isCorpsHq ? 1.25f : 1.0f);
                float sx = hw - 2.2f, sy = hh - 1.8f;
                if (t[17] < 6) {
                    c.drawLine(x - sx, y - sy, x + sx, y + sy, p);
                    c.drawLine(x - sx, y + sy, x + sx, y - sy, p);
                } else if (t[17] < 10) {
                    c.drawLine(x - sx, y + sy, x + sx, y - sy, p);
                } else if (t[17] < 14) {
                    p.setStyle(Paint.Style.FILL);
                    c.drawCircle(x, y, isCorpsHq ? 2.1f : 1.6f, p);
                } else {
                    c.drawLine(x - sx * 0.85f, y + sy * 0.55f, x + sx * 0.85f, y + sy * 0.55f, p);
                    c.drawLine(x, y - sy * 0.85f, x, y + sy * 0.75f, p);
                }

                // Corps echelon XXX crown above Corps HQ counter
                if (isCorpsHq) {
                    p.setStyle(Paint.Style.FILL);
                    p.setColor(0xe616202a);
                    c.drawRoundRect(x - 6.6f, y - hh - 4.6f, x + 6.6f, y - hh - 0.3f, 1.2f, 1.2f, p);
                    p.setStyle(Paint.Style.STROKE);
                    p.setStrokeWidth(0.95f);
                    p.setColor(0xffffe298);
                    for (float ox : new float[]{-3.6f, 0f, 3.6f}) {
                        c.drawLine(x + ox - 1.1f, y - hh - 3.7f, x + ox + 1.1f, y - hh - 1.1f, p);
                        c.drawLine(x + ox - 1.1f, y - hh - 1.1f, x + ox + 1.1f, y - hh - 3.7f, p);
                    }
                }
            }

            // 5. Strategic Objective Medallions & Plaques (★ 要地)
            JSONArray objectives = book.optJSONArray("goals").optJSONArray(player);
            for (int i = 0; objectives != null && i < objectives.length(); i++) {
                JSONObject goal = objectives.optJSONObject(i);
                int tile = goal.optInt("tile");
                if (tile < 0 || tile >= lon.length) continue;
                float gx = x(tile), gy = y(tile);
                if (!bounds.contains(gx, gy)) continue;
                int[] gt = tiles.get(tile);
                int gSide = gt == null ? 2 : BattlefieldArt.side(gt, false, player, group);
                int ringCol = gSide <= 1 ? 0xff2b8454 : 0xffbd3a32;

                p.setStyle(Paint.Style.FILL);
                p.setColor(0xe0121b24);
                c.drawCircle(gx, gy, 7.0f, p);
                p.setStyle(Paint.Style.STROKE);
                p.setStrokeWidth(1.9f);
                p.setColor(0xfff2d27e);
                c.drawCircle(gx, gy, 6.5f, p);
                p.setStyle(Paint.Style.FILL);
                p.setColor(ringCol);
                c.drawCircle(gx, gy, 3.4f, p);

                placeCallout(c, "★ " + goal.optString("name"), gx, gy, true, ringCol);
            }

            // 6. Historical Corps Callout Plaques (军团建制旗牌)
            for (LiveCorps corps : regionCorps) {
                if (!bounds.contains(corps.px, corps.py)) continue;
                int stripe = corps.side == 0 ? 0xff2264a8 : corps.side == 1 ? 0xff2b8454
                        : corps.side == 2 ? 0xffbd3a32 : 0xff6e634f;
                placeCallout(c, corps.name, corps.px, corps.py, false, stripe);
            }

            // 7. Top-left Sector Header & Bottom-right Legend
            drawSectorPlaque(c);
            drawLegendStrip(c);

            // Recessed double brass-and-walnut frame
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(5.0f);
            p.setColor(0x5522180c);
            c.drawRect(bounds, p);
            p.setStrokeWidth(2.2f);
            p.setColor(0xff4a3920);
            c.drawRect(1.1f, 1.1f, 938.9f, 434.9f, p);
            p.setStrokeWidth(1.1f);
            p.setColor(0xffd4b26a);
            c.drawRect(frameInner, p);

            c.restoreToCount(save);
        }

        private void drawSectorPlaques(Canvas c) {
            SectorSpec spec = region != null ? SECTOR_SPECS.get(region.optString("key")) : null;
            if (spec == null) return;
            textPaint.setTextSize(11.8f);
            textPaint.getFontMetrics(fm);
            for (int i = 0; i < spec.names.length; i++) {
                float sx = projLon(spec.labelLonLat[i][0]);
                float sy = projLat(spec.labelLonLat[i][1]) - 5.5f;
                if (sx < 45f || sx > 895f || sy < 20f || sy > 400f) continue;
                String label = "◇ " + spec.names[i];
                float tw = textPaint.measureText(label);
                float bw = tw + 18f, bh = 22.5f;
                badgeBox.set(sx - bw * 0.5f, sy - bh * 0.5f, sx + bw * 0.5f, sy + bh * 0.5f);
                reserved.add(new RectF(badgeBox));

                p.setStyle(Paint.Style.FILL);
                p.setColor(0x400c1014);
                c.drawRoundRect(badgeBox.left + 0.8f, badgeBox.top + 1.1f,
                        badgeBox.right + 0.8f, badgeBox.bottom + 1.1f, 3.2f, 3.2f, p);
                p.setColor(0xe6202d3b);
                c.drawRoundRect(badgeBox, 3.2f, 3.2f, p);
                p.setStyle(Paint.Style.STROKE);
                p.setStrokeWidth(0.95f);
                p.setColor(0xffcca962);
                c.drawRoundRect(badgeBox, 3.2f, 3.2f, p);

                textPaint.setColor(0xffffefc6);
                c.drawText(label, badgeBox.left + 8f, badgeBox.centerY() - (fm.ascent + fm.descent) * 0.5f, textPaint);
            }
        }

        private void drawOperationalArrows(Canvas c) {
            HashMap<Integer, Integer> targetConvergenceCount = new HashMap<>();
            HashSet<Long> drawnPairs = new HashSet<>();

            for (LiveCorps corps : regionCorps) {
                if (corps.targetTile < 0 || corps.targetTile >= lon.length || corps.targetTile == corps.leadTile) {
                    continue;
                }
                float tx = x(corps.targetTile), ty = y(corps.targetTile);
                if (!bounds.contains(corps.px, corps.py) && !bounds.contains(tx, ty)) continue;
                float dist = (float) Math.hypot(tx - corps.px, ty - corps.py);
                if (dist < 22f || dist > 560f) continue;

                int[] tTile = tiles.get(corps.targetTile);
                int targetSide = tTile == null ? -1 : strategicSide(tTile, false);
                boolean isStagingMarch = (corps.side <= 1 && targetSide <= 1) || (corps.side == 2 && targetSide == 2);

                int idx = targetConvergenceCount.getOrDefault(corps.targetTile, 0);
                targetConvergenceCount.put(corps.targetTile, idx + 1);
                float bendSign = (idx % 2 == 0) ? 1f : -1f;
                if (corps.py < ty - 14f) bendSign = -1f;
                else if (corps.py > ty + 14f) bendSign = 1f;

                long pairKey = (((long) corps.leadTile) << 20) ^ corps.targetTile;
                drawnPairs.add(pairKey);

                if (isStagingMarch) {
                    int marchCol = corps.side == 0 ? 0xc01d588e : corps.side == 1 ? 0xb8296f4d : 0xb89c3127;
                    drawStagingArrow(c, corps.px, corps.py, tx, ty, marchCol);
                } else {
                    int fillCol = corps.side == 0 ? 0xb81a5690 : corps.side == 1 ? 0xae26704c : 0xb4aa2d23;
                    int rimCol = corps.side == 0 ? 0xeefff2c8 : corps.side == 1 ? 0xe6e8f8ed : 0xeeffdfd6;
                    drawSweepingStaffArrow(c, corps.px, corps.py, tx, ty, bendSign, fillCol, rimCol);
                }
            }

            // Additional theater directives not already represented by a Corps arrow
            if (snapshot != null) {
                JSONArray directives = snapshot.optJSONArray("friendlyDirectives");
                for (int i = 0; directives != null && i < directives.length(); ++i) {
                    JSONObject dir = directives.optJSONObject(i);
                    if (dir == null) continue;
                    int from = dir.optInt("centerTile", -1);
                    int to = dir.optInt("target", -1);
                    if (from < 0 || to < 0 || from == to || from >= lon.length || to >= lon.length) continue;
                    long pairKey = (((long) from) << 20) ^ to;
                    if (drawnPairs.contains(pairKey)) continue;
                    float fx = x(from), fy = y(from), tx = x(to), ty = y(to);
                    if (!bounds.contains(fx, fy) && !bounds.contains(tx, ty)) continue;
                    boolean own = dir.optInt("country", -1) == player;
                    drawStagingArrow(c, fx, fy, tx, ty, own ? 0xc41d588e : 0xbc296f4d);
                }
            }
        }

        private void drawSweepingStaffArrow(Canvas c, float fx, float fy, float tx, float ty,
                                            float bendSign, int fillCol, int rimCol) {
            float dx = tx - fx, dy = ty - fy;
            float len = (float) Math.hypot(dx, dy);
            if (len < 22f) return;
            float ux = dx / len, uy = dy / len;
            float nx = -uy, ny = ux;

            float sx = fx + ux * 10f, sy = fy + uy * 10f;
            float ex = tx - ux * 11f, ey = ty - uy * 11f;
            float span = (float) Math.hypot(ex - sx, ey - sy);
            if (span < 14f) return;

            float arch = Math.min(24f, Math.max(7f, span * 0.14f)) * bendSign;
            float cx = (sx + ex) * 0.5f + nx * arch;
            float cy = (sy + ey) * 0.5f + ny * arch;

            float neckT = Math.max(0.62f, 1f - 15f / span);
            int samples = 12;
            float[] lx = new float[samples + 1];
            float[] ly = new float[samples + 1];
            float[] rx = new float[samples + 1];
            float[] ry = new float[samples + 1];

            for (int i = 0; i <= samples; i++) {
                float t = neckT * (i / (float) samples);
                float omt = 1f - t;
                float px = omt * omt * sx + 2f * omt * t * cx + t * t * ex;
                float py = omt * omt * sy + 2f * omt * t * cy + t * t * ey;
                float dtx = 2f * omt * (cx - sx) + 2f * t * (ex - cx);
                float dty = 2f * omt * (cy - sy) + 2f * t * (ey - cy);
                float dl = Math.max(0.01f, (float) Math.hypot(dtx, dty));
                float pnx = -dty / dl, pny = dtx / dl;
                float halfW = 1.8f + 2.7f * (i / (float) samples);
                lx[i] = px + pnx * halfW;
                ly[i] = py + pny * halfW;
                rx[i] = px - pnx * halfW;
                ry[i] = py - pny * halfW;
            }

            float endDx = 2f * (ex - cx), endDy = 2f * (ey - cy);
            float endL = Math.max(0.01f, (float) Math.hypot(endDx, endDy));
            float eux = endDx / endL, euy = endDy / endL;
            float enx = -euy, eny = eux;
            float neckPx = (lx[samples] + rx[samples]) * 0.5f;
            float neckPy = (ly[samples] + ry[samples]) * 0.5f;

            arrowBody.rewind();
            arrowBody.moveTo(lx[0], ly[0]);
            for (int i = 1; i <= samples; i++) arrowBody.lineTo(lx[i], ly[i]);
            arrowBody.lineTo(neckPx - eux * 2.2f + enx * 8.6f, neckPy - euy * 2.2f + eny * 8.6f);
            arrowBody.lineTo(ex + eux * 2.5f, ey + euy * 2.5f);
            arrowBody.lineTo(neckPx - eux * 2.2f - enx * 8.6f, neckPy - euy * 2.2f - eny * 8.6f);
            for (int i = samples; i >= 0; i--) arrowBody.lineTo(rx[i], ry[i]);
            arrowBody.close();

            p.setStyle(Paint.Style.FILL);
            p.setColor(0x400d1218);
            int shSave = c.save();
            c.translate(1.0f, 1.4f);
            c.drawPath(arrowBody, p);
            c.restoreToCount(shSave);

            p.setColor(fillCol);
            c.drawPath(arrowBody, p);

            p.setStyle(Paint.Style.STROKE);
            p.setStrokeJoin(Paint.Join.ROUND);
            p.setStrokeWidth(1.05f);
            p.setColor(rimCol);
            c.drawPath(arrowBody, p);
        }

        private void drawStagingArrow(Canvas c, float fx, float fy, float tx, float ty, int color) {
            float dx = tx - fx, dy = ty - fy;
            float len = (float) Math.hypot(dx, dy);
            if (len < 18f) return;
            float ux = dx / len, uy = dy / len;
            float sx = fx + ux * 9f, sy = fy + uy * 9f;
            float ex = tx - ux * 10f, ey = ty - uy * 10f;

            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(2.4f);
            p.setColor(color);
            p.setPathEffect(marchDash);
            c.drawLine(sx, sy, ex, ey, p);
            p.setPathEffect(null);

            arrowBody.rewind();
            arrowBody.moveTo(ex + ux * 2.5f, ey + uy * 2.5f);
            arrowBody.lineTo(ex - ux * 6.8f - uy * 4.2f, ey - uy * 6.8f + ux * 4.2f);
            arrowBody.lineTo(ex - ux * 6.8f + uy * 4.2f, ey - uy * 6.8f - ux * 4.2f);
            arrowBody.close();
            p.setStyle(Paint.Style.FILL);
            c.drawPath(arrowBody, p);
        }

        private void placeCallout(Canvas c, String text, float gx, float gy, boolean cityBanner, int accentColor) {
            textPaint.setTextSize(cityBanner ? 12.8f : 11.4f);
            textPaint.getFontMetrics(fm);
            float textW = textPaint.measureText(text);
            float padLeft = cityBanner ? 7.5f : 9.5f;
            float padRight = 6.5f;
            float boxW = padLeft + textW + padRight;
            float boxH = cityBanner ? 19.2f : 17.4f;

            for (float[] off : CALLOUT_OFFSETS) {
                float ox = off[0], oy = off[1];
                float left = ox > 0 ? (gx + ox) : (ox < 0 ? (gx + ox - boxW) : (gx - boxW * 0.5f));
                float top = gy + oy - boxH * 0.5f;
                candBox.set(left, top, left + boxW, top + boxH);
                if (candBox.left < 8f || candBox.right > 932f || candBox.top < 8f || candBox.bottom > 428f) {
                    continue;
                }
                padBox.set(candBox.left - 2.8f, candBox.top - 2.2f, candBox.right + 2.8f, candBox.bottom + 2.2f);
                boolean free = !padBox.contains(gx, gy);
                if (free) {
                    for (RectF prior : reserved) {
                        if (RectF.intersects(prior, padBox)) {
                            free = false;
                            break;
                        }
                    }
                }
                if (!free) continue;
                reserved.add(new RectF(candBox));

                float nearX = Math.max(candBox.left, Math.min(gx, candBox.right));
                float nearY = Math.max(candBox.top, Math.min(gy, candBox.bottom));
                p.setStyle(Paint.Style.STROKE);
                p.setStrokeWidth(cityBanner ? 1.3f : 1.0f);
                p.setColor(cityBanner ? 0xd8d4af62 : 0xb8584b36);
                c.drawLine(gx, gy, nearX, nearY, p);

                p.setStyle(Paint.Style.FILL);
                p.setColor(0x440d1116);
                c.drawRoundRect(candBox.left + 1.0f, candBox.top + 1.3f,
                        candBox.right + 1.0f, candBox.bottom + 1.3f, 3.2f, 3.2f, p);

                if (cityBanner) {
                    p.setColor(0xf2162636);
                    c.drawRoundRect(candBox, 3.2f, 3.2f, p);
                    p.setStyle(Paint.Style.STROKE);
                    p.setStrokeWidth(1.1f);
                    p.setColor(0xffe2be70);
                    c.drawRoundRect(candBox, 3.2f, 3.2f, p);
                    textPaint.setColor(0xfffff2d2);
                } else {
                    p.setColor(0xf5f8f0dc);
                    c.drawRoundRect(candBox, 3.0f, 3.0f, p);
                    p.setColor(accentColor);
                    c.drawRoundRect(candBox.left + 1.2f, candBox.top + 1.6f,
                            candBox.left + 4.4f, candBox.bottom - 1.6f, 1.5f, 1.5f, p);
                    p.setStyle(Paint.Style.STROKE);
                    p.setStrokeWidth(0.95f);
                    p.setColor(0xff9c8456);
                    c.drawRoundRect(candBox, 3.0f, 3.0f, p);
                    textPaint.setColor(0xff1b2329);
                }

                float baseline = candBox.centerY() - (fm.ascent + fm.descent) * 0.5f;
                c.drawText(text, candBox.left + padLeft, baseline, textPaint);
                return;
            }
        }

        private void drawSectorPlaque(Canvas c) {
            String title = "当前战区 · " + (region != null ? region.optString("name") : "");
            textPaint.setTextSize(13.2f);
            textPaint.getFontMetrics(fm);
            float w = textPaint.measureText(title) + 22f;
            badgeBox.set(10f, 9f, 10f + w, 34f);
            p.setStyle(Paint.Style.FILL);
            p.setColor(0xec152535);
            c.drawRoundRect(badgeBox, 3.5f, 3.5f, p);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(1.1f);
            p.setColor(0xffd7b46a);
            c.drawRoundRect(badgeBox, 3.5f, 3.5f, p);
            textPaint.setColor(0xfffff2d4);
            c.drawText(title, badgeBox.left + 11f, badgeBox.centerY() - (fm.ascent + fm.descent) * 0.5f, textPaint);
        }

        private void drawLegendStrip(Canvas c) {
            badgeBox.set(446f, 405f, 930f, 427f);
            p.setStyle(Paint.Style.FILL);
            p.setColor(0xecf4ecd4);
            c.drawRoundRect(badgeBox, 3.0f, 3.0f, p);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(0.95f);
            p.setColor(0xff9c8456);
            c.drawRoundRect(badgeBox, 3.0f, 3.0f, p);

            textPaint.setTextSize(10.6f);
            textPaint.getFontMetrics(fm);
            float cy = badgeBox.centerY();
            float base = cy - (fm.ascent + fm.descent) * 0.5f;
            float lx = badgeBox.left + 8f;

            int[] cols = {0xff1d5380, 0xff2b6d4c, 0xff9e3328};
            String[] names = {"本国", "友军", "敌军"};
            p.setStyle(Paint.Style.FILL);
            for (int i = 0; i < 3; i++) {
                p.setColor(cols[i]);
                c.drawRect(lx, cy - 3.6f, lx + 9f, cy + 3.6f, p);
                textPaint.setColor(0xff20262b);
                c.drawText(names[i], lx + 12f, base, textPaint);
                lx += 48f;
            }

            // Frontline symbol
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(2.6f);
            p.setColor(0xffa12019);
            c.drawLine(lx, cy, lx + 12f, cy, p);
            p.setStrokeWidth(1.0f);
            p.setColor(0xffffe294);
            c.drawLine(lx, cy, lx + 12f, cy, p);
            p.setStyle(Paint.Style.FILL);
            c.drawText("前线", lx + 15f, base, textPaint);
            lx += 52f;

            // Spiked Defense Line symbol
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(2.0f);
            p.setColor(0xff164978);
            c.drawLine(lx, cy + 2f, lx + 13f, cy + 2f, p);
            arrowBody.rewind();
            arrowBody.moveTo(lx + 1.5f, cy + 2f);
            arrowBody.lineTo(lx + 4.0f, cy - 2.8f);
            arrowBody.lineTo(lx + 6.5f, cy + 2f);
            arrowBody.moveTo(lx + 6.5f, cy + 2f);
            arrowBody.lineTo(lx + 9.0f, cy - 2.8f);
            arrowBody.lineTo(lx + 11.5f, cy + 2f);
            arrowBody.close();
            p.setStyle(Paint.Style.FILL);
            c.drawPath(arrowBody, p);
            c.drawText("防线", lx + 16f, base, textPaint);
            lx += 52f;

            // Offensive Axis arrow symbol
            arrowBody.rewind();
            arrowBody.moveTo(lx, cy - 2.2f);
            arrowBody.lineTo(lx + 8.5f, cy - 2.2f);
            arrowBody.lineTo(lx + 8.5f, cy - 4.5f);
            arrowBody.lineTo(lx + 14.5f, cy);
            arrowBody.lineTo(lx + 8.5f, cy + 4.5f);
            arrowBody.lineTo(lx + 8.5f, cy + 2.2f);
            arrowBody.lineTo(lx, cy + 2.2f);
            arrowBody.close();
            p.setColor(0xff1a5690);
            c.drawPath(arrowBody, p);
            c.drawText("进攻轴", lx + 17.5f, base, textPaint);
            lx += 63f;

            // Corps XXX symbol
            p.setColor(0xff1d5380);
            c.drawRect(lx, cy - 2.2f, lx + 10.5f, cy + 3.8f, p);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(0.9f);
            p.setColor(0xff20262b);
            c.drawLine(lx + 2f, cy - 4.8f, lx + 4f, cy - 2.8f, p);
            c.drawLine(lx + 2f, cy - 2.8f, lx + 4f, cy - 4.8f, p);
            c.drawLine(lx + 6.5f, cy - 4.8f, lx + 8.5f, cy - 2.8f, p);
            c.drawLine(lx + 6.5f, cy - 2.8f, lx + 8.5f, cy - 4.8f, p);
            p.setStyle(Paint.Style.FILL);
            c.drawText("军团", lx + 13.5f, base, textPaint);
            lx += 50f;

            // Objective Star Medallion
            p.setColor(0xff162636);
            c.drawCircle(lx + 4.2f, cy, 4.2f, p);
            p.setColor(0xfff0cf7b);
            c.drawCircle(lx + 4.2f, cy, 2.0f, p);
            c.drawText("要地", lx + 11.5f, base, textPaint);
        }

        @Override
        public boolean onTouchEvent(MotionEvent event) {
            if (event.getAction() == MotionEvent.ACTION_UP) {
                performClick();
                int tile = nearest(event.getX() * 940 / getWidth(), event.getY() * 436 / getHeight());
                dialog.dismiss();
                focus.accept(tile);
            }
            return true;
        }

        @Override
        public boolean performClick() {
            super.performClick();
            return true;
        }
    }
}
