package org.ew4.rebuild;


import android.app.Dialog;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

final class WorldDialogTheme {
    final Context context;
    final BattlefieldArt art;

    WorldDialogTheme(Context context, BattlefieldArt art) {
        this.context = context;
        this.art = art;
    }
    static final int COL_PANEL_TOP = 0xDE162230;
    static final int COL_PANEL_BOT = 0xE80D1622;
    static final int COL_GOLD = 0xFFC8A252;
    static final int COL_CREAM = 0xFFF5EBD2;

    // 100% Authentic EW4 Treasure / Item definitions synced with global_v05_types.hpp
    int dp(float v) {
        return Math.round(TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP, v, context.getResources().getDisplayMetrics()));
    }

    GradientDrawable panelBg(int topColor, int bottomColor, int strokeColor, float radiusDp, float strokeDp) {
        GradientDrawable gd = new GradientDrawable(
                GradientDrawable.Orientation.TOP_BOTTOM, new int[]{topColor, bottomColor});
        gd.setCornerRadius(dp(radiusDp));
        if (strokeDp > 0.0f) {
            gd.setStroke(Math.max(1, dp(strokeDp)), strokeColor);
        }
        return gd;
    }

    TextView styledPillButton(String text, int bgTop, int bgBot, int strokeCol, int textCol, float sp) {
        TextView tv = new TextView(context);
        tv.setText(text);
        tv.setTextColor(textCol);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        tv.setTypeface(Typeface.SANS_SERIF, Typeface.BOLD);
        tv.setGravity(Gravity.CENTER);
        tv.setPadding(dp(9), dp(5), dp(9), dp(5));
        tv.setBackground(panelBg(bgTop, bgBot, strokeCol, 6, 1.0f));
        return tv;
    }

    Drawable createArtBoxDrawable(final String spriteName, final int fallbackTop, final int fallbackBot) {
        return new Drawable() {
            private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
            private final RectF rf = new RectF();

            @Override
            public void draw(Canvas canvas) {
                Rect b = getBounds();
                rf.set(b);
                if (art != null) {
                    try {
                        art.uiBox(canvas, spriteName, rf, 20);
                        return;
                    } catch (Throwable ignored) {
                    }
                }
                p.setStyle(Paint.Style.FILL);
                p.setColor(fallbackTop);
                canvas.drawRoundRect(rf, dp(6), dp(6), p);
                p.setStyle(Paint.Style.STROKE);
                p.setStrokeWidth(dp(1.2f));
                p.setColor(COL_GOLD);
                canvas.drawRoundRect(rf, dp(6), dp(6), p);
            }

            @Override
            public void setAlpha(int alpha) {}

            @Override
            public void setColorFilter(android.graphics.ColorFilter colorFilter) {}

            @Override
            public int getOpacity() {
                return android.graphics.PixelFormat.TRANSLUCENT;
            }
        };
    }

    Dialog createEw4Dialog(String title, int widthDp, LinearLayout bodyOut) {
        final Dialog dlg = new Dialog(context);
        dlg.requestWindowFeature(Window.FEATURE_NO_TITLE);
        if (dlg.getWindow() != null) {
            dlg.getWindow().setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        }

        LinearLayout shell = new LinearLayout(context);
        shell.setOrientation(LinearLayout.VERTICAL);
        shell.setPadding(dp(16), dp(14), dp(16), dp(14));
        shell.setBackground(createArtBoxDrawable("form_back.png", 0xFA0E1B2B, 0xFA142538));

        LinearLayout top = new LinearLayout(context);
        top.setOrientation(LinearLayout.HORIZONTAL);
        top.setGravity(Gravity.CENTER_VERTICAL);
        top.setPadding(dp(6), dp(2), dp(6), dp(8));

        TextView titleTv = new TextView(context);
        titleTv.setText(title);
        titleTv.setTextColor(0xFF3A220E);
        titleTv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f);
        titleTv.setTypeface(Typeface.SERIF, Typeface.BOLD);
        top.addView(titleTv, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f));

        TextView closeTv = styledPillButton("关闭", 0xFF331B22, 0xFF201015, 0xAAC8A252, 0xFFF5E8D0, 11.0f);
        closeTv.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                dlg.dismiss();
            }
        });
        top.addView(closeTv);
        shell.addView(top);

        bodyOut.setOrientation(LinearLayout.VERTICAL);
        ScrollView sv = new ScrollView(context);
        sv.addView(bodyOut);
        int maxW = Math.min(dp(widthDp), (int) (context.getResources().getDisplayMetrics().widthPixels * 0.88f));
        int maxH = Math.min(dp(260), (int) (context.getResources().getDisplayMetrics().heightPixels * 0.70f));
        shell.addView(sv, new LinearLayout.LayoutParams(maxW, maxH));

        dlg.setContentView(shell);
        return dlg;
    }

    LinearLayout makeSubCard() {
        LinearLayout card = new LinearLayout(context);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(9), dp(7), dp(9), dp(7));
        card.setBackground(panelBg(0xD8132234, 0xD80D1825, 0x88B8964E, 6, 0.9f));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = dp(6);
        card.setLayoutParams(lp);
        return card;
    }

}
