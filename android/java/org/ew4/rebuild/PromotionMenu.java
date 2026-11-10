package org.ew4.rebuild;

import android.app.Dialog;
import android.content.Context;
import android.graphics.*;
import android.view.*;
import android.widget.FrameLayout;
import org.json.JSONArray;

/** Original upgrade artwork; prices, eligibility and bonuses come from C++. */
final class PromotionMenu extends Dialog {
    interface Purchase {
        void run(int kind);
    }
    private final BattlefieldArt art;
    private final JSONArray commander;
    private final float scale;
    private final String name;

    PromotionMenu(Context context, BattlefieldArt art, JSONArray commander, int medals, String name, float scale,
                  Purchase purchase) {
        super(context);
        this.art = art;
        this.commander = commander;
        this.name = name;
        this.scale = scale;
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        FrameLayout panel = new FrameLayout(context);
        panel.setContentDescription(name + " 晋升 军衔 " + commander.optInt(1) + " 爵位 " + commander.optInt(2) +
                                    " 勋章 " + medals);
        panel.addView(new View(context) {
            @Override
            protected void onDraw(Canvas canvas) {
                int saved = canvas.save();
                canvas.scale(scale, scale);
                try {
                    drawPanel(canvas);
                } catch (Exception error) {
                    android.util.Log.e("EW4Promotion", "Upgrade panel failed", error);
                    setContentDescription("晋升面板绘制失败 " + error.getMessage());
                } finally {
                    canvas.restoreToCount(saved);
                }
            }
        }, new FrameLayout.LayoutParams(-1, -1));
        String[] labels = {"晋升军衔", "晋升爵位", "满级晋升"};
        for (int kind = 0; kind < 3; kind++) {
            final int choice = kind, price = commander.optInt(8 + kind);
            if (price <= 0)
                continue;
            View button = new View(context) {
                private final Paint feedback = new Paint();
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
                    int saved = canvas.save();
                    canvas.scale(scale, scale);
                    try {
                        art.uiBox(canvas, choice == 2 ? "btn_common_green.png" : "btn_common_blue.png",
                                  new RectF(0, 0, 75, 30), 8);
                        art.uiNatural(canvas, "medals.png", 10, 6);
                        art.text(canvas, "font_char_2", Integer.toString(price), 25, 9,
                                 choice == 2 ? Color.DKGRAY : 0xffc8c8c8);
                        if (isPressed() || !isEnabled()) {
                            feedback.setColor(isEnabled() ? 0x55ffffff : 0x77000000);
                            canvas.drawRect(0, 0, 75, 30, feedback);
                        }
                    } catch (Exception error) {
                        android.util.Log.e("EW4Promotion", "Upgrade button failed", error);
                        setContentDescription("晋升按钮绘制失败 " + error.getMessage());
                    } finally {
                        canvas.restoreToCount(saved);
                    }
                }
            };
            button.setContentDescription(labels[kind] + " " + price + " 勋章");
            button.setClickable(true);
            button.setFocusable(true);
            button.setEnabled(commander.optInt(11) != 0 && medals >= price);
            button.setOnClickListener(v -> purchase.run(choice));
            put(panel, button, 242, 42 + kind * 50, 75, 30);
        }
        BattleHud.Icon close = new BattleHud.Icon(context, art, "button_close.png", "关闭晋升", "");
        close.setOnClickListener(v -> dismiss());
        put(panel, close, 4, 4, 23, 23);
        setContentView(panel);
        getWindow().setBackgroundDrawableResource(android.R.color.transparent);
    }

    private void put(FrameLayout panel, View view, int x, int y, int w, int h) {
        FrameLayout.LayoutParams bounds =
            new FrameLayout.LayoutParams(Math.round(w * scale), Math.round(h * scale));
        bounds.leftMargin = Math.round(x * scale);
        bounds.topMargin = Math.round(y * scale);
        panel.addView(view, bounds);
    }

    private void rank(Canvas c, int level, boolean noble, float x, float y) throws Exception {
        if (level > 0)
            art.uiNatural(c, (noble ? "class_" : "rank_") + level + ".png", x, y);
    }

    private void number(Canvas c, int value, int x, int y) throws Exception {
        String text = Integer.toString(value);
        art.text(c, "font_char_2", text, x + (35 - art.textWidth("font_char_2", text)) / 2, y, Color.DKGRAY);
    }

    private void drawPanel(Canvas c) throws Exception {
        art.uiBox(c, "form_back.png", new RectF(0, 0, 325, 185), 18);
        art.uiBox(c, "form_title.png", new RectF(0, 0, 325, 28), 12);
        String title = "升  级";
        art.text(c, "font_text_3", title, (325 - art.textWidth("font_text_3", title)) / 2, 8, Color.WHITE);
        art.portrait(c, commander.optInt(0), new RectF(5, 32, 83, 130));
        art.text(c, "font_text_2", name, 5 + Math.max(0, (78 - art.textWidth("font_text_2", name)) / 2), 133,
                 Color.DKGRAY);
        art.uiNatural(c, "pattern_stage_intro.png", 28, 148);
        for (int kind = 0; kind < 3; kind++) {
            int saved = c.save();
            c.translate(86, 33 + kind * 50);
            art.uiBox(c, "gray_board.png", new RectF(0, 0, 235, 47), 8);
            if (kind < 2) {
                int level = commander.optInt(1 + kind), max = kind == 0 ? 14 : 9;
                rank(c, level, kind == 1, 7, 10);
                rank(c, Math.min(max, level + 1), kind == 1, 100, 10);
                String marker = kind == 0 ? "marker_hp_dark.png" : "marker_recover_dark.png";
                art.uiNatural(c, marker, 40, 10);
                art.uiNatural(c, marker, 132, 10);
                number(c, commander.optInt(12 + kind * 2), 29, 25);
                number(c, commander.optInt(13 + kind * 2), 121, 25);
            } else {
                rank(c, 14, false, 5, 15);
                rank(c, 9, true, 35, 15);
                art.uiNatural(c, "marker_max_2.png", 100, 10);
            }
            int arrow = c.save();
            c.translate(90, 11);
            c.scale(-.6f, .6f);
            art.uiNatural(c, "arrow_reoganizion.png", 0, 0);
            c.restoreToCount(arrow);
            c.restoreToCount(saved);
        }
    }

    @Override
    public void show() {
        super.show();
        getWindow().setLayout(Math.round(325 * scale), Math.round(185 * scale));
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
                                                         View.SYSTEM_UI_FLAG_FULLSCREEN |
                                                         View.SYSTEM_UI_FLAG_HIDE_NAVIGATION);
    }
}
