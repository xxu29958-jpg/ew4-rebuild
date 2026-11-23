package org.ew4.rebuild;

import android.graphics.*;
import java.util.*;
import org.json.*;

/** A country's colour, title and flag always use the scenario's current owner index. */
final class PoliticalMap {
    static final int NEUTRAL=0xffcebfa3;
    static final class Nation {
        final String name,flag; final int color;
        Nation(String name,String flag,int color){this.name=name;this.flag=flag;this.color=color;}
    }
    private static final Nation UNCLAIMED=new Nation("中立","",NEUTRAL);
    private final Nation[] countries;
    PoliticalMap(JSONArray flags,JSONArray originalColors,JSONObject names) throws JSONException {
        countries=new Nation[flags.length()];
        for(int i=0;i<countries.length;i++){
            String tag=flags.getString(i);
            JSONArray c=originalColors.getJSONArray(i);
            int original=Color.rgb(c.getInt(0),c.getInt(1),c.getInt(2));
            countries[i]=new Nation(names.getString(tag),tag,pigment(tag,original));
        }
    }
    private static int pigment(String tag,int original){
        switch(tag){
        case "fra":case "fr":return 0xff427fb7;
        case "aus":return 0xffdfa23f;
        case "gbr":case "gb":return 0xffb95460;
        case "rus":return 0xff527c4c;
        case "ned":return 0xffcd7142;
        case "spa":return 0xffa876ab;
        case "pru":case "de":return 0xff626e91;
        case "usa":return 0xff489393;
        case "koi":return 0xff699169;
        case "che":return 0xffaf755f;
        case "pie":return 0xff878353;
        default:return original;
        }
    }
    Nation nation(int owner){return owner<0||owner>=countries.length?UNCLAIMED:countries[owner];}
    private final Paint pen=new Paint(Paint.ANTI_ALIAS_FLAG|Paint.FILTER_BITMAP_FLAG);
    private final Paint cut=new Paint(Paint.FILTER_BITMAP_FLAG);
    private final Path hex=new Path();
    void wash(Canvas canvas,Iterable<int[]> visible,int width,Rect clip,BoardReliefTiles relief) throws java.io.IOException {
        Path[] regions=new Path[countries.length+1];
        RectF extent=new RectF();
        for(int[] t:visible){
            if(t[1]==1)continue;
            float x=BattlefieldArt.worldX(t[0],width),y=BattlefieldArt.worldY(t[0],width);
            if(!clip.intersects((int)x-32,(int)y-36,(int)x+32,(int)y+36))continue;
            extent.union(x-40,y-44,x+40,y+44);
            int key=t[2]+1;
            if(regions[key]==null)regions[key]=new Path();
            BattlefieldBackground.tileShape(hex,x,y);regions[key].addPath(hex);
        }
        if (extent.isEmpty()) return;
        int layer=canvas.saveLayer(extent,null);
        for(int i=0;i<regions.length;i++)if(regions[i]!=null){
            pen.setColor(nation(i-1).color);pen.setAlpha(i==0?2:28);
            canvas.drawPath(regions[i],pen);
        }
        cut.setXfermode(new PorterDuffXfermode(PorterDuff.Mode.DST_IN));relief.mask(canvas,cut);
        canvas.restoreToCount(layer);
    }
    static final class PlacedTitle {
        final String name;
        final float x,y,textSize,strokeWidth;
        PlacedTitle(String name,float x,float y,float textSize,float strokeWidth){
            this.name=name;this.x=x;this.y=y;this.textSize=textSize;this.strokeWidth=strokeWidth;
        }
    }
    List<PlacedTitle> layoutTitles(Map<Integer,int[]> tiles,Iterable<int[]> visible,int width,float ox,float oy,float radius,int w,int h) {
        int[] best=new int[countries.length];double[] score=new double[best.length];Arrays.fill(best,-1);
        for(int[] t:visible){
            int owner=t[2];if(owner<0||t[1]==1||t[4]>=0||t[9]>=0)continue;
            int id=t[0];float x=ox+BattlefieldArt.worldX(id,width)*radius/36,y=oy+BattlefieldArt.worldY(id,width)*radius/36;
            if(x<w*.08||x>w*.91||y<h*.16||y>h*.87)continue;
            int inside=0;int row=id/width,col=id%width,offset=row%2;
            for(int k=0;k<6;k++){
                int nc=col+(k==0?1:k==3?-1:k==1||k==5?offset:offset-1);
                int nr=row+(k==1||k==2?1:k==4||k==5?-1:0);
                int[] n=nc<0||nc>=width?null:tiles.get(nr*width+nc);
                if(n!=null && n[2]==owner && n[1]!=1)inside++;
            }
            double value=inside*5-Math.hypot((x-w*.5)/w,(y-h*.46)/h)*4;
            if(inside>=3 && value>score[owner]){score[owner]=value;best[owner]=id;}
        }
        float textSize=Math.max(17,h/28f), strokeWidth=h/240f;
        pen.setTypeface(Typeface.create("serif",Typeface.BOLD));pen.setTextAlign(Paint.Align.CENTER);
        pen.setTextSize(textSize);
        ArrayList<RectF> placed=new ArrayList<>();
        ArrayList<PlacedTitle> result=new ArrayList<>();
        for(int i=0;i<best.length;i++)if(best[i]>=0){
            float x=ox+BattlefieldArt.worldX(best[i],width)*radius/36,y=oy+BattlefieldArt.worldY(best[i],width)*radius/36;
            String name=countries[i].name;float half=pen.measureText(name)/2+3;
            RectF bounds=new RectF(x-half,y-textSize,x+half,y+2);
            boolean clear=true;for(RectF prev:placed)if(RectF.intersects(prev,bounds)){clear=false;break;}
            if(!clear)continue;placed.add(bounds);
            result.add(new PlacedTitle(name,x,y,textSize,strokeWidth));
        }
        return result;
    }
    void drawPlacedTitles(Canvas canvas,List<PlacedTitle> placed,float dx,float dy) {
        if (placed == null || placed.isEmpty()) return;
        pen.setShader(null);
        pen.setTypeface(Typeface.create("serif",Typeface.BOLD));
        pen.setTextAlign(Paint.Align.CENTER);
        pen.setStrokeJoin(Paint.Join.ROUND);
        for (PlacedTitle title : placed) {
            pen.setTextSize(title.textSize);
            pen.setStyle(Paint.Style.STROKE);pen.setColor(0xcaf2e6c9);pen.setStrokeWidth(title.strokeWidth);
            canvas.drawText(title.name,title.x+dx,title.y+dy,pen);
            pen.setStyle(Paint.Style.FILL);pen.setColor(0xff344339);
            canvas.drawText(title.name,title.x+dx,title.y+dy,pen);
        }
    }
    void titles(Canvas canvas,Map<Integer,int[]> tiles,Iterable<int[]> visible,int width,float ox,float oy,float radius,int w,int h) {
        drawPlacedTitles(canvas,layoutTitles(tiles,visible,width,ox,oy,radius,w,h),0f,0f);
    }
}
