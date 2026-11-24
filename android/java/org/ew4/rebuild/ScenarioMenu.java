package org.ew4.rebuild;

import android.app.Dialog;
import android.content.Context;
import android.graphics.*;
import android.view.*;
import android.widget.*;
import java.util.*;
import org.json.*;

/** Original selection artwork; the supplied career snapshot owns all eligibility. */
final class ScenarioMenu extends Dialog {
    interface Actions {
        void start(String file, int country);
        void countries(String file, ScenarioMenu menu);
        void load(int mode);
        void error(String message);
        void home(String action);
        void world(ScenarioMenu menu);
    }
    private interface Drawing {
        void draw(Canvas canvas) throws Exception;
    }
    private final BattlefieldArt art;
    private JSONObject state;
    private final JSONObject labels;
    private final Actions actions;
    private Page page;
    private Runnable back;
    private boolean loading;
    private boolean homeEntry;
    private boolean showingAchievements;
    private final String[] themes = {"france", "coalition", "holyroman", "east", "usa", "uk"};
    void updateState(JSONObject next) {
        state = next;
        if (showingAchievements) achievements();
    }

    ScenarioMenu(Context context, BattlefieldArt art, JSONObject state, JSONObject labels, Actions actions) {
        super(context, android.R.style.Theme_Material_Light_NoActionBar_Fullscreen);
        this.art = art;
        this.state = state;
        this.labels = labels;
        this.actions = actions;
        setOnKeyListener((d, key, event) -> {
            if (key != KeyEvent.KEYCODE_BACK)
                return false;
            if (event.getAction() == KeyEvent.ACTION_UP)
                back.run();
            return true;
        });
    }

