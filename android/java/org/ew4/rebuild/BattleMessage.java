package org.ew4.rebuild;

import android.app.Dialog;
import android.graphics.*;
import android.view.*;
import android.widget.FrameLayout;
import java.util.*;
import java.util.function.IntFunction;
import org.json.*;

/** Original battle forms observe the native prompt and committed result. */
final class BattleMessage extends Dialog {
  private final MainActivity owner;
  private final BattlefieldArt art;
  private final JSONObject state, report, dialogue;
  private final IntFunction<String> commanderName;
  private final JSONArray reportedCommanders;
  private final float scale;
  private final int width, height;
  private final boolean talk, result, elimination;
  private final FrameLayout panel;
  private final ArrayList<View> controls = new ArrayList<>();
  private interface Drawing {
    void draw(Canvas canvas) throws Exception;
  }

  static String mission(JSONObject state) {
    String entryMode = state.optString("entryMode", "classic");
    JSONObject hegemony = state.optJSONObject("hegemony");
    JSONObject report = state.optJSONObject("battleReport");
    if ("global_conquest".equals(entryMode)
        || ("hegemony".equals(entryMode) && hegemony != null && hegemony.optBoolean("continuing"))) {
      String goal = "hegemony".equals(entryMode) ? "霸权已达成 · 继续统一全球" : "全球征服 · 统一各国领土";
      return report != null && report.has("independentCountries")
          ? goal + " · 仍有领土的其他国家 " + report.optInt("independentCountries") + " 国" : goal;
    }
    if ("hegemony".equals(entryMode) && hegemony != null) {
      return "霸权目标 · 要地 " + hegemony.optInt("controlled") + "/" + hegemony.optInt("total")
          + " · 连续控制 " + hegemony.optInt("holdCurrent") + "/" + hegemony.optInt("holdRequired") + " 回合";
    }
    if (report == null || !report.has("enemyCountries")) return "";
    if (report.optInt("mode") == 3 || report.optInt("victoryMode") != 0)
      return "消灭敌对国家 · 剩余 " + report.optInt("enemyCountries") + " 国";
    return "争夺目标 · 我方阵营 " + report.optInt("alliedObjectives")
        + "   敌方阵营 " + report.optInt("enemyObjectives");
  }

