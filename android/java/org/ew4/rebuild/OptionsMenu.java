package org.ew4.rebuild;

import android.app.Dialog;
import android.content.Context;
import android.graphics.*;
import android.view.*;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.FrameLayout;
import java.util.function.Consumer;

/** Original form_option coordinates. Preview is reversible; only the check button commits. */
final class OptionsMenu extends Dialog {
    interface Save {
        boolean apply(GameOptions options);
    }
    private interface Drawing {
        void draw(Canvas canvas) throws Exception;
    }
    private final BattlefieldArt art;
    private final float scale;
    private final FrameLayout panel;
    private final Consumer<GameOptions> preview;
    private final GameOptions original;
    private GameOptions draft;
    private boolean committed;
    private View grid, aiPolicy;
    private final View[] speeds = new View[5];

    OptionsMenu(Context context, BattlefieldArt art, float scale, GameOptions options,
                Consumer<GameOptions> preview, Save save) {
        super(context);
        this.art = art;
        this.scale = scale;
        this.preview = preview;
        original = draft = options;
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().setBackgroundDrawableResource(android.R.color.transparent);
        panel = new FrameLayout(context);
        add(null, 0, 0, 360, 293, c -> {
            art.uiBox(c, "form_back.png", new RectF(0, 0, 360, 293), 18);
            art.uiBox(c, "form_title.png", new RectF(0, 0, 360, 28), 12);
            centered(c, "font_text_3", "游戏设定", 0, 7, 360, Color.WHITE);
            centered(c, "font_text_2", "音乐", 32, 35, 120, Color.DKGRAY);
            centered(c, "font_text_2", "音效", 206, 35, 120, Color.DKGRAY);
            art.uiNatural(c, "volume_bar.png", 25, 68);
            art.uiNatural(c, "volume_bar.png", 202, 68);
            art.uiImage(c, "common_boldline.png", new RectF(5, 102, 355, 103));
            centered(c, "font_text_2", "游戏速度", 32, 123, 120, Color.DKGRAY);
            art.uiNatural(c, "speed_bar.png", 205, 124);
            art.uiImage(c, "common_boldline.png", new RectF(5, 160, 355, 161));
            centered(c, "font_text_2", "地图网格", 32, 180, 120, Color.DKGRAY);
            art.uiImage(c, "common_boldline.png", new RectF(5, 212, 355, 213));
            centered(c, "font_text_2", "电脑战术", 32, 226, 120, Color.DKGRAY);
        }, null);
        add("取消设置", 4, 3, 23, 23, c -> art.uiNatural(c, "button_close.png", 0, 0), this::dismiss);
        add("保存设置", 327, 0, 30, 30, c -> art.uiNatural(c, "button_ok_noshadow.png", 0, 0), () -> {
            if (save.apply(draft)) {
                committed = true;
                dismiss();
            }
        });
        slider(true, 41, 68);
        slider(false, 218, 68);
        for (int i = 0; i < 5; ++i) {
            final int speed = i + 1;
            speeds[i] = add("游戏速度 " + speed, 218 + i * 20, 125, 20, 15, c -> {
                if (draft.speed >= speed)
                    art.uiNatural(c, "speed_brick.png", 0, 0);
            }, () -> change(new GameOptions(draft.music, draft.sound, speed, draft.grid, draft.enhancedAi)));
        }
        grid = add("地图网格", 258, 180, 19, 19,
                   c -> art.uiNatural(c, draft.grid ? "grid_box_tick.png" : "grid_box.png", 0, 0),
                   () -> change(new GameOptions(draft.music, draft.sound, draft.speed, !draft.grid, draft.enhancedAi)));
        aiPolicy = add("电脑战术", 205, 217, 120, 35, c -> {
            art.uiBox(c, "btn_common_blue.png", new RectF(0, 3, 120, 32), 7);
            centered(c, "font_text_2", draft.enhancedAi ? "增强" : "经典", 0, 9, 120, Color.WHITE);
        }, () -> change(new GameOptions(draft.music, draft.sound, draft.speed, draft.grid, !draft.enhancedAi)));
        add("查看战斗规则", 94, 254, 172, 32, c -> {
            art.uiBox(c, "btn_common_blue.png", new RectF(0, 1, 172, 30), 7);
            centered(c, "font_text_2", "查看战斗规则", 0, 7, 172, Color.WHITE);
        }, () -> GameDialog.message(context, art, scale, "战役和征服规则",
            "点按目标正常进攻。步兵战术、机动、弹道分别让步兵、骑兵、炮兵可选求稳。长按目标查看范围，再长按返回战场确认求稳。"
            + "\\n求稳收窄伤害，均值保持。反击、城内恢复和旗帜支援照原版结算。", "返回设定", null, null));
        change(draft);
        setContentView(panel);
        setOnKeyListener((d, key, event) -> {
            if (key != KeyEvent.KEYCODE_BACK)
                return false;
            if (event.getAction() == KeyEvent.ACTION_UP)
                dismiss();
            return true;
        });
        setCanceledOnTouchOutside(false);
    }

    private void centered(Canvas c, String font, String text, float x, float y, float width, int color)
        throws Exception {
        art.text(c, font, text, x + (width - art.textWidth(font, text)) / 2, y, color);
    }