    @Override
    public void show() {
        super.show();
        getWindow().setLayout(-1, -1);
        getWindow().getDecorView().setSystemUiVisibility(
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN |
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN |
            View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
    }

    private String label(String group, String key, String fallback) {
        JSONObject values = labels.optJSONObject(group);
        return values == null ? fallback : values.optString(key, fallback);
    }

    private JSONObject child(JSONObject form, String id) throws JSONException {
        return form.getJSONObject("children").getJSONObject(id).getJSONObject("attributes");
    }

    private RectF bounds(JSONObject a) {
        float x = (float)a.optDouble("x"), y = (float)a.optDouble("y");
        return new RectF(x, y, x + (float)a.optDouble("w"), y + (float)a.optDouble("h"));
    }

    private void centered(Canvas canvas, String font, String text, float x, float y, float width, int color)
        throws Exception {
        art.text(canvas, font, text, x + Math.max(0, (width - art.textWidth(font, text)) / 2), y, color);
    }

    private void begin(String title, Drawing background, Runnable backAction) {
        begin(title,background,backAction,null);
    }

    private void begin(String title, Drawing background, Runnable backAction, WorldAtlasArt atlas) {
        showingAchievements = false;
        loading = false;
        back = backAction;
        page = new Page(getContext(), background);
        page.setContentDescription(title);
        setContentView(page);
        page.put(new Surface(640, 23, c -> {
                       if (atlas != null) {
                           atlas.heading(c);
                           return;
                       }
                       art.uiBox(c, "form_title.png", new RectF(0, 0, 640, 23), 10);
                     centered(c, "font_text_4", title, 0, 3, 640, Color.WHITE);
                 }), new RectF(0, 0, 640, 23));
        button("返回", new RectF(0, 0, 23, 23), c -> {
            if (atlas != null) atlas.back(c);
            else art.uiNatural(c,"button_back.png",0,0);
        }, () -> back.run());
    }

    private void loadButton(int mode) {
        button("读取游戏", new RectF(558, 0, 640, 23),
               c
               -> {
                   art.uiNatural(c, "button_load.png", 0, 0);
                   centered(c, "font_text_3", "读取", 23, 5, 59, Color.WHITE);
               },
               () -> {
                   if (!homeEntry)
                       dismiss();
                   actions.load(mode);
               });
    }

    private void background(Canvas canvas, JSONObject form) throws Exception {
        JSONObject a = form.getJSONObject("attributes");
        int x = a.getInt("tx"), y = a.getInt("ty");
        art.texture(canvas, a.getString("back"), new Rect(x, y, x + a.getInt("tw"), y + a.getInt("th")),
                    new RectF(0, 0, 640, 320));
    }

    private void mainBackground(Canvas c) throws Exception {
        JSONObject form = art.selectionForm("form_mainmenu");
        art.campaignPrint.frontispiece(c,new RectF(0,0,640,320));
        JSONObject title = child(form, "image_title");
        art.campaignPrint.title(c,(float)title.getDouble("x"),(float)title.getDouble("y"));
    }

    void home(boolean instructions) {
        showingAchievements = false;
        homeEntry = true;
        setCanceledOnTouchOutside(false);
        if (instructions) {
            instructions(() -> {
                actions.home("notice-read");
                home(false);
            });
            return;
        }
        try {
            loading = false;
            back = () -> actions.home("exit");
            page = new Page(getContext(), this::mainBackground);
            page.setContentDescription("欧陆战争4 主菜单");
            setContentView(page);
            JSONObject menu = art.selectionForm("form_mainmenu").getJSONObject("children").getJSONObject("menu");
            JSONObject origin = menu.getJSONObject("attributes"), text = art.homeText();
            String[] ids = {"btn_battle", "btn_conquest", "btn_tutorials", "btn_hq", "btn_options"};
            for (int i = 0; i < ids.length; i++) {
                JSONObject a = child(menu, ids[i]);
                String name = text.getString(new String[] {"btn2_campaign", "btn2_conquest", "btn2_tutorials",
                                                           "btn2_hq", "btn2_options"}[i]);
                RectF rect = bounds(a);
                rect.offset((float)origin.getDouble("x"), (float)origin.getDouble("y"));
                final int action = i;
                button(name, rect,
                       c
                       -> {
                           art.campaignPrint.menuEntry(c,name,new RectF(0,0,rect.width(),rect.height()),false);
                       },
                       () -> {
                           if (action == 0)
                               campaigns();
                           else if (action == 1)
                               conquests();
                           else
                               actions.home(new String[] {"", "", "tutorials", "hq", "options"}[action]);
                       });
            }
            JSONObject achievement = child(art.selectionForm("form_mainmenu"), "btn_achi");
            RectF achiRect = bounds(achievement);
            button("成就与统治记录", achiRect, c -> {
                art.chrome.panel(c, 0, 0, achiRect.width(), achiRect.height(), false);
                float pad = Math.min(achiRect.width(), achiRect.height()) * 0.14f;
                art.chrome.symbol(c, "achievement", pad, pad,
                                  Math.min(achiRect.width(), achiRect.height()) - 2 * pad, 0xfffce3a4);
            }, this::achievements);
            if (state.has("slot") || !MainActivity.lastWorldSlot(page.getContext()).isEmpty())
                button("继续游戏", new RectF(524, 8, 632, 35),
                       c
                       -> {
                           art.campaignPrint.menuEntry(c,"继续游戏",new RectF(0,0,108,27),true);
                       },
                       () -> {
                           actions.home("continue");
                       });
            if (MainActivity.hasGlobalExpansion(getContext())) {
                button("1805 全球征服", new RectF(492, 42, 632, 70),
                   c
                   -> {
                       art.campaignPrint.menuEntry(c,"1805 全球征服",new RectF(0,0,140,28),true);
                   },
                   () -> {
                       actions.world(this);
                   });
            }
        } catch (Exception failure) {
            actions.error(failure.getMessage());
        }
    }

    private void achievements() {
        try {
            JSONObject summary = state.getJSONObject("headquarters").getJSONObject("achievements");
            JSONObject conquest = state.getJSONObject("conquest");
            JSONArray stars = summary.getJSONArray("stars"), military = summary.getJSONArray("military"),
                      nobility = summary.getJSONArray("nobility"), years = conquest.getJSONArray("scores");
            begin("成就", c -> art.uiBox(c, "form_back.png", new RectF(0, 0, 640, 320), 18),
                  () -> home(false));
            showingAchievements = true;
            String starText = "战役星数 " + stars.getInt(0) + "/" + stars.getInt(1);
            Surface starView = new Surface(170, 32, c -> {
                art.uiNatural(c, "stage_star.png", 4, 7);
                centered(c, "font_char_4", stars.getInt(0) + "/" + stars.getInt(1), 22, 8, 145, Color.DKGRAY);
            });
            starView.setContentDescription(starText);
            page.put(starView, new RectF(220, 30, 390, 62));
            for (int i = 0; i < 2; ++i) {
                final JSONArray rating = i == 0 ? military : nobility;
                final String name = i == 0 ? "军衔" : "爵位", icon = i == 0 ? "marker_rank.png" : "marker_class.png";
                Surface view = new Surface(120, 38, c -> {
                    art.uiNatural(c, "board_rankclass.png", 0, 0);
                    art.uiNatural(c, icon, 7, 2);
                    art.text(c, "font_char_1", "Lv " + rating.getInt(0), 5, 24, Color.WHITE);
                    art.text(c, "font_char_4", Integer.toString(rating.getInt(1)), 43, 10, Color.DKGRAY);
                });
                view.setContentDescription(name + "等级 " + rating.getInt(0) + " 评分 " + rating.getInt(1));
                page.put(view, new RectF(399 + i * 120, 28, 519 + i * 120, 66));
            }
            button("在线成就 已关闭", new RectF(15, 31, 64, 63),
                   c -> art.uiNatural(c, "button_champion.png", 0, 0),
                   () -> serviceUnavailable("在线成就"));
            button("在线排行榜 已关闭", new RectF(80, 31, 129, 63),
                   c -> art.uiNatural(c, "button_rank.png", 0, 0),
                   () -> serviceUnavailable("在线排行榜"));
            for (int i = 0; i < 3; ++i) {
                final int year = Math.max(0, Math.min(999, years.getInt(i)));
                final String name = new String[] {"欧洲", "美洲", "亚洲"}[i];
                final String icon = new String[] {"button_rule_europa.png", "button_rule_america.png",
                                                  "button_rule_asia.png"}[i];
                Surface continent = new Surface(190, 142, c -> {
                    centered(c, "font_text_4", name, 0, 0, 190, Color.DKGRAY);
                    art.uiImage(c, icon, new RectF(44, 18, 146, 116));
                    centered(c, "font_text_2", "统治 " + year + " 年", 0, 124, 190, Color.DKGRAY);
                });
                continent.setContentDescription(name + "最高统治 " + year + " 年");
                page.put(continent, new RectF(34 + i * 191, 70, 224 + i * 191, 212));
            }
            JSONArray princesses = conquest.getJSONArray("princesses");
            for (int i = 0; i < princesses.length(); ++i) {
                final JSONArray row = princesses.getJSONArray(i);
                final int commander = row.getInt(1);
                final boolean unlocked = row.getInt(4) != 0;
                final String name = label("commanders", Integer.toString(commander), "公主");
                String status = row.getInt(5) != 0 ? "已领取" : unlocked ? "已解锁" : "未解锁";
                button(name + " " + status + " 查看收藏", new RectF(15 + i * 78, 216, 75 + i * 78, 316), c -> {
                    if (unlocked) art.portrait(c, commander, new RectF(0, 0, 60, 60));
                    else art.princessSketch(c, commander, new RectF(0, 0, 60, 60));
                    centered(c, "font_text_1", name, 0, 61, 60, Color.DKGRAY);
                    centered(c, "font_text_1", status, 0, 77, 60, Color.DKGRAY);
                }, () -> actions.home("princesses"));
            }
        } catch (Exception failure) {
            home(false);
            actions.error("成就数据不可用：" + failure.getMessage());
        }
    }

    private void serviceUnavailable(String title) {
        GameDialog.message(getContext(), art, Math.min(page.getWidth() / 640f, page.getHeight() / 320f), title,
            "本版本为离线单机，不连接在线成就或排行榜。当前页面显示本地成就与最高统治记录。",
            "返回", null, null);
    }

    void instructions(Runnable closed) {
        try {
            begin("玩法说明", this::mainBackground, closed);
            page.put(new Surface(400, 250, c -> { art.uiBox(c, "form_back.png", new RectF(0, 0, 400, 250), 18); }),
                     new RectF(120, 35, 520, 285));
            ArrayList<Surface> rows = new ArrayList<>();
            for (String line : art.homeText().getString("html_notice").split("<br>"))
                if (!line.isEmpty())
                    rows.add(paragraph(line, 370));
            page.list(rows, new RectF(135, 45, 505, 239));
            button("进入主菜单", new RectF(265, 247, 375, 278), c -> {
                art.uiBox(c, "btn_common_blue.png", new RectF(0, 0, 110, 31), 8);
                centered(c, "font_text_3", "进入主菜单", 0, 7, 110, Color.WHITE);
            }, closed);
        } catch (Exception failure) {
            actions.error(failure.getMessage());
        }
    }

    void campaigns() {
        try {
            JSONObject form = art.selectionForm("form_selcampaign");
            JSONArray campaigns = state.getJSONArray("campaigns");
            boolean[] unlocked = new boolean[6];
            int[] stars = new int[6];
            HashSet<String> counted = new HashSet<>();
            for (int i = 0; i < campaigns.length(); ++i) {
                JSONObject item = campaigns.getJSONObject(i);
                int line = item.getInt("line");
                unlocked[line] = item.getBoolean("lineUnlocked");
                if (counted.add(line + ":" + item.getInt("mission")))
                    stars[line] += item.getInt("stars");
            }
            begin("剧   本", c -> background(c, form), homeEntry ? () -> home(false) : this::dismiss);
            loadButton(1);
            for (int i = 0; i < 6; ++i) {
                final int line = i;
                JSONObject definition = art.selectionLine(i);
                JSONObject button = child(form, "btn_selcamp_" + (i + 1));
                String image = unlocked[i] ? button.getString("frm1") : "button_choosebattlezone_locked.png";
                String title = definition.getString("title");
                button(title + " · " + stars[i] + " 星" + (unlocked[i] ? "" : " · 未解锁"), bounds(button),
                       c -> art.uiNatural(c, image, 0, 0), () -> {
                           if (unlocked[line])
                               missions(line);
                           else
                               actions.error(line == 2 ? "完成帝国雄鹰或反法同盟战役后解锁"
                                                       : "完成前一战役后解锁");
                       });
            }
        } catch (Exception failure) {
            actions.error(failure.getMessage());
        }
    }

    void conquests() {
        try {
            JSONObject form = art.selectionForm("form_selconquest");
            begin("征   服", c -> background(c, form), homeEntry ? () -> home(false) : this::dismiss);
            loadButton(2);
            for (int i = 1; i <= 6; ++i) {
                String file = "conquest" + i + ".btl";
                JSONObject group = form.getJSONObject("children").getJSONObject("group_conq_" + i);
                JSONObject card = child(group, "btn_selconq_" + i);
                JSONObject region = child(group, "image_pos"), age = child(group, "image_age");
                RectF cardBounds = bounds(group.getJSONObject("attributes"));
                page.put(new Surface(cardBounds.width(), cardBounds.height(),
                                     c -> art.uiBox(c, "common_shadow.png", new RectF(0, 0, 222, 83), 8)),
                         new RectF(cardBounds.left + 7, cardBounds.top + 9, cardBounds.right + 7,
                                   cardBounds.bottom + 9));
                button(label("scenarios", file, file), cardBounds,
                       c
                       -> {
                           art.texture(c, card.getString("tex1"), null, new RectF(0, 0, 221, 83));
                           art.uiNatural(c, region.getString("name"), (float)region.getDouble("x"),
                                         (float)region.getDouble("y"));
                           art.uiNatural(c, age.getString("name"), (float)age.getDouble("x"),
                                         (float)age.getDouble("y"));
                           art.uiImage(c, "button_conquest_whiteline.png", new RectF(15, 61, 195, 63));
                       },
                       () -> {
                           if (!loading) {
                               loading = true;
                               actions.countries(file, this);
                           }
                       });
                completedCountries(file, cardBounds);
            }
            if (MainActivity.hasGlobalExpansion(getContext())) {
                button("1805 全球征服 · 世界剧本", new RectF(204, 278, 436, 308),
                   c
                   -> {
                       art.uiBox(c, "btn_common_blue.png", new RectF(0, 0, 232, 30), 8);
                       centered(c, "font_text_3", "1805 全球征服 (新世界地图)", 0, 7, 232,
                                Color.rgb(252, 232, 168));
                   },
                   () -> {
                       actions.world(this);
                   });
            }
        } catch (Exception failure) {
            actions.error(failure.getMessage());
        }
    }

    private void completedCountries(String file, RectF card) throws Exception {
        JSONArray records = state.getJSONObject("conquest").getJSONArray("countries");
        for (int i = 0; i < records.length(); ++i) {
            JSONObject record = records.getJSONObject(i);
            if (!file.equals(record.getString("file")))
                continue;
            JSONArray countries = record.getJSONArray("names");
            if (countries.length() == 0)
                return;
            HorizontalScrollView scroll = new HorizontalScrollView(getContext());
            Surface flags = new Surface(countries.length() * 28, 15, c -> {
                for (int n = 0; n < countries.length(); ++n)
                    art.flag(c, art.selectionFlag(file, countries.getString(n)),
                             new RectF(n * 28, 0, n * 28 + 25, 15));
            });
            flags.setContentDescription("已征服：" + countries.join("、").replace("\"", ""));
            scroll.addView(flags, new FrameLayout.LayoutParams(-2, -1));
            page.put(scroll, new RectF(card.left + 15, card.top + 62, card.left + 215, card.top + 77));
        }
    }

    private void preview(Canvas canvas, String file, boolean campaign) throws Exception {
        JSONObject battle = art.selectionBattle(file);
        // The source lists preview centers in the campaign-map texture. Keep
        // this independent of battle camera/state; exact original pan remains a visual comparison item.
        int x = Math.max(0, Math.min(544, battle.getInt("centerx") - 240));
        int y = Math.max(0, Math.min(704, battle.getInt("centery") - 160));
        art.texture(canvas, "tex_campaign_back.pkm", new Rect(x, y, x + 480, y + 320), new RectF(0, 0, 480, 320));
        art.uiBox(canvas, "choosestage_back.png", new RectF(480, 23, 640, 320), 8);
        if (!campaign)
            return;
        art.text(canvas, "font_char_2", battle.optString("age"), 24, 34, Color.DKGRAY);
        int commander = battle.getInt("commanderId");
        art.uiBox(canvas, "board_dialog_ex.png", new RectF(123, 225, 426, 320), 12);
        if (commander >= 0) {
            art.portrait(canvas, commander, new RectF(72, 232, 142, 302));
            art.uiImage(canvas, "general_nameboard.png", new RectF(72, 302, 142, 320));
            centered(canvas, "font_text_2", label("commanders", Integer.toString(commander), ""), 72, 305, 70,
                     Color.WHITE);
        }
    }

    private void missions(int line) {
        try {
            JSONArray campaigns = state.getJSONArray("campaigns");
            ArrayList<JSONObject> items = new ArrayList<>();
            for (int i = 0; i < campaigns.length(); ++i) {
                JSONObject item = campaigns.getJSONObject(i);
                if (item.getInt("line") == line && !item.getBoolean("hidden"))
                    items.add(item);
            }
            if (items.isEmpty())
                throw new JSONException("战役没有可显示的关卡");
            int[] selected = {0};
            begin(art.selectionLine(line).getString("title"),
                  c -> preview(c, items.get(selected[0]).getString("file"), true), this::campaigns);
            button("战役科技升级", new RectF(450, 0, 535, 23), c -> {
                art.uiBox(c, "btn_common_blue.png", new RectF(0, 0, 85, 23), 6);
                centered(c, "font_text_2", "升级", 0, 4, 85, Color.WHITE);
            }, () -> actions.home("technology:" + line));
            Surface confirm = button("开始战役", new RectF(540, 298, 620, 320),
                                     c -> art.uiImage(c, "new_confirm.png", new RectF(0, 0, 80, 22)), () -> {
                                         JSONObject item = items.get(selected[0]);
                                         if (item.optBoolean("available")) {
                                             dismiss();
                                             actions.start(item.optString("file"), -1);
                                         }
                                     });
            ArrayList<Surface> rows = new ArrayList<>();
            ArrayList<Surface> descriptions = new ArrayList<>();
            ScrollView intro = new ScrollView(getContext());
            for (int i = 0; i < items.size(); ++i) {
                final int index = i;
                JSONObject item = items.get(i);
                String file = item.getString("file"), title = label("scenarios", file, file);
                String country = item.optString("country");
                String accessibility = (item.getInt("mission") + 1) + ". " + title +
                                       (country.isEmpty() ? "" : " · " + country) + " · " + item.getInt("stars") +
                                       " 星" + (item.getBoolean("available") ? "" : " · 未解锁");
                String description = art.selectionBattle(file).optString("description");
                descriptions.add(paragraph(description, 267));
                Surface row = new Surface(160, 47, c -> {
                    art.uiImage(c, "button_choosestage_" + themes[line] + ".png", new RectF(0, 0, 160, 45));
                    centered(c, "font_text_2", title, 3, 7, 154, Color.DKGRAY);
                    if (!country.isEmpty())
                        art.text(c, "font_text_1", country, 8, 27, Color.DKGRAY);
                    for (int star = 0; star < 5; ++star)
                        art.uiNatural(c,
                                      star < item.getInt("stars") ? "star_campaign.png" : "star_campaign_gray.png",
                                      110 + star * 8, 30);
                    if (!item.getBoolean("available"))
                        art.uiNatural(c, "button_upgrade_locked.png", 4, 23);
                    if (selected[0] == index)
                        art.uiBox(c, "item_selected_ex.png", new RectF(0, 0, 160, 45), 8);
                });
                row.setContentDescription(accessibility);
                row.setOnClickListener(v -> {
                    selected[0] = index;
                    confirm.setEnabled(item.optBoolean("available"));
                    intro.removeAllViews();
                    intro.addView(descriptions.get(index));
                    intro.scrollTo(0, 0);
                    for (int n = 0; n < rows.size(); ++n) {
                        rows.get(n).setSelected(n == index);
                        rows.get(n).invalidate();
                    }
                    page.invalidate();
                });
                rows.add(row);
            }
            page.list(rows, new RectF(482, 23, 642, 298));
            page.put(intro, new RectF(146, 235, 413, 317));
            rows.get(0).performClick();
        } catch (Exception failure) {
            actions.error(failure.getMessage());
        }
    }

    void worldCountries(WorldConquestMenu world, WorldConquestMenu.OpeningAction start,
                        Runnable loadWorld, Runnable switchMap) throws JSONException {
        int[] selected = {0};
        android.util.SparseIntArray priorities = new android.util.SparseIntArray();
        world.chart.reset();
        begin(world.scenario.equals(WorldConquestMenu.THEATER) ? "1805 全球征服" : "1805 世界征服 (旧版快照)", c -> world.draw(c,art,selected[0],priorities.get(selected[0],-1)), this::conquests,world.atlas);
        operationsChart(world.chart);
        String mapChoice = world.scenario.equals(WorldConquestMenu.THEATER) ? "返回旧地图" : "进入战区地图";
        button(mapChoice, new RectF(290,0,395,23),
               c -> world.atlas.text(c,mapChoice,12,16,11.5f,WorldAtlasArt.PAPER,false), switchMap);
        button("部署重点", new RectF(398,0,478,23),
               c -> world.atlas.text(c,"部署重点",12,16,11.5f,WorldAtlasArt.PAPER,false), () -> {
            try {
                int seat = selected[0];
                JSONArray goals = world.goals(seat);
                String[] choices = new String[goals.length() + 1];
                choices[0] = "从主力位置开始";
                for (int i = 0; i < goals.length(); i++) {
                    JSONObject goal = goals.getJSONObject(i);
                    choices[i+1] = (goal.getBoolean("defend") ? "守住 " : "争夺 ") + goal.getString("name");
                }
                GameDialog.choices(getContext(), art, Math.min(page.getWidth()/640f, page.getHeight()/320f),
                    "选择开局关注地点", choices, i -> {
                        priorities.put(seat, i == 0 ? -1 : goals.optJSONObject(i-1).optInt("tile",-1));
                        page.background.invalidate();
                    });
            } catch (JSONException e) { throw new IllegalStateException("读取战区目标失败", e); }
        });
        button("读取世界征服",new RectF(540,0,640,23),world.atlas::load,loadWorld);
        boolean theater = world.scenario.equals(WorldConquestMenu.THEATER);
        String hegemonyLabel = theater ? "霸权目标" : "战区目标";
        String conquestLabel = theater ? "全球征服" : "全图征服";
        button(hegemonyLabel,new RectF(480,298,560,320),c -> world.atlas.command(c,hegemonyLabel,false),
               () -> start.start(selected[0],false,priorities.get(selected[0],-1)));
        button(theater ? "全球征服" : "开始征服",new RectF(560,298,640,320),c -> world.atlas.command(c,conquestLabel,true),
               () -> start.start(selected[0],true,priorities.get(selected[0],-1)));
        JSONArray names = new JSONArray();
        for (int i=0; i<world.openings.length(); i++)
            names.put(world.openings.getJSONObject(i).getString("label").split(" · ")[0]);
        countryRows(world.scenario,names,selected,world.atlas);
    }

    private void operationsChart(CampaignOperationsMap chart) {
        Surface view = button("军团与战区图",CampaignOperationsMap.FRAME,c -> {},() -> {
            chart.toggle(.5f,.5f);
            page.background.invalidate();
        });
        view.setOnTouchListener(new View.OnTouchListener() {
            float downX, downY, lastX, lastY;
            boolean dragging;
            public boolean onTouch(View target, MotionEvent event) {
                float x=event.getX(), y=event.getY();
                switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    downX=lastX=x; downY=lastY=y; dragging=false;
                    return true;
                case MotionEvent.ACTION_MOVE:
                    if (Math.hypot(x-downX,y-downY)>ViewConfiguration.get(target.getContext()).getScaledTouchSlop())
                        dragging=true;
                    if (dragging && chart.detailed()) {
                        chart.pan((x-lastX)/target.getWidth(),(y-lastY)/target.getHeight());
                        page.background.invalidate();
                    }
                    lastX=x; lastY=y;
                    return true;
                case MotionEvent.ACTION_UP:
                    if (!dragging) chart.toggle(x/target.getWidth(),y/target.getHeight());
                    page.background.invalidate();
                    return true;
                default: return true;
                }
            }
        });
    }