  BattleMessage(MainActivity owner, BattlefieldArt art, float scale,
                JSONObject state, IntFunction<String> commanderName,
                String battleName, Runnable proceed, Runnable exit)
      throws JSONException {
    this(owner, art, scale, state, commanderName, battleName, proceed, exit, false);
  }
  BattleMessage(MainActivity owner, BattlefieldArt art, float scale,
                JSONObject state, IntFunction<String> commanderName,
                String battleName, Runnable proceed, Runnable exit, boolean outcomeTalk)
      throws JSONException {
    super(owner);
    this.owner = owner;
    this.art = art;
    this.scale = scale;
    this.state = state;
    this.commanderName = commanderName;
    report = state.optJSONObject("battleReport");
    talk = outcomeTalk || state.optInt("prompt") == 2 || state.optInt("prompt") == 4;
    elimination = state.optInt("prompt") == 3;
    dialogue = state.optJSONObject(outcomeTalk ? "resultDialogue" : "promptDialogue");
    result = state.optInt("ended", -1) >= 0 && state.optInt("prompt") == 0;
    reportedCommanders = talk || elimination ? new JSONArray() : commandersInReport(state);
    String form = talk     ? "form_talk"
                  : elimination ? "form_failure"
                  : result ? "form_victory"
                           : "form_roundturn";
    JSONObject layout = art.battleMessageForm(form).getJSONObject("attributes");
    width = layout.getInt("w");
    String mission = talk || elimination ? "" : mission(state);
    String priority = state.optString("priorityStatus");
    int footer = mission.isEmpty() ? 0 : priority.isEmpty() ? 20 : 38;
    height = layout.getInt("h") + footer;
    requestWindowFeature(Window.FEATURE_NO_TITLE);
    getWindow().setBackgroundDrawableResource(android.R.color.transparent);
    if (talk) {
      getWindow().clearFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
      getWindow().setGravity(Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
    }
    setCancelable(false);
    setCanceledOnTouchOutside(false);
    panel = new FrameLayout(owner);
    if (talk) {
      add((outcomeTalk ? "战后对白" : dialogue.has("id") ? "剧情 " + dialogue.getInt("id") : "将领发言") + " " +
              commanderName.apply(dialogue.getInt("commander")) + " " +
              dialogue.optString("text", state.optString("promptText")) + " 点击继续",
          0, 0, width, height, this::drawTalk, proceed);
    } else if (elimination) {
      String country = state.getJSONObject("eliminatedCountry").getString("name");
      add("国家灭亡 " + country, 0, 0, width, height, this::drawElimination, null);
      add("确认国家灭亡", width - 26, height - 26, 31, 31,
          c -> art.uiNatural(c, "button_confrim.png", 0, 0), proceed);
    } else {
      String title = result ? state.optInt("ended") == 1 ? "胜  利" : "失  败"
                            : "你的回合";
      String description = title + " 第 " + state.optInt("round") + " 回合";
      for (int i = 0; i < reportedCommanders.length(); ++i)
        description += " 出阵将领 " + commanderName.apply(reportedCommanders.getJSONArray(i).getInt(0));
      if (result) {
        JSONObject reward = state.optJSONObject("campaignResult");
        description += " " + battleName + " " +
                       (reward == null ? 0 : reward.optInt("stars")) +
                       " 星 奖励 " +
                       (reward == null ? 0 : reward.optInt("medals")) +
                       " 勋章 战斗收获 " + report.optInt("collectedMedals");
      } else {
        JSONArray economy = report.getJSONArray("economy");
        description += " 经济 " + economy.getInt(0) + " 工业 " +
                       economy.getInt(1) + " 粮食补给 " + economy.getInt(2) +
                       " 消耗 " + economy.getInt(3);
      }
      add(description, 0, 0, width, height, c -> {
        art.uiBox(c, "form_back.png", new RectF(0, 0, width, height), 18);
        art.uiBox(c, "form_title.png", new RectF(0, 0, width, 28), 12);
        centered(c, "font_text_3", title, 0, 7, width, Color.WHITE);
        if (result)
          drawResult(c, battleName);
        else
          drawRound(c);
      }, null);
      if (footer > 0) {
        add(mission, 4, height-footer, width-8, 18,
            c -> centered(c,"font_text_2",mission,0,1,width-8,Color.DKGRAY), null);
        if (!priority.isEmpty()) {
          String tracked = "重点 " + priority;
          add(tracked,4,height-20,width-8,18,
              c -> centered(c,"font_text_2",tracked,0,1,width-8,Color.DKGRAY),null);
        }
      }
      if (result) {
        boolean won = state.optInt("ended") == 1;
        button(won ? "继续战役" : "重新开始战役", won ? "继续" : "重新开始",
               "btn_common_green.png", 40, 165, proceed);
        button("退出战役结算", "退出", "btn_common_blue.png", 235, 165, exit);
      } else
        add("继续回合", 4, 3, 23, 23,
            c -> art.uiNatural(c, "button_close.png", 0, 0), proceed);
    }
    setContentView(panel);
  }

  private void centered(Canvas c, String font, String text, float x, float y,
                        float w, int color) throws Exception {
    art.text(c, font, text, x + (w - art.textWidth(font, text)) / 2, y, color);
  }
  private void number(Canvas c, String font, int value, float x, float y)
      throws Exception {
    art.text(c, font, Integer.toString(value), x, y, Color.DKGRAY);
  }
  private void line(Canvas c, float x, float y, float w, float h)
      throws Exception {
    art.uiImage(c, w > h ? "common_line_hor.png" : "common_line_ver.png",
                new RectF(x, y, x + w, y + h));
  }
  private void drawTalk(Canvas c) throws Exception {
    boolean left = dialogue.getBoolean("left");
    art.uiBox(c, "board_dialog_ex.png", new RectF(0, 0, width, height), 12);
    float portrait = left ? 10 : 238.5f, content = left ? 88 : 13;
    art.portrait(c, dialogue.getInt("commander"),
                 new RectF(portrait, 7, portrait + 78, 85));
    centered(c, "font_text_2",
             commanderName.apply(dialogue.getInt("commander")), content + 4, 8,
             216, Color.rgb(100, 100, 100));
    art.text(c,
             art.textLayout("font_text_1", dialogue.optString("text", state.optString("promptText")), 220),
             content + 2, 27, Color.DKGRAY);
  }
  private void drawElimination(Canvas c) throws Exception {
    JSONObject country = state.getJSONObject("eliminatedCountry");
    art.uiBox(c, "form_back.png", new RectF(0, 0, width, height), 18);
    art.uiBox(c, "form_title.png", new RectF(0, 0, width, 28), 12);
    centered(c, "font_text_3", "失  败", 0, 7, width, Color.WHITE);
    art.uiBox(c, "common_lineframe_bold.png", new RectF(33, 58, 118, 125), 4);
    art.uiNatural(c, "pattern_save.png", 35, 80);
    int saved = c.save();
    c.translate(115, 80);
    c.scale(-1, 1);
    art.uiNatural(c, "pattern_save.png", 0, 0);
    c.restoreToCount(saved);
    art.flag(c, country.getString("flag"),
             new RectF(63, 74, 89, 89));
    art.uiImage(c, "Board_generalinfomarker.png", new RectF(33, 105, 118, 125));
    centered(c, "font_text_2", country.getString("name"), 33, 110, 85, Color.WHITE);
    art.uiImage(c, "common_boldline.png", new RectF(0, 153, width, 154));
    art.uiNatural(c, "pattern_stage_intro.png",
                  (width - 31) / 2f, 160);
  }
  private void drawRound(Canvas c) throws Exception {
    line(c, 106, 28, 1, 63);
    line(c, 213, 28, 1, 63);
    line(c, 3, 91, 314, 1);
    line(c, 3, 100, 314, 1);
    line(c, 3, 167, 314, 1);
    for (int x : new int[] {4, 111, 217})
      line(c, x, 45, x == 111 ? 97 : 100, 1);
    boolean opening = state.getInt("round") == 1;
    centered(c, "font_text_2", opening ? "开局储备" : "本轮收入", 4, 30, 100, Color.DKGRAY);
    centered(c, "font_text_2", opening ? "开局粮食" : "粮食补给", 217, 30, 100, Color.DKGRAY);
    boolean campaign = report.optInt("mode") == 1;
    centered(c, "font_text_2", "回合", 111, 30, campaign ? 56 : 97,
             Color.DKGRAY);
    centered(c, "font_char_4", Integer.toString(state.optInt("round")), 111, 59,
             campaign ? 50 : 97, Color.DKGRAY);
    if (campaign) {
      art.uiNatural(c, "star_board.png", 162, 28);
      number(c, "font_char_2", report.getInt("roundLimit"), 190, 39);
      number(c, "font_char_2", report.getInt("fiveStarRound"), 190, 69);
    }
    JSONArray e = report.getJSONArray("economy");
    art.uiNatural(c, "marker_money.png", 28, 50);
    art.uiNatural(c, "marker_industry.png", 28, 70);
    art.uiNatural(c, "food_add.png", 240, 50);
    art.uiNatural(c, "food_reduce.png", 240, 70);
    number(c, "font_char_2", e.getInt(0), 55, 55);
    number(c, "font_char_2", e.getInt(1), 55, 75);
    number(c, "font_char_2", e.getInt(2), 270, 55);
    number(c, "font_char_2", e.getInt(3), 270, 75);
    drawGenerals(c, 11, 105, 49.2f);
  }
  private void drawResult(Canvas c, String battleName) throws Exception {
    boolean won = state.optInt("ended") == 1;
    JSONObject reward = state.optJSONObject("campaignResult");
    int stars = reward == null ? 0 : reward.optInt("stars");
    line(c, 240, 27, 1, 63);
    line(c, 0, 90, 346, 1);
    line(c, 240, 47, 105, 1);
    line(c, 0, 158, 346, 1);
    line(c, 0, 206, 346, 1);
    centered(c, "font_text_2", battleName, 2, 30, 238, Color.DKGRAY);
    centered(c, "font_text_2", "回合", 240, 30, won ? 65 : 105, Color.DKGRAY);
    centered(c, "font_char_4", Integer.toString(state.optInt("round")), 240, 59,
             won ? 57 : 105, Color.DKGRAY);
    for (int i = 0; i < 5; ++i)
      art.uiNatural(c, i < stars ? "star_middle.png" : "diffcult_1.png",
                    85 + 14 * i, 47);
    if (won) {
      art.uiNatural(c, "star_board.png", 295, 27);
      number(c, "font_char_2", report.getInt("roundLimit"), 324, 38);
      number(c, "font_char_2", report.getInt("fiveStarRound"), 324, 69);
    }
    art.text(c, "font_text_2", "奖励", 32, 71, Color.DKGRAY);
    art.uiNatural(c, "medals.png", 67, 69);
    number(c, "font_char_2", reward == null ? 0 : reward.optInt("medals"), 80,
           71);
    art.text(c, "font_text_2", "收获", 145, 71, Color.DKGRAY);
    art.uiNatural(c, "medals.png", 182, 69);
    number(c, "font_char_2", report.getInt("collectedMedals"), 195, 71);
    drawGenerals(c, 13, 95, 51.6f);
    art.uiNatural(c, "pattern_stage_intro.png", 153, 172);
  }
  private static JSONArray commandersInReport(JSONObject state) throws JSONException {
    JSONArray selected = new JSONArray();
    JSONObject hq = state.optJSONObject("headquarters");
    JSONArray roster = hq == null ? null : hq.optJSONArray("roster");
    if (roster == null) return selected;
    JSONObject deployment = hq.optJSONObject("deployment");
    JSONArray used = deployment == null ? null : deployment.optJSONArray("used");
    if (used == null) {
      // Legacy saves have no complete history; preserve their existing report.
      for (int i = 0; i < roster.length() && selected.length() < 6; ++i) {
        JSONArray row = roster.getJSONArray(i);
        if (row.optInt(5, -1) >= 0) selected.put(row);
      }
      return selected;
    }
    for (int slot = 0; slot < used.length(); ++slot) {
      JSONArray commander = null;
      for (int i = 0; i < roster.length(); ++i)
        if (roster.getJSONArray(i).getInt(0) == used.getInt(slot)) {
          commander = roster.getJSONArray(i);
          break;
        }
      if (commander == null) throw new JSONException("战报将领与总部名单不一致");
      selected.put(commander);
    }
    return selected;
  }
  private void drawGenerals(Canvas c, float x, float y, float spacing)
      throws Exception {
    for (int i = 0; i < reportedCommanders.length(); ++i) {
      JSONArray row = reportedCommanders.getJSONArray(i);
      int saved = c.save();
      c.translate(x + i * spacing, y);
      c.scale(.6f, .6f);
      if (!result && row.optInt(5, -1) < 0) {
        Paint tint = new Paint();
        tint.setColorFilter(new PorterDuffColorFilter(Color.rgb(80, 80, 80), PorterDuff.Mode.MULTIPLY));
        c.saveLayer(new RectF(0, 0, 78, 98), tint);
      }
      art.portrait(c, row.getInt(0), new RectF(0, 0, 78, 78));
      art.uiNatural(c, "general_nameboard.png", 0, 78);
      centered(c, "font_text_2", commanderName.apply(row.getInt(0)), 0, 80, 78,
               Color.DKGRAY);
      if (row.optInt(1) > 0)
        art.uiImage(c, "rank_" + row.getInt(1) + ".png",
                    new RectF(1, 1, 22, 22));
      if (row.optInt(2) > 0)
        art.uiImage(c, "class_" + row.getInt(2) + ".png",
                    new RectF(1, 23, 22, 44));
      c.restoreToCount(saved);
    }
  }
  private void button(String label, String text, String image, int x, int y,
                      Runnable action) {
    add(label, x, y, 70, 35, c -> {
      art.uiBox(c, image, new RectF(0, 0, 70, 35), 7);
      centered(c, "font_text_3", text, 0, 10, 70, Color.WHITE);
    }, action);
  }
  private void add(String label, int x, int y, int w, int h, Drawing drawing,
                   Runnable action) {
    View view = new View(owner) {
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
          drawing.draw(c);
          if (action != null && (isPressed() || !isEnabled()))
            c.drawColor(isEnabled() ? 0x44ffffff : 0x55000000);
        } catch (Exception error) {
          android.util.Log.e("EW4Messages", "Drawing failed", error);
        } finally {
          c.restoreToCount(saved);
        }
      }
      @Override
      public CharSequence getAccessibilityClassName() {
        return action == null ? "android.view.View" : "android.widget.Button";
      }
    };
    view.setContentDescription(label);
    if (action != null) {
      controls.add(view);
      view.setFocusable(true);
      view.setOnClickListener(v -> action.run());
    }
    FrameLayout.LayoutParams bounds = new FrameLayout.LayoutParams(
        Math.round(w * scale), Math.round(h * scale));
    bounds.leftMargin = Math.round(x * scale);
    bounds.topMargin = Math.round(y * scale);
    panel.addView(view, bounds);
  }
  void busy(boolean value) {
    for (View control : controls)
      control.setEnabled(!value);
  }
  @Override
  public void show() {
    super.show();
    getWindow().setLayout(Math.round((width + (elimination ? 5 : 0)) * scale),
                          Math.round((height + (elimination ? 5 : 0)) * scale));
  }
}
