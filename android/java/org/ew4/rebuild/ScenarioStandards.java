package org.ew4.rebuild;

import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;

/** Scenario standards for governments absent from the classic flag atlas. */
final class ScenarioStandards {
    private final Paint ink=new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path cloth=new Path();

    boolean draw(Canvas canvas,String tag,RectF bounds) {
        int field;
        switch(tag) {
        case "chi": field=0xffffcf45;break;
        case "mhr": field=0xffea842a;break;
        case "jap": field=0xff283c50;break;
        case "kor": field=0xffa34942;break;
        case "sia": field=0xff9d3636;break;
        case "sik": field=0xffe2a13b;break;
        case "vnm": field=0xffe7bd59;break;
        case "bur": field=0xffeee7cf;break;
        case "hai": field=0xff2a2a31;break;
        default:return false;
        }
        int save=canvas.save();
        canvas.translate(bounds.left,bounds.top);canvas.scale(bounds.width()/40,bounds.height()/24);
        ink.setStyle(Paint.Style.FILL);ink.setColor(field);
        cloth.rewind();cloth.moveTo(0,0);cloth.lineTo(40,tag.equals("chi")?9:0);
        if(tag.equals("mhr"))cloth.lineTo(26,12);
        if(!tag.equals("chi"))cloth.lineTo(40,24);
        cloth.lineTo(0,24);cloth.close();canvas.drawPath(cloth,ink);
        if(tag.equals("hai")) {
            ink.setColor(0xffab3a39);canvas.drawRect(20,0,40,24,ink);
        } else if(tag.equals("jap")) {
            ink.setColor(0xffd3ae65);
            canvas.drawCircle(20,12,7.2f,ink);ink.setColor(field);canvas.drawCircle(20,12,6,ink);
            ink.setColor(0xffd3ae65);
            for(int i=0;i<3;i++){canvas.drawOval(18,6.5f,22,12,ink);canvas.rotate(120,20,12);}
        } else if(tag.equals("sia")) {
            ink.setColor(0xfff0e0b5);ink.setStyle(Paint.Style.STROKE);ink.setStrokeWidth(1.5f);
            canvas.drawCircle(20,12,6,ink);
            for(int i=0;i<4;i++){canvas.drawLine(14,12,26,12,ink);canvas.rotate(45,20,12);}
            canvas.rotate(-180,20,12);
        } else if(tag.equals("sik")) {
            ink.setColor(0xff334d61);ink.setStrokeWidth(2.4f);
            canvas.drawLine(14,18,24,6,ink);canvas.drawLine(14,6,24,18,ink);
            ink.setStyle(Paint.Style.STROKE);canvas.drawCircle(19,13,3.6f,ink);
        } else if(tag.equals("bur")) {
            ink.setColor(0xff387568);canvas.drawOval(12,4,28,16,ink);
            ink.setColor(0xff294f6b);canvas.drawOval(18,10,22,20,ink);
            ink.setColor(0xffc0a154);canvas.drawCircle(20,9,2.4f,ink);
        } else if(!tag.equals("mhr")) {
            String symbol=tag.equals("chi")?"清":tag.equals("kor")?"朝":"阮";
            ink.setColor(tag.equals("kor")?0xfff1daac:0xff90372a);ink.setTypeface(Typeface.DEFAULT_BOLD);
            ink.setTextSize(15);canvas.drawText(symbol,tag.equals("chi")?4:13,17,ink);
        }
        ink.setStyle(Paint.Style.STROKE);ink.setColor(0xff67543d);ink.setStrokeWidth(1);
        canvas.drawPath(cloth,ink);canvas.restoreToCount(save);
        return true;
    }
}
