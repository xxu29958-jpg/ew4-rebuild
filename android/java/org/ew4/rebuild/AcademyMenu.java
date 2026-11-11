package org.ew4.rebuild;

import android.app.Dialog;
import android.content.Context;
import android.graphics.*;
import android.view.*;
import android.widget.FrameLayout;
import java.util.function.IntConsumer;
import java.util.function.IntFunction;
import org.json.*;

/** Original academy artwork. Candidate generation and transactions belong to C++. */
final class AcademyMenu extends Dialog {
    interface Purchase { void run(int slot, int commander, int currency); }
    private interface Drawing { void draw(Canvas canvas) throws Exception; }
    private final BattlefieldArt art;
    private final JSONObject hq;
    private final JSONArray offers;
    private final int group;
    private final float scale;
    private final IntFunction<String> name;
    private final IntConsumer chooseGroup;
    private final Purchase purchase;
    private FrameLayout panel;
    private int selected = -1;

    AcademyMenu(Context context, BattlefieldArt art, JSONObject hq, int group, float scale,
                IntFunction<String> name, IntConsumer chooseGroup, Purchase purchase) {
        super(context);
        this.art = art;
        this.hq = hq;
        this.group = group;
        this.scale = scale;
        this.name = name;
        this.chooseGroup = chooseGroup;
        this.purchase = purchase;
        offers = hq.optJSONArray("academy").optJSONArray(group);
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        for (int i = 0; i < offers.length(); i++)
            if (offers.optJSONArray(i).optInt(0) >= 0) {
                selected = i;
                break;
            }
        render();
        getWindow().setBackgroundDrawableResource(android.R.color.transparent);
    }

    private void center(Canvas c, String font, String text, float x, float y, float width, int color)
        throws Exception {
        art.text(c, font, text, x + Math.max(0, (width - art.textWidth(font, text)) / 2), y, color);
    }

    private void surface(String label, int x, int y, int w, int h, boolean enabled, Drawing draw, Runnable action) {
        View view = new View(getContext()) {
            private final Paint feedback = new Paint();
            @Override public CharSequence getAccessibilityClassName() {
                return action == null ? "android.view.View" : "android.widget.Button";
            }
            @Override protected void drawableStateChanged() { super.drawableStateChanged(); invalidate(); }
            @Override protected void onDraw(Canvas c) {
                int saved = c.save();
                c.scale(scale, scale);
                try {
                    draw.draw(c);
                    if (action != null && (isPressed() || !isEnabled())) {
                        feedback.setColor(isEnabled() ? 0x55ffffff : 0x77000000);
                        c.drawRect(0, 0, w, h, feedback);
                    }
                } catch (Exception error) {
                    android.util.Log.e("EW4Academy", "Academy drawing failed", error);
                    setContentDescription("军校绘制失败 " + error.getMessage());
                } finally { c.restoreToCount(saved); }
            }
        };
        if (label != null) view.setContentDescription(label);
        if (action != null) {
            view.setClickable(true);
            view.setFocusable(true);
            view.setEnabled(enabled);
            view.setOnClickListener(v -> action.run());
        }
        FrameLayout.LayoutParams bounds = new FrameLayout.LayoutParams(Math.round(w * scale), Math.round(h * scale));
        bounds.leftMargin = Math.round(x * scale);
        bounds.topMargin = Math.round(y * scale);
        panel.addView(view, bounds);
    }

