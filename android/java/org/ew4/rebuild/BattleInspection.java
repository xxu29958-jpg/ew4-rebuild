package org.ew4.rebuild;

import android.app.Dialog;
import android.graphics.*;
import android.view.*;
import android.widget.FrameLayout;
import java.util.LinkedHashMap;
import java.util.function.Consumer;
import java.util.function.IntConsumer;
import java.util.function.IntFunction;
import org.json.*;

/** Unit information and tavern offers observe authoritative native snapshots. */
final class BattleInspection extends Dialog {
    private interface Drawing { void draw(Canvas canvas) throws Exception; }
    private final MainActivity owner;
    private final BattlefieldArt art;
    private final float scale;
    private final int width, height;
    private final FrameLayout panel;
    private final LinkedHashMap<View, Boolean> controls = new LinkedHashMap<>();

    BattleInspection(MainActivity owner, BattlefieldArt art, float scale, JSONObject state, boolean tavern,
                     IntFunction<String> name, Consumer<JSONArray> inspect, IntConsumer recruit)
        throws JSONException {
        super(owner);
        this.owner = owner;
        this.art = art;
        this.scale = scale;
        JSONObject layout = art.battleInspectionForm(tavern ? "form_recruitgeneral" : "form_unitinfo")
                                .getJSONObject("attributes");
        width = layout.getInt("w");
        JSONArray offers = state.getJSONArray("tavern");
        // Original SceneRecruitGeneral presents up to four ordered offers.
        int count = Math.min(4, offers.length());
        height = tavern ? Math.round(30 + Math.max(1, count) * 57.5f) : layout.getInt("h");
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().setBackgroundDrawableResource(android.R.color.transparent);
        panel = new FrameLayout(owner);
        String title = tavern ? "酒  馆" : "部队信息";
        add(title, 0, 0, width, height, true, c -> {
            art.uiBox(c, "form_back.png", new RectF(0, 0, width, height), 18);
            art.uiBox(c, "form_title.png", new RectF(0, 0, width, 28), 12);
            centered(c, "font_text_3", title, 0, 7, width, Color.WHITE);
        }, null);
        add(tavern ? "关闭酒馆" : "关闭部队信息", 4, 3, 23, 23, true,
            c -> art.uiNatural(c, "button_close.png", 0, 0), this::dismiss);
        if (tavern) {
            if (count == 0)
                add("暂无可招募将领", 0, 30, width, 55, true,
                    c -> centered(c, "font_text_2", "暂无可招募将领", 0, 20, width, Color.DKGRAY), null);
            for (int i = 0; i < count; ++i) {
                JSONArray offer = offers.getJSONArray(i), commander = offer.getJSONArray(7);
                int id = offer.getInt(1), row = Math.round(30 + i * 57.5f);
                String label = name.apply(id);
                add(label + " 金币 " + offer.getInt(2) + " 工业 " + offer.getInt(3) + " 勋章 " +
                    offer.getInt(4) + " 解锁回合 " + offer.getInt(5), 0, row, width, 55, true, c -> {
                    frame(c, 0, 0, width, 55);
                    art.portrait(c, id, new RectF(5, 2, 55.7f, 52.7f));
                    art.uiBox(c, "general_nameboard.png", new RectF(60, 5, 135, 20), 4);
                    centered(c, "font_text_2", label, 60, 6, 75, Color.WHITE);
                    for (int rank = 0; rank < 2; ++rank) {
                        int value = commander.getInt(1 + rank);
                        if (value > 0)
                            art.uiImage(c, (rank == 0 ? "rank_" : "class_") + value + ".png",
                                new RectF(65 + rank * 39, 24, 90 + rank * 39, 49));
                    }
                    frame(c, 139, 3, 75, 49);
                    String[] icons = {"medals.png", "resource_small_money.png", "resource_small_industry.png"};
                    int[] costs = {offer.getInt(4), offer.getInt(2), offer.getInt(3)};
                    int[] balances = {state.getJSONObject("headquarters").getInt("medals"),
                                      state.getInt("money"), state.getInt("industry")};
                    for (int price = 0; price < 3; ++price) {
                        art.uiNatural(c, icons[price], 145, 7 + price * 15);
                        art.text(c, "font_char_2", Integer.toString(costs[price]), 166, 8 + price * 15,
                            costs[price] > balances[price] ? Color.rgb(255, 50, 0) : Color.DKGRAY);
                    }
                }, null);
                add("查看酒馆将领 " + label, 23, row + 3, 23, 23, true,
                    c -> art.uiNatural(c, "button_generalinfo_blue.png", 0, 0), () -> inspect.accept(commander));
                String button = state.getInt("round") < offer.getInt(5)
                    ? "回合 " + state.getInt("round") + "/" + offer.getInt(5) : "招募";
                add("招募酒馆将领 " + label + " " + button, 216, row + 8, 80, 40, offer.getInt(6) != 0,
                    c -> {
                        art.uiBox(c, "btn_common_green.png", new RectF(0, 0, 80, 40), 8);
                        centered(c, "font_text_3", button, 0, 13, 80, Color.WHITE);
                    }, () -> { busy(true); recruit.accept(offer.optInt(0)); });
            }
        } else {
            JSONObject unit = state.getJSONObject("unitInfo");
            int type = unit.getInt("type"), grade = unit.getInt("grade");
            StringBuilder profileDesc = new StringBuilder();
            JSONObject profile = unit.optJSONObject("commanderProfile");
            if (profile != null) {
                profileDesc.append(" 将风 ").append(profile.optString("styleTag"))
                           .append(" 战功 ").append(profile.optInt("meritPoints"));
                JSONArray honors = profile.optJSONArray("honors");
                if (honors != null && honors.length() > 0) {
                    profileDesc.append(" 勋章 ");
                    for (int i = 0; i < honors.length(); ++i) {
                        if (i > 0) profileDesc.append("、");
                        profileDesc.append(honors.optString(i));
                    }
                }
            }
            String description = "攻击 " + unit.getInt("attackMin") + "-" + unit.getInt("attackMax") +
                " 编队 " + (grade + 1) + " 兵力上限 " + unit.getInt("maximumStrength") +
                " 耗粮 " + unit.getInt("consumption") + " 射程 " + unit.getInt("range") +
                " 基础移动 " + unit.getInt("movement") + profileDesc.toString();
            add(description, 2, 30, 325, 155, true, c -> drawUnit(c, unit, type, grade, WorldConquestMenu.isWorld(state.optString("session"))), null);
            JSONArray commander = unit.optJSONArray("commander");
            if (commander != null) {
                int id = commander.getInt(0);
                add(name.apply(id), 249, 30, 78, 78, true,
                    c -> art.portrait(c, id, new RectF(0, 0, 78, 78)), null);
                add("查看部队将领 " + name.apply(id), 304, 32, 23, 23, true,
                    c -> art.uiNatural(c, "button_generalinfo_blue.png", 0, 0), () -> inspect.accept(commander));
            }
        }
        setContentView(panel);
    }