    private void countryRows(String file, JSONArray countries, int[] selected, WorldAtlasArt atlas) throws JSONException {
        boolean world = atlas != null;
        ArrayList<Surface> rows = new ArrayList<>();
        for (int i = 0; i < countries.length(); ++i) {
            final int index = i;
            String title = countries.getString(i), flag = art.countryFlag(file, i, "");
            Surface row = new Surface(160, world ? 45 : 47, c -> {
                if (world) {
                    atlas.country(c,art,flag,title,selected[0] == index);
                    return;
                }
                art.uiImage(c, "button_choosestage_conquest.png", new RectF(0, 0, 160, 45));
                art.flag(c, flag, new RectF(12, 14, 38, 29));
                centered(c, "font_text_2", title, 42, 16, 110, Color.DKGRAY);
                if (selected[0] == index)
                    art.uiBox(c, "item_selected_ex.png", new RectF(0, 0, 160, 45), 8);
            });
            row.setContentDescription(title);
            row.setOnClickListener(v -> {
                selected[0] = index;
                page.background.invalidate();
                for (int n = 0; n < rows.size(); ++n) {
                    rows.get(n).setSelected(n == index);
                    rows.get(n).invalidate();
                }
            });
            rows.add(row);
        }
        page.list(rows, world ? new RectF(480, 23, 640, 298) : new RectF(482, 23, 642, 298));
        rows.get(0).performClick();
    }

