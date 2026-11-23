package org.ew4.rebuild;

import android.app.Activity;
import android.app.Dialog;
import android.graphics.*;
import android.view.*;
import android.widget.*;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.function.IntConsumer;
import org.json.*;

/** Operations map for inspecting committed orders and choosing a focus on the live board. */
final class BattleAtlas {
    private final Activity host;
    private final JSONObject book,commanders;
    private final Map<Integer,int[]> tiles;
    private final int player,group;
    private final IntConsumer focus;
    private final Dialog dialog;
    private final LinearLayout body,bar,goals;
    private final FieldChrome chrome=new FieldChrome();
    private final Chart chart;
    private JSONObject region;
    private final String directory;
    private Bitmap paper;
    private final float[] lon,lat;
    private final Button regions;
    BattleAtlas(Activity host,String directory,JSONObject book,JSONObject commanders,Map<Integer,int[]> tiles,int player,int group,
                JSONArray orders, JSONObject areaNames, JSONObject snapshot, BattlefieldArt art, float hudScale,
                IntConsumer focus, IntConsumer priority) throws Exception {
        this.directory=directory;this.host=host;this.book=book;this.commanders=commanders;this.tiles=tiles;this.player=player;this.group=group;this.focus=focus;
        JSONArray positions=book.getJSONArray("locations");
        lon=new float[positions.length()];lat=new float[positions.length()];
        for(int i=0;i<lon.length;i++){JSONArray p=positions.getJSONArray(i);lon[i]=(float)p.getDouble(0);lat[i]=(float)p.getDouble(1);}
        dialog=new Dialog(host);dialog.requestWindowFeature(Window.FEATURE_NO_TITLE);
        body=new LinearLayout(host);body.setOrientation(LinearLayout.VERTICAL);body.setBackgroundColor(FieldChrome.PAPER);
        bar=new LinearLayout(host);bar.setBackgroundColor(FieldChrome.INK);body.addView(bar);
        regions=button(bar,"切换战区",true);regions.setContentDescription("切换战区");
        regions.setOnClickListener(v->choose());
        if (snapshot != null && snapshot.optBoolean("cityIndustry")) {
            Button reportBtn = button(bar, "战报与荣誉", true);
            reportBtn.setContentDescription("战报与荣誉");
            reportBtn.setOnClickListener(v -> GameDialog.message(
                host, art, hudScale, "战区战报与国家荣誉",
                formatPublicReport(snapshot, areaNames), "返回", null, null));
        }
        if (orders != null && orders.length() > 0) {
            Button reports = button(bar,"战区军情",true);
            reports.setOnClickListener(v -> {
                PopupMenu list = new PopupMenu(host,reports);
                String[] missions = {"进军","防守","休整","疏通补给"};
                for (int i=0; i<orders.length(); ++i) {
                    JSONArray row = orders.optJSONArray(i);
                    int target = row.optInt(2);
                    String area = areaNames.optString(Integer.toString(target),"地块 "+target);
                    String sector = book.optJSONArray("regions").optJSONObject(row.optInt(3)).optString("name");
                    String hostileFleet = row.optString(9);
                    String objective = hostileFleet.isEmpty() ? missions[row.optInt(1)]+" "+area : "追击"+hostileFleet;
                    String label = row.optString(0)+" · "+sector+" · "+objective+" · 第 "+row.optInt(4)+" 回合下令";
                    focusItem(list,label,target);
                    int reserveCity=row.optInt(5,-1);
                    if (reserveCity>=0) {
                        String city=areaNames.optString(Integer.toString(reserveCity),"地块 "+reserveCity);
                        String action=row.optInt(6)==reserveCity ? "预备队驻守 " : "预备队增援 ";
                        focusItem(list,row.optString(0)+" · "+action+city,reserveCity);
                    }
                    int transport=row.optInt(7,-1), ship=row.optInt(8,-1);
                    if (transport>=0) focusItem(list,row.optString(0)+" · 登陆部队前往 "+area,transport);
                    if (ship>=0) {
                        String task = hostileFleet.isEmpty() ? "远征舰队前往 "+area : "舰队追击"+hostileFleet;
                        focusItem(list,row.optString(0)+" · "+task,ship);
                    }
                }
                list.show();
            });
        }
        Button track = button(bar,"更换重点",true);
        JSONArray localGoals = book.getJSONArray("goals").getJSONArray(player);
        track.setOnClickListener(v -> {
            PopupMenu choices = new PopupMenu(host, track);
            for (int i=0; i<localGoals.length(); i++) {
                JSONObject goal = localGoals.optJSONObject(i);
                choices.getMenu().add(0, i+1, i, goal.optString("name"));
            }
            choices.getMenu().add(0, 0, localGoals.length(), "取消关注");
            choices.setOnMenuItemClickListener(item -> {
                int index = item.getItemId() - 1;
                dialog.dismiss();
                priority.accept(index < 0 ? -1 : localGoals.optJSONObject(index).optInt("tile",-1));
                return true;
            });
            choices.show();
        });
        button(bar,"定位战区",true).setOnClickListener(v->{dialog.dismiss();focus.accept(nearest(470,222));});
        button(bar,"返回战场",true).setOnClickListener(v->dialog.dismiss());
        chart=new Chart();chart.setContentDescription("战区态势图，轻点定位");body.addView(chart,new LinearLayout.LayoutParams(-1,0,1));
        goals=new LinearLayout(host);body.addView(goals);makeGoals();
        dialog.setContentView(body);
        JSONArray all=book.getJSONArray("regions");
        String home=book.getJSONArray("home").getString(player);
        for(int i=0;i<all.length();i++)if(all.getJSONObject(i).getString("key").equals(home))select(all.getJSONObject(i));
        dialog.getWindow().setBackgroundDrawableResource(android.R.color.transparent);
        dialog.getWindow().getDecorView().setSystemUiVisibility(host.getWindow().getDecorView().getSystemUiVisibility());
        dialog.show();
        View screen=host.getWindow().getDecorView();
        dialog.getWindow().setLayout(Math.round(Math.min(screen.getWidth()*.86f,screen.getHeight()*1.75f)),Math.round(screen.getHeight()*.79f));
    }
    private String formatPublicReport(JSONObject snapshot, JSONObject areaNames) {
        StringBuilder sb = new StringBuilder();
        sb.append("【作战目标与模式】\n");
        String entryMode = snapshot.optString("entryMode", "classic");
        if ("hegemony".equals(entryMode)) {
            JSONObject h = snapshot.optJSONObject("hegemony");
            if (h != null) {
                if (h.optBoolean("continuing")) {
                    sb.append("• 模式：霸权已达成（第 ").append(h.optInt("achievedRound"))
                      .append(" 回合），当前继续全球征服。\n");
                } else {
                    sb.append("• 模式：霸权目标 · 战略要地 ")
                      .append(h.optInt("controlled")).append("/").append(h.optInt("total"))
                      .append(" · 连续控制 ").append(h.optInt("holdCurrent")).append("/")
                      .append(h.optInt("holdRequired")).append(" 回合\n");
                }
            }
        } else if ("global_conquest".equals(entryMode)) {
            sb.append("• 模式：全球征服（统一各国领土）\n");
        }

        JSONArray directives = snapshot.optJSONArray("friendlyDirectives");
        if (directives != null && directives.length() > 0) {
            sb.append("\n【友方战区协同与国家支援】\n");
            String[] missions = {"进军", "防守", "休整", "疏通补给"};
            List<JSONObject> orders = new ArrayList<>();
            for (int i = 0; i < directives.length(); ++i) {
                JSONObject d = directives.optJSONObject(i);
                if (d != null) orders.add(d);
            }
            // Stable ordering keeps each country's sectors together and shows the player's country first.
            orders.sort((left, right) -> Boolean.compare(right.optInt("country") == player,
                                                         left.optInt("country") == player));
            for (JSONObject d : orders) {
                int mIdx = Math.max(0, Math.min(missions.length - 1, d.optInt("mission")));
                JSONArray reserves = d.optJSONArray("reserves");
                int committed = 0, moving = 0, arrived = 0, missing = 0;
                for (int j = 0; reserves != null && j < reserves.length(); j++) {
                    String status = reserves.optJSONObject(j).optString("status");
                    if ("arrived".equals(status)) arrived++;
                    else if ("in_transit".equals(status)) moving++;
                    else if ("unavailable".equals(status)) missing++;
                    else committed++;
                }
                int target = d.optInt("target", -1);
                String tName = target >= 0 ? areaNames.optString(Integer.toString(target), "地块 " + target) : "本区";
                sb.append("• ").append(d.optString("countryName")).append("：")
                  .append(missions[mIdx]).append(" ").append(tName);
                String lead = commanders.optString(Integer.toString(d.optInt("leadCommander", -1)));
                if (!lead.isEmpty()) sb.append(" · 本次任用 ").append(lead);
                if (committed + moving + arrived + missing == 0) sb.append(" · 战区任务");
                if (committed > 0) sb.append(" · 待出发 ").append(committed);
                if (moving > 0) sb.append(" · 在途 ").append(moving);
                if (arrived > 0) sb.append(" · 已到位 ").append(arrived);
                if (missing > 0) sb.append(" · 已离队 ").append(missing);
                sb.append("\n");
            }
        }
        JSONArray supports = snapshot.optJSONArray("supportSectors");
        if (supports != null && supports.length() > 0) {
            for (int i = 0; i < supports.length(); ++i) {
                JSONObject s = supports.optJSONObject(i);
                sb.append("• ").append(s.optString("countryName")).append("国家重点拨付：金+")
                  .append(s.optInt("money")).append(" 工+").append(s.optInt("industry")).append("\n");
            }
        }

        JSONArray diplomacy = snapshot.optJSONArray("diplomacySummary");
        JSONArray diplomacyEvents = snapshot.optJSONArray("unificationDiplomacy");
        for (int i = 0; diplomacyEvents != null && i < diplomacyEvents.length(); i++) {
            JSONObject event = diplomacyEvents.optJSONObject(i);
            sb.append("\n第 ").append(event.optInt("round")).append(" 回合，").append(event.optString("actor"))
              .append(event.optBoolean("war") ? "向" : "结束与").append(event.optString("partner"))
              .append(event.optBoolean("war") ? "宣战。" : "的军事协定。");
        }
        if (diplomacy != null && diplomacy.length() > 0) {
            sb.append("\n【外交与同盟关系】\n");
            int shown = 0;
            for (int i = 0; i < diplomacy.length(); ++i) {
                JSONObject rel = diplomacy.optJSONObject(i);
                String st = rel.optString("status");
                int aidM = rel.optInt("aidMoney"), aidI = rel.optInt("aidIndustry");
                if ("neutral".equals(st) && rel.optInt("sinceRound") <= 1 && aidM == 0 && aidI == 0) continue;
                String stZh = "war".equals(st) ? "交战" : "allied".equals(st) ? "同盟"
                            : "truce".equals(st) ? "停战至R" + rel.optInt("expiresRound") : "neutral".equals(st) ? "中立" : "通行";
                sb.append("• ").append(rel.optString("name")).append("：").append(stZh)
                  .append("（信赖 ").append(rel.optInt("trust")).append("）");
                if (aidM > 0 || aidI > 0) sb.append(" 援助 金").append(aidM).append("/工").append(aidI);
                sb.append("\n");
                if (++shown >= 10) break;
            }
        }

        sb.append("\n【国家荣誉与战功勋章】\n");
        JSONArray honors = snapshot.optJSONArray("honors");
        if (honors == null || honors.length() == 0) {
            sb.append("• 尚无授勋记录；夺取要地、解救围城或履行同盟支援可获国家授勋。");
        } else {
            for (int i = 0; i < honors.length(); ++i) {
                JSONObject h = honors.optJSONObject(i);
                String tag = "historical".equals(h.optString("provenance")) ? "[史实]" : "[原创]";
                sb.append("• ").append(tag).append(" ").append(h.optString("title"))
                  .append("（R").append(h.optInt("roundAwarded")).append(" · ")
                  .append(h.optString("countryName")).append("）\n  ")
                  .append(h.optString("factSummary")).append("\n");
            }
        }
        return sb.toString().trim();
    }