    private void drawUnit(Canvas c, JSONObject unit, int type, int grade, boolean world) throws Exception {
        art.formationPortrait(c,type,grade,unit.getString("armyCountry"),new RectF(7,8,71,54),world);
        int tint = grade == 0 ? Color.rgb(100, 100, 100) : grade == 1 ? Color.rgb(47, 110, 149) : Color.rgb(65, 139, 56);
        art.uiTinted(c, "build_frame.png", new RectF(3, 6, 75, 71), tint);
        String marker = art.technologyIcon(type).replace("recruit_", "recruitmarker_").replace("build_", "buildmarker_");
        for (int i = 0; i <= grade; ++i) {
            art.uiTinted(c, "buildmaker.png", new RectF(3 + i * 4, 42, 22 + i * 4, 62), tint);
            art.uiNatural(c, marker, 4 + i * 4, 42);
        }
        if (unit.has("money")) {
            art.uiNatural(c, "resource_small_money.png", 4, 59);
            art.uiNatural(c, "resource_small_industry.png", 44, 59);
            art.text(c, "font_char_2", Integer.toString(unit.getInt("money")), 15, 59, Color.DKGRAY);
            art.text(c, "font_char_2", Integer.toString(unit.getInt("industry")), 54, 59, Color.DKGRAY);
        }
        frame(c, 78, 3, 165, 72);
        String[] icons = {"infomarker_attack.png", "button_upgrade_line.png", "infomarker_hp.png",
                          "infomarker_food.png", "infomarker_range.png", "infomarker_move.png"};
        String[] values = {unit.getInt("attackMin") + "-" + unit.getInt("attackMax"), "",
                           Integer.toString(unit.getInt("maximumStrength")), Integer.toString(unit.getInt("consumption")),
                           Integer.toString(unit.getInt("range")), Integer.toString(unit.getInt("movement"))};
        for (int i = 0; i < 6; ++i) {
            float x = 78 + (i % 2) * 82.5f, y = 3 + (i / 2) * 24;
            art.uiImage(c, "infomarker_board.png", new RectF(x, y, x + 25, y + 24));
            art.uiNatural(c, icons[i], x + 4, y + 4);
            if (i == 1) {
                for (int n = 0; n <= grade; ++n)
                    art.uiNatural(c, "infomarker_soldiernumber.png", x + 30 + n * 12.5f, y + 4);
            } else
                centered(c, "font_char_4", values[i], x + 25, y + 5, 57.5f, Color.DKGRAY);
        }
        art.uiImage(c, "common_line_hor.png", new RectF(78, 26.5f, 243, 27.5f));
        art.uiImage(c, "common_line_hor.png", new RectF(78, 50.5f, 243, 51.5f));
        frame(c, 2, 80, 323, 74);
        centered(c, "font_text_2", art.technologyName(type), 2, 81, 323, Color.rgb(100, 100, 100));
        String unitDesc = art.unitDescription(type);
        JSONObject profile = unit.optJSONObject("commanderProfile");
        if (profile != null) {
            StringBuilder line = new StringBuilder();
            line.append("将风：").append(profile.optString("styleTag"))
                .append(" · 核实战功 ").append(profile.optInt("meritPoints"));
            JSONArray honors = profile.optJSONArray("honors");
            if (honors != null && honors.length() > 0) {
                line.append(" · 勋章：").append(honors.optString(0));
                if (honors.length() > 1) line.append(" 等").append(honors.length()).append("枚");
            }
            art.text(c, art.textLayout("font_text_1", unitDesc, 320), 4, 98, Color.DKGRAY);
            art.text(c, "font_text_1", line.toString(), 4, 138, Color.rgb(32, 62, 85));
        } else {
            art.text(c, art.textLayout("font_text_1", unitDesc, 320), 4, 100, Color.DKGRAY);
        }
    }
    private void centered(Canvas c, String font, String text, float x, float y, float width, int color)
        throws Exception {
        art.text(c, font, text, x + (width - art.textWidth(font, text)) / 2, y, color);
    }
    private void frame(Canvas c, float x, float y, float w, float h) throws Exception {
        art.uiBox(c, "common_lineframe_bold.png", new RectF(x, y, x + w, y + h), 3);
    }
    private void add(String label, int x, int y, int w, int h, boolean enabled, Drawing draw, Runnable action) {
        View view = new View(owner) {
            @Override protected void drawableStateChanged() { super.drawableStateChanged(); invalidate(); }
            @Override public CharSequence getAccessibilityClassName() {
                return action == null ? "android.view.View" : "android.widget.Button";
            }
            @Override protected void onDraw(Canvas canvas) {
                int saved = canvas.save();
                canvas.scale(scale, scale);
                try {
                    draw.draw(canvas);
                    if (action != null && (isPressed() || !isEnabled()))
                        canvas.drawColor(isEnabled() ? 0x44ffffff : 0x55000000);
                } catch (Exception error) {
                    android.util.Log.e("EW4Inspection", "Drawing failed", error);
                } finally { canvas.restoreToCount(saved); }
            }
        };
        view.setContentDescription(label);
        if (action != null) {
            controls.put(view, enabled);
            view.setEnabled(enabled);
            view.setOnClickListener(v -> action.run());
        }
        FrameLayout.LayoutParams bounds = new FrameLayout.LayoutParams(Math.round(w * scale), Math.round(h * scale));
        bounds.leftMargin = Math.round(x * scale);
        bounds.topMargin = Math.round(y * scale);
        panel.addView(view, bounds);
    }
    void busy(boolean value) {
        setCancelable(!value);
        controls.forEach((view, enabled) -> view.setEnabled(enabled && !value));
    }
    @Override public void show() {
        super.show();
        getWindow().setLayout(Math.round(width * scale), Math.round(height * scale));
    }
}
