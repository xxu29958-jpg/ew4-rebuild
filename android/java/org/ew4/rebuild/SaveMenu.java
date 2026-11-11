package org.ew4.rebuild;

import android.app.Dialog;
import android.content.Context;
import android.graphics.*;
import android.view.*;
import android.widget.FrameLayout;
import java.text.SimpleDateFormat;
import java.util.*;
import java.util.function.Consumer;
import java.util.function.Function;
import org.json.*;

/** Original form_save geometry/artwork; native records own availability and state. */
final class SaveMenu extends Dialog {
    private interface Drawing { void draw(Canvas canvas) throws Exception; }
    private final BattlefieldArt art;
    private final float scale;
    private final boolean saving;
    private final JSONObject form;
    private final Function<String, String> title;
    private final Consumer<JSONObject> choose;
    private final Runnable history;
    private final ArrayList<View> controls = new ArrayList<>();
    private FrameLayout panel;
    private final int width, height;

    SaveMenu(Context context, BattlefieldArt art, float scale, boolean saving, JSONObject data,
             Function<String, String> title, Consumer<JSONObject> choose, Runnable history) throws JSONException {
        super(context);
        this.art = art;
        this.scale = scale;
        this.saving = saving;
        this.title = title;
        this.choose = choose;
        this.history = history;
        form = art.selectionForm("form_save");
        width = form.getJSONObject("attributes").getInt("w");
        height = form.getJSONObject("attributes").getInt("h");
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().setBackgroundDrawableResource(android.R.color.transparent);
        setCanceledOnTouchOutside(false);
        update(data);
    }
    private JSONObject group(String id) throws JSONException {
        return form.getJSONObject("children").getJSONObject(id);
    }
    private JSONObject attributes(JSONObject node) throws JSONException { return node.getJSONObject("attributes"); }
    private RectF bounds(JSONObject a) {
        float x = (float)a.optDouble("x"), y = (float)a.optDouble("y");
        return new RectF(x, y, x + (float)a.optDouble("w"), y + (float)a.optDouble("h"));
    }
    private void centered(Canvas c, String font, String text, float y, float w, int color) throws Exception {
        art.text(c, font, text, (w - art.textWidth(font, text)) / 2, y, color);
    }
    void update(JSONObject data) throws JSONException {
        controls.clear();
        panel = new FrameLayout(getContext());
        panel.setContentDescription((data.getInt("mode") == 1 ? "战役" : "征服") + (saving ? "保存游戏" : "读取游戏"));
        add(new RectF(0, 0, width, height), "", c -> {
            art.uiBox(c, "form_back.png", new RectF(0, 0, width, height), 18);
            art.uiBox(c, "form_title.png", new RectF(0, 0, width, 23), 12);
            centered(c, "font_text_4", saving ? "保存游戏" : "读取游戏", 3, width, Color.WHITE);
        }, null, true);
        add(new RectF(0, 0, 23, 23), "关闭存档窗口",
            c -> art.uiNatural(c, "button_close.png", 0, 0), this::dismiss, true);
        JSONObject auto = group("group_autosave");
        add(bounds(attributes(auto)), "自动存档", c -> {
            for (String id : new String[]{"image_back1", "image_back2"}) {
                JSONObject a = attributes(auto.getJSONObject("children").getJSONObject(id));
                art.uiImage(c, a.getString("name"), bounds(a));
            }
            centered(c, "font_text_2", "自动保存", 24, 114, Color.DKGRAY);
            art.uiTinted(c, "common_pattern.png", new RectF(7, 23, 18, 35), Color.DKGRAY);
            art.uiTinted(c, "common_pattern.png", new RectF(96, 23, 107, 35), Color.DKGRAY);
            art.uiNatural(c, "pattern_stage_intro.png", 37, 165);
        }, null, true);
        JSONArray slots = data.getJSONArray("slots");
        SimpleDateFormat date = new SimpleDateFormat("yyyy/MM/dd", Locale.getDefault());
        SimpleDateFormat time = new SimpleDateFormat("HH:mm", Locale.getDefault());
        for (int i = 0; i < slots.length(); ++i) {
            JSONObject slot = slots.getJSONObject(i);
            int index = slot.getInt("index");
            boolean occupied = slot.optBoolean("occupied"), failed = slot.has("error");
            boolean enabled = !failed && (saving ? index != 0 : occupied);
            JSONObject node = group("group_save_" + index), a = attributes(node);
            RectF rectangle = bounds(a);
            String name = failed ? "无法读取" : occupied ? title.apply(slot.getString("file")) : "空";
            Date savedAt = new Date(slot.optLong("savedAt"));
            String description = (index == 0 ? "自动存档" : "槽 " + index) + " " + name;
            if (occupied) description += " 第 " + slot.getInt("round") + " 回合 " + date.format(savedAt) + " " + time.format(savedAt);
            if (slot.has("warning")) description += " " + slot.getString("warning");
            add(rectangle, description, c -> {
                art.uiImage(c, "general_nameboard.png", new RectF(0, 0, rectangle.width(), 23));
                art.uiBox(c, "common_lineframe_bold.png", new RectF(0, 0, rectangle.width(), rectangle.height()), 2);
                if (occupied) {
                    int saved = c.save();
                    c.clipRect(2, 1, 112, 22);
                    centered(c, "font_text_2", name, 7, 114, Color.WHITE);
                    c.restoreToCount(saved);
                    float y = index == 0 ? 30 : 25;
                    centered(c, "font_char_1", date.format(savedAt), y, 114, Color.DKGRAY);
                    centered(c, "font_char_1", time.format(savedAt), y + 11, 114, Color.DKGRAY);
                    if (!slot.optString("flag").isEmpty())
                        art.flag(c, slot.getString("flag"), new RectF(44, index == 0 ? 53 : 47, 70, index == 0 ? 68 : 62));
                } else centered(c, "font_text_2", name, 30, 114, Color.DKGRAY);
            }, null, true);
            RectF button = bounds(attributes(node.getJSONObject("children").getJSONObject("btn_ok_" + index)));
            button.offset(rectangle.left, rectangle.top);
            add(button, (saving ? "保存到槽 " : "读取槽 ") + index,
                c -> art.uiNatural(c, enabled ? "button_ok_noshadow.png" : "button_ok_gray_noshadow.png", 0, 0),
                () -> choose.accept(slot), enabled);
            if (failed) {
                // A damaged slot remains visible and explains the failure; it
                // cannot silently turn into an empty, overwriteable slot.
                add(new RectF(rectangle.left + 8, rectangle.top + 25, rectangle.right - 35, rectangle.top + 46),
                    "存档错误 " + slot.optString("error"), c -> {}, () -> choose.accept(slot), true);
            }
        }
        if (history != null)
            add(new RectF(width - 96, height + 4, width, height + 22), "历史战斗副本",
                c -> { art.uiBox(c, "form_title.png", new RectF(0, 0, 96, 18), 6);
                       centered(c, "font_text_2", "历史战斗副本", 4, 96, Color.WHITE); }, history, true);
        setContentView(panel);
    }
    private void add(RectF r, String description, Drawing drawing, Runnable action, boolean enabled) {
        View view = new View(getContext()) {
            @Override public CharSequence getAccessibilityClassName() {
                return action == null ? "android.view.View" : "android.widget.Button";
            }
            @Override protected void onDraw(Canvas c) {
                int saved = c.save(); c.scale(scale, scale);
                try { drawing.draw(c); }
                catch (Exception error) { android.util.Log.e("EW4SaveMenu", "Drawing failed", error); }
                finally { c.restoreToCount(saved); }
            }
        };
        view.setContentDescription(description);
        if (action != null) {
            view.setOnClickListener(v -> action.run());
            view.setEnabled(enabled);
            if (enabled) controls.add(view);
        }
        FrameLayout.LayoutParams p = new FrameLayout.LayoutParams(Math.round(r.width() * scale), Math.round(r.height() * scale));
        p.leftMargin = Math.round(r.left * scale); p.topMargin = Math.round(r.top * scale);
        panel.addView(view, p);
    }
    void busy(boolean value) {
        for (View view : controls) view.setEnabled(!value);
        setCancelable(!value);
    }
    @Override public void show() {
        super.show();
        getWindow().setLayout(Math.round(width * scale), Math.round((height + (history == null ? 0 : 24)) * scale));
        WindowManager.LayoutParams placement = getWindow().getAttributes();
        placement.y = history == null ? 0 : Math.round(12 * scale);
        getWindow().setAttributes(placement);
    }
}
