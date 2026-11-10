package org.ew4.rebuild;

import android.content.Context;
import android.graphics.*;
import android.view.*;
import android.widget.FrameLayout;
import java.util.*;
import org.json.*;

/** Original battle artwork with real Android controls and accessible action names. */
final class BattleHud extends FrameLayout {
    interface Actions {
        void run(String action);
    }
    private final BattlefieldArt art;
    private final Actions actions;
    private final Icon pause, next, start, headquarters, undo;
    private final ArrayList<Icon> dock = new ArrayList<>();
    private JSONObject state = new JSONObject();
    private float scale = 1;
    private String failure = "";
    private boolean aiPaused, animating;

    void setAnimating(boolean value) { animating = value; }

    void setPaused(boolean paused) {
        aiPaused = paused;
        invalidate();
    }

    BattleHud(Context context, BattlefieldArt art, Actions actions) {
        super(context);
        this.art = art;
        this.actions = actions;
        setWillNotDraw(false);
        pause = icon("button_pause.png", "暂停", "pause", "");
        next = icon("button_round.png", "结束回合", "结束回合", "");
        undo = icon("button_return.png", "撤销移动", "undo", "");
        start = icon("btn_common_blue.png", "选择关卡", "关卡", "选择关卡");
        headquarters = icon("btn_common_blue.png", "总部", "总部", "总部");
    }

    private Icon icon(String image, String label, String action, String text) {
        Icon icon = new Icon(getContext(), art, image, label, text);
        icon.setOnClickListener(v -> actions.run(action));
        addView(icon);
        return icon;
    }

    static String cardGroup(JSONArray card) {
        int id = card.optInt(0), army = card.optInt(1);
        if (id == 44)
            return "upgrade";
        if (id == 45)
            return "training";
        if (id == 46)
            return "ship";
        if (id >= 41)
            return "defense";
        if (id >= 37)
            return "fortress";
        return army < 6 ? "city" : army < 10 ? "stable" : army < 14 ? "factory" : "port";
    }

    void update(JSONObject data, int[] selected, boolean busy) {
        state = data;
        boolean battle = data.has("slot"), ai = data.optBoolean("ai"), locked = busy || animating;
        next.setVisibility(battle ? VISIBLE : GONE);
        undo.setVisibility(battle && data.optBoolean("undo") ? VISIBLE : GONE);
        undo.setEnabled(!locked && !ai);
        next.setEnabled(!locked && !ai && data.optInt("ended", -1) < 0 && data.optInt("prompt") == 0);
        start.setVisibility(battle ? GONE : VISIBLE);
        headquarters.setVisibility(battle ? GONE : VISIBLE);
        pause.setEnabled(!busy);
        start.setEnabled(!locked);
        headquarters.setEnabled(!locked);
        for (Icon icon : dock)
            removeView(icon);
        dock.clear();
        LinkedHashSet<String> groups = new LinkedHashSet<>();
        JSONArray cards = data.optJSONArray("cards");
        for (int i = 0; cards != null && i < cards.length(); i++)
            groups.add(cardGroup(cards.optJSONArray(i)));
        if (data.optJSONArray("tavern") != null && data.optJSONArray("tavern").length() > 0)
            groups.add("bar");
        if (data.optJSONArray("consumables") != null && data.optJSONArray("consumables").length() > 0)
            groups.add("item");
        if (selected != null && selected[4] >= 0) {
            groups.add("info");
            if (selected[2] == data.optInt("countryId"))
                groups.add("general");
        }
        String[][] definitions = {{"upgrade", "button_buildupgrade.png", "建筑升级"},
                                  {"defense", "button_builddefense.png", "修建设施"},
                                  {"fortress", "button_buildfortress.png", "修建要塞"},
                                  {"general", "button_generals.png", "将领"},
                                  {"training", "button_training.png", "训练"},
                                  {"factory", "button_factory.png", "招募炮兵"},
                                  {"stable", "button_stable.png", "招募骑兵"},
                                  {"city", "button_city.png", "招募步兵"},
                                  {"port", "button_dock.png", "招募舰船"},
                                  {"bar", "button_bar.png", "酒馆"},
                                  {"item", "button_items.png", "使用物品"},
                                  {"ship", "button_buyship.png", "运输船"},
                                  {"info", "button_info.png", "部队信息"}};
        for (String[] definition : definitions)
            if (groups.contains(definition[0])) {
                Icon icon = icon(definition[1], definition[2], definition[0], "");
                icon.setEnabled(!locked && !ai);
                dock.add(icon);
            }
        setContentDescription(battle ? "第 " + data.optInt("round") + " 回合 " + data.optString("country") +
                                           " 金币 " + data.optInt("money") + " 工业 " + data.optInt("industry") +
                                           " 粮食 " + data.optInt("food") + (ai ? " 敌军行动中" : " 玩家回合")
                                     : "选择关卡开始游戏");
        requestLayout();
        invalidate();
    }

