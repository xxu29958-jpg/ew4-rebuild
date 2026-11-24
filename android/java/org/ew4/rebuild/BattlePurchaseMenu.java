package org.ew4.rebuild;

import android.app.Dialog;
import android.content.Context;
import android.graphics.*;
import android.view.*;
import android.widget.FrameLayout;
import java.util.*;
import java.util.function.BiConsumer;
import org.json.*;

/** Original recruitment/defense/exchange forms. C++ supplies prices and eligibility. */
final class BattlePurchaseMenu extends Dialog {
    private interface Drawing { void draw(Canvas canvas) throws Exception; }
    private final BattlefieldArt art;
    private final FieldChrome chrome = new FieldChrome();
    private final MainActivity owner;
    private final float scale;
    private final String group;
    private final FrameLayout panel;
    private final BiConsumer<Integer, Boolean> purchase;
    private final ArrayList<Integer> rowCards = new ArrayList<>();
    private final ArrayList<View> rows = new ArrayList<>();
    private final int[] grades = new int[6];
    private final JSONObject definitions;
    private final boolean market;
    private final int width, height;
    private final Paint cardPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
    private final RectF cardRect = new RectF();
    private final RectF barRect = new RectF();
    private JSONObject state;
    private View confirm;
    private int selected;
    private boolean busy;

    BattlePurchaseMenu(Context context, BattlefieldArt art, float scale, JSONObject state, String group,
                       BiConsumer<Integer, Boolean> purchase) throws JSONException {
        super(context);
        owner = (MainActivity)context;
        this.art = art;
        this.scale = scale;
        this.state = state;
        this.group = group;
        this.purchase = purchase;
        market = group.equals("trading");
        definitions = art.purchaseCards();
        JSONObject form = art.purchaseForm(market ? "form_exchange" :
            group.equals("defense") || group.equals("fortress") ? "form_defense" : "form_recruitunit");
        width = form.getInt("w");
        height = form.getInt("h");
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().setBackgroundDrawableResource(android.R.color.transparent);
        panel = new FrameLayout(context);
        add(null, 0, 0, width, height, this::background, null);
        add("关闭" + title(), 4, 3, 23, 23,
            c
            -> art.uiNatural(c, "button_close.png", 0, 0),
            () -> owner.guided("winbtn_close", -1, this::dismiss))
            .setTag("tutorial:winbtn_close:-1");
        if (market) {
            for (int i = 0; i < 8; ++i) {
                final int offer = i;
                int x = i < 4 ? new int[] {86,173,261,348}[i] : new int[] {8,96,183,271}[i - 4];
                rows.add(add("交易", x, i < 4 ? 65 : 196, 83, 46,
                             c
                             -> drawTrade(c, offer),
                             ()
                                 -> owner.guided((offer < 4 ? "btn_buy_" : "btn_sell_") + (offer % 4 + 1), -1,
                                                 () -> purchase.accept(offer, true))));
                rows.get(i).setTag("tutorial:" + (offer < 4 ? "btn_buy_" : "btn_sell_") + (offer % 4 + 1) +
                                   ":-1");
            }
        } else {
            for (int id = 0; id <= 43; ++id) {
                JSONObject card = definitions.optJSONObject(Integer.toString(id));
                if (card == null || card.optInt("grade") != 0) continue;
                JSONArray identity = new JSONArray().put(id).put(card.getInt("armyType"));
                if (BattleHud.cardGroup(identity).equals(group)) rowCards.add(id);
            }
            int cell = group.equals("defense") || group.equals("fortress") ? 75 : 73;
            for (int i = 0; i < rowCards.size(); ++i) {
                final int row = i;
                rows.add(
                    add("兵种", 2 + i * cell,
                        group.equals("city") || group.equals("stable") || group.equals("factory") ||
                                group.equals("port")
                            ? 37
                            : 30,
                        cell - 1, 65,
                        c -> drawCard(c, row), () -> owner.guided(listTarget(), row, () -> select(row))));
                rows.get(i).setTag("tutorial:" + listTarget() + ":" + i);
            }
            confirm = add("确认购买", width - 33, 0, 30, 30,
                          c
                          -> art.uiNatural(c, "button_ok_noshadow.png", 0, 0),
                          () -> owner.guided("winbtn_ok", -1, () -> {
                              JSONArray quote = currentQuote();
                              if (quote != null)
                                  purchase.accept(quote.optInt(0), false);
                          }));
            confirm.setTag("tutorial:winbtn_ok:-1");
        }
        setContentView(panel);
        setCanceledOnTouchOutside(false);
        setCancelable(owner.tutorialState() == null);
        update(state, false);
    }

