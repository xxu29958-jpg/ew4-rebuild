package org.ew4.rebuild;

import android.graphics.*;
import java.util.HashMap;

/** Engraved symbols drawn in design coordinates at the actual display resolution. */
final class FieldChrome {
    static final int INK=0xff203e55, DARK=0xff132a43, BRASS=0xffc9ac75, PAPER=0xfff0e4c9;
    private static final String[] COMMANDS={"city","stable","factory","dock","generals","training","buildupgrade","builddefense","buildfortress","items","info","shop","bar","trade","buyship","operations"};
    private final Bitmap commands;
    private final Rect iconSource=new Rect();
    private final RectF iconBounds=new RectF();
    private final Paint iconPaint=new Paint(Paint.FILTER_BITMAP_FLAG);
    FieldChrome(){this(null);}
    FieldChrome(Bitmap commands){this.commands=commands;}
    private final Paint p=new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Shader enamel=new LinearGradient(0,-1,0,1,0xff487287,0xff203b53,Shader.TileMode.CLAMP);
    private final RectF frame=new RectF();
    private static final Typeface TYPE=Typeface.create("serif",Typeface.BOLD);
    private static final HashMap<String,Path> SYMBOLS=new HashMap<>();
    static {
        glyph("pause","10 7 12 7 12 25 10 25 Z | 20 7 22 7 22 25 20 25 Z");
        glyph("round","7 9 16 16 7 23 | 16 9 25 16 16 23");
        glyph("return","13 8 6 14 13 19 | 7 14 17 14 23 17 24 22 22 25");
        glyph("ok","6 16 13 22 26 8");
        glyph("close","8 8 24 24 | 8 24 24 8");
        glyph("operations","5 8 12 5 20 9 27 6 27 24 20 27 12 23 5 26 Z | 12 5 12 23 | 20 9 20 27");
        glyph("city","5 24 5 14 9 14 9 9 13 9 13 14 18 14 18 9 22 9 22 14 26 14 26 24 Z | 13 24 13 19 18 19 18 24");
        glyph("stable","5 25 10 19 17 17 11 16 8 18 6 16 13 9 16 5 18 10 22 7 25 15 23 23 27 25 Z");
        glyph("factory","5 25 5 14 12 10 12 15 18 11 18 16 22 16 22 5 26 5 27 25 Z");
        glyph("dock","5 20 27 20 22 25 10 25 Z | 16 6 16 20 | 14 8 8 17 14 17 Z | 18 9 23 17 18 17 Z");
        glyph("generals","6 22 9 18 12 19 20 19 23 18 26 22 | 4 16 10 12 13 7 18 6 23 13 28 16 21 18 10 18 Z");
        glyph("training","8 24 24 8 26 5 22 6 7 21 | 5 19 13 27 | 9 6 23 23 | 19 25 25 19");
        glyph("buildupgrade","6 25 6 16 13 16 13 25 Z | 17 23 17 12 12 12 20 5 28 12 23 12 23 23");
        glyph("builddefense","6 7 16 10 26 7 25 18 21 23 16 27 11 23 7 18 Z | 16 12 16 23");
        glyph("buildfortress","6 23 8 9 14 10 17 5 21 10 26 9 25 23 17 27 Z");
        glyph("items","5 13 27 13 27 25 5 25 Z | 10 13 10 9 13 7 20 7 22 9 22 13 | 13 18 19 18");
        glyph("info","15 14 17 14 17 23 | 13 23 20 23 | 16 8 16 9");
        glyph("shop","6 14 6 24 26 24 26 14 | 4 14 7 6 25 6 28 14 Z | 12 7 11 13 | 20 7 21 13");
        glyph("bar","8 8 21 8 20 24 10 24 Z | 22 11 26 11 26 17 21 18");
        glyph("trade","5 11 25 11 20 6 | 26 21 6 21 11 26");
        glyph("buyship","5 20 27 20 22 25 10 25 Z | 16 5 16 16 | 11 10 21 10");
        glyph("money","16 4 24 8 27 15 24 23 16 27 8 23 5 15 8 8 Z | 19 10 13 10 12 15 19 16 18 21 12 21");
        glyph("industry","7 24 19 12 18 7 22 4 22 9 27 9 25 14 21 15 10 27 Z");
        glyph("food","9 27 22 5 | 13 21 7 16 7 12 14 17 | 16 16 12 10 13 6 18 12 | 17 17 25 13 26 9 19 11");
        SYMBOLS.put("dfs_all",SYMBOLS.get("builddefense")); SYMBOLS.put("dfs_artillery",SYMBOLS.get("training"));
    }
    private static void glyph(String name,String lines) {
        Path path=new Path();
        for(String segment:lines.split("[|]")) {
            String[] words=segment.trim().split(" ");path.moveTo(Float.parseFloat(words[0]),Float.parseFloat(words[1]));
            for(int i=2;i<words.length;) {if(words[i].equals("Z")){path.close();break;}
                float x=Float.parseFloat(words[i++]);path.lineTo(x,Float.parseFloat(words[i++]));}
        }
        SYMBOLS.put(name,path);
    }
    void panel(Canvas c,float x,float y,float w,float h,boolean paper) {
        frame.set(x+.6f,y+.6f,x+w-.6f,y+h-.6f);p.setStyle(Paint.Style.FILL);p.setColor(paper?PAPER:INK);
        c.drawRoundRect(frame,3,3,p);p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(1);p.setColor(BRASS);
        c.drawRoundRect(frame,3,3,p);
        if(w>18 && h>10) {
            p.setStrokeWidth(.58f);p.setColor(paper?0x997c7251:0xff657568);
            c.drawRoundRect(x+2.3f,y+2.3f,x+w-2.3f,y+h-2.3f,2,2,p);
        }
        p.setStyle(Paint.Style.FILL);
    }
    boolean image(Canvas c,String name,RectF b) {
        String symbol;
        switch(name) {
        case "button_close.png":symbol="close";break;
        case "button_confrim.png":case "button_ok_noshadow.png":case "button_ok_gray_noshadow.png":symbol="ok";break;
        case "button_generalinfo_blue.png":symbol="info";break;
        case "common_line_hor.png":case "common_line_ver.png":
            p.setStyle(Paint.Style.FILL);p.setColor(0xccac966a);c.drawRect(b,p);return true;
        case "board_dialog_ex.png":panel(c,b.left,b.top,b.width(),b.height(),true);return true;
        case "general_nameboard.png":panel(c,b.left,b.top,b.width(),b.height(),false);return true;
        default:return false;
        }
        control(c,symbol,"",b,!name.contains("gray"),false);
        return true;
    }
    void swatch(Canvas c,float x,float y,float w,float h,int color) {
        p.setStyle(Paint.Style.FILL);p.setColor(0xff635841);c.drawRect(x,y,x+w,y+h,p);
        p.setColor(color);c.drawRect(x+1,y+1,x+w-1,y+h-1,p);
    }
    void text(Canvas c,String value,float x,float baseline,float size,int color,boolean centred) {
        p.setTypeface(TYPE);p.setStyle(Paint.Style.FILL);p.setTextSize(size);p.setColor(color);
        p.setTextAlign(centred?Paint.Align.CENTER:Paint.Align.LEFT);c.drawText(value,x,baseline,p);
    }
    void symbol(Canvas c,String key,float x,float y,float size,int color) {
        Path path=SYMBOLS.get(key);if(path==null)return;
        int s=c.save();c.translate(x,y);c.scale(size/32,size/32);
        if(key.equals("city") || key.equals("stable") || key.equals("factory") || key.equals("dock") || key.equals("generals") || key.startsWith("build")) {
            p.setStyle(Paint.Style.FILL);p.setColor(color==0xff989da3?0xff626e75:
                key.equals("stable")?0xffce8b52:key.equals("factory")?0xffc06f49:key.equals("dock")?0xffa1cfdd:0xffbe9c5e);
            c.drawPath(path,p);
        }
        p.setColor(color);p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(2.2f);
        p.setStrokeJoin(Paint.Join.ROUND);p.setStrokeCap(Paint.Cap.ROUND);c.drawPath(path,p);
        p.setStyle(Paint.Style.FILL);c.restoreToCount(s);
    }
    void control(Canvas c,String key,String label,RectF b,boolean enabled,boolean pressed) {
        if(!label.isEmpty()) {
            panel(c,0,0,b.width(),b.height(),pressed);
            text(c,label,b.centerX(),b.centerY()+4.5f,13,pressed?INK:PAPER,true);return;
        }
        float size=Math.min(b.width(),b.height())*.83f,r=size*.5f;
        float x=b.centerX(),y=b.centerY();
        int saved=c.save();c.translate(x,y);c.scale(r,r);
        p.setStyle(Paint.Style.FILL);p.setColor(enabled?0xffffffff:0xff677079);
        if(enabled && !pressed)p.setShader(enamel);
        c.drawCircle(0,0,1,p);p.setShader(null);c.restoreToCount(saved);
        p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(1.15f);p.setColor(BRASS);c.drawCircle(x,y,r-.6f,p);
        p.setStrokeWidth(.6f);p.setColor(0xff77909a);c.drawCircle(x,y,r-2.4f,p);
        if(commands!=null) {
            for(int i=0;i<COMMANDS.length;i++) if(COMMANDS[i].equals(key)) {
                int cell=commands.getWidth()/4, left=i%4*cell, top=i/4*cell;
                iconSource.set(left,top,left+cell,top+cell);
                float half=r*.76f;
                iconBounds.set(x-half,y-half,x+half,y+half);
                iconPaint.setAlpha(enabled?255:125);
                c.drawBitmap(commands,iconSource,iconBounds,iconPaint);
                return;
            }
        }
        symbol(c,key,x-r+2,y-r+2,size-4,enabled?0xffffe9ac:0xff989da3);
    }
}
