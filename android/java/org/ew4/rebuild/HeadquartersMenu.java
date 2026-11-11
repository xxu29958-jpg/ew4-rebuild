package org.ew4.rebuild;

import android.app.Dialog;
import android.content.Context;
import android.graphics.*;
import android.view.*;
import android.widget.*;
import java.util.function.Function;
import java.util.function.IntFunction;
import org.json.*;

/** Read-only presentation of the C++ headquarters; actions return to the native queue. */
final class HeadquartersMenu extends Dialog {
    interface ShopActions {
        void buy(int slot, int item);
        void sell(int item);
    }
    interface Actions {
        void academy();
        void inventory();
        void princesses();
        void grant(int product);
        void promotion(int commander);
        void deploy(int commander);
        void equip(int commander, int item);
        void unequip(int commander, int slot);
        void buy(int slot, int item);
        void sell(int item);
        void claimPrincess(int id);
        void regroup(int commander, int donor);
    }
    private interface Drawing {
        void draw(Canvas canvas) throws Exception;
    }
    private final BattlefieldArt art;
    private final MainActivity owner;
    private final float scale;
    private final IntFunction<String> name;
    private final Function<String, String> scenarioName;
    private final Actions actions;
    private final ShopActions shopActions;
    private final boolean atHome;
    private final JSONArray inspected;
    private JSONObject hq, conquest, battleShop;
    private FrameLayout panel;
    private ScrollView inventoryScroll;
    private HorizontalScrollView regroupScroll, grantsScroll;
    private int initialGrantScroll;
    private int page, commanderId = -1, selectedItem = -1, equippedSlot = -1;
    private int pageWidth = 640, pageHeight = 320;
    private boolean busy;
    private boolean buying;
    private int storeSlot = -1, messageReturnPage = 1;
    private int donorId = -1;
    private String messageTitle = "", messageText = "";
    private String grantFeedback = "";

    HeadquartersMenu(Context context, BattlefieldArt art, JSONObject snapshot, boolean atHome, float scale,
                     IntFunction<String> name, Function<String, String> scenarioName, Actions actions) {
        this(context, art, snapshot, atHome, scale, name, scenarioName, actions, null, null);
    }
    static HeadquartersMenu inspection(MainActivity owner, BattlefieldArt art, JSONObject snapshot, float scale,
                                       IntFunction<String> name, JSONArray commander) {
        return new HeadquartersMenu(owner, art, snapshot, false, scale, name, file -> file, null, commander, null);
    }
    static HeadquartersMenu battleShop(MainActivity owner, BattlefieldArt art, JSONObject snapshot, float scale,
                                       IntFunction<String> name, ShopActions actions) {
        return new HeadquartersMenu(owner, art, snapshot, false, scale, name, file -> file, null, null, actions);
    }
    private HeadquartersMenu(Context context, BattlefieldArt art, JSONObject snapshot, boolean atHome, float scale,
                             IntFunction<String> name, Function<String, String> scenarioName, Actions actions,
                             JSONArray inspected, ShopActions shopActions) {
        super(context);
        owner = (MainActivity)context;
        this.art = art;
        this.scale = scale;
        this.name = name;
        this.scenarioName = scenarioName;
        this.actions = actions;
        this.shopActions = shopActions;
        this.atHome = atHome;
        this.inspected = inspected;
        if (inspected != null) {
            commanderId = inspected.optInt(0);
            page = 1;
        }
        this.hq = snapshot.optJSONObject("headquarters");
        this.conquest = snapshot.optJSONObject("conquest");
        this.battleShop = shopActions == null ? null : snapshot.optJSONObject("battleShop");
        if (shopActions != null) page = 4;
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        setOnKeyListener((d, key, event) -> {
            if (key != KeyEvent.KEYCODE_BACK)
                return false;
            if (event.getAction() == KeyEvent.ACTION_UP && !busy)
                owner.guided("winbtn_back", -1, this::back);
            return true;
        });
        render();
        getWindow().setBackgroundDrawableResource(android.R.color.transparent);
    }

