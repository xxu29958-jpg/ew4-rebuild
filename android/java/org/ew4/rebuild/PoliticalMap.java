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
        this(flags, originalColors, names, null);
    }
    PoliticalMap(JSONArray flags,JSONArray originalColors,JSONObject names,ArtInterfaces interfaces) throws JSONException {
        countries=new Nation[flags.length()];
        for(int i=0;i<countries.length;i++){
            String tag=flags.getString(i);
            JSONArray c=originalColors.getJSONArray(i);
            int original=Color.rgb(c.getInt(0),c.getInt(1),c.getInt(2));
            ArtInterfaces.NationSpec spec = interfaces == null ? null : interfaces.nationByTag(tag);
            int tint = spec != null ? spec.territoryColor : original;
            countries[i]=new Nation(names.getString(tag),tag,tint);
        }
    }
    Nation nation(int owner){return owner<0||owner>=countries.length?UNCLAIMED:countries[owner];}
    private static final Typeface SERIF_BOLD = Typeface.create("serif", Typeface.BOLD);
    private final Paint pen=new Paint(Paint.ANTI_ALIAS_FLAG|Paint.FILTER_BITMAP_FLAG);
    private final Paint cut=new Paint(Paint.FILTER_BITMAP_FLAG);
    private final Path hex=new Path();
    private final ArrayList<RectF> scratchPlaced = new ArrayList<>();
    private final ArrayList<PlacedTitle> scratchResult = new ArrayList<>();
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
            int owner=t[2];if(owner<0||t[1]==1||t[4]>=0||t[9]>=0||t[26]>=0||t[12]==1)continue;
            int id=t[0];float x=ox+BattlefieldArt.worldX(id,width)*radius/36,y=oy+BattlefieldArt.worldY(id,width)*radius/36;
            if(x<w*.10||x>w*.90||y<h*.18||y>h*.85)continue;
            int inside=0, clutter=0, ring2Inside=0, coastOrBorder=0;
            int row=id/width,col=id%width,offset=row%2;
            for(int k=0;k<6;k++){
                int nc=col+(k==0?1:k==3?-1:k==1||k==5?offset:offset-1);
                int nr=row+(k==1||k==2?1:k==4||k==5?-1:0);
                int nid=nr*width+nc;
                int[] n=nc<0||nc>=width?null:tiles.get(nid);
                if(n!=null && n[2]==owner && n[1]!=1) {
                    inside++;
                    int ro=nr%2;
                    for (int m=0;m<2;m++) {
                        int km = (k + (m == 0 ? 0 : 1)) % 6;
                        int mc=nc+(km==0?1:km==3?-1:km==1||km==5?ro:ro-1);
                        int mr=nr+(km==1||km==2?1:km==4||km==5?-1:0);
                        int[] r2 = mc<0||mc>=width?null:tiles.get(mr*width+mc);
                        if (r2 != null && r2[2] == owner && r2[1] != 1) ring2Inside++;
                    }
                } else {
                    coastOrBorder++;
                }
                if(n!=null && (n[4]>=0 || n[9]>=0 || n[26]>=0)) clutter++;
            }
            double value=inside*5.0 + ring2Inside*1.4 - clutter*2.6 - coastOrBorder*1.8 - Math.hypot((x-w*.5)/w,(y-h*.46)/h)*4.0;
            if(inside>=3 && value>score[owner]){score[owner]=value;best[owner]=id;}
        }
        float textSize=Math.max(17,h/28f), strokeWidth=Math.max(2f, h/230f);
        pen.setTypeface(SERIF_BOLD);pen.setTextAlign(Paint.Align.CENTER);
        pen.setTextSize(textSize);
        pen.setLetterSpacing(0.18f);
        scratchPlaced.clear();
        scratchResult.clear();
        for(int i=0;i<best.length;i++)if(best[i]>=0){
            float x=ox+BattlefieldArt.worldX(best[i],width)*radius/36,y=oy+BattlefieldArt.worldY(best[i],width)*radius/36;
            String name=countries[i].name;float half=pen.measureText(name)/2+4;
            RectF bounds=new RectF(x-half,y-textSize,x+half,y+3);
            boolean clear=true;for(RectF prev:scratchPlaced)if(RectF.intersects(prev,bounds)){clear=false;break;}
            if(!clear)continue;scratchPlaced.add(bounds);
            scratchResult.add(new PlacedTitle(name,x,y,textSize,strokeWidth));
        }
        pen.setLetterSpacing(0f);
        return new ArrayList<>(scratchResult);
    }
    void drawPlacedTitles(Canvas canvas,List<PlacedTitle> placed,float dx,float dy) {
        drawPlacedTitles(canvas, placed, dx, dy, 1.0f);
    }
    void drawPlacedTitles(Canvas canvas,List<PlacedTitle> placed,float dx,float dy,float zoom) {
        if (placed == null || placed.isEmpty() || zoom >= 1.62f) return;
        float fade = zoom <= 1.38f ? 1f : Math.max(0f, (1.62f - zoom) / (1.62f - 1.38f));
        int alpha = Math.round(255f * fade);
        if (alpha <= 10) return;
        pen.setShader(null);
        pen.setTypeface(SERIF_BOLD);
        pen.setTextAlign(Paint.Align.CENTER);
        pen.setStrokeJoin(Paint.Join.ROUND);
        pen.setLetterSpacing(0.18f);
        for (PlacedTitle title : placed) {
            pen.setTextSize(title.textSize);
            pen.setStyle(Paint.Style.STROKE);pen.setColor(0xcff3ead1);pen.setAlpha(Math.round(208f * fade));pen.setStrokeWidth(title.strokeWidth);
            canvas.drawText(title.name,title.x+dx,title.y+dy,pen);
            pen.setStyle(Paint.Style.FILL);pen.setColor(0xff2c3c34);pen.setAlpha(Math.round(236f * fade));
            canvas.drawText(title.name,title.x+dx,title.y+dy,pen);
        }
        pen.setAlpha(255);
        pen.setLetterSpacing(0f);
    }
    void titles(Canvas canvas,Map<Integer,int[]> tiles,Iterable<int[]> visible,int width,float ox,float oy,float radius,int w,int h) {
        drawPlacedTitles(canvas,layoutTitles(tiles,visible,width,ox,oy,radius,w,h),0f,0f);
    }
}
