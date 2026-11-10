package org.ew4.rebuild;

import android.app.Dialog;
import android.graphics.*;
import android.view.*;
import android.widget.FrameLayout;
import java.util.function.IntConsumer;
import org.json.*;

/** Five original consumable rows remain inspectable even at zero quantity. */
final class BattleItemMenu extends Dialog {
    private final MainActivity owner;
    private final BattlefieldArt art;
    private final float scale;
    private final IntConsumer use;
    private final FrameLayout panel;
    private final View[] rows = new View[5];
    private View confirm;
    private JSONObject state;
    private int selected;
    private boolean busy;
    private interface Drawing {
        void draw(Canvas canvas) throws Exception;
    }
    BattleItemMenu(MainActivity owner, BattlefieldArt art, float scale, JSONObject state, IntConsumer use) {
        super(owner);
        this.owner = owner;
        this.art = art;
        this.scale = scale;
        this.state = state;
        this.use = use;
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().setBackgroundDrawableResource(android.R.color.transparent);
        panel = new FrameLayout(owner);
        add(null, 0, 0, 280, 175, c -> {
            art.uiBox(c, "form_back.png", new RectF(0, 0, 280, 175), 18);
            art.uiBox(c, "form_title.png", new RectF(0, 0, 280, 28), 12);
            art.text(c, "font_text_3", "使用物品", 110, 7, Color.WHITE);
            art.uiBox(c, "common_lineframe_bold.png", new RectF(2, 88, 277, 172), 3);
            JSONObject info = art.itemInfo(11 + selected);
            String name = info.optString("name");
            art.text(c, "font_text_2", name, (280 - art.textWidth("font_text_2", name)) / 2, 90,
                     Color.DKGRAY);
            art.text(c, art.textLayout("font_text_1", info.optString("description"), 269), 5, 107,
                     Color.DKGRAY);
        }, null);
        add("关闭使用物品", 4, 3, 23, 23,
            c
            -> art.uiNatural(c, "button_close.png", 0, 0),
            () -> owner.guided("winbtn_close", -1, this::dismiss))
            .setTag("tutorial:winbtn_close:-1");
        for (int i = 0; i < 5; ++i) {
            final int row = i;
            rows[i] = add("", 9 + i * 54, 35, 45, 45, c -> {
                art.uiImage(c, art.itemInfo(11 + row).getString("image"), new RectF(0, 0, 45, 45));
                art.text(c, "font_char_2", Integer.toString(offer(row).optInt(1)), 2, 32, Color.WHITE);
                if (row == selected)
                    art.uiBox(c, "item_selected_ex.png", new RectF(0, 0, 45, 45), 3);
            }, () -> owner.guided("lbox_item", row, () -> {
                selected = row;
                update(this.state, false);
            }));
            rows[i].setTag("tutorial:lbox_item:" + i);
        }
        confirm = add("确认使用物品", 247, 0, 30, 30,
                      c
                      -> art.uiNatural(c, "button_ok_noshadow.png", 0, 0),
                      () -> owner.guided("winbtn_ok", -1, () -> this.use.accept(11 + selected)));
        confirm.setTag("tutorial:winbtn_ok:-1");
        setContentView(panel);
        setCanceledOnTouchOutside(false);
        setCancelable(owner.tutorialState() == null);
        update(state, false);
    }
    private JSONArray offer(int row) {
        JSONArray offers = state.optJSONArray("itemOffers");
        return offers == null ? new JSONArray() : offers.optJSONArray(row);
    }
    void update(JSONObject snapshot, boolean busy) {
        this.state = snapshot;
        this.busy = busy;
        for (int i = 0; i < 5; ++i) {
            rows[i].setEnabled(!busy);
            try {
                rows[i].setContentDescription(art.itemInfo(11 + i).optString("name") + " 数量 " +
                                              offer(i).optInt(1));
            } catch (JSONException error) {
                throw new IllegalStateException(error);
            }
            rows[i].invalidate();
        }
        confirm.setEnabled(!busy && offer(selected).optInt(2) != 0);
        panel.getChildAt(0).invalidate();
    }
    private View add(String label, int x, int y, int w, int h, Drawing draw, Runnable action) {
        View view = new View(owner) {
            @Override
            protected void drawableStateChanged() {
                super.drawableStateChanged();
                invalidate();
            }
            @Override
            public CharSequence getAccessibilityClassName() {
                return action == null ? "android.view.View" : "android.widget.Button";
            }
            @Override
            protected void onDraw(Canvas c) {
                int saved = c.save();
                c.scale(scale, scale);
                try {
                    draw.draw(c);
                    if (action != null && (!isEnabled() || isPressed()))
                        c.drawColor(isEnabled() ? 0x55ffffff : 0x66000000);
                } catch (Exception e) {
                    android.util.Log.e("EW4Items", "Drawing failed", e);
                } finally {
                    c.restoreToCount(saved);
                }
            }
        };
        view.setContentDescription(label);
        if (action != null) {
            view.setClickable(true);
            view.setFocusable(true);
            view.setOnClickListener(v -> {
                if (!busy)
                    action.run();
            });
        }
        FrameLayout.LayoutParams bounds =
            new FrameLayout.LayoutParams(Math.round(w * scale), Math.round(h * scale));
        bounds.leftMargin = Math.round(x * scale);
        bounds.topMargin = Math.round(y * scale);
        panel.addView(view, bounds);
        return view;
    }
    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        return owner.tutorialIntercept(event) || super.dispatchTouchEvent(event);
    }
    @Override
    public void show() {
        super.show();
        getWindow().setLayout(Math.round(280 * scale), Math.round(175 * scale));
        owner.attachTutorial(this);
    }
}
