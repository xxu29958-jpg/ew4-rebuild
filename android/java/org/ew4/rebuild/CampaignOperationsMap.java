package org.ew4.rebuild;

import android.content.res.AssetManager;
import android.graphics.*;
import java.io.*;
import org.json.*;

/** The staff map opens at the selected country's main theatre. The chart's lower
 * right index returns to the world sheet. Zooming and dragging affect only this view. */
final class CampaignOperationsMap {
    static final RectF FRAME = new RectF(5,27,475,245);
    static final int DEFEND=0xff244d46, CAPTURE=0xff803e2c;
    private final AssetManager assets;
    private final String directory;
    private final JSONArray charts;
    private final JSONObject sheets;
    private final Paint ink=new Paint(Paint.FILTER_BITMAP_FLAG | Paint.ANTI_ALIAS_FLAG);
    private final Typeface bold=Typeface.create("serif",Typeface.BOLD);
    private Bitmap sheet;
    private String loaded="";
    private String region="world";
    private int country=-1;
    private float zoom=1, centerX=.5f, centerY=.5f;

    CampaignOperationsMap(AssetManager assets, String directory, JSONObject index) throws JSONException {
        this.assets=assets;
        this.directory=directory;
        charts=index.getJSONArray("charts");
        sheets=index.getJSONObject("sheets");
    }

    void reset() {country=-1; normalSize();}
    private void normalSize() { zoom=1;centerX=.5f;centerY=.5f; }

    void select(int selected) throws JSONException {
        if (country==selected) return;
        country=selected;
        region=charts.getJSONObject(country).getString("home");
        normalSize();
    }

    private float limit(float coordinate) {
        float margin=.5f/zoom;
        return Math.max(margin,Math.min(1-margin,coordinate));
    }

    boolean detailed() {return zoom>1;}
    void pan(float dx,float dy) {
        centerX=limit(centerX-dx/zoom);
        centerY=limit(centerY-dy/zoom);
    }

    void toggle(float u,float v) {
        if (country<0) return;
        if (region.equals("world")) {
            JSONArray regions=charts.optJSONObject(country).optJSONArray("regions");
            double nearest=Double.POSITIVE_INFINITY;
            for (int i=0;i<regions.length();i++) {
                JSONObject sector=regions.optJSONObject(i);
                JSONArray box=sector.optJSONArray("box"), center=sector.optJSONArray("center");
                if (u>=box.optDouble(0) && u<=box.optDouble(2) && v>=box.optDouble(1) && v<=box.optDouble(3)) {
                    region=sector.optString("key");break;
                }
                double distance=Math.hypot((u-center.optDouble(0))*FRAME.width(),(v-center.optDouble(1))*FRAME.height());
                if (distance<nearest) {nearest=distance;region=sector.optString("key");}
            }
            normalSize();
        } else if (v>.89 && u>.72) {
            region="world";normalSize();
        } else if (detailed()) {
            normalSize();
        } else {
            zoom=1.8f;centerX=limit(u);centerY=limit(v);
        }
    }

    void draw(Canvas canvas,int selected) throws IOException, JSONException {
        select(selected);
        String key=sheets.getString(charts.getJSONObject(country).getString("country")+"-"+region);
        if (!key.equals(loaded)) {
            try(InputStream input=assets.open(directory+"/operations/"+key+".png")) {
                sheet=BitmapFactory.decodeStream(input);
            }
            if (sheet==null) throw new IOException("无法读取战区图 "+key);
            loaded=key;
        }
        int saved=canvas.save();
        canvas.clipRect(FRAME);
        float width=FRAME.width()*zoom,height=FRAME.height()*zoom;
        float x=FRAME.centerX()-width*centerX,y=FRAME.centerY()-height*centerY;
        ink.setColor(Color.WHITE);
        canvas.drawBitmap(sheet,null,new RectF(x,y,x+width,y+height),ink);
        if (detailed()) {
            ink.setColor(0xfff1ead5);
            canvas.drawRect(FRAME.right-82,FRAME.bottom-17,FRAME.right,FRAME.bottom,ink);
            ink.setColor(0xff194b68);ink.setTextSize(9);ink.setTypeface(bold);
            canvas.drawText("全局战区  ↗",FRAME.right-62,FRAME.bottom-4,ink);
        }
        canvas.restoreToCount(saved);
    }
}

