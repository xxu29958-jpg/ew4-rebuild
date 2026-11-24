package org.ew4.rebuild;

import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;
import java.io.IOException;
import org.json.JSONException;

/** Ink, type and controls for the world chart and the facing country register. */
final class WorldAtlasArt {
    static final int INK = 0xff293b39;
    static final int PAPER = 0xffe7ddc5;
    static final int EDGE = 0xffb3a582;
    static final int GOLD = 0xffc4ae77;
    private static final Typeface PRINT = Typeface.create("serif",Typeface.NORMAL);
    private static final Typeface BOLD = Typeface.create("serif",Typeface.BOLD);
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);

    final CampaignPrint print;
    WorldAtlasArt(CampaignPrint print) { this.print=print; }

    void fill(Canvas c, float l, float t, float r, float b, int color) {
        paint.setColor(color);
        c.drawRect(l,t,r,b,paint);
    }

    void line(Canvas c, float x, float y, float endX, float endY, int color, float weight) {
        paint.setStrokeWidth(weight);
        paint.setColor(color);
        c.drawLine(x,y,endX,endY,paint);
    }

    void text(Canvas c, String value, float x, float baseline, float size, int color, boolean bold) {
        paint.setColor(color);
        paint.setTypeface(bold ? BOLD : PRINT);
        paint.setTextSize(size);
        c.drawText(value,x,baseline,paint);
    }

    void heading(Canvas c) {
        print.cover(c,new RectF(0,0,640,23));
        line(c,0,22,640,22,GOLD,.8f);
        text(c,"1805",35,16,14,PAPER,true);
        line(c,77,5,77,17,GOLD,.7f);
        text(c,"世界征服",88,16,13,PAPER,false);
    }

    void back(Canvas c) {
        line(c,13,6,8,11,PAPER,1.4f);
        line(c,8,11,13,16,PAPER,1.4f);
    }

    void load(Canvas c) {
        line(c,17,6,17,17,GOLD,.6f);
        text(c,"读取游戏",29,16,11.5f,PAPER,false);
    }

    void command(Canvas c, String title, boolean primary) {
        RectF box = new RectF(0,0,80,22);
        if (primary) print.cover(c,box); else print.paper(c,box);
        paint.setStyle(Paint.Style.STROKE);
        paint.setColor(primary ? GOLD : EDGE);
        paint.setStrokeWidth(1.0f);
        c.drawRect(0.5f, 0.5f, 79.5f, 21.5f, paint);
        paint.setStyle(Paint.Style.FILL);
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTypeface(primary ? BOLD : PRINT);
        paint.setTextSize(11.5f);
        paint.setColor(primary ? 0xffffeed1 : INK);
        c.drawText(title, 40f, 15.2f, paint);
        paint.setTextAlign(Paint.Align.LEFT);
    }

    void country(Canvas c, BattlefieldArt art, String flag, String name, boolean selected)
            throws IOException, JSONException {
        RectF box = new RectF(0,0,160,45);
        if (selected) print.cover(c,box); else print.paper(c,box);
        if (selected) {
            paint.setColor(0x1afff3cf);
            c.drawRect(3, 1, 159, 20, paint);
        }
        line(c,12,44.5f,150,44.5f,selected ? GOLD : 0xffc8bb9c,.65f);
        if (selected) fill(c,0,0,3.5f,45,GOLD);
        fill(c,13.5f,14f,42.5f,31f,selected ? 0xff4c3d22 : 0xff8b7c5e);
        fill(c,14.2f,14.7f,41.8f,30.3f,selected ? GOLD : EDGE);
        art.flag(c,flag,new RectF(15,15.5f,41,29.5f));
        text(c,name,52,27.5f,14.5f,selected ? 0xfffff1d4 : INK,selected);
        if (selected) {
            line(c,143,19,147,23,GOLD,1.2f);
            line(c,147,23,143,27,GOLD,1.2f);
        }
    }
}