    void countries(String file, JSONArray countries) {
        loading = false;
        if (!isShowing())
            return;
        try {
            if (countries.length() == 0)
                throw new JSONException("未能读取可选国家");
            int[] selected = {0};
            begin(label("scenarios", file, file), c -> preview(c, file, false), this::conquests);
            button("开始征服", new RectF(540, 298, 620, 320),
                   c -> art.uiImage(c, "new_confirm.png", new RectF(0, 0, 80, 22)), () -> {
                       dismiss();
                       actions.start(file, selected[0]);
                   });
            countryRows(file,countries,selected,null);
        } catch (Exception failure) {
            conquests();
            actions.error(failure.getMessage());
        }
    }

    private Surface paragraph(String text, float width) {
        float[] layout = art.textLayout("font_text_1", text, width);
        Surface view = new Surface(width, layout[1] * 15 + 3, c -> art.text(c, layout, 0, 2, Color.DKGRAY));
        view.setContentDescription(text);
        return view;
    }

    private Surface button(String name, RectF rect, Drawing drawing, Runnable click) {
        Surface view = new Surface(rect.width(), rect.height(), drawing);
        view.setContentDescription(name);
        view.setOnClickListener(v -> click.run());
        page.put(view, rect);
        return view;
    }

    private final class Surface extends View {
        final float width, height;
        final Drawing drawing;
        private boolean failed;
        private final Paint feedback = new Paint();

