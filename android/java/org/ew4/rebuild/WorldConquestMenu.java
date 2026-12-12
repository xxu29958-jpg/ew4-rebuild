package org.ew4.rebuild;

import android.app.Activity;
import android.graphics.*;
import java.io.IOException;
import java.io.InputStream;
import java.io.File;
import java.util.Arrays;
import java.util.function.Consumer;

import org.json.JSONArray;
import org.json.JSONObject;
import org.json.JSONException;

final class WorldConquestMenu {
    static final String SCENARIO = "world1805-v3.btl";
    static final String THEATER = "world1805-theater.btl";
    static final String CHALLENGE_SLOT = THEATER + "-1805";
    final String scenario;
    final String directory;
    JSONObject liveAtlas;
    final JSONArray openings;
    final CampaignOperationsMap chart;
    final WorldAtlasArt atlas;
    private final Paint type = new Paint(Paint.ANTI_ALIAS_FLAG);

    WorldConquestMenu(Activity activity, String scenario, JSONArray openings, org.json.JSONObject operations, CampaignPrint print)
            throws JSONException {
        this.scenario = scenario;
        directory = scenario.equals(THEATER) ? "theater" : "global";
        atlas = new WorldAtlasArt(print);
        chart = new CampaignOperationsMap(activity.getAssets(),directory,operations);
        this.openings = openings;
    }

    static boolean isWorld(String session) {
        return session.startsWith(SCENARIO + "-") || session.startsWith(THEATER + "-");
    }

    interface OpeningAction { void start(int country, boolean domination, int priority); }

    JSONArray goals(int country) throws JSONException {
        return openings.getJSONObject(country).getJSONArray("objectives");
    }

    static JSONObject priorityGoal(JSONArray goals, int tile) throws JSONException {
        for (int i = 0; i < goals.length(); i++) {
            JSONObject goal = goals.getJSONObject(i);
            if (goal.getInt("tile") == tile) return goal;
        }
        return null;
    }

    static String control(int[] tile, int player, int group) {
        if (tile == null) return "归属未知";
        int side = BattlefieldArt.side(tile, false, player, group);
        return side == 0 ? "本国控制" : side == 1 ? "友军控制" : side == 2 ? "敌军控制" : "中立";
    }

    void draw(Canvas canvas, BattlefieldArt art, int country, int priority) throws Exception {
        canvas.drawColor(WorldAtlasArt.PAPER);
        atlas.fill(canvas,4,26,476,246,WorldAtlasArt.EDGE);
        chart.draw(canvas,country);
        org.json.JSONObject opening=openings.getJSONObject(country);
        atlas.print.orders(canvas,new RectF(0,247,479,320));
        type.setStyle(Paint.Style.FILL);
        type.setColor(0xbcebe0c5);
        canvas.drawRect(68, 249, 476, 318, type);
        atlas.line(canvas,479,23,479,320,WorldAtlasArt.EDGE,1);
        String[] briefing = opening.getString("label").split(" · ",2);
        atlas.fill(canvas,8,251,63,315,WorldAtlasArt.EDGE);
        atlas.fill(canvas,9,252,62,314,WorldAtlasArt.INK);
        int commander = opening.getInt("commander");
        if (commander >= 0)
            art.portrait(canvas,commander,new RectF(10,253,61,313));
        else
            art.flag(canvas,opening.getString("country"),new RectF(15,271,56,295));
        atlas.text(canvas,briefing[0],72,268,18,WorldAtlasArt.INK,true);
        type.setTypeface(Typeface.create("serif",Typeface.BOLD));
        type.setTextSize(18);
        float divider = 81+type.measureText(briefing[0]);
        atlas.line(canvas,divider,254,divider,268,WorldAtlasArt.EDGE,1);
        if (briefing.length == 2)
            atlas.text(canvas,briefing[1],divider+9,267,12,WorldAtlasArt.INK,false);
        atlas.line(canvas,72,275,466,275,WorldAtlasArt.EDGE,.55f);
        boolean theater = scenario.equals(THEATER);
        atlas.text(canvas, theater ? "全球征服" : "全图征服", 72, 292, 11.5f, WorldAtlasArt.INK, true);
        atlas.text(canvas, theater ? "统一各国领土" : "消灭全部敌对国家", 132, 292, 11.5f, WorldAtlasArt.INK, false);
        JSONArray reserves = opening.getJSONArray("reserves");
        String economy = opening.getInt("cities") + "城   金 " + reserves.getInt(0)
                + "   工 " + reserves.getInt(1) + "   粮 " + reserves.getInt(2);
        atlas.text(canvas,economy,260,292,11.5f,WorldAtlasArt.INK,false);
        atlas.text(canvas, theater ? "霸权目标" : "战区目标", 72, 311, 11.5f, WorldAtlasArt.INK, true);
        type.setTypeface(Typeface.create("serif",Typeface.NORMAL));
        type.setTextSize(11.5f);
        float left = 132;
        JSONArray targets = opening.getJSONArray("objectives");
        for (boolean defend : new boolean[]{true,false}) {
            java.util.ArrayList<String> names = new java.util.ArrayList<>();
            for (int i=0; i<targets.length(); i++) {
                org.json.JSONObject target = targets.getJSONObject(i);
                if (target.getBoolean("defend") == defend) {
                    String name = target.getString("name");
                    names.add(target.getInt("tile") == priority ? "★" + name : name);
                }
            }
            type.setColor(defend ? CampaignOperationsMap.DEFEND : CampaignOperationsMap.CAPTURE);
            canvas.drawCircle(left+3,307.5f,2.3f,type);
            String line = (defend ? "守住 " : "夺取 ") + android.text.TextUtils.join("、",names);
            canvas.drawText(line,left+10,311,type);
            left += 25 + type.measureText(line);
        }
    }

    void savedGames(Activity activity, BattlefieldArt art, float scale, Consumer<String> resume) {
        File directory = new File(activity.getFilesDir(), "independent-saves");
        File[] games = directory.listFiles(f -> f.isDirectory() && isWorld(f.getName()));
        if (games == null) games = new File[0];
        Arrays.sort(games, (a,b) -> Long.compare(b.lastModified(), a.lastModified()));
        final File[] saved = games;
        if (saved.length == 0) {
            GameDialog.message(activity,art,scale,"读取世界征服","还没有世界征服进度。","返回",null,null);
            return;
        }
        String[] options = new String[saved.length];
        for (int i = 0; i < saved.length; i++) {
            String name = saved[i].getName();
            String fallback = name.equals(CHALLENGE_SLOT) ? "1805 战区挑战" : "世界征服";
            options[i] = "继续 · " + activity.getPreferences(0).getString(name, fallback) + " · " +
                    android.text.format.DateFormat.format("MM-dd HH:mm", saved[i].lastModified());
        }
        GameDialog.choices(activity,art,scale,"读取世界征服",options,i -> resume.accept(saved[i].getName()));
    }
}
