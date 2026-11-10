package org.ew4.rebuild;

import android.app.Dialog;
import android.content.Context;
import android.graphics.*;
import android.view.*;
import android.widget.FrameLayout;
import java.util.function.IntConsumer;
import org.json.*;

/** Original campaign upgrade layout; costs, levels and eligibility come from C++. */
final class TechnologyMenu extends Dialog {
    private interface Drawing {
        void draw(Canvas canvas) throws Exception;
    }
    private final BattlefieldArt art;
    private final float scale;
    private final int line;
    private final IntConsumer purchase;
    private JSONObject hq;
    private FrameLayout panel;
    private boolean busy;
    private int group, selected;
    private static final int[] START = {0, 6, 10, 14, 18}, COUNT = {6, 4, 4, 4, 4};
    private static final String[] ICON = {"infantry", "cavalry", "artillery", "ship", "fortress"};
    private static final String[] TITLE = {"步兵", "骑兵", "炮兵", "海军", "要塞"};

    TechnologyMenu(Context context, BattlefieldArt art, JSONObject snapshot, int line, float scale,
                   IntConsumer purchase) {
        super(context);
        this.art = art;
        this.line = line;
        this.scale = scale;
        this.purchase = purchase;
        hq = snapshot.optJSONObject("headquarters");
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().setBackgroundDrawableResource(android.R.color.transparent);
        setOnKeyListener((d, key, event) -> {
            if (key != KeyEvent.KEYCODE_BACK)
                return false;
            if (event.getAction() == KeyEvent.ACTION_UP && !busy)
                dismiss();
            return true;
        });
        render();
    }
    void update(JSONObject snapshot) {
        hq = snapshot.optJSONObject("headquarters");
        busy = false;
        render();
    }
    void setBusy(boolean next) {
        busy = next;
        render();
    }
    private JSONArray row(int type) throws JSONException {
        return hq.getJSONArray("technology").getJSONArray(line).getJSONArray(type);
    }
    private void text(Canvas c, String font, String value, float x, float y, float w, int color) throws Exception {
        art.text(c, font, value, x + Math.max(0, (w - art.textWidth(font, value)) / 2), y, color);
    }
    private void add(String label, int x, int y, int w, int h, boolean enabled, Drawing drawing, Runnable action) {
        View view = new View(getContext()) {
            @Override
            public CharSequence getAccessibilityClassName() {
                return action == null ? "android.view.View" : "android.widget.Button";
            }
            @Override
            protected void drawableStateChanged() {
                super.drawableStateChanged();
                invalidate();
            }
            @Override
            protected void onDraw(Canvas c) {
                int saved = c.save();
                c.scale(scale, scale);
                try {
                    drawing.draw(c);
                    if (action != null && (isPressed() || !isEnabled())) {
                        Paint p = new Paint();
                        p.setColor(isEnabled() ? 0x55ffffff : 0x66000000);
                        c.drawRect(0, 0, w, h, p);
                    }
                } catch (Exception e) {
                    android.util.Log.e("EW4Technology", "Technology drawing failed", e);
                    setContentDescription("科技绘制失败 " + e.getMessage());
                } finally {
                    c.restoreToCount(saved);
                }
            }
        };
        view.setContentDescription(label);
        view.setEnabled(enabled && !busy);
        if (action != null) {
            view.setClickable(true);
            view.setFocusable(true);
            view.setOnClickListener(v -> {
                if (!busy)
                    action.run();
            });
        }
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(Math.round(w * scale), Math.round(h * scale));
        lp.leftMargin = Math.round(x * scale);
        lp.topMargin = Math.round(y * scale);
        panel.addView(view, lp);
    }
    private void render() {
        panel = new FrameLayout(getContext());
        panel.setContentDescription("战役科技 星章 " + hq.optInt("stars"));
        add(null, 0, 0, 421, 265, true, c -> {
            art.uiBox(c, "form_back.png", new RectF(0, 0, 421, 265), 18);
            art.uiBox(c, "form_title.png", new RectF(0, 0, 421, 28), 12);
            text(c, "font_text_3", "升  级", 0, 7, 421, Color.WHITE);
            art.uiBox(c, "common_lineframe_bold.png", new RectF(3, 60, 303, 262), 3);
            art.uiImage(c, "upgrade_back.png", new RectF(3, 60, 52, 262));
        }, null);
        add("关闭科技升级", 4, 3, 23, 23, true, c -> art.uiNatural(c, "button_back.png", 0, 0), this::dismiss);
        for (int g = 0; g < 5; ++g) {
            final int tab = g;
            add(TITLE[g] + "科技", 4 + g * 50, 30, 49, 27, true,
                c
                -> {
                    art.uiNatural(c, group == tab ? "upgrade_tag_selected.png" : "upgrade_tag.png", 0, 0);
                    art.uiNatural(c, "upgrade_tag_" + ICON[tab] + (group == tab ? "_s" : "") + ".png", 12, 3);
                },
                () -> {
                    group = tab;
                    selected = START[tab];
                    render();
                });
        }
        try {
            for (int i = 0; i < COUNT[group]; ++i) {
                final int type = START[group] + i;
                final int level = row(type).getInt(0);
                final String name = art.technologyName(type);
                for (int rank = 0; rank < 4; ++rank) {
                    final int r = rank;
                    add("选择科技 " + name + " 等级 " + (level + 1) + " 查看LV" + (rank + 1), 3 + i * 50, 65 + (3 - rank) * 50, 50, 40,
                        true,
                        c
                        -> {
                            art.uiImage(c, art.technologyIcon(type), new RectF(3, 0, 47, 32));
                            if (r > level)
                                art.uiNatural(c, "button_upgrade_locked.png", 15, 8);
                            text(c, "font_char_1", "LV" + (r + 1), 0, 29, 50, Color.DKGRAY);
                            if (selected == type && r == Math.min(level + 1, 3))
                                art.uiImage(c, "button_upgrade_selbox.png", new RectF(0, 0, 50, 40));
                        },
                        () -> {
                            selected = type;
                            render();
                        });
                }
            }
            final JSONArray info = row(selected);
            final int level = info.getInt(0), price = info.getInt(1);
            add("科技 " + art.technologyName(selected) + " 当前等级 " + (level + 1) + " 所需星章 " + price, 305,
                30, 111, 160, true, c -> {
                    art.uiImage(c, "general_nameboard.png", new RectF(6, 56, 106, 80));
                    art.uiNatural(c, "stage_star.png", 20, 59);
                    art.text(c, "font_char_3", Integer.toString(hq.getInt("stars")), 45, 62, Color.WHITE);
                    text(c, "font_text_2", art.technologyName(selected), 2, 85, 109, Color.DKGRAY);
                    art.uiImage(c, art.technologyIcon(selected), new RectF(20, 110, 92, 160));
                }, null);
            add(null, 305, 190, 111, 25, true, c -> {
                text(c, "font_char_1", level < 0 ? "LOCK" : "LV" + (level + 1), 8, 3, 43, Color.DKGRAY);
                art.uiNatural(c, "arrow.png", 52, 6);
                text(c, "font_char_1", level == 3 ? "MAX" : "LV" + (level + 2), 63, 3, 45, Color.DKGRAY);
            }, null);
            add("升级 " + art.technologyName(selected) + " 消耗星章 " + Math.max(0, price), 320, 220, 83, 35,
                info.getInt(2) != 0, c -> {
                    art.uiImage(c, "btn_common_blue.png", new RectF(0, 0, 83, 35));
                    art.uiNatural(c, "stage_star.png", 15, 9);
                    text(c, "font_char_3", price < 0 ? "MAX" : Integer.toString(price), 35, 12, 38, Color.WHITE);
                }, () -> purchase.accept(selected));
        } catch (Exception e) {
            android.util.Log.e("EW4Technology", "Technology data failed", e);
            panel.setContentDescription("科技数据失败 " + e.getMessage());
        }
        setContentView(panel);
        getWindow().setLayout(Math.round(421 * scale), Math.round(265 * scale));
    }
    @Override
    public void show() {
        super.show();
        getWindow().setLayout(Math.round(421 * scale), Math.round(265 * scale));
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
                                                         View.SYSTEM_UI_FLAG_FULLSCREEN |
                                                         View.SYSTEM_UI_FLAG_HIDE_NAVIGATION);
    }
}
