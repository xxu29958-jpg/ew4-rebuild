package org.ew4.rebuild;

import android.graphics.*;
import android.util.SparseArray;

/** The scenario's original line breaks and glyph advances, typeset at device resolution. */
final class FieldTypography {
    private final Paint ink=new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
    private final SparseArray<Glyph> glyphs=new SparseArray<>();
    private static final class Glyph {
        final String text;
        final Rect bounds=new Rect();
        Glyph(char code,Paint pen) {
            text=Character.toString(code);
            pen.getTextBounds(text,0,text.length(),bounds);
        }
    }
    FieldTypography() {
        ink.setTypeface(Typeface.create("serif",Typeface.BOLD));
        ink.setTextSize(64);
        ink.setStrokeJoin(Paint.Join.ROUND);
    }
    void draw(Canvas c,float[] layout,float x,float y,int color) {
        for(int i=2;i<layout.length;i+=8) {
            char code=(char)layout[i+1];
            if(Character.isWhitespace(code))continue;
            Glyph glyph=glyphs.get(code);
            if(glyph==null){glyph=new Glyph(code,ink);glyphs.put(code,glyph);}
            Rect b=glyph.bounds;
            if(b.isEmpty())continue;
            float w=layout[i+4], h=layout[i+5];
            if(w<=0 || h<=0){w=12;h=14;}
            int save=c.save();
            c.translate(x+layout[i+6],y+layout[i+7]);
            c.scale(w/b.width(),h/b.height());
            if(Color.red(color)+Color.green(color)+Color.blue(color)>555){
                ink.setStyle(Paint.Style.STROKE);ink.setStrokeWidth(6);ink.setColor(0xdf393d34);
                c.drawText(glyph.text,-b.left,-b.top,ink);
            }
            ink.setStyle(Paint.Style.FILL);ink.setColor(color);
            c.drawText(glyph.text,-b.left,-b.top,ink);
            c.restoreToCount(save);
        }
    }
}

