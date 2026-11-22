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
    private final int height;
    private View acceptButton;
    private static final int WIDTH = 300;

    private GameDialog(Context context, BattlefieldArt art, float scale, String title, int height) {
        super(context);
        this.art = art;
        this.scale = scale;
        this.height = height;
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().setBackgroundDrawableResource(android.R.color.transparent);
        setCanceledOnTouchOutside(false);
        panel = new FrameLayout(context);
        panel.setContentDescription(title);
        place(surface(null, c -> {
            chrome.panel(c,0,0,WIDTH,height,true);
            chrome.panel(c,1,1,WIDTH-2,27,false);
            float titleWidth = art.textWidth("font_text_3", title);
            // Keep long historical titles inside the original title ornaments.
            float titleScale = Math.min(1, 210 / Math.max(1, titleWidth));
            int saved = c.save();
            c.translate((WIDTH - titleWidth * titleScale) / 2, 7);
            c.scale(titleScale, titleScale);
            art.text(c, "font_text_3", title, 0, 0, Color.WHITE);
            c.restoreToCount(saved);
        }), 0, 0, WIDTH, height);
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
        BattleHud.Icon button = new BattleHud.Icon(getContext(), art, "btn_common_blue.png", label, label);
        button.setOnClickListener(v -> {
            dismiss();
            if (action != null) action.run();
        });
        place(button, x, y, width, 30);
        return button;
    }

    @Override public void show() {
        super.show();
        getWindow().setLayout(pixels(WIDTH), pixels(height));
        getWindow().getDecorView().setSystemUiVisibility(
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN |
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN |
            View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
    }
}