    private View add(String label, int x, int y, int w, int h, Drawing drawing, Runnable action) {
        View view = new View(getContext()) {
            @Override
            public CharSequence getAccessibilityClassName() {
                return action == null ? "android.view.View" : "android.widget.Button";
            }
            @Override
            protected void onDraw(Canvas c) {
                int saved = c.save();
                c.scale(scale, scale);
                try {
                    drawing.draw(c);
                } catch (Exception failure) {
                    android.util.Log.e("EW4Options", "Options drawing failed", failure);
                    setContentDescription("设置绘制失败 " + failure.getMessage());
                } finally {
                    c.restoreToCount(saved);
                }
            }
        };
        view.setContentDescription(label);
        if (action != null) {
            view.setFocusable(true);
            view.setOnClickListener(v -> action.run());
        }
        place(view, x, y, w, h);
        return view;
    }

    private void place(View view, int x, int y, int w, int h) {
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(Math.round(w * scale), Math.round(h * scale));
        lp.leftMargin = Math.round(x * scale);
        lp.topMargin = Math.round(y * scale);
        panel.addView(view, lp);
    }

    private void slider(boolean music, int x, int y) {
        View slider = new View(getContext()) {
            int value() { return music ? draft.music : draft.sound; }
            void update(int value) {
                value = Math.max(0, Math.min(100, value));
                change(music ? new GameOptions(value, draft.sound, draft.speed, draft.grid, draft.enhancedAi)
                             : new GameOptions(draft.music, value, draft.speed, draft.grid, draft.enhancedAi));
                setContentDescription((music ? "音乐音量 " : "音效音量 ") + value);
                invalidate();
            }
            private final Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
            private final RectF fillBar = new RectF();
            @Override
            protected void onDraw(Canvas c) {
                int saved = c.save();
                c.scale(scale, scale);
                try {
                    fillPaint.setStyle(Paint.Style.FILL);
                    fillPaint.setColor(0xffe0b958);
                    fillBar.set(-10f, 7.2f, Math.max(-8f, value() * .93f + 4f), 10.8f);
                    c.drawRoundRect(fillBar, 1.8f, 1.8f, fillPaint);
                    art.uiNatural(c, isPressed() ? "slider_press.png" : "slider_gray.png", value() * .93f, 0);
                } catch (Exception failure) {
                    android.util.Log.e("EW4Options", "Options drawing failed", failure);
                    setContentDescription("音量绘制失败 " + failure.getMessage());
                } finally {
                    c.restoreToCount(saved);
                }
            }
            @Override
            public boolean onTouchEvent(MotionEvent event) {
                if (event.getActionMasked() == MotionEvent.ACTION_DOWN ||
                    event.getActionMasked() == MotionEvent.ACTION_MOVE ||
                    event.getActionMasked() == MotionEvent.ACTION_UP) {
                    setPressed(event.getActionMasked() != MotionEvent.ACTION_UP);
                    update(Math.round((event.getX() / scale - 3.5f) / 93 * 100));
                    return true;
                }
                setPressed(false);
                return true;
            }
            @Override
            public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo node) {
                super.onInitializeAccessibilityNodeInfo(node);
                node.setClassName("android.widget.SeekBar");
                node.setRangeInfo(AccessibilityNodeInfo.RangeInfo.obtain(AccessibilityNodeInfo.RangeInfo.RANGE_TYPE_INT,
                                                                        0, 100, value()));
                node.addAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_SET_PROGRESS);
            }
            @Override
            public boolean performAccessibilityAction(int action, android.os.Bundle args) {
                if (action == AccessibilityNodeInfo.AccessibilityAction.ACTION_SET_PROGRESS.getId() && args != null) {
                    update(Math.round(args.getFloat(AccessibilityNodeInfo.ACTION_ARGUMENT_PROGRESS_VALUE)));
                    return true;
                }
                return super.performAccessibilityAction(action, args);
            }
        };
        slider.setContentDescription((music ? "音乐音量 " : "音效音量 ") + (music ? draft.music : draft.sound));
        slider.setFocusable(true);
        slider.setClickable(true);
        place(slider, x, y, 100, 18);
    }

    private void change(GameOptions next) {
        draft = next;
        if (grid != null)
            grid.setContentDescription("地图网格 " + (draft.grid ? "开启" : "关闭"));
        if (aiPolicy != null)
            aiPolicy.setContentDescription("电脑战术 " + (draft.enhancedAi ? "增强" : "经典"));
        for (int i = 0; i < speeds.length; ++i)
            if (speeds[i] != null)
                speeds[i].setSelected(draft.speed == i + 1);
        for (int i = 0; i < panel.getChildCount(); ++i)
            panel.getChildAt(i).invalidate();
        preview.accept(draft);
    }

    @Override
    public void dismiss() {
        if (!committed)
            preview.accept(original);
        super.dismiss();
    }

    @Override
    public void show() {
        super.show();
        getWindow().setLayout(Math.round(360 * scale), Math.round(293 * scale));
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
                                                         View.SYSTEM_UI_FLAG_FULLSCREEN |
                                                         View.SYSTEM_UI_FLAG_HIDE_NAVIGATION);
    }
}