    private void focusItem(PopupMenu menu,String label,int tile) {
        menu.getMenu().add(label).setOnMenuItemClickListener(item -> {
            dialog.dismiss();
            focus.accept(tile);
            return true;
        });
    }
    private Button button(LinearLayout row,String label,boolean dark){
        Button b=new Button(host);b.setText(label);b.setAllCaps(false);b.setSingleLine(true);b.setPadding(3,0,3,0);
        b.setMinWidth(0);b.setMinimumWidth(0);b.setTextSize(13);b.setTextColor(dark?FieldChrome.PAPER:FieldChrome.INK);
        b.setBackgroundColor(dark?FieldChrome.INK:FieldChrome.PAPER);row.addView(b,new LinearLayout.LayoutParams(0,-2,1));return b;
    }
    private void makeGoals() throws JSONException {
        JSONArray list=book.getJSONArray("goals").getJSONArray(player);
        for(int i=0;i<list.length();i++){
            JSONObject goal=list.getJSONObject(i);int tile=goal.getInt("tile");int[] t=tiles.get(tile);if(t==null)continue;
            String name=goal.getString("name");
            String side=WorldConquestMenu.control(t, player, group);
            Button b=button(goals,(goal.getBoolean("defend")?"守 ":"取 ")+name+" · "+side,false);
            b.setContentDescription(name+" · "+side);b.setOnClickListener(v->{dialog.dismiss();focus.accept(tile);});
        }
    }
    private void select(JSONObject r) throws Exception {
        region=r;try(InputStream in=host.getAssets().open(directory+"/operations/live-"+r.getString("key")+".png")){
            paper=BitmapFactory.decodeStream(in);if(paper==null)throw new java.io.IOException("战区图读取失败");
        }
        regions.setText(r.getString("name")+" ▾");chart.invalidate();
    }
    private void choose(){
        PopupMenu menu=new PopupMenu(host,regions);
        JSONArray all=book.optJSONArray("regions");
        for(int i=0;i<all.length();i++)menu.getMenu().add(0,i,0,all.optJSONObject(i).optString("name"));
        menu.setOnMenuItemClickListener(item->{try{select(all.getJSONObject(item.getItemId()));}
            catch(Exception ex){throw new IllegalStateException(ex);}return true;});menu.show();
    }
    private float x(int tile){return (float)(470+(lon[tile]-region.optDouble("cx"))*940/region.optDouble("span"));}
    private float y(int tile){return (float)(222.36-(lat[tile]-region.optDouble("cy"))*940/region.optDouble("span")/Math.cos(Math.toRadians(region.optDouble("cy"))));}
    private int nearest(float px,float py){
        double best=Double.MAX_VALUE;int result=-1;
        for(int tile:tiles.keySet()){double d=Math.hypot(px-x(tile),py-y(tile));if(d<best){best=d;result=tile;}}
        return result;
    }
    private final class Chart extends View {
        final Paint p=new Paint(Paint.ANTI_ALIAS_FLAG|Paint.FILTER_BITMAP_FLAG);
        final RectF bounds=new RectF(0,0,940,436);
        Chart(){super(host);setClickable(true);}
        @Override protected void onDraw(Canvas c){
            if(paper==null)return;int save=c.save();c.scale(getWidth()/940f,getHeight()/436f);
            p.setColor(Color.WHITE);c.drawBitmap(paper,null,bounds,p);
            for(int[] t:tiles.values()){
                if(t[4]<0)continue;
                float x=x(t[0]),y=y(t[0]);if(!bounds.contains(x,y))continue;
                p.setColor(0xffeee6cd);c.drawRect(x-7,y-5,x+7,y+5,p);
                int side = BattlefieldArt.side(t, true, player, group);
                p.setColor(side==0?0xff294f68:side==1?0xff4e7156:side==2?0xff994e40:0xff766e61);c.drawRect(x-6,y-4,x+6,y+4,p);
                p.setColor(FieldChrome.PAPER);p.setStrokeWidth(1.4f);
                c.drawLine(x-4,y+2,x+4,y-2,p);
                if(t[17]<6)c.drawLine(x-4,y-2,x+4,y+2,p);
                if(t[17]>=14)c.drawLine(x-4,y+2,x+4,y+2,p);
            }
            java.util.ArrayList<RectF> reserved=new java.util.ArrayList<>();
            JSONArray objectives=book.optJSONArray("goals").optJSONArray(player);
            for(int i=0;i<objectives.length();i++){
                JSONObject goal=objectives.optJSONObject(i);
                int tile=goal.optInt("tile");float gx=x(tile),gy=y(tile);
                if(!bounds.contains(gx,gy))continue;
                p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(2);p.setColor(0xff6b5734);c.drawCircle(gx,gy,5,p);
                p.setStyle(Paint.Style.FILL);label(c,goal.optString("name"),gx,gy,reserved);
            }
            for(int[] t:tiles.values()){
                if(t[4]<0||t[11]<0)continue;
                float gx=x(t[0]),gy=y(t[0]);
                if(bounds.contains(gx,gy))label(c,commanders.optString(Integer.toString(t[11])),gx,gy,reserved);
            }
            chrome.panel(c,5,5,172,25,false);chrome.text(c,"当前部署 · "+region.optString("name"),13,22,15,FieldChrome.PAPER,false);
            c.restoreToCount(save);
        }
        private void label(Canvas c,String text,float gx,float gy,java.util.ArrayList<RectF> reserved) {
            if(text.isEmpty())return;
            float w=10+text.length()*13;
            for(int i=0;i<8;i++){
                float left=i%2==0?gx+8:gx-8-w, top=gy-10+(i/2)*17;
                RectF box=new RectF(left,top,left+w,top+17);
                if(!bounds.contains(box)||top<32)continue;
                boolean free=true;for(RectF prior:reserved)if(RectF.intersects(prior,box)){free=false;break;}
                if(!free)continue;reserved.add(box);
                p.setColor(0xff776e53);p.setStrokeWidth(.9f);c.drawLine(gx,gy,Math.max(left,Math.min(gx,box.right)),top+8,p);
                p.setColor(0xeef5ecd6);c.drawRect(box,p);
                chrome.text(c,text,left+4,top+13,12,FieldChrome.INK,false);return;
            }
        }
        @Override public boolean onTouchEvent(MotionEvent event){
            if(event.getAction()==MotionEvent.ACTION_UP){performClick();int tile=nearest(event.getX()*940/getWidth(),event.getY()*436/getHeight());dialog.dismiss();focus.accept(tile);}return true;
        }
        @Override public boolean performClick(){super.performClick();return true;}
    }
}
