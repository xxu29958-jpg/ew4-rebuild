package org.ew4.rebuild;

import android.app.Dialog;
import android.graphics.*;
import android.view.*;
import android.widget.FrameLayout;
import java.util.ArrayList;
import java.util.function.IntConsumer;
import org.json.*;

/** SceneComplete's campaign and conquest branches observe a committed C++ result. */
final class CompletionMenu extends Dialog {
    private interface Drawing { void draw(Canvas canvas) throws Exception; }
    private final MainActivity owner;
    private final BattlefieldArt art;
    private final float scale;
    private final int width, height;
    private final FrameLayout panel;
    private final ArrayList<View> controls = new ArrayList<>();

    CompletionMenu(MainActivity owner, BattlefieldArt art, float scale, JSONObject state, String campaignName,
                       IntConsumer choose, Runnable confirm) throws JSONException {
        super(owner);
        this.owner = owner;
        this.art = art;
        this.scale = scale;
        JSONObject form = art.conquestResultForm().getJSONObject("attributes");
        width = form.getInt("w");
        height = form.getInt("h");
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().setBackgroundDrawableResource(android.R.color.transparent);
        setCancelable(false);
        setCanceledOnTouchOutside(false);
        panel = new FrameLayout(owner);
        JSONObject campaign = state.optJSONObject("campaignResult");
        if (campaign != null && campaign.has("completion")) {
            campaign(campaign.getJSONObject("completion"), campaignName, confirm);
            setContentView(panel);
            return;
        }
        JSONObject result = state.getJSONObject("conquestResult");
        int chosen = result.getInt("selected");
        boolean pending = chosen < 0;
        int score = pending ? 0 : Math.min(999, result.getInt(chosen == 2 ? "asia" : "normal"));
        String title = art.conquestResultText(pending ? "title_challenge"
            : score > 0 ? "title_conquest_victory" : "title_conquest_lost");
        String description = pending ? title + " " + art.conquestResultText("desc_challenge")
            : title + " 回合 " + result.getInt("round") + " 统治 " + score + " 年 获得 " +
                state.getJSONObject("battleReport").getInt("collectedMedals") + " 勋章";
        add(description, 0, 0, width, height, c -> {
            art.uiBox(c, "form_back.png", new RectF(0, 0, width, height), 18);
            art.uiBox(c, "form_title.png", new RectF(0, 0, width, 25), 12);
            centered(c, "font_text_3", title, 0, 6, width, Color.WHITE);
            art.uiImage(c, "common_boldline.png", new RectF(0, 135, width, 136));
            art.uiImage(c, "common_boldline.png", new RectF(0, 186, width, 187));
            if (pending) {
                art.texture(c, "conquest_asia.png", null, new RectF(2, 25, 345, 125));
                centered(c, "font_text_1", art.conquestResultText("desc_challenge"), 0, 120, width,
                         Color.rgb(80, 80, 80));
                art.uiNatural(c, "pattern_stage_intro.png", (width - 40) / 2f, 157);
            } else {
                String file = state.getJSONObject("battleReport").getString("file");
                if (chosen == 2)
                    art.texture(c, "button_conquest_asia.png", new Rect(6, 5, 234, 95), new RectF(8, 40, 236, 130));
                else
                    art.texture(c, art.conquestResultPicture(file), null, new RectF(8, 40, 229, 123));
                art.uiNatural(c, score <= 0 ? "button_rule_locked.png"
                    : chosen == 0 ? "button_rule_europa.png"
                    : chosen == 1 ? "button_rule_america.png" : "button_rule_asia.png", 237, 30);
                centered(c, "font_text_3", art.conquestResultText("text_rule"), 250, 140, 80, Color.rgb(80, 80, 80));
                art.text(c, "font_text_2", art.conquestResultText("text_year"), 297, 166, Color.rgb(80, 80, 80));
                int[] digits = {score / 100, score / 10 % 10, score % 10};
                for (int i = 0; i < 3; ++i)
                    if (i == 2 || score >= (i == 0 ? 100 : 10))
                        art.uiNatural(c, "rule_" + digits[i] + ".png", 237 + i * 20, 155);
                centered(c, "font_text_3", art.conquestResultText("text_round"), 18, 143, 80, Color.rgb(80, 80, 80));
                centered(c, "font_char_4", Integer.toString(result.getInt("round")), 18, 161, 80, Color.rgb(80, 80, 80));
                art.text(c, "font_text_2", art.conquestResultText("text_gain"), 125, 155, Color.rgb(80, 80, 80));
                art.uiNatural(c, "medals.png", 188, 153);
                art.text(c, "font_char_2", Integer.toString(state.getJSONObject("battleReport").getInt("collectedMedals")),
                         208, 156, Color.rgb(80, 80, 80));
                art.uiImage(c, "common_line_ver.png", new RectF(115, 137, 116, 185));
                art.uiImage(c, "common_line_ver.png", new RectF(231, 137, 232, 185));
            }
        }, null);
        if (pending) {
            String asia = art.conquestResultText("btn_chal_asia");
            String local = art.conquestResultText(result.getInt("source") == 0 ? "btn_chal_euro" : "btn_chal_amer");
            button(asia, "btn_common_green.png", 40, () -> { busy(true); choose.accept(1); });
            button(local, "btn_common_blue.png", 205, () -> { busy(true); choose.accept(0); });
        } else {
            add("确认征服结果", 317, 161, 31, 31,
                c -> art.uiNatural(c, "button_confrim.png", 0, 0), confirm);
        }
        setContentView(panel);
    }
    private void campaign(JSONObject award, String name, Runnable confirm) throws JSONException {
        String[] pictures = {"campaignend_fr.png", "campaignend_coalitiont.png", "campaignend_holyroma.png",
                             "campaignend_east.png", "campaignend_us.png", "campaignend_gb.png"};
        String picture = pictures[award.getInt("line")];
        String description = "战役线完成 " + name + " 奖励 " + award.getInt("medals") + " 勋章 " +
            award.getInt("badges") + " 徽章 " + award.getInt("refreshes") + " 次军校刷新";
        add(description, 0, 0, width, height, c -> {
            art.uiBox(c, "form_back.png", new RectF(0, 0, width, height), 18);
            art.uiBox(c, "form_title.png", new RectF(0, 0, width, 25), 12);
            centered(c, "font_text_3", "战役线完成 · " + name, 0, 6, width, Color.WHITE);
            art.uiImage(c, picture, new RectF(3, 26, width-3, 150));
            art.uiImage(c, "common_boldline.png", new RectF(0, 151, width, 152));
            art.text(c, "font_text_2", "奖励", 12, 165, Color.DKGRAY);
            String[] icons = {"medals.png", "badges.png", "button_refresh.png"};
            String[] keys = {"medals", "badges", "refreshes"};
            for (int i=0; i<3; ++i) {
                if (i == 2)
                    art.uiTinted(c, icons[i], new RectF(222, 160, 238, 177), Color.DKGRAY);
                else
                    art.uiNatural(c, icons[i], 70+i*76, 160);
                art.text(c, "font_char_3", Integer.toString(award.getInt(keys[i])), 96+i*76, 164, Color.DKGRAY);
            }
        }, null);
        add("确认战役线完成", width-31, height-31, 31, 31,
            c -> art.uiNatural(c, "button_confrim.png", 0, 0), confirm);
    }
    private void button(String label, String image, int x, Runnable action) {
        add(label, x, 142, 100, 35, c -> {
            art.uiBox(c, image, new RectF(0, 0, 100, 35), 7);
            centered(c, "font_text_3", label, 0, 10, 100, Color.WHITE);
        }, action);
    }
    private void centered(Canvas c, String font, String label, float x, float y, float w, int color) throws Exception {
        art.text(c, font, label, x + (w - art.textWidth(font, label)) / 2, y, color);
    }
    private void add(String label, int x, int y, int w, int h, Drawing draw, Runnable action) {
        View view = new View(owner) {
            @Override protected void drawableStateChanged() { super.drawableStateChanged(); invalidate(); }
            @Override public CharSequence getAccessibilityClassName() {
                return action == null ? "android.view.View" : "android.widget.Button";
            }
            @Override protected void onDraw(Canvas c) {
                int saved = c.save();
                c.scale(scale, scale);
                try {
                    draw.draw(c);
                    if (action != null && (isPressed() || !isEnabled()))
                        c.drawColor(isEnabled() ? 0x44ffffff : 0x55000000);
                } catch (Exception error) { android.util.Log.e("EW4Completion", "Drawing failed", error); }
                finally { c.restoreToCount(saved); }
            }
        };
        view.setContentDescription(label);
        if (action != null) {
            controls.add(view);
            view.setOnClickListener(v -> action.run());
        }
        FrameLayout.LayoutParams bounds = new FrameLayout.LayoutParams(Math.round(w * scale), Math.round(h * scale));
        bounds.leftMargin = Math.round(x * scale);
        bounds.topMargin = Math.round(y * scale);
        panel.addView(view, bounds);
    }
    void busy(boolean value) { for (View view : controls) view.setEnabled(!value); }
    @Override public void show() {
        super.show();
        getWindow().setLayout(Math.round(width * scale), Math.round(height * scale));
    }
}