    private void place(View child, float x, float y, float w, float h) {
        int left = Math.round(x), top = Math.round(y), width = Math.round(w), height = Math.round(h);
        child.measure(MeasureSpec.makeMeasureSpec(width, MeasureSpec.EXACTLY),
                      MeasureSpec.makeMeasureSpec(height, MeasureSpec.EXACTLY));
        child.layout(left, top, left + width, top + height);
    }

    @Override
    protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
        scale = Math.min(getWidth() / 480f, getHeight() / 320f);
        float side = 37 * scale;
        place(pause, getWidth() - side, 0, side, side);
        place(next, getWidth() - side, getHeight() - side, side, side);
        place(undo, 0, getHeight() - side, side, side);
        place(start, getWidth() / 2f - 80 * scale, getHeight() / 2f - 40 * scale, 160 * scale, 35 * scale);
        place(headquarters, getWidth() / 2f - 80 * scale, getHeight() / 2f + 10 * scale, 160 * scale, 35 * scale);
        float x = (getWidth() - dock.size() * 35 * scale) / 2;
        for (Icon icon : dock) {
            place(icon, x, getHeight() - 33 * scale, 33 * scale, 33 * scale);
            x += 35 * scale;
        }
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        if (!state.has("slot"))
            return;
        int saved = canvas.save();
        canvas.scale(scale, scale);
        try {
            art.uiBox(canvas, "board_resources.png", new RectF(0, 0, 165, 23), 10);
            String[] keys = {"money", "industry", "food"};
            for (String key : keys) {
                JSONObject image = art.hudElement("image_" + key), text = art.hudElement("text_" + key);
                int x = image.getInt("x"), y = image.getInt("y");
                art.uiImage(canvas, image.getString("name"), new RectF(x, y, x + 21, y + 21));
                art.text(canvas, "font_char_3", Integer.toString(state.optInt(key)), text.getInt("x"), 2,
                         Color.WHITE);
            }
            if (!dock.isEmpty()) {
                float width = dock.size() * 35, x = (getWidth() / scale - width) / 2;
                art.uiBox(canvas, "board_buttons.png",
                          new RectF(x - 7, getHeight() / scale - 11, x + width + 7, getHeight() / scale), 4);
            }
            if (state.optBoolean("ai")) {
                String text = state.optString("country") + (aiPaused ? "  暂停" : "  >>>");
                art.text(canvas, "font_text_2", text, getWidth() / scale - 140, getHeight() / scale - 23,
                         Color.WHITE);
            }
        } catch (Exception error) {
            if (failure.isEmpty()) {
                failure = error.toString();
                android.util.Log.e("EW4Hud", "HUD render failed", error);
                setContentDescription("界面绘制失败 " + failure);
            }
        } finally {
            canvas.restoreToCount(saved);
        }
    }

    static final class Icon extends View {
        final BattlefieldArt art;
        final String image, text;
        final Paint feedback = new Paint();
        Icon(Context context, BattlefieldArt art, String image, String label, String text) {
            super(context);
            this.art = art;
            this.image = image;
            this.text = text;
            setContentDescription(label);
            setFocusable(true);
            setClickable(true);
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
            super.onDraw(canvas);
            int saved = canvas.save();
            float scale = getHeight() /
                          (text.isEmpty()
                               ? (image.equals("button_pause.png") || image.equals("button_round.png") || image.equals("button_return.png") ? 37f : 33f)
                               : 35f);
            canvas.scale(scale, scale);
            RectF bounds = new RectF(0, 0, getWidth() / scale, getHeight() / scale);
            try {
                if (text.isEmpty())
                    art.uiImage(canvas, image, bounds);
                else {
                    art.uiBox(canvas, image, bounds, 8);
                    art.text(canvas, "font_text_3", text,
                             (bounds.width() - art.textWidth("font_text_3", text)) / 2, 10, Color.WHITE);
                }
                if (isPressed() || !isEnabled()) {
                    feedback.setColor(isEnabled() ? 0x55ffffff : 0x77000000);
                    canvas.drawRect(bounds, feedback);
                }
            } catch (Exception error) {
                feedback.setColor(Color.MAGENTA);
                canvas.drawRect(bounds, feedback);
                android.util.Log.e("EW4Hud", "Button render failed: " + image, error);
            } finally {
                canvas.restoreToCount(saved);
            }
        }
    }
}