        Surface(float width, float height, Drawing drawing) {
            super(ScenarioMenu.this.getContext());
            this.width = width;
            this.height = height;
            this.drawing = drawing;
        }
        @Override
        public void setOnClickListener(OnClickListener listener) {
            super.setOnClickListener(listener);
            setFocusable(true);
        }
        @Override
        public CharSequence getAccessibilityClassName() {
            return isClickable() ? "android.widget.Button" : "android.view.View";
        }
        @Override
        protected void onMeasure(int widthSpec, int heightSpec) {
            int w = MeasureSpec.getSize(widthSpec);
            if (MeasureSpec.getMode(widthSpec) == MeasureSpec.UNSPECIFIED)
                w = Math.round(MeasureSpec.getSize(heightSpec) * width / height);
            setMeasuredDimension(w, MeasureSpec.getMode(heightSpec) == MeasureSpec.EXACTLY
                                        ? MeasureSpec.getSize(heightSpec)
                                        : Math.round(w * height / width));
        }
        @Override
        protected void drawableStateChanged() {
            super.drawableStateChanged();
            invalidate();
        }
        @Override
        protected void onDraw(Canvas canvas) {
            int saved = canvas.save();
            canvas.scale(getWidth() / width, getHeight() / height);
            try {
                drawing.draw(canvas);
                if (isPressed() || !isEnabled()) {
                    feedback.setColor(isEnabled() ? 0x44ffffff : 0x77000000);
                    canvas.drawRect(0, 0, width, height, feedback);
                }
            } catch (Exception failure) {
                canvas.drawColor(Color.MAGENTA);
                if (!failed) {
                    failed = true;
                    android.util.Log.e("EW4Menus", "Selection drawing failed", failure);
                }
            } finally {
                canvas.restoreToCount(saved);
            }
        }
    }

