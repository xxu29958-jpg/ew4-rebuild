package org.ew4.rebuild;

import android.graphics.*;

/** Small map paintings anchored at the centre of the original cell. */
final class FieldFurniture {
    private final Paint ink = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RadialGradient shade = new RadialGradient(0,0,1,
        new int[]{0x72403022,0x37433627,0x00453d30},new float[]{0,.53f,1},Shader.TileMode.CLAMP);
    static int tier(int[] t) {
        if (t[21] >= 0 || t[12] == 1) return 3;
        if (t[9] == 3 || (t[9] == 0 && t[10] >= 2)) return 2;
        return 1;
    }
    void lakeFerry(Canvas canvas, boolean facingRight) {
        int save=canvas.save();
        if (!facingRight) canvas.scale(-1,1);
        Path hull=new Path();
        hull.moveTo(-18,-2); hull.quadTo(-12,7,10,6); hull.lineTo(20,-3);
        hull.quadTo(1,1,-18,-2); hull.close();
        ink.setStyle(Paint.Style.FILL); ink.setColor(0xff503c2d); canvas.drawPath(hull,ink);
        ink.setStrokeCap(Paint.Cap.ROUND);ink.setStrokeWidth(2.2f);ink.setColor(0xffb99d64);
        canvas.drawLine(-15,-2,17,-3,ink);
        for (int x=-8;x<=8;x+=8) {
            ink.setColor(0xff344b5b);canvas.drawRoundRect(x-2,-8,x+2,-2,1,1,ink);
            ink.setColor(0xffcfb58e);canvas.drawCircle(x,-9,1.7f,ink);
            ink.setColor(0xff9e8358);canvas.drawLine(x+1,-4,x+8,8,ink);
        }
        canvas.restoreToCount(save);
    }
    void contact(Canvas c,float x,float y,float w,float h) {
        int save=c.save(); c.translate(x,y); c.scale(w,h);
        ink.setStyle(Paint.Style.FILL); ink.setColor(Color.WHITE); ink.setShader(shade);
        c.drawCircle(0,0,1,ink); ink.setShader(null); c.restoreToCount(save);
    }
    void grounding(Canvas c,int[] t) {
        boolean sea=t[1]==1 && (t[17]>=14 || BattlefieldArt.embarked(t));
        // Land formations carry a contact shadow on each soldier, horse or carriage.
        // A second ellipse at the hex centre detaches from asymmetrical formations.
        if (!sea && t[17]>=18) {
            contact(c,4,10,24,7);
        }
        if (sea) {
            contact(c,5,6,31,8);
            ink.setStyle(Paint.Style.STROKE); ink.setStrokeCap(Paint.Cap.ROUND);
            ink.setStrokeWidth(1.15f); ink.setColor(0xa4dce1c6);
            c.drawArc(-31,-3,29,11,12,146,false,ink);
            ink.setColor(0x72d2d9c5); ink.setStrokeWidth(.8f);
            c.drawArc(-33,-2,32,15,23,104,false,ink);
            ink.setStyle(Paint.Style.FILL);
        }
    }
    void mooring(Canvas canvas, int dx, int dy) {
        float distance = (float)Math.hypot(dx,dy);
        if (distance < 4) return;
        float nx = dx/distance, ny = dy/distance;
        float length = Math.min(17,distance);
        ink.setColor(0xff78664a);
        ink.setStrokeWidth(3.4f);
        canvas.drawLine(dx,dy,dx-nx*length,dy-ny*length,ink);
        ink.setColor(0xffc0a880);
        ink.setStrokeWidth(1.15f);
        for (int step=2;step<length;step+=4) {
            float x=dx-nx*step,y=dy-ny*step;
            canvas.drawLine(x-ny*2,y+nx*2,x+ny*2,y-nx*2,ink);
        }
    }

    void ownershipSeal(Canvas canvas, int color) {
        ink.setStyle(Paint.Style.FILL);
        ink.setColor(0xff645743);
        canvas.drawCircle(11,8,3.4f,ink);
        ink.setColor(0xffe4d0a1);
        canvas.drawCircle(11,8,2.9f,ink);
        ink.setColor(color);
        canvas.drawCircle(11,8,2.1f,ink);
    }


}