    private String listTarget() {
        return group.equals("defense") || group.equals("fortress") ? "lbox_defense" : "lbox_unit";
    }
    private String title() {
        return market ? "交易所" : group.equals("defense") ? "修建设施" :
               group.equals("fortress") ? "修建要塞" : "招募部队";
    }
    private JSONArray quote(int card) {
        JSONArray all = state.optJSONArray("cards");
        for (int i = 0; all != null && i < all.length(); ++i)
            if (all.optJSONArray(i).optInt(0) == card) return all.optJSONArray(i);
        return null;
    }
    private JSONArray currentQuote() { return rowCards.isEmpty() ? null : quote(rowCards.get(selected) + grades[selected]); }

    static String budget(JSONObject state, JSONArray quote) {
        if (quote == null) return "此地无法购买";
        JSONObject forecast = quote.optJSONObject(quote.length()-1);
        if (forecast == null) return "未取得报价";
        if (quote.optInt(6) != 0) {
            JSONArray balance = forecast.optJSONArray("remaining");
            return "购后 金 " + balance.optInt(0) + " · 工 " + balance.optInt(1) + " · 粮 " + balance.optInt(2);
        }
        ArrayList<String> reasons = new ArrayList<>();
        String[] keys = {"money", "industry", "food"}, names = {"金币", "工业", "粮食"};
        for (int i=0; i<keys.length; i++) {
            int missing = quote.optInt(3+i) - state.optInt(keys[i]);
            if (missing > 0) reasons.add(names[i] + "差 " + missing);
        }
        int cooldown = forecast.optInt("cooldown");
        if (cooldown > 0) reasons.add("冷却 " + cooldown + " 回合");
        return reasons.isEmpty() ? "暂不可购买" : android.text.TextUtils.join(" · ", reasons);
    }
    private void select(int row) {
        if (busy) return;
        if (selected == row) {
            int next = grades[row] + 1;
            grades[row] = quote(rowCards.get(row) + next) != null && sameArmy(rowCards.get(row), rowCards.get(row) + next)
                ? next : 0;
        }
        selected = row;
        update(state, false);
    }
    private boolean sameArmy(int a, int b) {
        JSONObject first = definitions.optJSONObject(Integer.toString(a));
        JSONObject second = definitions.optJSONObject(Integer.toString(b));
        return first != null && second != null && first.optString("type").equals("recruit") &&
               first.optInt("armyType") == second.optInt("armyType");
    }
    void update(JSONObject next, boolean locked) {
        state = next;
        busy = locked;
        JSONArray trades = state.optJSONArray("trades");
        for (int i = 0; i < rows.size(); ++i) {
            if (market) {
                JSONArray offer = trades == null ? null : trades.optJSONArray(i);
                rows.get(i).setEnabled(!busy && offer != null && offer.optInt(7) != 0);
                rows.get(i).setContentDescription(offer == null ? "交易不可用" : tradeLabel(offer));
            } else {
                JSONObject definition = definitions.optJSONObject(Integer.toString(rowCards.get(i)));
                JSONArray offer = quote(rowCards.get(i) + grades[i]);
                rows.get(i).setEnabled(!busy);
                rows.get(i).setContentDescription(definition.optString("title") +
                    (definition.optString("type").equals("recruit") ? " 编队 " + (grades[i] + 1) : "") +
                    (offer == null ? " 不可招募" : " 金币 " + offer.optInt(3) + " 工业 " + offer.optInt(4)));
                rows.get(i).setSelected(i == selected);
            }
            rows.get(i).invalidate();
        }
        if (confirm != null) {
            confirm.setEnabled(!busy && currentQuote() != null && currentQuote().optInt(6) != 0);
            panel.getChildAt(0).setContentDescription(budget(state,currentQuote()));
        }
        panel.getChildAt(0).invalidate();
    }
    private String tradeLabel(JSONArray q) {
        int id = q.optInt(0);
        return (id < 4 ? "购买" : "出售") + (id % 4 < 2 ? "工业" : "粮食") + " " +
            (id < 4 ? q.optInt(id % 4 < 2 ? 5 : 6) : q.optInt(id % 4 < 2 ? 2 : 3)) + " 金币 " +
            q.optInt(id < 4 ? 1 : 4);
    }
    private void centered(Canvas c, String text, int y, int width, int color) throws Exception {
        art.text(c, "font_text_2", text, Math.max(0, (width - art.textWidth("font_text_2", text)) / 2), y, color);
    }
    private void background(Canvas c) throws Exception {
        art.uiBox(c, "form_back.png", new RectF(0, 0, width, height), 18);
        art.uiBox(c, "form_title.png", new RectF(0, 0, width, 28), 12);
        centered(c, title(), 7, width, Color.WHITE);
        if (market) {
            art.namedPortrait(c, "Merchant.png", new RectF(1,30,79,108));
            art.uiImage(c, "general_nameboard.png", new RectF(1,108,79,128));
            art.text(c, "font_text_2", "商人", 25, 111, Color.WHITE);
            art.text(c, "font_text_2", "购买", 237, 34, Color.DKGRAY);
            art.text(c, "font_text_2", "出售", 165, 166, Color.DKGRAY);
            art.text(c, "font_text_2", "金币 " + state.optInt("money") + "    工业 " + state.optInt("industry") +
                "    粮食 " + state.optInt("food"), 80, 138, Color.DKGRAY);
            return;
        }
        int top = width > 400 ? 109 : 98;
        int descriptionX = width > 400 ? 155 : 4;
        cardRect.set(descriptionX, top, width - 4, height - 4);
        art.uiBox(c, "common_lineframe_bold.png", cardRect, 3);
        if (rowCards.isEmpty()) return;
        JSONObject definition = definitions.getJSONObject(Integer.toString(rowCards.get(selected)));
        JSONArray q = currentQuote();
        String name = definition.getString("title");
        art.text(c, "font_text_2", name,
            descriptionX + (width - 4 - descriptionX - art.textWidth("font_text_2", name)) / 2, top + 2, 0xff1e242a);
        barRect.set(descriptionX + 8, top + 17, width - 12, top + 21);
        art.uiImage(c, "common_boldline.png", barRect);
        int clip = c.save();
        c.clipRect(descriptionX + 6, top + 21, width - 6, height - 22);
        art.text(c, art.textLayout("font_text_1", definition.optString("description"), width - descriptionX - 14),
            descriptionX + 6, top + 21, 0xff2b3137);
        c.restoreToCount(clip);

        // Treasury Forecast Ribbon at bottom of description panel
        String cost = budget(state, q);
        boolean canBuy = q != null && q.optInt(6) != 0;
        cardRect.set(descriptionX + 4, height - 20, width - 8, height - 6);
        cardPaint.setStyle(Paint.Style.FILL);
        cardPaint.setColor(canBuy ? 0xe6172737 : 0xe6361918);
        c.drawRoundRect(cardRect, 2.5f, 2.5f, cardPaint);
        cardPaint.setStyle(Paint.Style.STROKE);
        cardPaint.setStrokeWidth(0.75f);
        cardPaint.setColor(canBuy ? 0xffcfa862 : 0xffcf6a58);
        c.drawRoundRect(cardRect, 2.5f, 2.5f, cardPaint);
        chrome.text(c, cost, descriptionX + 9, height - 9.5f, 9.6f,
                canBuy ? 0xfff3ebd3 : 0xffffc8bc, false);

        if (width > 400) {
            cardRect.set(4, 109, 152, height - 4);
            art.uiBox(c, "common_lineframe_bold.png", cardRect, 3);
            String tierText = "编队 " + (grades[selected] == 0 ? "I" : grades[selected] == 1 ? "II" : "III");
            chrome.text(c, tierText, 10, 120.5f, 8.6f, FieldChrome.INK, false);
            for (int i = 0; i <= grades[selected]; ++i) {
                barRect.set(112 + i * 11.5f, 111.5f, 122 + i * 11.5f, 121.5f);
                art.uiImage(c, "infomarker_soldiernumber.png", barRect);
            }
            barRect.set(8, 121.5f, 148, 125.5f);
            art.uiImage(c, "common_boldline.png", barRect);
            if (q != null && q.length() >= 13) {
                String[] icons = {"attack", "hp", "food", "range", "move"};
                String[] labels = {"攻击", "兵力", "补给", "射程", "机动"};
                String[] values = {q.optInt(7) + "-" + q.optInt(8), Integer.toString(q.optInt(9)),
                    Integer.toString(q.optInt(10)), Integer.toString(q.optInt(11)), Integer.toString(q.optInt(12))};
                float[] ratios = {
                    Math.min(1f, q.optInt(8) / 65f),
                    Math.min(1f, q.optInt(9) / 320f),
                    Math.min(1f, q.optInt(10) / 10f),
                    Math.min(1f, q.optInt(11) / 4f),
                    Math.min(1f, q.optInt(12) / 14f)
                };
                int[] barColors = {0xffb84237, 0xff3b945e, 0xffc69436, 0xff3d709c, 0xff44848e};
                cardPaint.setTypeface(Typeface.create("sans-serif", Typeface.BOLD));
                cardPaint.setFontFeatureSettings("tnum");
                cardPaint.setTextSize(8.6f);
                for (int i = 0; i < icons.length; ++i) {
                    float ry = 127.5f + i * 11.2f;
                    barRect.set(9f, ry, 18.5f, ry + 9.5f);
                    art.uiImage(c, "infomarker_" + icons[i] + ".png", barRect);
                    chrome.text(c, labels[i], 21f, ry + 7.5f, 8.0f, FieldChrome.INK, false);

                    barRect.set(45f, ry + 2.5f, 114f, ry + 7.2f);
                    cardPaint.setStyle(Paint.Style.FILL);
                    cardPaint.setColor(0x36221b12);
                    c.drawRoundRect(barRect, 2.0f, 2.0f, cardPaint);

                    barRect.right = 45f + Math.max(4f, 69f * ratios[i]);
                    cardPaint.setColor(barColors[i]);
                    c.drawRoundRect(barRect, 2.0f, 2.0f, cardPaint);

                    cardPaint.setTextAlign(Paint.Align.RIGHT);
                    cardPaint.setColor(0xff1e242a);
                    c.drawText(values[i], 147f, ry + 7.6f, cardPaint);
                }
                cardPaint.setTextAlign(Paint.Align.LEFT);
            }
        }
    }
    private void drawCard(Canvas c, int row) throws Exception {
        JSONObject card = definitions.getJSONObject(Integer.toString(rowCards.get(row)));
        int army = card.getInt("armyType");
        String image = army >= 0 ? art.technologyIcon(army) :
            new String[] {"build_moat.png","build_fences.png","build_bunker.png"}[rowCards.get(row) - 41];
        JSONArray q = quote(rowCards.get(row) + grades[row]);
        boolean world = WorldConquestMenu.isWorld(state.optString("session"));
        cardRect.set(1f, 1f, 71f, 64f);
        cardPaint.setStyle(Paint.Style.FILL);
        cardPaint.setColor(0x1e382b18);
        c.drawRoundRect(cardRect, 3.0f, 3.0f, cardPaint);
        if (card.getString("type").equals("recruit") || (world && army >= 18 && army <= 21)) {
            cardPaint.setColor(0x165e4c2e);
            c.drawOval(12f, 39f, 60f, 49f, cardPaint);
            String nation = state.getJSONObject("visualCountries").getString(Integer.toString(state.getInt("countryId")));
            cardRect.set(7, 4, 65, 49);
            art.formationPortrait(c, army, q == null ? 0 : q.getInt(2), nation, cardRect, world);
        } else {
            cardRect.set(4, 3, 68, 49);
            art.uiImage(c, image, cardRect);
        }
        cardRect.set(0, 0, 72, 65);
        art.uiImage(c, "build_frame.png", cardRect);
        if (q == null) {
            c.drawColor(0x660b141c);
        } else {
            cardRect.set(1.5f, 49.5f, 70.5f, 63.5f);
            cardPaint.setStyle(Paint.Style.FILL);
            cardPaint.setColor(0xe2162535);
            c.drawRoundRect(cardRect, 2.0f, 2.0f, cardPaint);
            barRect.set(3.5f, 51.5f, 13.5f, 61.5f);
            art.uiImage(c, "resource_small_money.png", barRect);
            barRect.set(38.5f, 51.5f, 48.5f, 61.5f);
            art.uiImage(c, "resource_small_industry.png", barRect);
            chrome.text(c, Integer.toString(q.optInt(3)), 15.5f, 59.8f, 8.6f,
                        state.optInt("money") >= q.optInt(3) ? 0xfff5ebd2 : 0xffff7e6b, false);
            chrome.text(c, Integer.toString(q.optInt(4)), 50.5f, 59.8f, 8.6f,
                        state.optInt("industry") >= q.optInt(4) ? 0xfff5ebd2 : 0xffff7e6b, false);
        }
        if (card.getString("type").equals("recruit")) {
            for (int g = 0; g <= grades[row]; g++) {
                barRect.set(4f + g * 9.5f, 3.5f, 13f + g * 9.5f, 12.5f);
                art.uiImage(c, "infomarker_soldiernumber.png", barRect);
            }
        }
        if (selected == row) {
            cardPaint.setStyle(Paint.Style.STROKE);
            cardPaint.setStrokeWidth(2.1f);
            cardPaint.setColor(0xffffd873);
            cardRect.set(1.4f, 1.4f, 70.6f, 63.6f);
            c.drawRoundRect(cardRect, 2.8f, 2.8f, cardPaint);
        }
    }
    private void drawTrade(Canvas c, int offer) throws Exception {
        art.uiBox(c, offer < 4 ? "btn_common_blue.png" : "btn_common_green.png", new RectF(0,0,83,46), 8);
        JSONArray all = state.optJSONArray("trades"), q = all == null ? null : all.optJSONArray(offer);
        if (q == null) return;
        boolean industry = offer % 4 < 2;
        String goods = industry ? "marker_industry.png" : "marker_food.png";
        art.uiImage(c, offer < 4 ? "marker_money.png" : goods, new RectF(3,14,19,30));
        art.uiImage(c, offer < 4 ? goods : "marker_money.png", new RectF(45,14,61,30));
        int from = offer < 4 ? q.getInt(1) : q.getInt(industry ? 2 : 3);
        int to = offer < 4 ? q.getInt(industry ? 5 : 6) : q.getInt(4);
        int color = q.optInt(7) != 0 ? Color.WHITE : 0xff999999;
        art.text(c,"font_char_2",Integer.toString(from),19,17,color);
        art.text(c,"font_char_2","=",39,17,color);
        art.text(c,"font_char_2",Integer.toString(to),61,17,color);
    }
    private View add(String label, int x, int y, int w, int h, Drawing drawing, Runnable action) {
        View view = new View(getContext()) {
            @Override protected void drawableStateChanged() {
                super.drawableStateChanged();
                invalidate();
            }
            @Override public CharSequence getAccessibilityClassName() {
                return action == null ? "android.view.View" : "android.widget.Button";
            }
            @Override protected void onDraw(Canvas c) {
                int saved = c.save(); c.scale(scale,scale);
                try {
                    drawing.draw(c);
                    if (action != null && (isPressed() || !isEnabled()))
                        c.drawColor(isEnabled() ? 0x33ffffff : 0x77000000);
                }
                catch (Exception e) {
                    android.util.Log.e("EW4Purchase", "Purchase rendering failed", e);
                    setContentDescription("购买界面绘制失败 " + e.getMessage());
                } finally { c.restoreToCount(saved); }
            }
        };
        view.setContentDescription(label);
        if (action != null) view.setOnClickListener(v -> { if (!busy) action.run(); });
        FrameLayout.LayoutParams layout = new FrameLayout.LayoutParams(Math.round(w*scale),Math.round(h*scale));
        layout.leftMargin=Math.round(x*scale);layout.topMargin=Math.round(y*scale);
        panel.addView(view,layout);
        return view;
    }
    @Override public void show() {
        super.show();
        getWindow().setLayout(Math.round(width*scale),Math.round(height*scale));
        owner.attachTutorial(this);
    }
    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        return owner.tutorialIntercept(event) || super.dispatchTouchEvent(event);
    }
}
