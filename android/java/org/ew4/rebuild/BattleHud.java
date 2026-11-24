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
    private final Icon pause, next, start, headquarters, undo, confirm, operations;
    private final Icon supply, fastTurn, readyBtn, lensBtn;
    private boolean lensActive = false;
    private final FieldChrome chrome=new FieldChrome();
    private final ArrayList<Icon> dock = new ArrayList<>();
    private JSONObject state = new JSONObject();
    private float scale = 1;
    private int[] legendOwners=new int[0];
    private int[] inspected;
    void territoryKey(int[] owners) {
        if(!Arrays.equals(legendOwners,owners)){legendOwners=owners;invalidate();}
    }
    private void countryLegend(Canvas canvas) throws Exception {
        PoliticalMap map=art.politics(state.getString("session"));
        float x=174;
        float limit=Math.min(384,(getWidth()-3*Math.max(37*scale,44*getResources().getDisplayMetrics().density))/scale-3);
        if (state.has("priorityStatus")) {
            String name=state.getString("priorityStatus").split(" · ",2)[0];
            float w=Math.min(20+name.length()*12,limit-x);
            if (w>=30) {
                chrome.panel(canvas,x,2,w,20,false);
                int clip=canvas.save();
                canvas.clipRect(x+2,2,x+w-2,22);
                chrome.text(canvas,"★ "+name,x+3,16,11,FieldChrome.PAPER,false);
                canvas.restoreToCount(clip);
                x+=w+2;
            }
        }
        for(int owner:legendOwners) {
            if (owner < 0 || inspected != null) continue;
            PoliticalMap.Nation n=map.nation(owner);
            float width=25+n.name.length()*12;
            if(x+width>limit)break;
            chrome.panel(canvas,x,2,width,20,true);
            chrome.swatch(canvas,x+4,6,13,12,n.color);
            chrome.text(canvas,n.name,x+21,16.4f,11.8f,FieldChrome.INK,false);
            x+=width+2;
        }
        if(inspected!=null){
            int owner=inspected[2];
            PoliticalMap.Nation n=map.nation(owner);
            String name=owner<0&&inspected[1]==1?"公海":n.name;
            chrome.panel(canvas,1,79,108,19,true);chrome.swatch(canvas,6,84,12,9,n.color);
            chrome.text(canvas,"归属  "+name,23,92,10.5f,FieldChrome.INK,false);
            if (inspected.length >= 38 && state.optBoolean("dynamicBattlefield")) {
                if (inspected[9] >= 0) {
                    chrome.panel(canvas, 1, 99, 142, 18, false);
                    chrome.text(canvas, "人口 " + inspected[36] + " · 繁 " + inspected[37] + " · 耐 " + inspected[32] + "%",
                                5, 111.5f, 9.2f, FieldChrome.PAPER, false);
                } else if (inspected[26] >= 0) {
                    chrome.panel(canvas, 1, 99, 108, 18, false);
                    chrome.text(canvas, "工事耐久  " + inspected[33] + "%", 5, 111.5f, 9.5f, FieldChrome.PAPER, false);
                }
            }
        }
    }
    private String failure = "";
    private boolean aiPaused, animating;
    private String orderHint="";
    private String zoomTier = "战区";
    private int previewCard = -1, previewTile = -1;
    private float previewX, previewY;

    void setZoomTier(String tier) {
        if (tier == null || tier.equals(zoomTier)) return;
        zoomTier = tier;
        refreshDescription();
        invalidate();
    }

    private String modeBadgeText() {
        String entryMode = state.optString("entryMode", "classic");
        if ("hegemony".equals(entryMode)) {
            JSONObject hegemony = state.optJSONObject("hegemony");
            if (hegemony != null) {
                if (hegemony.optBoolean("continuing")) return "霸权已成 · 全图";
                return "霸权 " + hegemony.optInt("controlled") + "/" + hegemony.optInt("total")
                    + " · " + hegemony.optInt("holdCurrent") + "/" + hegemony.optInt("holdRequired");
            }
            return "霸权目标";
        }
        if ("global_conquest".equals(entryMode)) return "全球征服";
        return "";
    }

    private void refreshDescription() {
        if (!state.has("slot")) {
            setContentDescription("选择关卡开始游戏");
            return;
        }
        boolean ai = state.optBoolean("ai");
        String badge = modeBadgeText();
        setContentDescription("第 " + state.optInt("round") + " 回合 " + state.optString("country")
            + " 金币 " + state.optInt("money") + " 工业 " + state.optInt("industry")
            + " 粮食 " + state.optInt("food") + (ai ? " 敌军行动中" : " 玩家回合")
            + (state.has("commandCaption") ? " " + state.optString("commandCaption") : "")
            + (badge.isEmpty() ? "" : " 模式:" + badge)
            + (WorldConquestMenu.isWorld(state.optString("session")) ? " 视野:" + zoomTier : "")
            + (orderHint.isEmpty() ? "" : " " + orderHint)
            + (state.has("priorityStatus") ? " 重点 " + state.optString("priorityStatus") : ""));
    }

    private JSONArray card(int id) {
        JSONArray cards = state.optJSONArray("cards");
        for (int i = 0; cards != null && i < cards.length(); ++i)
            if (cards.optJSONArray(i).optInt(0) == id) return cards.optJSONArray(i);
        return null;
    }

    void previewCard(int id) {
        if (card(id) == null) return;
        previewCard = id;
        previewTile = state.optInt("selected", -1);
        refreshPreview(false);
        requestLayout();
        invalidate();
    }

    void clearPreview() {
        previewCard = -1;
        refreshPreview(false);
        requestLayout();
        invalidate();
    }

    private void refreshPreview(boolean locked) {
        JSONArray quote = card(previewCard);
        if (previewTile != state.optInt("selected", -1) || quote == null) previewCard = -1;
        confirm.setVisibility(previewCard < 0 ? GONE : VISIBLE);
        confirm.setEnabled(!locked && previewCard >= 0 && quote.optInt(6) != 0);
        if (previewCard >= 0)
            confirm.setContentDescription("确认" + (previewCard == 44 ? "建筑升级" : previewCard == 45 ? "训练" : "运输船") +
                " 金币 " + quote.optInt(3) + " 工业 " + quote.optInt(4) + " 粮食 " + quote.optInt(5)
                + " " + BattlePurchaseMenu.budget(state,quote));
        for (Icon icon : dock) {
            String action = (String) icon.getTag();
            boolean replace = previewCard == 44 && action.equals("upgrade") || previewCard == 45 && action.equals("training") ||
                previewCard == 46 && action.equals("ship");
            icon.setVisibility(replace ? INVISIBLE : VISIBLE);
        }
    }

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
        fastTurn=icon("button_round.png","结束回合并快进电脑行动","fastTurn","快进");
        supply=icon("button_operations.png","城市军需与部队配发","supply","军需");
        operations=icon("button_operations.png","战区沙盘","operations","");
        readyBtn = icon("button_operations.png", "定位待命部队或待修设施", "nextReady", "待命");
        lensBtn = icon("button_operations.png", "切换防线与补给态势透镜", "toggleLens", "态势");
        readyBtn.setVisibility(GONE);
        lensBtn.setVisibility(GONE);
        pause = icon("button_pause.png", "暂停", "pause", "");
        next = icon("button_round.png", "结束回合", "结束回合", "");
        undo = icon("button_return.png", "撤销移动", "undo", "");
        start = icon("btn_common_blue.png", "选择关卡", "关卡", "选择关卡");
        headquarters = icon("btn_common_blue.png", "总部", "总部", "总部");
        confirm = icon("button_ok.png", "确认购买", "confirm", "");
        confirm.setOnClickListener(v -> { if (previewCard >= 0) actions.run("confirm:" + previewCard); });
        confirm.setVisibility(GONE);
    }

    private Icon icon(String image, String label, String action, String text) {
        Icon icon = new Icon(getContext(), art, image, label, text);
        icon.setTag(action);
        icon.setOnClickListener(v -> actions.run(action));
        addView(icon);
        return icon;
    }

    RectF tutorialBounds(String target) {
        if (target.equals("group_res") || target.equals("group_incom")) {
            int[] p = new int[2];
            getLocationOnScreen(p);
            return target.equals("group_res")
                ? new RectF(p[0], p[1], p[0] + 208 * scale, p[1] + 23 * scale)
                : new RectF(p[0], p[1] + 31 * scale, p[0] + 110 * scale, p[1] + 79 * scale);
        }
        String action = target.equals("btn_next")   ? "结束回合"
                        : target.equals("btn_done") ? "confirm"
                        : target.startsWith("btn_") ? target.substring(4)
                                                    : target;
        for (int i = 0; i < getChildCount(); ++i) {
            View view = getChildAt(i);
            if (action.equals(view.getTag()))
                return MainActivity.screenBounds(view);
        }
        return null;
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
        inspected=selected;
        boolean battle = data.has("slot"), ai = data.optBoolean("ai"), locked = busy || animating;
        JSONObject counterattackPreviews = data.optJSONObject("counterattackPreviews");
        JSONArray moves=data.optJSONArray("moves");
        boolean canMove=moves!=null && moves.length()>0;
        boolean canFight=counterattackPreviews!=null && counterattackPreviews.length()>0;
        orderHint="";
        if(!locked && !ai){
            if(canMove && canFight)orderHint="长按预览路线或反击";
            else if(canMove)orderHint="长按可达格查看路线";
            else if(canFight)orderHint="长按敌军查看反击";
        }
        operations.setVisibility(battle && WorldConquestMenu.isWorld(data.optString("session")) ? VISIBLE : GONE);
        operations.setEnabled(!locked && !ai);
        supply.setVisibility(battle && data.has("supply") ? VISIBLE : GONE);
        supply.setContentDescription(data.optBoolean("cityIndustry") ? "战区工业与补给" : "城市军需与部队配发");
        supply.setEnabled(!locked && !ai);
        fastTurn.setVisibility(battle && WorldConquestMenu.isWorld(data.optString("session")) && !ai ? VISIBLE : GONE);
        fastTurn.setEnabled(!locked);
        boolean dynamicUx = battle && data.optBoolean("dynamicBattlefield") && !ai && !data.has("tutorial");
        readyBtn.setVisibility(dynamicUx ? VISIBLE : GONE);
        lensBtn.setVisibility(dynamicUx ? VISIBLE : GONE);
        if (dynamicUx) {
            JSONObject brief = data.optJSONObject("advisorBrief");
            JSONArray readyTiles = brief != null ? brief.optJSONArray("readyTiles") : null;
            JSONArray repairTiles = brief != null ? brief.optJSONArray("repairTiles") : null;
            int readyCount = readyTiles != null ? readyTiles.length() : 0;
            int repairCount = repairTiles != null ? repairTiles.length() : 0;
            if (readyCount > 0) {
                readyBtn.setTextLabel("待命", "定位待命部队 (" + readyCount + ")");
                readyBtn.setEnabled(!locked);
            } else if (repairCount > 0) {
                readyBtn.setTextLabel("抢修", "定位待修设施 (" + repairCount + ")");
                readyBtn.setEnabled(!locked);
            } else {
                readyBtn.setTextLabel("完毕", "无待命部队或待修设施");
                readyBtn.setEnabled(false);
            }
            lensBtn.setTextLabel("态势",
                                 lensActive ? "关闭防线与补给态势透镜" : "开启防线与补给态势透镜");
            lensBtn.setHighlighted(lensActive);
            lensBtn.setEnabled(!locked);
        }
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
        if (data.optJSONArray("trades") != null && data.optJSONArray("trades").length() > 0)
            groups.add("trading");
        if (selected != null && selected[4] >= 0) {
            groups.add("info");
            if (selected[2] == data.optInt("countryId")) {
                groups.add("general");
                groups.add("item");
            }
        }
        if (data.optJSONObject("battleShop") != null)
            groups.add("shop");
        JSONObject repairOffer = data.optJSONObject("repairOffer");
        if (repairOffer != null)
            groups.add("repair");
        String[][] definitions = {{"upgrade", "button_buildupgrade.png", "建筑升级", ""},
                                  {"repair", "button_buildupgrade.png", "修复建筑", "修"},
                                  {"defense", "button_builddefense.png", "修建设施", ""},
                                  {"fortress", "button_buildfortress.png", "修建要塞", ""},
                                  {"general", "button_generals.png", "将领", ""},
                                  {"training", "button_training.png", "训练", ""},
                                  {"factory", "button_factory.png", "招募炮兵", ""},
                                  {"trading", "button_trade.png", "交易所", ""},
                                  {"stable", "button_stable.png", "招募骑兵", ""},
                                  {"city", "button_city.png", "招募步兵", ""},
                                  {"shop", "button_shop.png", "战场商店", ""},
                                  {"port", "button_dock.png", "招募舰船", ""},
                                  {"bar", "button_bar.png", "酒馆", ""},
                                  {"item", "button_items.png", "使用物品", ""},
                                  {"ship", "button_buyship.png", "运输船", ""},
                                  {"info", "button_info.png", "部队信息", ""}};
        for (String[] definition : definitions)
            if (groups.contains(definition[0])) {
                String label = definition[2];
                if ("repair".equals(definition[0]) && repairOffer != null) {
                    label = "修复建筑 金" + repairOffer.optInt("costMoney") + " 工" + repairOffer.optInt("costIndustry");
                }
                Icon icon = icon(definition[1], label, definition[0], definition[3]);
                boolean canAct = !locked && !ai && (!"repair".equals(definition[0]) || (repairOffer != null && repairOffer.optBoolean("canRepair")));
                icon.setEnabled(canAct);
                dock.add(icon);
            }
        refreshPreview(locked || ai);
        refreshDescription();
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
        float minTouch=44*getResources().getDisplayMetrics().density;
        side=Math.max(side,minTouch);
        place(fastTurn,getWidth()-side,getHeight()-2*side,side,side);
        place(supply,getWidth()-3*side,0,side,side);
        place(operations,getWidth()-2*side,0,side,side);
        place(pause, getWidth() - side, 0, side, side);
        place(lensBtn, getWidth() - 2 * side, side + 2, side, side);
        place(readyBtn, getWidth() - side, side + 2, side, side);
        place(next, getWidth() - side, getHeight() - side, side, side);
        place(undo, 0, getHeight() - side, side, side);
        place(start, getWidth() / 2f - 80 * scale, getHeight() / 2f - 40 * scale, 160 * scale, 35 * scale);
        place(headquarters, getWidth() / 2f - 80 * scale, getHeight() / 2f + 10 * scale, 160 * scale, 35 * scale);
        float spacing=Math.max(35*scale,Math.min(minTouch,(getWidth()-2*side)/Math.max(1,dock.size())));
        float x = (getWidth() - dock.size() * spacing) / 2;
        for (Icon icon : dock) {
            place(icon,x,getHeight()-spacing,spacing-1,spacing);
            if (icon.getVisibility() == INVISIBLE) {
                place(confirm,x,getHeight()-spacing,spacing-1,spacing);
                previewX = x / scale - 33;
                previewY = getHeight() / scale - 88;
            }
            x += spacing;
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
            chrome.panel(canvas,1,1,168,23,false);
            String[] keys = {"money", "industry", "food"};
            for (String key : keys) {
                JSONObject image = art.hudElement("image_" + key), text = art.hudElement("text_" + key);
                int x = image.getInt("x"), y = image.getInt("y");
                chrome.symbol(canvas,key,x+2,3,17,FieldChrome.BRASS);
                chrome.text(canvas,Integer.toString(state.optInt(key)),text.getInt("x"),17,13,FieldChrome.PAPER,false);
            }
            countryLegend(canvas);
            if (state.has("commandCaption")) {
                chrome.panel(canvas, 102, 26, 114, 18, false);
                chrome.text(canvas, state.optString("commandCaption"), 159, 39, 10, FieldChrome.PAPER, true);
            }
            String modeBadge = modeBadgeText();
            if (!modeBadge.isEmpty()) {
                chrome.panel(canvas, 219, 26, 118, 18, true);
                chrome.text(canvas, modeBadge, 278, 39, 9.5f, FieldChrome.INK, true);
            }
            JSONArray tileInfo = state.optJSONArray("tileInfo");
            if (tileInfo != null) {
                chrome.panel(canvas,1,31,108,47,false);
                boolean food = tileInfo.optInt(2) > 0;
                String[] icons = {food ? "food" : "money", "industry", "dfs_all", "dfs_artillery"};
                String[] values = {Integer.toString(tileInfo.optInt(food ? 2 : 0)),
                                   Integer.toString(tileInfo.optInt(1)), tileInfo.optInt(3) + "%",
                                   tileInfo.optInt(4) + "%"};
                for (int i = 0; i < 4; ++i) {
                    int x = i < 2 ? 2 : 48, y = i % 2 == 0 ? 34 : 57;
                    chrome.symbol(canvas,icons[i],x+1,y,17,FieldChrome.BRASS);
                    chrome.text(canvas,values[i],x+20,y+14,10.5f,FieldChrome.PAPER,false);
                }
            }

            if (!dock.isEmpty()) {
                float width = dock.size() * 35, x = (getWidth() / scale - width) / 2;
                chrome.panel(canvas,x-4,getHeight()/scale-7,width+8,7,false);
            }
            JSONArray quote = card(previewCard);
            if (previewCard >= 0 && quote != null) {
                int preview = canvas.save();
                canvas.translate(previewX, previewY);
                chrome.panel(canvas,14,8,84,56,true);
                chrome.symbol(canvas,"money",14,8,18,FieldChrome.INK);
                chrome.symbol(canvas,quote.optInt(5)>0?"food":"industry",15,29,18,FieldChrome.INK);
                String money = Integer.toString(quote.optInt(3));
                art.text(canvas, "font_text_4", money, 32 + (50 - art.textWidth("font_text_4", money)) / 2, 9,
                    state.optInt("money") >= quote.optInt(3) ? Color.DKGRAY : Color.RED);
                int secondary = quote.optInt(5) > 0 ? quote.optInt(5) : quote.optInt(4);
                String amount = Integer.toString(secondary);
                art.text(canvas, "font_text_4", amount, 32 + (50 - art.textWidth("font_text_4", amount)) / 2, 29,
                    state.optInt(quote.optInt(5) > 0 ? "food" : "industry") >= secondary ? Color.DKGRAY : Color.RED);
                art.uiImage(canvas, "common_line_hor.png", new RectF(14, 28, 82, 29));
                canvas.restoreToCount(preview);
                String balance = BattlePurchaseMenu.budget(state,quote);
                chrome.panel(canvas,1,119,balance.length()*10+10,18,true);
                chrome.text(canvas,balance,5,132,11,FieldChrome.INK,false);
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

    void setLensActive(boolean active) {
        lensActive = active;
    }

    static final class Icon extends View {
        final BattlefieldArt art;
        final String image;
        String text;
        boolean highlighted = false;
        private final Paint highlightPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF highlightBounds = new RectF();

        final String symbol;
        Icon(Context context, BattlefieldArt art, String image, String label, String text) {
            super(context);
            this.art = art;
            this.image = image;
            symbol=image.replace("button_","").replace(".png","");
            this.text = text;
            setContentDescription(label);
            setFocusable(true);
            setClickable(true);
        }
        void setTextLabel(String text, String label) {
            if (!text.equals(this.text)) {
                this.text = text;
                invalidate();
            }
            if (!label.equals(getContentDescription())) {
                setContentDescription(label);
            }
        }
        void setHighlighted(boolean highlighted) {
            if (this.highlighted != highlighted) {
                this.highlighted = highlighted;
                invalidate();
            }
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
                art.chrome.control(canvas,symbol,text,bounds,isEnabled(),isPressed());
                if (highlighted) {
                    highlightPaint.setStyle(Paint.Style.STROKE);
                    highlightPaint.setStrokeWidth(1.6f);
                    highlightPaint.setColor(0xffe8c266);
                    highlightBounds.set(bounds.left + 1.2f, bounds.top + 1.2f,
                                        bounds.right - 1.2f, bounds.bottom - 1.2f);
                    canvas.drawRoundRect(highlightBounds, 3f, 3f, highlightPaint);
                    highlightPaint.setStyle(Paint.Style.FILL);
                    highlightPaint.setColor(0xff62d482);
                    canvas.drawCircle(bounds.right - 5.2f, bounds.top + 5.2f, 2.4f, highlightPaint);
                }
            } finally {
                canvas.restoreToCount(saved);
            }
        }
    }
}