    private void render() {
        panel = new FrameLayout(getContext());
        int points = hq.optInt("refreshPoints");
        panel.setContentDescription("军校 勋章 " + hq.optInt("medals") + " 徽章 " + hq.optInt("badges") +
                                    " 刷新积分 " + points);
        surface(null, 0, 0, 640, 320, true, c -> {
            art.uiBox(c, "form_back.png", new RectF(0, 0, 640, 320), 18);
            art.uiBox(c, "form_title.png", new RectF(0, 0, 640, 23), 10);
            center(c, "font_text_4", "招募将领", 0, 3, 640, Color.WHITE);
            art.uiBox(c, "gray_board.png", new RectF(0, 93, 640, 245), 8);
            art.uiBox(c, "framebox_thin.png", new RectF(0, 93, 640, 245), 4);
            art.uiNatural(c, "medals.png", 450, 5);
            art.text(c, "font_char_2", Integer.toString(hq.optInt("medals")), 468, 6, Color.WHITE);
            art.uiNatural(c, "badges.png", 550, 5);
            art.text(c, "font_char_2", Integer.toString(hq.optInt("badges")), 568, 6, Color.WHITE);
            art.uiImage(c, "button_lottery_generals.png", new RectF(82 + group * 156, 36, 240 + group * 156, 94));
            art.uiNatural(c, "pattern_bg_bottom.png", 230, 303);
        }, null);
        surface("返回总部", 0, 0, 23, 23, true,
                c -> art.uiNatural(c, "button_back.png", 0, 0), this::dismiss);
        for (int g = 0; g < 3; ++g) {
            final int choice = g, count = 6 - 2 * g;
            surface("军校 " + count + " 人档", 87 + g * 156, 36, 152, 55, true,
                    c -> art.uiImage(c, "button_general_" + count + ".png", new RectF(0, 0, 152, 55)),
                    () -> chooseGroup.accept(choice));
        }
        int start = (640 - (offers.length() * 92 - 14)) / 2;
        for (int i = 0; i < offers.length(); ++i) {
            final int slot = i;
            JSONArray offer = offers.optJSONArray(i);
            int id = offer.optInt(0);
            if (id < 0) continue;
            String label = name.apply(id);
            surface("候选 " + label, start + i * 92, 110, 78, 98, true, c -> {
                art.portrait(c, id, new RectF(0, 0, 78, 78));
                art.uiNatural(c, "general_nameboard.png", 0, 78);
                if (selected == slot)
                    art.uiBox(c, "item_selected_ex.png", new RectF(0, 0, 78, 98), 4);
                center(c, "font_text_2", label, 0, 80, 78, Color.WHITE);
            }, () -> { selected = slot; render(); });
        }
        if (selected >= 0) {
            JSONArray offer = offers.optJSONArray(selected);
            int id = offer.optInt(0);
            for (int currency = 0; currency < 2; ++currency) {
                final int kind = currency, slot = selected, price = offer.optInt(1 + currency);
                if (price <= 0) continue;
                String coin = kind == 0 ? "勋章" : "徽章";
                surface("招募 " + name.apply(id) + " " + price + " " + coin,
                        260 + kind * 60, 210, 55, 32, offer.optInt(3 + kind) != 0, c -> {
                            art.uiBox(c, kind == 0 ? "btn_common_green.png" : "btn_common_red.png",
                                      new RectF(0, 0, 55, 32), 8);
                            art.uiNatural(c, kind == 0 ? "medals.png" : "badges.png", 5, 7);
                            center(c, "font_char_2", Integer.toString(price), 16, 10, 38, Color.DKGRAY);
                        }, () -> purchase.run(slot, id, kind));
            }
        }
        surface("刷新军校 剩余 " + points / 150 + " 次", 270, 257, 100, 40, points >= 150, c -> {
            art.uiBox(c, "btn_common_blue.png", new RectF(0, 0, 100, 40), 8);
            if (points >= 150) {
                for (int i = 0; i < points / 150; ++i)
                    art.uiNatural(c, "button_refresh.png", 15 + i * 28, 12);
            } else {
                art.uiBox(c, "gray_board.png", new RectF(10, 9, 90, 31), 4);
                center(c, "font_char_2", points * 100 / 150 + "%", 10, 14, 80, Color.DKGRAY);
            }
        }, () -> purchase.run(-1, -1, -1));
        setContentView(panel);
    }

    @Override public void show() {
        super.show();
        getWindow().setLayout(Math.round(640 * scale), Math.round(320 * scale));
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
                                                        View.SYSTEM_UI_FLAG_FULLSCREEN |
                                                        View.SYSTEM_UI_FLAG_HIDE_NAVIGATION);
    }
}
