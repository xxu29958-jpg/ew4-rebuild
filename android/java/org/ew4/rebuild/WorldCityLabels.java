package org.ew4.rebuild;

import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;
import java.util.ArrayList;
import java.util.Iterator;
import java.util.Map;
import org.json.JSONObject;

final class WorldCityLabels {
    static void draw(Canvas canvas, BattlefieldArt art, JSONObject names, Map<Integer,int[]> tiles, Iterable<int[]> visible, int columns,
                     float offsetX, float offsetY, float radius,int viewportHeight,float zoom) throws java.io.IOException {
        Paint pen = new Paint(Paint.ANTI_ALIAS_FLAG);
        pen.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        float size = Math.max(12, Math.min(viewportHeight / 33f, radius * .80f));
        pen.setTextSize(size);
        pen.setTextAlign(Paint.Align.CENTER);
        pen.setStrokeJoin(Paint.Join.ROUND);
        ArrayList<int[]> sites = new ArrayList<>();
        for (Iterator<String> keys = names.keys(); keys.hasNext();) {
            int[] site = tiles.get(Integer.parseInt(keys.next()));
            if (site != null) sites.add(site);
        }
        sites.sort((a,b) -> {
            int order = Integer.compare(FieldFurniture.tier(b), FieldFurniture.tier(a));
            return order != 0 ? order : Integer.compare(a[0],b[0]);
        });
        ArrayList<RectF> occupied = new ArrayList<>();
        for(int[] t:visible) {
            if(t[4]<0)continue;
            float ux=offsetX+BattlefieldArt.worldX(t[0],columns)*radius/36;
            float uy=offsetY+BattlefieldArt.worldY(t[0],columns)*radius/36;
            if(ux>=-radius && uy>=-radius && ux<canvas.getWidth()+radius && uy<canvas.getHeight()+radius)
                occupied.add(new RectF(ux-radius*.72f,uy-radius*.93f,ux+radius*.75f,uy+radius*.50f));
        }
        for (int[] site : sites) {
            int tier=FieldFurniture.tier(site);
            if(tier==1 && zoom<1.12f || tier==2 && zoom<.66f)continue;
            pen.setTextSize(size*(tier==3?1:tier==2?.93f:.86f));
            String name = names.optString(Integer.toString(site[0]));
            org.json.JSONArray shore = art.structureAnchor(site[0]);
            float dx=shore==null?0:shore.optInt(0), dy=shore==null?0:shore.optInt(1);
            float x = offsetX + (BattlefieldArt.worldX(site[0],columns)+dx) * radius / 36;
            float y = offsetY + (BattlefieldArt.worldY(site[0],columns)+dy) * radius / 36 + radius * .78f;
            float half = pen.measureText(name) / 2 + 3;
            y += radius * .17f;
            RectF bounds = new RectF();
            float anchorX=x, anchorY=y;
            boolean placed=false;
            for (int slot=0;slot<(tier==3?4:1);slot++) {
                x=anchorX+(slot==2?-1:slot==3?1:0)*radius*.62f;
                y=anchorY+(slot==1?size*.9f:0);
                bounds.set(x-half,y-pen.getTextSize(),x+half,y+3);
                if (bounds.left<0 || bounds.right>canvas.getWidth()
                        || bounds.top<0 || bounds.bottom>canvas.getHeight()) continue;
                boolean clear=true;
                for (RectF other:occupied) if (RectF.intersects(bounds,other)) { clear=false; break; }
                if (clear) { placed=true; break; }
            }
            if (!placed) continue;
            occupied.add(bounds);
            pen.setStyle(Paint.Style.STROKE);
            pen.setStrokeWidth(Math.max(2, size*.19f));
            pen.setColor(0xfff1e8d2);
            canvas.drawText(name,x,y,pen);
            pen.setStyle(Paint.Style.FILL);
            pen.setColor(0xff35463d);
            canvas.drawText(name,x,y,pen);
        }
    }

}

