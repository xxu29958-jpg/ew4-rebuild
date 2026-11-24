package org.ew4.rebuild;

import android.app.Dialog;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.graphics.RectF;
import android.view.View;
import android.view.Window;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import java.util.function.IntConsumer;

/** Original message-box artwork for the independent game's notices and choices. */
final class GameDialog extends Dialog {
    private interface Drawing { void draw(Canvas canvas) throws Exception; }
    private final BattlefieldArt art;
    private final float scale;
    private final FrameLayout panel;
    private final int width, height;
    private View acceptButton;
    private static final int WIDTH = 300;

    private GameDialog(Context context, BattlefieldArt art, float scale, String title, int height) {
        this(context, art, scale, title, WIDTH, height);
    }

    private GameDialog(Context context, BattlefieldArt art, float scale, String title, int width, int height) {
        super(context);
        this.art = art;
        this.scale = scale;
        this.width = width;
        this.height = height;
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().setBackgroundDrawableResource(android.R.color.transparent);
        setCanceledOnTouchOutside(false);
        panel = new FrameLayout(context);
        panel.setContentDescription(title);
        place(surface(null, c -> {
            chrome.panel(c, 0, 0, width, height, true);
            chrome.panel(c, 1, 1, width - 2, 27, false);
            float titleWidth = art.textWidth("font_text_3", title);
            // Keep long historical titles inside the original title ornaments.
            float titleScale = Math.min(1, (width - 90f) / Math.max(1, titleWidth));
            int saved = c.save();
            c.translate((width - titleWidth * titleScale) / 2, 7);
            c.scale(titleScale, titleScale);
            art.text(c, "font_text_3", title, 0, 0, Color.WHITE);
            c.restoreToCount(saved);
        }), 0, 0, width, height);
        setContentView(panel);
    }

    static GameDialog message(Context context, BattlefieldArt art, float scale, String title,
                              String message, String accept, Runnable action, String cancel) {
        return message(context, art, scale, title, message, accept, action, cancel, null);
    }

    static GameDialog message(Context context, BattlefieldArt art, float scale, String title,
                              String message, String accept, Runnable action, String cancel,
                              Runnable cancelAction) {
        TextPaint ink=new TextPaint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
        ink.setColor(0xff313b39);
        ink.setTypeface(Typeface.create("sans-serif",Typeface.NORMAL));
        ink.setTextSize(13);
        StaticLayout text=StaticLayout.Builder.obtain(message,0,message.length(),ink,252)
                .setAlignment(Layout.Alignment.ALIGN_NORMAL).setIncludePad(false)
                .setLineSpacing(2f,1f).build();
        int textHeight=text.getHeight();
        int bodyHeight = Math.max(40, Math.min(150, textHeight));
        int height = 110 + bodyHeight;
        GameDialog dialog = new GameDialog(context, art, scale, title, height);
        View content = dialog.surface(message, text::draw);
        ScrollView scroll = new ScrollView(context);
        scroll.setFillViewport(true);
        scroll.addView(content, new ScrollView.LayoutParams(-1, dialog.pixels(Math.max(bodyHeight, textHeight))));
        dialog.place(scroll, 24, 40, 252, bodyHeight);
        // form_messagebox: 300x150, confirm/cancel at (50,100)/(175,100).
        int buttonWidth = accept.length() > 5 || cancel != null && cancel.length() > 5 ? 115 : 75;
        dialog.acceptButton = dialog.button(accept, cancel == null ? (WIDTH - buttonWidth) / 2 : 50 - (buttonWidth - 75) / 2,
                      height - 50, buttonWidth, action);
        if (cancel != null)
            dialog.button(cancel, 175 - (buttonWidth - 75) / 2, height - 50, buttonWidth, cancelAction);
        dialog.show();
        return dialog;
    }