    void update(JSONObject snapshot, String failure) {
        hq = snapshot.optJSONObject("headquarters");
        conquest = snapshot.optJSONObject("conquest");
        if (shopActions != null) {
            battleShop = snapshot.optJSONObject("battleShop");
            if (battleShop == null) {
                dismiss();
                return;
            }
        }
        if (page == 9) grantFeedback = failure.isEmpty() ? snapshot.optString("notice")
                                                       : "领取未完成，请查看错误提示";
        busy = false;
        render();
    }
    void setBusy(boolean next) {
        busy = next;
        render();
    }
    void openInventory() {
        page = 4;
        storeSlot = -1;
        render();
    }
    void openPrincesses() {
        page = 5;
        render();
    }
    private JSONArray commander() {
        return row(commanderId);
    }
    private JSONArray row(int id) {
        if (inspected != null && inspected.optInt(0) == id) return inspected;
        JSONArray roster = hq.optJSONArray("roster");
        for (int i = 0; i < roster.length(); i++)
            if (roster.optJSONArray(i).optInt(0) == id)
                return roster.optJSONArray(i);
        return null;
    }
    private void back() {
        if (shopActions != null || page == 0 || (inspected != null && page == 1))
            dismiss();
        else {
            page = page == 3 ? messageReturnPage : page == 2 || page == 7 ? 1 : page == 6 ? 5 : page == 8 ? 7 : 0;
            render();
        }
    }
    private void centered(Canvas c, String font, String text, float x, float y, float width, int color)
        throws Exception {
        art.text(c, font, text, x + Math.max(0, (width - art.textWidth(font, text)) / 2), y, color);
    }
    private void frame(Canvas c, int x, int y, int w, int h) throws Exception {
        art.uiBox(c, "common_lineframe_bold.png", new RectF(x, y, x + w, y + h), 3);
    }
    private View surface(FrameLayout parent, String label, int x, int y, int w, int h, boolean enabled,
                         Drawing draw, Runnable action) {
        View view = new View(getContext()) {
            final Paint feedback = new Paint();
            @Override
            public CharSequence getAccessibilityClassName() {
                return action == null ? "android.view.View" : "android.widget.Button";
            }
            @Override
            protected void drawableStateChanged() {
                super.drawableStateChanged();
                invalidate();
            }
            @Override
            protected void onDraw(Canvas c) {
                int saved = c.save();
                c.scale(scale, scale);
                try {
                    draw.draw(c);
                    if (action != null && (isPressed() || !isEnabled())) {
                        feedback.setColor(isEnabled() ? 0x55ffffff : 0x66000000);
                        c.drawRect(0, 0, w, h, feedback);
                    }
                } catch (Exception error) {
                    android.util.Log.e("EW4Headquarters", "Headquarters drawing failed", error);
                    setContentDescription("总部绘制失败 " + error.getMessage());
                } finally {
                    c.restoreToCount(saved);
                }
            }
        };
        if (label != null)
            view.setContentDescription(label);
        if (action != null) {
            view.setClickable(true);
            view.setFocusable(true);
            view.setEnabled(enabled && !busy);
            view.setOnClickListener(v -> {
                if (busy)
                    return;
                if (owner.tutorialState() == null) {
                    action.run();
                    return;
                }
                String tag = v.getTag() instanceof String ? (String)v.getTag() : "tutorial:unknown:-1";
                String[] fields = tag.split(":");
                owner.guided(fields[1], Integer.parseInt(fields[2]), action);
            });
        }
        put(parent, view, x, y, w, h);
        return view;
    }
    private void put(FrameLayout parent, View view, int x, int y, int w, int h) {
        FrameLayout.LayoutParams bounds =
            new FrameLayout.LayoutParams(Math.round(w * scale), Math.round(h * scale));
        bounds.leftMargin = Math.round(x * scale);
        bounds.topMargin = Math.round(y * scale);
        parent.addView(view, bounds);
    }
    private void button(String label, String image, int x, int y, int w, int h, boolean enabled, Runnable action) {
        button(label, label, image, x, y, w, h, enabled, action);
    }
    private void button(String label, String text, String image, int x, int y, int w, int h, boolean enabled,
                        Runnable action) {
        surface(panel, label, x, y, w, h, enabled, c -> {
            art.uiBox(c, image, new RectF(0, 0, w, h), 7);
            centered(c, "font_text_3", text, 0, (h - 15) / 2f, w, Color.WHITE);
        }, action);
    }
    private void card(Canvas c, JSONArray row) throws Exception {
        art.portrait(c, row.optInt(0), new RectF(0, 0, 78, 78));
        art.uiNatural(c, "general_nameboard.png", 0, 78);
        centered(c, "font_text_2", name.apply(row.optInt(0)), 0, 80, 78, Color.WHITE);
        if (row.optInt(1) > 0)
            art.uiImage(c, "rank_" + row.optInt(1) + ".png", new RectF(1, 1, 22, 22));
        if (row.optInt(2) > 0)
            art.uiImage(c, "class_" + row.optInt(2) + ".png", new RectF(1, 23, 22, 44));
    }
    private String description(JSONArray row) {
        return name.apply(row.optInt(0)) + " 军衔 " + row.optInt(1) + " 爵位 " + row.optInt(2) + " 经验 " +
            row.optInt(3) + " / " + row.optInt(4) + (row.optInt(5) < 0 ? " 待命" : " 上阵地块 " + row.optInt(5));
    }
    private void render() {
        int scrollY = inventoryScroll == null ? 0 : inventoryScroll.getScrollY();
        int scrollX = regroupScroll == null ? 0 : regroupScroll.getScrollX();
        int grantScrollX = grantsScroll == null ? initialGrantScroll : grantsScroll.getScrollX();
        inventoryScroll = null;
        regroupScroll = null;
        grantsScroll = null;
        if ((page == 1 || page == 2 || page == 7 || page == 8 || (page == 3 && messageReturnPage == 1)) && commander() == null)
            page = 0;
        if (page == 8 && preview(donorId) == null) {
            page = 7;
            donorId = -1;
        }
        pageWidth = page == 0 || page == 7 || page == 9 ? 640 : page == 8 ? 320 : page == 2 ? 353 : page == 3 ? 300 : page == 4 ? 425 : page >= 5 ? 468 : 440;
        pageHeight = page == 0 || page == 7 || page == 9 ? 320
                     : page == 8 ? 222
                     : page == 2 ? 261
                     : page == 3 ? 170
                     : page == 4 ? 259
                     : page == 5 ? 300
                     : page == 6 ? 260
                                 : 217;
        panel = new FrameLayout(getContext());
        String title = page == 0   ? "指挥部"
                       : page == 2 ? "物  品"
                       : page == 3 ? messageTitle
                       : page == 4 ? "商  店"
                       : page == 5 ? "公  主"
                       : page == 6 ? "征服记录"
                       : page == 9 ? "本地领取"
                       : page >= 7 ? "整  编"
                                   : name.apply(commanderId);
        panel.setContentDescription(page == 0 ? "总部 勋章 " + hq.optInt("medals") + " 徽章 " +
                                                    hq.optInt("badges") + " 将领 " +
                                                    hq.optJSONArray("roster").length() + "/" + hq.optInt("slots")
                                    : page == 4              ? (shopActions == null ? "物品库与商店 勋章 " : "战场商店 勋章 ") + hq.optInt("medals")
                                    : page >= 5 || page == 3 ? title
                                                             : title + " " + description(commander()));
        surface(panel, null, 0, 0, pageWidth, pageHeight, true, c -> {
            boolean fullScreen = page == 0 || page == 9;
            int titleHeight = fullScreen ? 23 : 28;
            if (fullScreen) {
                // Original full-screen windows have opaque parchment and a
                // solid title band, not the inset border of a small dialog.
                c.drawColor(0xffebe6e1);
                art.uiBox(c, "form_title.png", new RectF(0, 0, pageWidth, titleHeight), 12);
            } else {
                art.uiBox(c, "form_back.png", new RectF(0, 0, pageWidth, pageHeight), 18);
                art.uiBox(c, "form_title.png", new RectF(0, 0, pageWidth, titleHeight), 12);
            }
            centered(c, fullScreen ? "font_text_4" : "font_text_3", title, 0,
                     fullScreen ? 3 : 7, pageWidth, Color.WHITE);
        }, null);
        surface(
            panel,
            shopActions != null                                 ? "返回战场"
            : inspected != null && page == 1                     ? "关闭将领信息"
            : page == 0                                          ? "关闭总部"
            : page == 6 || (page == 3 && messageReturnPage == 5) ? "返回公主"
            : page == 7                                          ? "返回将领"
            : page == 8                                          ? "返回整编"
            : page >= 4                                          ? "返回总部"
                                                                 : "返回将领",
            page == 0 || page == 9 ? 0 : 4, page == 0 || page == 9 ? 0 : 3, 23, 23, true,
            c -> art.uiNatural(c, "button_back.png", 0, 0), () -> owner.guided("winbtn_back", -1, this::back))
            .setTag("tutorial:winbtn_back:-1");
        if (page == 0)
            roster();
        else if (page == 1)
            details();
        else if (page == 2)
            equipment(scrollY);
        else if (page == 4)
            store(scrollY);
        else if (page == 5)
            princesses();
        else if (page == 6)
            conquestRecords();
        else if (page == 7)
            regroup(scrollX);
        else if (page == 8)
            confirmRegroup();
        else if (page == 9)
            grants(grantScrollX);
        else
            surface(panel, messageText, 12, 38, 276, 120, true,
                    c -> art.text(c, art.textLayout("font_text_1", messageText, 276), 0, 0, Color.DKGRAY), null);
        setContentView(panel);
        if (isShowing())
            getWindow().setLayout(Math.round(pageWidth * scale), Math.round(pageHeight * scale));
    }
    private void roster() {
        JSONArray roster = hq.optJSONArray("roster");
        JSONObject deployment = hq.optJSONObject("deployment");
        JSONArray usedCommanders = deployment == null ? null : deployment.optJSONArray("used");
        if (!atHome && usedCommanders != null) {
            String usage = "本局出阵 " + usedCommanders.length() + "/" + deployment.optInt("limit");
            surface(panel, usage, 370, 39, 150, 24, true,
                    c -> centered(c, "font_text_3", usage, 0, 0, 150, Color.DKGRAY), null);
        }
        final boolean canOpenGrants = atHome && owner.tutorialState() == null && !hq.optBoolean("legacy");
        button("公主", "btn_common_green.png", 20, 30, 70, 40, true, actions::princesses);
        button("军校", "btn_common_green.png", 552, 30, 70, 40, true, actions::academy);
        surface(panel, "物品", 285, 30, 70, 40, true, c -> {
            art.uiBox(c, "btn_common_blue.png", new RectF(0, 0, 70, 40), 7);
            art.uiNatural(c, "image_shop.png", 25, 12);
        }, actions::inventory);
        surface(panel, null, 0, 73, 640, 247, true, c -> {
            art.uiImage(c, "common_boldline.png", new RectF(0, 0, 640, 1));
            art.uiImage(c, "common_boldline.png", new RectF(0, 225, 640, 226));
            art.uiNatural(c, "pattern_bg_bottom.png", 284, 230);
            art.uiImage(c, "common_boldline.png", new RectF(0, 243, 640, 247));
        }, null);
        surface(panel, "本地领取", 617, 0, 23, 23, canOpenGrants,
                c -> art.uiNatural(c, "button_addiapp.png", 0, 0), this::openGrants);
        surface(panel, null, 552, 1, 64, 21, true, c -> {
            art.uiNatural(c, "medals.png", 0, 0);
            art.text(c, "font_char_2", Integer.toString(hq.optInt("medals")), 16, 4, Color.WHITE);
        }, null);
        for (int i = 0; i < 12; ++i) {
            int x = 66 + i % 6 * 86, y = 85 + i / 6 * 105;
            if (i >= roster.length()) {
                final boolean locked = i >= hq.optInt("slots");
                surface(panel, (locked ? "未解锁栏位 " : "空余栏位 ") + (i + 1), x, y, 78, 78, !locked || canOpenGrants,
                        c
                        -> art.uiNatural(c, locked ? "button_lock.png" : "button_add_generals.png", 0, 0),
                        locked ? () -> openGrants(true) : actions::academy)
                    .setTag("tutorial:grid_general:" + i);
                continue;
            }
            JSONArray row = roster.optJSONArray(i);
            int id = row.optInt(0);
            boolean used = false;
            if (usedCommanders != null)
                for (int entry = 0; entry < usedCommanders.length(); ++entry)
                    if (usedCommanders.optInt(entry) == id) used = true;
            final String deploymentLabel;
            if (row.optInt(5) >= 0)
                deploymentLabel = "上阵";
            else if (used)
                deploymentLabel = "已出阵";
            else
                deploymentLabel = "";
            String cardLabel = "选择将领 " + description(row);
            if (!atHome && used) cardLabel += " 本局已出阵";
            surface(panel, cardLabel, x, y, 78, 98, true,
                    c
                    -> {
                        card(c, row);
                        if (id == commanderId)
                            art.uiBox(c, "item_selected_ex.png", new RectF(0, 0, 78, 78), 4);
                        if (!atHome && !deploymentLabel.isEmpty()) {
                            art.uiImage(c, "general_nameboard.png", new RectF(0, 55, 78, 77));
                            centered(c, "font_text_3", deploymentLabel, 0, 57, 78, Color.WHITE);
                        }
                    },
                    () -> {
                        commanderId = id;
                        render();
                    })
                .setTag("tutorial:grid_general:" + i);
            surface(panel, "查看将领 " + name.apply(id), x + 54, y + 2, 23, 23, true,
                    c -> art.uiImage(c, "button_generalinfo_blue.png", new RectF(0, 0, 23, 23)), () -> {
                        commanderId = id;
                        page = 1;
                        render();
                    });
            if (!atHome && id == commanderId && row.optInt(19) != 0)
                button("上阵", "button_confirm_blue.png", x + 10, y + 49, 59, 26, true, () -> actions.deploy(id));
        }
    }
    private void openGrants() { openGrants(false); }
    private void openGrants(boolean showSlots) {
        if (!atHome || owner.tutorialState() != null || hq.optBoolean("legacy")) return;
        page = 9;
        grantFeedback = "";
        grantsScroll = null;
        initialGrantScroll = showSlots ? -1 : 0;
        render();
    }
    private void grants(int scrollX) {
        try {
            // Frozen form_buymedal supplies the original full-screen card strip.
            JSONObject children = art.selectionForm("form_buymedal").getJSONObject("children");
            JSONObject listBounds = children.getJSONObject("lbox_medal").getJSONObject("attributes");
            int listX = listBounds.getInt("x"), listY = listBounds.getInt("y");
            int listWidth = listBounds.getInt("w"), listHeight = listBounds.getInt("h");
            int stride = listBounds.getInt("itemh") + listBounds.getInt("interval");
            surface(panel, null, 0, 23, 640, 49, true, c -> {
                art.uiNatural(c, "pattern_inapp.png", 206, 18);
                int saved = c.save();
                c.translate(432, 18);
                c.scale(-1, 1);
                art.uiNatural(c, "pattern_inapp.png", 0, 0);
                c.restoreToCount(saved);
                art.uiNatural(c, "pattern_stage_intro.png", 304, 13);
                art.uiImage(c, "common_boldline.png", new RectF(0, 37, 640, 39));
            }, null);
            JSONArray products = hq.getJSONArray("grants");
            HorizontalScrollView scroll = new HorizontalScrollView(getContext());
            grantsScroll = scroll;
            scroll.setContentDescription("本地领取商品 横向滑动");
            scroll.setHorizontalScrollBarEnabled(false);
            FrameLayout list = new FrameLayout(getContext());
            list.setLayoutParams(new FrameLayout.LayoutParams(
                Math.round(Math.max(listWidth, products.length() * stride) * scale),
                Math.round(listHeight * scale)));
            scroll.addView(list);
            put(panel, scroll, listX, listY, listWidth, listHeight);
            int targetScroll = scrollX < 0 ? Math.round(products.length() * stride * scale) : scrollX;
            scroll.post(() -> scroll.scrollTo(targetScroll, 0));
            for (int i = 0; i < products.length(); ++i) {
                JSONArray product = products.getJSONArray(i);
                final int id = product.getInt(0), kind = product.getInt(1), quantity = product.getInt(2);
                final boolean capped = kind == 2 && hq.optInt("slots") >= 12;
                String label = kind == 2 ? capped ? "将领栏位已满 12/12" : "将领栏位 +" + quantity
                    : "本地领取 " + quantity + (kind == 0 ? " 勋章" : " 徽章");
                surface(list, label, i * stride, 0, 112, 185, product.getInt(3) != 0, c -> {
                    if (kind == 2) {
                        art.uiImage(c, "gray_board.png", new RectF(0, 0, 112, 155));
                        art.uiNatural(c, "button_lock.png", 17, 22);
                        centered(c, "font_text_2", "将领栏位 +1", 0, 123, 112, Color.DKGRAY);
                    } else {
                        art.uiNatural(c, kind == 0 ? "button_iapp_medal_" + (id + 1) + ".png"
                                                  : "button_iapp_badge.png", 0, 0);
                        String amount = Integer.toString(quantity);
                        float x = 108 - art.textWidth("font_char_4", amount);
                        art.uiNatural(c, kind == 0 ? "medals.png" : "badges.png", x - 16, 136);
                        art.text(c, "font_char_4", amount, x, 137, Color.WHITE);
                    }
                    Paint price = new Paint();
                    price.setColor(0xffff7000);
                    c.drawRect(0, 157, 112, 185, price);
                    centered(c, "font_text_4", capped ? "栏位已满" : "本地领取", 0, 162, 112, Color.WHITE);
                }, () -> actions.grant(id));
            }
            String balances = "勋章 " + hq.optInt("medals") + "    徽章 " + hq.optInt("badges") +
                              "    将领栏位 " + hq.optInt("slots") + "/12";
            surface(panel, balances, 0, 266, 640, 54, true, c -> {
                art.uiImage(c, "common_boldline.png", new RectF(0, 0, 640, 2));
                art.uiNatural(c, "medals.png", 120, 16);
                art.text(c, "font_char_4", Integer.toString(hq.optInt("medals")), 137, 14, Color.DKGRAY);
                art.uiNatural(c, "badges.png", 432, 16);
                art.text(c, "font_char_4", Integer.toString(hq.optInt("badges")), 452, 14, Color.DKGRAY);
                String feedback = "栏位 " + hq.optInt("slots") + "/12";
                if (!grantFeedback.isEmpty()) feedback += grantFeedback.startsWith("领取未完成") ? " · 领取失败" : " · 已保存";
                centered(c, "font_text_1", feedback, 238, 16, 170, Color.DKGRAY);
                art.uiNatural(c, "pattern_bg_bottom.png", 284, 37);
                art.uiImage(c, "common_boldline.png", new RectF(0, 50, 640, 54));
            }, null);
        } catch (JSONException failure) {
            android.util.Log.e("EW4Headquarters", "Original grant layout failed", failure);
            String message = "商店布局加载失败：" + failure.getMessage();
            surface(panel, message, 20, 80, 600, 80, true,
                    c -> art.text(c, art.textLayout("font_text_2", message, 600), 0, 0, Color.DKGRAY), null);
        }
    }
    private void details() {
        JSONArray row = commander();
        surface(panel, description(row), 2, 30, 78, 98, true, c -> card(c, row), null);
        surface(panel, null, 82, 30, 194, 74, true, c -> {
            frame(c, 0, 0, 194, 74);
            centered(c, "font_text_2", "装备", 3, 4, 100, Color.DKGRAY);
            for (int i = 0; i < 2; ++i) {
                int item = row.optInt(6 + i);
                if (item >= 0)
                    art.uiImage(c, art.itemInfo(item).getString("image"),
                                new RectF(5 + i * 50, 23, 50 + i * 50, 68));
            }
        }, null);
        if (inspected == null) {
            button("整编", "btn_common_org.png", 189, 33, 83, 33, atHome, () -> {
                donorId = -1;
                page = 7;
                render();
            });
            button("物品", "btn_common_blue.png", 189, 68, 83, 33, true, () -> {
                page = 2;
                selectedItem = -1;
                equippedSlot = -1;
                render();
            });
        }
        JSONArray skills = row.optJSONArray(18);
        for (int i = 0; i < skills.length(); ++i) {
            final int skill = skills.optInt(i);
            if (skill < 0)
                continue;
            surface(panel, "技能 " + skill, 278, 30 + i * 19, 160, 19, true,
                    c
                    -> {
                        JSONObject data = art.skillInfo(skill);
                        art.uiImage(c, data.getString("image"), new RectF(2, 1, 19, 18));
                        art.text(c, "font_text_2", data.getString("name"), 25, 3, Color.DKGRAY);
                        frame(c, 0, 0, 160, 19);
                    },
                    () -> {
                        try {
                            JSONObject data = art.skillInfo(skill);
                            messageTitle = data.getString("name");
                            messageText = data.getString("description");
                            messageReturnPage = 1;
                            page = 3;
                            render();
                        } catch (JSONException error) {
                            throw new IllegalStateException(error);
                        }
                    });
        }
        surface(panel, (inspected == null ? "晋升 " : "军衔与爵位 ") + description(row), 2, 130, 78, 85, inspected == null && row.optInt(11) != 0, c -> {
            frame(c, 0, 0, 78, 85);
            for (int kind = 0; kind < 2; ++kind) {
                int level = row.optInt(1 + kind), y = 5 + 42 * kind;
                if (level > 0)
                    art.uiImage(c, (kind == 0 ? "rank_" : "class_") + level + ".png", new RectF(8, y, 33, y + 25));
                art.uiNatural(c, kind == 0 ? "marker_hp_dark.png" : "marker_recover_dark.png", 49, y + 3);
                centered(c, "font_char_2", Integer.toString(row.optInt(kind == 0 ? 12 : 14)), 36, y + 20, 40,
                         Color.DKGRAY);
                art.text(c, "font_char_2", Integer.toString(row.optInt(3 + kind)), 7, y + 29, Color.DKGRAY);
            }
        }, inspected == null ? () -> actions.promotion(commanderId) : null);
        String[] titles = {"步兵", "骑兵", "炮兵", "海军", "要塞", "经济", "行军", "训练"};
        JSONArray abilities = row.optJSONArray(16);
        for (int i = 0; i < 8; i++) {
            final int stat = i, value = i < 7 ? abilities.optInt(i) : row.optInt(17);
            surface(panel, titles[i] + " " + value, 82 + i / 4 * 178, 106 + i % 4 * 27, 178, 27, true, c -> {
                frame(c, 0, 0, 178, 27);
                art.text(c, "font_text_2", titles[stat], 5, 7, Color.DKGRAY);
                for (int n = 0; n < value; ++n)
                    art.uiImage(c, "star_middle.png", new RectF(45 + n * 14, 7, 58 + n * 14, 20));
            }, null);
        }
    }
    private JSONArray preview(int id) {
        JSONArray current = commander();
        JSONArray choices = current == null ? null : current.optJSONArray(22);
        if (choices != null)
            for (int i = 0; i < choices.length(); ++i)
                if (choices.optJSONArray(i).optInt(0) == id)
                    return choices.optJSONArray(i);
        return null;
    }
    private void donorItems(Canvas c, JSONArray donor) throws Exception {
        if (donor != null)
            for (int i = 0; i < 2; ++i) {
                int item = donor.optInt(6 + i);
                if (item >= 0)
                    art.uiImage(c, art.itemInfo(item).getString("image"), new RectF(i * 55, 0, i * 55 + 45, 45));
            }
    }
    private void regroup(int scrollX) {
        JSONArray source = commander(), donor = row(donorId), next = preview(donorId);
        surface(panel, "保留将领 " + description(source), 160, 37, 78, 98, true, c -> card(c, source), null);
        if (donor != null)
            surface(panel, "消耗将领 " + description(donor), 331, 37, 78, 98, true, c -> card(c, donor), null);
        surface(panel, null, 243, 48, 83, 44, true,
                c -> art.uiImage(c, "arrow_reoganizion.png", new RectF(0, 0, 83, 44)), null);
        String result = next == null ? "整编预览" : "整编预览 军衔 " + next.optInt(1) + " 爵位 " + next.optInt(2) +
            " 经验 " + next.optInt(3) + " / " + next.optInt(4) + " 能力 " + next.optJSONArray(7);
        surface(panel, result, 8, 37, 146, 120, true, c -> {
            frame(c, 0, 0, 146, 120);
            art.uiImage(c, "infomarker_board.png", new RectF(0, 0, 146, 26));
            centered(c, "font_text_2", "预览", 0, 6, 146, Color.WHITE);
            for (int k = 0; k < 2; ++k) {
                int rank = next == null ? source.optInt(1 + k) : next.optInt(1 + k);
                if (rank > 0)
                    art.uiImage(c, (k == 0 ? "rank_" : "class_") + rank + ".png",
                                new RectF(10 + k * 70, 32, 35 + k * 70, 57));
                art.uiNatural(c, k == 0 ? "marker_hp_dark.png" : "marker_recover_dark.png", 51 + k * 67, 30);
                int value = next == null ? source.optInt(k == 0 ? 12 : 14) : next.optInt(5 + k);
                centered(c, "font_char_2", Integer.toString(value), 37 + k * 67, 47, 40,
                         value == source.optInt(k == 0 ? 12 : 14) ? Color.DKGRAY : 0xff418b38);
            }
            if (next != null && donor != null) {
                JSONArray skills = donor.optJSONArray(18);
                int line = 0;
                for (int i = 0; i < skills.length() && line < 2; ++i) {
                    int skill = skills.optInt(i);
                    if (skill < 33 || skill > 39) continue;
                    int y = 67 + line++ * 27;
                    art.uiImage(c, art.skillInfo(skill).getString("image"), new RectF(4, y, 27, y + 23));
                    for (int n = 0; n < next.optJSONArray(7).optInt(skill - 33); ++n)
                        art.uiImage(c, "star_middle.png", new RectF(36 + n * 20, y + 4, 49 + n * 20, y + 17));
                }
            }
        }, null);
        surface(panel, "被消耗装备", 415, 37, 146, 120, true, c -> {
            frame(c, 0, 0, 146, 120);
            art.uiImage(c, "infomarker_board.png", new RectF(0, 0, 146, 26));
            centered(c, "font_text_2", "装备物品", 0, 6, 146, Color.WHITE);
            c.translate(22, 51);
            donorItems(c, donor);
        }, null);
        button("整编确认", "整编", "btn_common_red.png", 243, 100, 83, 35, next != null, () -> {
            page = 8;
            render();
        });
        surface(panel, "注意：被整编的将领和物品会消失", 0, 164, 640, 15, true,
                c -> centered(c, "font_text_2", "注意：被整编的将领和物品会消失", 0, 0, 640, Color.DKGRAY), null);
        HorizontalScrollView scroll = new HorizontalScrollView(getContext());
        regroupScroll = scroll;
        FrameLayout list = new FrameLayout(getContext());
        JSONArray roster = hq.optJSONArray("roster");
        list.setLayoutParams(new FrameLayout.LayoutParams(Math.round(Math.max(550, roster.length() * 88) * scale),
                                                         Math.round(98 * scale)));
        scroll.addView(list);
        put(panel, scroll, 24, 190, 550, 98);
        scroll.post(() -> scroll.scrollTo(scrollX, 0));
        for (int i = 0; i < roster.length(); ++i) {
            JSONArray candidate = roster.optJSONArray(i);
            int id = candidate.optInt(0);
            surface(list, "选择被整编将领 " + description(candidate), i * 88, 0, 78, 98,
                    preview(id) != null, c -> {
                        card(c, candidate);
                        if (id == donorId)
                            art.uiBox(c, "item_selected_ex.png", new RectF(0, 0, 78, 78), 4);
                    }, () -> { donorId = id; render(); });
        }
    }
    private void confirmRegroup() {
        JSONArray donor = row(donorId);
        surface(panel, "被整编的将领和物品会消失", 0, 30, 320, 35, true, c -> {
            centered(c, "font_text_2", "被整编的将领和物品会消失", 0, 0, 320, Color.DKGRAY);
            centered(c, "font_text_2", "确定要整编吗?", 0, 17, 320, Color.DKGRAY);
        }, null);
        surface(panel, "消耗将领 " + description(donor), 50, 70, 78, 98, true, c -> card(c, donor), null);
        surface(panel, "消耗装备 " + donor.optInt(6) + " / " + donor.optInt(7), 137, 70, 132, 98, true,
                c -> { frame(c, 0, 0, 132, 98); c.translate(14, 26); donorItems(c, donor); }, null);
        button("确定整编", "确定", "btn_common_red.png", 50, 182, 75, 30, true,
               () -> actions.regroup(commanderId, donorId));
        button("取消整编", "取消", "btn_common_blue.png", 195, 182, 75, 30, true, this::back);
    }
    private JSONArray offer(int slot) {
        JSONArray offers = (battleShop == null ? hq : battleShop).optJSONArray("shop");
        for (int i = 0; i < offers.length(); ++i)
            if (offers.optJSONArray(i).optInt(0) == slot)
                return offers.optJSONArray(i);
        return null;
    }
    private void itemCell(FrameLayout parent, String label, int x, int y, int item, int quantity, boolean selected,
                          boolean available, Runnable action) {
        surface(parent, label, x, y, 45, 45, true, c -> {
            frame(c, 0, 0, 45, 45);
            if (item >= 0) {
                art.uiImage(c, art.itemInfo(item).getString("image"), new RectF(0, 0, 45, 45));
                if (quantity > 0)
                    art.text(c, "font_char_2", Integer.toString(quantity), 29, 32, Color.WHITE);
                if (!available) {
                    Paint shade = new Paint();
                    shade.setColor(0x88000000);
                    c.drawRect(0, 0, 45, 45, shade);
                }
                if (selected)
                    art.uiBox(c, "item_selected_ex.png", new RectF(0, 0, 45, 45), 4);
            }
        }, action);
    }
    private void store(int scrollY) {
        surface(panel, null, 290, 3, 130, 23, true, c -> {
            art.uiNatural(c, "medals.png", 2, 3);
            art.text(c, "font_char_2", Integer.toString(hq.optInt("medals")), 23, 9, Color.WHITE);
        }, null);
        surface(panel, "商人", 0, 30, 78, 98, true, c -> {
            art.namedPortrait(c, "Merchant.png", new RectF(0, 0, 78, 78));
            art.uiNatural(c, "general_nameboard.png", 0, 78);
            centered(c, "font_text_2", "商人", 0, 80, 78, Color.DKGRAY);
        }, null);
        for (int i = 0; i < 14; ++i) {
            final int slot = i;
            JSONArray offer = offer(i);
            int item = offer == null ? -1 : offer.optInt(1);
            boolean available = offer != null && offer.optInt(3) != 0;
            itemCell(panel, item < 0 ? "空货架 " + (i + 1) : "选择商品 " + item + " 价格 " + offer.optInt(2) + " 货格 " + (i + 1),
                     82 + i % 7 * 49, 32 + i / 7 * 49, item, 0, buying && storeSlot == i, available,
                     item < 0 ? null : () -> {
                         buying = true;
                         storeSlot = slot;
                         render();
                     });
        }
        JSONArray slots = (battleShop == null ? hq : battleShop).optJSONArray("inventorySlots");
        inventoryScroll = new ScrollView(getContext());
        FrameLayout grid = new FrameLayout(getContext());
        inventoryScroll.addView(grid,
                                new ScrollView.LayoutParams(Math.round(345 * scale), Math.round(196 * scale)));
        for (int i = 0; i < slots.length(); ++i) {
            final int index = i;
            JSONArray row = slots.optJSONArray(i);
            int quantity = row.optInt(1), item = quantity > 0 ? row.optInt(0) : -1;
            itemCell(grid, item < 0 ? "空库存 " + (i + 1) : "选择库存 " + item + " 数量 " + quantity,
                     2 + i % 7 * 49, 2 + i / 7 * 49, item, quantity, !buying && storeSlot == i, true,
                     item < 0 ? null : () -> {
                         buying = false;
                         storeSlot = index;
                         render();
                     });
        }
        put(panel, inventoryScroll, 0, 161, 345, 98);
        ScrollView scroll = inventoryScroll;
        scroll.post(() -> scroll.scrollTo(0, scrollY));
        JSONArray selected = storeSlot < 0 ? null : buying ? offer(storeSlot) : slots.optJSONArray(storeSlot);
        final int item = selected == null ? -1 : selected.optInt(buying ? 1 : 0);
        final int price = selected == null ? 0 : selected.optInt(2);
        final int adjustment = selected == null || battleShop == null ? 0 : selected.optInt(buying ? 5 : 3);
        surface(panel, item < 0 ? "选择商品或库存" : (buying ? "购买价格 " : "出售所得 ") + price + " 勋章", 0,
                129, 425, 31, true, c -> {
                    art.uiImage(c, "gray_board.png", new RectF(0, 0, 425, 31));
                    art.uiImage(c, "general_nameboard.png", new RectF(100, 0, 325, 31));
                    if (item >= 0) {
                        JSONObject info = art.itemInfo(item);
                        centered(c, "font_text_2", info.getString("name"), 0, 0, 100, Color.DKGRAY);
                        art.uiImage(c, "medals.png", new RectF(20, 17, 31, 29));
                        art.text(c, "font_char_2", Integer.toString(price), 40, 20, Color.DKGRAY);
                        if (adjustment > 0)
                            art.text(c, "font_text_1", (buying ? "-" : "+") + adjustment + "%", 62, 18, Color.RED);
                        art.text(c, art.textLayout("font_text_1", info.getString("description"), 223), 101, 0,
                                 Color.DKGRAY);
                    }
                }, null);
        surface(panel, "物品库", 347, 161, 78, 98, true, c -> {
            if (battleShop != null) {
                int buyerId = battleShop.optInt("commander", -1);
                if (buyerId >= 0) art.portrait(c, buyerId, new RectF(0, 0, 78, 78));
            } else {
                JSONArray buyer = commander();
                if (buyer == null && hq.optJSONArray("roster").length() > 0)
                    buyer = hq.optJSONArray("roster").optJSONArray(0);
                if (buyer != null) art.portrait(c, buyer.optInt(0), new RectF(0, 0, 78, 78));
            }
            art.uiNatural(c, "general_nameboard.png", 0, 78);
            centered(c, "font_text_2", "物品库", 0, 80, 78, Color.DKGRAY);
        }, null);
        boolean allowed = item >= 0 && (buying ? selected.optInt(4) != 0 : selected.optInt(1) > 0);
        button(buying ? "购买商品 " + item : "出售物品 " + item, buying ? "购买" : "出售",
               "button_confirm_blue.png", 348, 131, 70, 26, allowed, () -> {
                   if (shopActions != null) {
                       if (buying) shopActions.buy(storeSlot, item);
                       else shopActions.sell(item);
                   } else if (buying)
                       actions.buy(storeSlot, item);
                   else
                       actions.sell(item);
               });
    }
    private String continent(int id) { return id == 0 ? "欧洲" : id == 1 ? "美洲" : "亚洲"; }
    private void princesses() {
        button("征服记录", "btn_common_blue.png", 378, 3, 84, 23, true, () -> {
            page = 6;
            render();
        });
        JSONArray princesses = conquest.optJSONArray("princesses");
        for (int i = 0; i < princesses.length(); ++i) {
            JSONArray row = princesses.optJSONArray(i);
            final int id = row.optInt(0), commander = row.optInt(1);
            boolean unlocked = row.optInt(4) != 0, claimed = row.optInt(5) != 0;
            int x = 50 + i % 4 * 98, y = 35 + i / 4 * 129;
            String condition = continent(row.optInt(2)) + "统治值超过 " + row.optInt(3);
            String state = claimed ? "已领取" : unlocked ? "已解锁" : condition;
            surface(panel, "公主 " + name.apply(commander) + " " + state, x, y, 78, 98, true,
                    c
                    -> {
                        if (unlocked)
                            art.portrait(c, commander, new RectF(0, 0, 78, 78));
                        else
                            art.princessSketch(c, commander, new RectF(0, 0, 78, 78));
                        art.uiNatural(c, "general_nameboard.png", 0, 78);
                        centered(c, "font_text_2", name.apply(commander), 0, 80, 78, Color.DKGRAY);
                    },
                    () -> {
                        messageTitle = name.apply(commander);
                        messageText = state + "\n" + condition + "\n最高统治值 " +
                                      Math.min(999, conquest.optJSONArray("scores").optInt(row.optInt(2))) +
                    (unlocked && !claimed && row.optInt(6) == 0 ? "\n当前无法领取，请检查总部空位及是否已拥有" : "");
                        messageReturnPage = 5;
                        page = 3;
                        render();
                    });
            button("领取公主 " + name.apply(commander), claimed ? "已领取" : "领取", "button_confirm_blue.png",
                   x + 10, y + 100, 55, 22, row.optInt(6) != 0, () -> actions.claimPrincess(id));
        }
    }
    private void conquestRecords() {
        JSONArray scores = conquest.optJSONArray("scores"), countries = conquest.optJSONArray("countries");
        StringBuilder text = new StringBuilder();
        for (int i = 0; i < 3; ++i)
            text.append(continent(i)).append("最高统治值 ").append(Math.min(999, scores.optInt(i))).append('\n');
        for (int i = 0; i < countries.length(); ++i) {
            JSONObject row = countries.optJSONObject(i);
            JSONArray names = row.optJSONArray("names");
            text.append('\n').append(scenarioName.apply(row.optString("file"))).append("：");
            if (names.length() == 0)
                text.append("暂无通关国家");
            for (int j = 0; j < names.length(); ++j)
                text.append(j == 0 ? "" : "、").append(names.optString(j));
            text.append('\n');
        }
        String value = text.toString();
        float[] layout = art.textLayout("font_text_1", value, 440);
        int height = (int)Math.ceil(layout[1] * 15 + 6);
        ScrollView scroll = new ScrollView(getContext());
        FrameLayout contents = new FrameLayout(getContext());
        scroll.addView(contents, new ScrollView.LayoutParams(Math.round(444 * scale), Math.round(height * scale)));
        surface(contents, value, 2, 0, 440, height, true, c -> art.text(c, layout, 0, 2, Color.DKGRAY), null);
        put(panel, scroll, 12, 34, 444, 214);
    }
    private void equipment(int scrollY) {
        JSONArray row = commander(), roster = hq.optJSONArray("roster");
        surface(panel, description(row), 5, 52, 78, 98, true, c -> card(c, row), null);
        for (int direction : new int[] {-1, 1}) {
            surface(panel, direction < 0 ? "上一位将领" : "下一位将领", direction < 0 ? 5 : 45, 31, 38, 20,
                    roster.length() > 1,
                    c
                    -> art.uiNatural(c, direction < 0 ? "button_changegeneral.png" : "button_changegeneral_2.png",
                                     0, 0),
                    () -> {
                        int index = 0;
                        while (roster.optJSONArray(index).optInt(0) != commanderId)
                            index++;
                        commanderId =
                            roster.optJSONArray((index + direction + roster.length()) % roster.length()).optInt(0);
                        selectedItem = -1;
                        equippedSlot = -1;
                        render();
                    });
        }
        surface(panel, null, 89, 31, 110, 52, true, c -> {
            frame(c, 0, 0, 110, 52);
            for (int kind = 0; kind < 2; ++kind) {
                int level = row.optInt(1 + kind);
                if (level > 0)
                    art.uiImage(c, (kind == 0 ? "rank_" : "class_") + level + ".png",
                                new RectF(15 + kind * 54, 5, 40 + kind * 54, 30));
                art.uiNatural(c, kind == 0 ? "marker_hp_dark.png" : "marker_recover_dark.png", 8 + kind * 54, 32);
                art.text(c, "font_char_2", Integer.toString(row.optInt(kind == 0 ? 12 : 14)), 26 + kind * 54, 38,
                         Color.DKGRAY);
            }
        }, null);
        surface(panel, null, 88, 85, 110, 16, true,
                c -> centered(c, "font_text_2", "装备", 0, 0, 110, Color.DKGRAY), null);
        for (int i = 0; i < 2; ++i) {
            final int slot = i, item = row.optInt(6 + i);
            surface(panel, item < 0 ? "空装备槽 " + (i + 1) : "已装备 " + item, 93 + i * 55, 106, 45, 45,
                    item >= 0,
                    c
                    -> {
                        frame(c, 0, 0, 45, 45);
                        if (item >= 0)
                            art.uiImage(c, art.itemInfo(item).getString("image"), new RectF(0, 0, 45, 45));
                        if (equippedSlot == slot)
                            art.uiBox(c, "item_selected_ex.png", new RectF(0, 0, 45, 45), 4);
                    },
                    () -> {
                        selectedItem = item;
                        equippedSlot = slot;
                        render();
                    });
        }
        surface(panel, selectedItem < 0 ? "选择物品查看说明" : "物品说明 " + selectedItem, 205, 31, 142, 98,
                true, c -> {
                    frame(c, 0, 0, 142, 98);
                    if (selectedItem >= 0) {
                        JSONObject info = art.itemInfo(selectedItem);
                        centered(c, "font_text_2", info.getString("name"), 0, 4, 142, Color.DKGRAY);
                        art.text(c, art.textLayout("font_text_1", info.getString("description"), 135), 4, 23,
                                 Color.DKGRAY);
                    }
                }, null);
        boolean allowed = false;
        if (selectedItem >= 0) {
            if (equippedSlot >= 0)
                allowed = row.optJSONArray(21).optInt(equippedSlot) != 0;
            else {
                JSONArray available = row.optJSONArray(20);
                for (int i = 0; i < available.length(); ++i)
                    allowed |= available.optInt(i) == selectedItem;
            }
        }
        button(equippedSlot < 0 ? "装备" : "卸下", "button_confirm_blue.png", 215, 132, 55, 21, allowed, () -> {
            if (equippedSlot >= 0)
                actions.unequip(commanderId, equippedSlot);
            else
                actions.equip(commanderId, selectedItem);
        });
        inventoryScroll = new ScrollView(getContext());
        inventoryScroll.setFillViewport(false);
        FrameLayout grid = new FrameLayout(getContext());
        JSONArray slots = hq.optJSONArray("inventorySlots");
        inventoryScroll.addView(grid,
                                new ScrollView.LayoutParams(Math.round(342 * scale), Math.round(192 * scale)));
        for (int i = 0; i < slots.length(); ++i) {
            JSONArray item = slots.optJSONArray(i);
            final int id = item.optInt(0), quantity = item.optInt(1);
            surface(grid, quantity > 0 ? "库存物品 " + id + " 数量 " + quantity : "空物品槽 " + (i + 1),
                    i % 7 * 49, i / 7 * 48, 45, 45, quantity > 0, c -> {
                        frame(c, 0, 0, 45, 45);
                        if (quantity > 0) {
                            art.uiImage(c, art.itemInfo(id).getString("image"), new RectF(0, 0, 45, 45));
                            art.text(c, "font_char_2", Integer.toString(quantity), 29, 32, Color.WHITE);
                            if (selectedItem == id && equippedSlot < 0)
                                art.uiBox(c, "item_selected_ex.png", new RectF(0, 0, 45, 45), 4);
                        }
                    }, quantity > 0 ? () -> {
                        selectedItem = id;
                        equippedSlot = -1;
                        render();
                    } : null);
        }
        put(panel, inventoryScroll, 6, 161, 342, 95);
        ScrollView scroll = inventoryScroll;
        scroll.post(() -> scroll.scrollTo(0, scrollY));
    }
    @Override
    public void show() {
        super.show();
        getWindow().setLayout(Math.round(pageWidth * scale), Math.round(pageHeight * scale));
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
                                                         View.SYSTEM_UI_FLAG_FULLSCREEN |
                                                         View.SYSTEM_UI_FLAG_HIDE_NAVIGATION);
        owner.attachTutorial(this);
    }
    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        return owner.tutorialIntercept(event) || super.dispatchTouchEvent(event);
    }
}
