package org.ew4.rebuild;

import android.app.Dialog;
import android.graphics.*;
import android.os.*;
import android.view.*;
import android.widget.FrameLayout;
import org.json.*;

/** Original result presentation; neither timer nor confirmation grants rewards. */
final class OutcomePresentation extends Dialog {
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final BattlefieldArt art;
    private final float scale;
    private final boolean victory;
    private final int width, height;
    private final Runnable complete;
    private final FrameLayout panel;
    private long elapsed, resumedAt;
    private boolean active, started, finished;
    private interface Drawing { void draw(Canvas canvas) throws Exception; }
    private final Runnable tick = new Runnable() {
        @Override public void run() {
            if (!active || !isShowing()) return;
            if (elapsedNow() >= 4700) {
                android.util.Log.i("EW4Outcome", "Victory complete elapsed=" + elapsedNow());
                finished = true;
                dismiss();
                complete.run();
                return;
            }
            panel.getChildAt(0).invalidate();
            handler.postDelayed(this, 16);
        }
    };

    OutcomePresentation(MainActivity owner, BattlefieldArt art, float scale,
                        int princess, String name, Runnable complete) throws JSONException {
        super(owner);
        this.art = art;
        this.scale = scale;
        this.complete = complete;
        victory = princess < 0;
        JSONObject form = art.outcomeForm(victory ? "form_victorytext" : "form_getgeneraltips");
        JSONObject attributes = form.getJSONObject("attributes");
        width = attributes.optInt("w", 640);
        height = attributes.optInt("h", 320);
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().setBackgroundDrawableResource(android.R.color.transparent);
        if (victory) getWindow().clearFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
        setCancelable(false);
        setCanceledOnTouchOutside(false);
        panel = new FrameLayout(owner);
        if (victory) {
            add("胜利横幅", 0, 0, width, height, c -> {
                // First map rendering can load many textures. Count visible presentation
                // time from this view's first draw, not from the dialog's creation.
                if (active && !started) {
                    started = true;
                    resumedAt = SystemClock.uptimeMillis();
                    android.util.Log.i("EW4Outcome", "Victory first draw");
                    handler.post(tick);
                }
                // Original 0x4ac00: sin(pi * elapsed / 4.5) * 300, capped by image alpha;
                // the scene advances after the timer passes -0.2 seconds.
                int alpha = Math.max(0, Math.min(255, (int)(Math.sin(Math.PI * elapsedNow() / 4500.0) * 300)));
                int layer = c.saveLayerAlpha(0, 0, width, height, alpha);
                art.uiImage(c, "board_victory.png", new RectF(0, 104, width, 211));
                art.naturalTexture(c, "tex_victory.png", (width - 351) / 2f, 130);
                c.restoreToCount(layer);
            }, null);
        } else {
            String title = art.outcomeText("princess");
            JSONArray profile = art.outcomeCommanderProfile(princess);
            add(title + " " + name, 0, 0, width, height, c -> {
                art.uiBox(c, "form_back.png", new RectF(0, 0, width, height), 18);
                art.uiBox(c, "form_title.png", new RectF(0, 0, width, 28), 12);
                centered(c, "font_text_3", title, 0, 7, width, Color.WHITE);
                art.portrait(c, princess, new RectF(36, 42, 114, 120));
                art.uiNatural(c, "general_nameboard.png", 36, 120);
                centered(c, "font_text_2", name, 36, 122, 78, Color.DKGRAY);
                for (int i = 0; i < 2; ++i)
                    if (profile.getInt(i) > 0)
                        art.uiImage(c, (i == 0 ? "rank_" : "class_") + profile.getInt(i) + ".png",
                                    new RectF(37, 43 + i * 22, 58, 64 + i * 22));
                art.uiImage(c, "common_boldline.png", new RectF(0, 153, width, 154));
                art.uiNatural(c, "pattern_gotgeneral.png", (width - 112) / 2f, 160);
            }, null);
            add("确认公主解锁", width - 31, height - 31, 31, 31,
                c -> art.uiNatural(c, "button_confrim.png", 0, 0), () -> {
                    if (finished) return;
                    finished = true;
                    dismiss();
                    complete.run();
                });
        }
        setContentView(panel);
    }
    private long elapsedNow() { return elapsed + (active && started ? SystemClock.uptimeMillis() - resumedAt : 0); }
    void foreground(boolean value) {
        if (!victory || active == value || finished) return;
        if (active && started) elapsed += SystemClock.uptimeMillis() - resumedAt;
        active = value;
        android.util.Log.i("EW4Outcome", "Victory foreground=" + value + " elapsed=" + elapsed);
        handler.removeCallbacks(tick);
        if (active && started) {
            resumedAt = SystemClock.uptimeMillis();
            handler.post(tick);
        }
    }
    private void centered(Canvas c, String font, String text, float x, float y, float w, int color) throws Exception {
        art.text(c, font, text, x + (w - art.textWidth(font, text)) / 2, y, color);
    }
    private void add(String label, int x, int y, int w, int h, Drawing draw, Runnable action) {
        View view = new View(getContext()) {
            @Override public CharSequence getAccessibilityClassName() {
                return action == null ? "android.view.View" : "android.widget.Button";
            }
            @Override protected void onDraw(Canvas c) {
                int saved = c.save();
                c.scale(scale, scale);
                try { draw.draw(c); }
                catch (Exception error) { android.util.Log.e("EW4Outcome", "Drawing failed", error); }
                finally { c.restoreToCount(saved); }
            }
        };
        view.setContentDescription(label);
        if (action != null) view.setOnClickListener(v -> action.run());
        FrameLayout.LayoutParams bounds = new FrameLayout.LayoutParams(Math.round(w * scale), Math.round(h * scale));
        bounds.leftMargin = Math.round(x * scale);
        bounds.topMargin = Math.round(y * scale);
        panel.addView(view, bounds);
    }
    @Override public void show() {
        super.show();
        getWindow().setLayout(Math.round(width * scale), Math.round(height * scale));
        foreground(true);
    }
    @Override public void dismiss() {
        foreground(false);
        handler.removeCallbacks(tick);
        super.dismiss();
    }
}