    private final class Page extends FrameLayout {
        private final LinkedHashMap<View, RectF> positions = new LinkedHashMap<>();
        private final Surface background;
        private float scale, left, top;

        Page(Context context, Drawing draw) {
            super(context);
            setBackgroundColor(Color.BLACK);
            background = new Surface(640, 320, draw);
            put(background, new RectF(0, 0, 640, 320));
        }
        void put(View view, RectF rect) {
            positions.put(view, rect);
            addView(view);
        }
        void list(ArrayList<Surface> rows, RectF rect) {
            ScrollView scroll = new ScrollView(getContext());
            LinearLayout list = new LinearLayout(getContext());
            list.setOrientation(LinearLayout.VERTICAL);
            for (Surface row : rows)
                list.addView(row, new LinearLayout.LayoutParams(-1, -2));
            scroll.addView(list);
            put(scroll, rect);
        }
        @Override
        public void invalidate() {
            super.invalidate();
            if (background != null)
                background.invalidate();
        }
        @Override
        protected void onLayout(boolean changed, int l, int t, int r, int b) {
            scale = Math.min(getWidth() / 640f, getHeight() / 320f);
            left = (getWidth() - 640 * scale) / 2;
            top = (getHeight() - 320 * scale) / 2;
            for (Map.Entry<View, RectF> entry : positions.entrySet()) {
                RectF rect = entry.getValue();
                View view = entry.getKey();
                int x = Math.round(left + rect.left * scale), y = Math.round(top + rect.top * scale);
                int w = Math.round(rect.width() * scale), h = Math.round(rect.height() * scale);
                view.measure(MeasureSpec.makeMeasureSpec(w, MeasureSpec.EXACTLY),
                             MeasureSpec.makeMeasureSpec(h, MeasureSpec.EXACTLY));
                view.layout(x, y, x + w, y + h);
            }
        }
    }
}