    static void development(android.app.Activity host, BattlefieldArt art, float scale, org.json.JSONArray routes,
                            String[] effects, IntConsumer choose) {
        int rowHeight=44, height=74+routes.length()*rowHeight;
        View screen=host.getWindow().getDecorView();
        float fit=Math.min(scale,Math.min((screen.getWidth()-12f)/WIDTH,(screen.getHeight()-12f)/height));
        GameDialog dialog=new GameDialog(host,art,fit,"国家发展",height);
        for (int i=0;i<routes.length();i++) {
            final int index=i;
            org.json.JSONArray route=routes.optJSONArray(i);
            String effect=effects[route.optInt(0)];
            int level=route.optInt(4);
            boolean capped=level>=route.optInt(7);
            String title=route.optString(3)+"   "+level+(capped ? " 级" : " → "+(level+1)+" 级");
            String price=capped ? "已满级" : "金 "+route.optInt(5)+"   工 "+route.optInt(6);
            View row=dialog.surface(route.optString(1)+"　"+effect,c -> {
                int ink=route.optInt(2)==0 ? 0xff655e52 : FieldChrome.INK;
                dialog.chrome.text(c,title,4,15,12,ink,false);
                TextPaint cost=new TextPaint(Paint.ANTI_ALIAS_FLAG);
                cost.setTextSize(12);cost.setColor(ink);cost.setTextAlign(Paint.Align.RIGHT);
                c.drawText(price,272,15,cost);
                dialog.chrome.text(c,effect,4,33,10.8f,FieldChrome.INK,false);
                cost.setColor(0xffb5a684);c.drawLine(3,43,273,43,cost);
            });
            row.setFocusable(true);
            row.setOnClickListener(v->{dialog.dismiss(); choose.accept(index);});
            dialog.place(row,12,31+i*rowHeight,276,rowHeight);
        }
        dialog.button("返回",(WIDTH-75)/2,height-36,75,null);
        dialog.show();
    }

    static GameDialog choices(Context context, BattlefieldArt art, float scale, String title,
                              String[] labels, IntConsumer action) {
        return choices(context,art,scale,title,labels,null,action);
    }

    static GameDialog choices(Context context, BattlefieldArt art, float scale, String title,
                              String[] labels, String[] terms, IntConsumer action) {
        int bodyHeight = Math.min(190, Math.max(38, labels.length * 38));
        GameDialog dialog = new GameDialog(context, art, scale, title, 80 + bodyHeight);
        LinearLayout rows = new LinearLayout(context);
        rows.setOrientation(LinearLayout.VERTICAL);
        for (int i = 0; i < labels.length; i++) {
            final int index = i;
            String label = labels[i];
            float[] text = art.textLayout("font_text_2", label, 256);
            int textHeight = (int)Math.ceil(text[1] * 15 + 3);
            int rowHeight = Math.max(38, textHeight + 14);
            View row = dialog.surface(label, c -> {
                art.text(c, text, 10, (rowHeight - textHeight) / 2, Color.DKGRAY);
                art.uiImage(c, "common_line_hor.png", new RectF(0, rowHeight - 1, 276, rowHeight));
            });
            row.setFocusable(true);
            row.setOnClickListener(v -> {
                dialog.dismiss();
                action.accept(index);
            });
            rows.addView(row, new LinearLayout.LayoutParams(-1, dialog.pixels(rowHeight)));
        }
        ScrollView scroll = new ScrollView(context);
        scroll.addView(rows);
        int searchHeight = terms == null ? 0 : 32;
        dialog.place(scroll,12,32+searchHeight,276,bodyHeight-searchHeight);
        if (terms != null) {
            android.widget.EditText search = new android.widget.EditText(context);
            search.setSingleLine(true);
            search.setHint("搜索城名或地块编号");
            search.setContentDescription("搜索城名或地块编号");
            search.setTextColor(Color.DKGRAY);
            search.setHintTextColor(0xff675d4a);
            search.setTextSize(android.util.TypedValue.COMPLEX_UNIT_PX,dialog.pixels(13));
            search.setImeOptions(android.view.inputmethod.EditorInfo.IME_ACTION_DONE
                    | android.view.inputmethod.EditorInfo.IME_FLAG_NO_EXTRACT_UI);
            search.addTextChangedListener(new android.text.TextWatcher() {
                public void beforeTextChanged(CharSequence s,int start,int count,int after) {}
                public void afterTextChanged(android.text.Editable s) {}
                public void onTextChanged(CharSequence s,int start,int before,int count) {
                    String query = s.toString().trim();
                    for (int i=0; i<terms.length; i++)
                        rows.getChildAt(i).setVisibility(terms[i].contains(query) ? View.VISIBLE : View.GONE);
                    scroll.scrollTo(0,0);
                }
            });
            dialog.panel.setFocusableInTouchMode(true);
            dialog.panel.requestFocus();
            dialog.place(search,18,30,264,searchHeight);
            dialog.getWindow().setSoftInputMode(android.view.WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_HIDDEN);
        }
        dialog.button("返回", 112, bodyHeight + 40, 75, null);
        dialog.show();
        return dialog;
    }

    private static String extractTag(String raw, String prefix, String endMarker) {
        if (raw == null) return "";
        int i = raw.indexOf(prefix);
        if (i < 0) return "";
        int start = i + prefix.length();
        int end = raw.indexOf(endMarker, start);
        return end < 0 ? "" : raw.substring(start, end);
    }

    static GameDialog combatPreview(Context context, BattlefieldArt art, float scale,
                                    int[] attacker, int[] defender,
                                    String attackerNation, String defenderNation,
                                    int[] forecast, String rawMessage, boolean world,
                                    Runnable attackAction, Runnable steadyAction) {
        int dlgW = 292, dlgH = 166;
        GameDialog dialog = new GameDialog(context, art, scale, "交战详情", dlgW, dlgH);
        dialog.setCanceledOnTouchOutside(true);
        int expDmg = forecast != null && forecast.length > 0 ? forecast[0] : 0;
        int estLoss = forecast != null && forecast.length > 1 ? forecast[1] : 0;
        int killPct = forecast != null && forecast.length > 2 ? forecast[2] : 0;
        int trenchDrop = forecast != null && forecast.length > 4 ? forecast[4] : 0;
        int cityDrop = forecast != null && forecast.length > 5 ? forecast[5] : 0;
        boolean breachesTier = forecast != null && forecast.length > 7 && forecast[7] != 0;

        String dmgRange = extractTag(rawMessage, "区间 ", "）");
        String cityDef = extractTag(rawMessage, "敌城防减伤 ", "%");
        String trenchDef = extractTag(rawMessage, "敌工事减伤 ", "%");
        boolean willCounter = rawMessage != null && (rawMessage.contains("守军会反击") || estLoss > 0);
        boolean flank = rawMessage != null && rawMessage.contains("双翼夹击");

        java.util.ArrayList<String> mods = new java.util.ArrayList<String>();
        if (!cityDef.isEmpty()) mods.add("敌城防减伤 " + cityDef + "%");
        if (!trenchDef.isEmpty()) mods.add("敌工事减伤 " + trenchDef + "%");
        if (flank) mods.add("双翼夹击加成");
        if (breachesTier) mods.add("击穿防御档位");

        View body = dialog.surface(rawMessage, c -> {
            Paint p = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG | Paint.LINEAR_TEXT_FLAG);
            p.setTypeface(FieldTypography.SANS_BOLD);
            p.setFontFeatureSettings("tnum");

            // Top-right counterattack badge
            String modeTag = willCounter ? "守军反击" : "免受反击";
            int tagBg = willCounter ? 0xff6e3b18 : 0xff1c5437;
            int tagRim = willCounter ? 0xffffbe76 : 0xff82e4a2;
            p.setStyle(Paint.Style.FILL);
            p.setColor(tagBg);
            c.drawRoundRect(dlgW - 64f, 6f, dlgW - 8f, 22f, 3f, 3f, p);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(0.85f);
            p.setColor(tagRim);
            c.drawRoundRect(dlgW - 64f, 6f, dlgW - 8f, 22f, 3f, 3f, p);
            p.setStyle(Paint.Style.FILL);
            p.setTextAlign(Paint.Align.CENTER);
            p.setTextSize(8.8f);
            p.setColor(0xfffff4da);
            c.drawText(modeTag, dlgW - 36f, 17.2f, p);

            // Left Card (Attacker) & Right Card (Defender)
            dialog.chrome.panel(c, 10, 32, 132, 66, false);
            dialog.chrome.panel(c, 150, 32, 132, 66, false);

            // Attacker Column
            if (!attackerNation.isEmpty()) art.flag(c, attackerNation, new RectF(16, 37.5f, 29, 46f));
            dialog.chrome.text(c, "我方攻击", 33f, 45f, 8.8f, FieldChrome.BRASS, false);
            int atkHp = attacker != null ? Math.max(0, attacker[5]) : 100;
            int atkMax = attacker != null ? Math.max(1, attacker[6]) : 100;
            int postAtk = Math.max(0, atkHp - estLoss);

            String mainDmg = expDmg > 0 ? ("预计杀伤  -" + expDmg) : ("设施破坏  -" + Math.max(cityDrop, trenchDrop) + "%");
            dialog.chrome.text(c, mainDmg, 16f, 59.5f, 9.8f, 0xffffe082, false);
            String rangeLine = !dmgRange.isEmpty() ? ("波动区间  " + dmgRange.replace("-", " ~ ")) : "直接火力打击";
            dialog.chrome.text(c, rangeLine, 16f, 71.5f, 8.1f, 0xffd2dfe6, false);
            String lossLine = estLoss > 0
                    ? ("承受反击  -" + estLoss + "  (" + atkHp + "→" + postAtk + ")")
                    : ("我方战损  0  (免受反击)");
            dialog.chrome.text(c, lossLine, 16f, 82.8f, 8.0f, estLoss > 0 ? 0xffff9e8c : 0xff85eba6, false);

            p.setStyle(Paint.Style.FILL);
            p.setColor(0xff0b1319);
            c.drawRoundRect(16f, 88f, 136f, 93.5f, 2f, 2f, p);
            float atkPreF = Math.min(1f, atkHp / (float) atkMax);
            float atkPostF = Math.min(atkPreF, postAtk / (float) atkMax);
            p.setColor(0xffcf463a);
            c.drawRoundRect(16f, 88f, 16f + 120f * atkPreF, 93.5f, 2f, 2f, p);
            p.setColor(0xff4cc476);
            c.drawRoundRect(16f, 88f, 16f + 120f * atkPostF, 93.5f, 2f, 2f, p);

            // Defender Column
            boolean hasUnit = defender != null && defender[4] >= 0;
            if (!defenderNation.isEmpty()) art.flag(c, defenderNation, new RectF(156, 37.5f, 169, 46f));
            dialog.chrome.text(c, hasUnit ? "敌方守军" : "敌方设防", 173f, 45f, 8.8f, FieldChrome.BRASS, false);

            int defHp = hasUnit ? Math.max(0, defender[5])
                    : Math.max(0, defender != null && defender.length > 32 ? defender[32] : 100);
            int defMax = hasUnit ? Math.max(1, defender[6]) : 100;
            int defDrop = hasUnit ? expDmg : Math.max(cityDrop, trenchDrop);
            int postDef = Math.max(0, defHp - defDrop);

            String defMain = hasUnit
                    ? ("守军兵力  " + defHp + " → " + postDef)
                    : ("设防完整  " + defHp + "% → " + postDef + "%");
            dialog.chrome.text(c, defMain, 156f, 59.5f, 9.8f, FieldChrome.PAPER, false);

            String killLine = killPct > 0
                    ? ("歼灭概率  " + killPct + "%")
                    : (hasUnit ? ("编制上限  " + defMax) : "据点耐久损耗");
            dialog.chrome.text(c, killLine, 156f, 71.5f, 8.1f, killPct >= 50 ? 0xffffd77a : 0xffd2dfe6, false);

            String wearLine;
            int wearCol = 0xffffcf78;
            if (cityDrop > 0 && trenchDrop > 0) {
                wearLine = "削减城防 -" + cityDrop + "% · 工事 -" + trenchDrop + "%";
            } else if (cityDrop > 0) {
                wearLine = "削减城防耐久  -" + cityDrop + "%";
            } else if (trenchDrop > 0) {
                wearLine = "削减工事耐久  -" + trenchDrop + "%";
            } else {
                wearLine = "无附带城防工事损耗";
                wearCol = 0xff9fb0ba;
            }
            dialog.chrome.text(c, wearLine, 156f, 82.8f, 8.0f, wearCol, false);

            p.setColor(0xff0b1319);
            c.drawRoundRect(156f, 88f, 276f, 93.5f, 2f, 2f, p);
            float defPreF = Math.min(1f, defHp / (float) defMax);
            float defPostF = Math.min(defPreF, postDef / (float) defMax);
            p.setColor(0xffcf463a);
            c.drawRoundRect(156f, 88f, 156f + 120f * defPreF, 93.5f, 2f, 2f, p);
            p.setColor(0xff4cc476);
            c.drawRoundRect(156f, 88f, 156f + 120f * defPostF, 93.5f, 2f, 2f, p);

            // Causal Modifiers Strip
            dialog.chrome.panel(c, 10, 102, dlgW - 20, 22, true);
            if (mods.isEmpty()) {
                dialog.chrome.text(c, "修正要素：正面火力交战 · 无城防与野战工事减免", 16f, 116.2f, 8.2f, FieldChrome.INK, false);
            } else {
                float px = 15f, py = 105.5f;
                p.setTextSize(8.0f);
                p.setTextAlign(Paint.Align.CENTER);
                for (String tag : mods) {
                    float pw = p.measureText(tag) + 9f;
                    if (px + pw > dlgW - 14f) break;
                    boolean bonus = tag.contains("夹击") || tag.contains("击穿");
                    p.setStyle(Paint.Style.FILL);
                    p.setColor(bonus ? 0xff1e4d34 : 0xff263e52);
                    c.drawRoundRect(px, py, px + pw, py + 15f, 2.5f, 2.5f, p);
                    p.setStyle(Paint.Style.STROKE);
                    p.setStrokeWidth(0.75f);
                    p.setColor(bonus ? 0xff7bd699 : FieldChrome.BRASS);
                    c.drawRoundRect(px, py, px + pw, py + 15f, 2.5f, 2.5f, p);
                    p.setStyle(Paint.Style.FILL);
                    p.setColor(FieldChrome.PAPER);
                    c.drawText(tag, px + pw * 0.5f, py + 10.6f, p);
                    px += pw + 4.5f;
                }
            }
        });
        dialog.place(body, 0, 0, dlgW, dlgH - 38);
        if (steadyAction != null) {
            dialog.button("发起攻击", "btn_common_red.png", 12, dlgH - 34, 84, 28, attackAction);
            dialog.button("求稳攻击", "btn_common_green.png", 104, dlgH - 34, 84, 28, steadyAction);
            dialog.acceptButton = dialog.button("关闭", "btn_common_blue.png", 196, dlgH - 34, 84, 28, null);
            dialog.onLongAccept("关闭，长按求稳攻击", steadyAction);
        } else {
            dialog.button("发起攻击", "btn_common_red.png", 34, dlgH - 34, 104, 28, attackAction);
            dialog.acceptButton = dialog.button("关闭", "btn_common_blue.png", 154, dlgH - 34, 104, 28, null);
        }
        dialog.show();
        return dialog;
    }

    private final FieldChrome chrome=new FieldChrome();

    private int pixels(float value) { return Math.round(value * scale); }

    private View surface(String label, Drawing drawing) {
        View view = new View(getContext()) {
            @Override public CharSequence getAccessibilityClassName() {
                return isClickable() ? "android.widget.Button" : "android.view.View";
            }
            @Override protected void onDraw(Canvas canvas) {
                int saved = canvas.save();
                canvas.scale(scale, scale);
                try {
                    drawing.draw(canvas);
                } catch (Exception failure) {
                    android.util.Log.e("EW4Dialog", "Dialog drawing failed", failure);
                    setContentDescription("窗口绘制失败 " + failure.getMessage());
                } finally {
                    canvas.restoreToCount(saved);
                }
            }
        };
        view.setContentDescription(label);
        return view;
    }

    private void place(View view, int x, int y, int width, int height) {
        FrameLayout.LayoutParams layout = new FrameLayout.LayoutParams(pixels(width), pixels(height));
        layout.leftMargin = pixels(x);
        layout.topMargin = pixels(y);
        panel.addView(view, layout);
    }

    void onLongAccept(String description, Runnable action) {
        acceptButton.setContentDescription(description);
        acceptButton.setOnLongClickListener(view -> {
            dismiss();
            action.run();
            return true;
        });
    }

    private View button(String label, int x, int y, int width, Runnable action) {
        return button(label, "btn_common_blue.png", x, y, width, 30, action);
    }

    private View button(String label, String boxStyle, int x, int y, int width, int height, Runnable action) {
        BattleHud.Icon button = new BattleHud.Icon(getContext(), art, boxStyle, label, label);
        button.setOnClickListener(v -> {
            dismiss();
            if (action != null) action.run();
        });
        place(button, x, y, width, height);
        return button;
    }

    @Override public void show() {
        super.show();
        getWindow().setLayout(pixels(width), pixels(height));
        getWindow().getDecorView().setSystemUiVisibility(
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN |
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN |
            View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
    }
}
