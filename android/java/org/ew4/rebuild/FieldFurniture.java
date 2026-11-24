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
    void contact(Canvas c,float x,float y,float w,float h) {
        int save=c.save(); c.translate(x,y); c.scale(w,h);
        ink.setStyle(Paint.Style.FILL); ink.setColor(Color.WHITE); ink.setShader(shade);
        c.drawCircle(0,0,1,ink); ink.setShader(null); c.restoreToCount(save);
    }
    void grounding(Canvas c,int[] t,boolean hasModelShadows) {
        boolean sea=t[1]==1 && (t[17]>=14 || BattlefieldArt.embarked(t));
        // Only add generic unit grounding when the formation renderer does not already draw per-figure shadows.
        if (!sea && !hasModelShadows) {
            contact(c, 3f, 4.5f, t[17] >= 18 ? 24f : 18f, t[17] >= 18 ? 7f : 5.5f);
        }
        if (sea) {
            // Hull water reflection & dark keel trough under NW-315 lighting
            contact(c, 2.5f, 5.5f, 27f, 7.2f);
            ink.setStyle(Paint.Style.STROKE);
            ink.setStrokeCap(Paint.Cap.ROUND);
            // Primary bright waterline foam collar & trailing sea wake arcs
            ink.setStrokeWidth(1.55f);
            ink.setColor(0xc2eef6ea);
            c.drawArc(-30, -3.5f, 28, 10.5f, 10, 152, false, ink);
            ink.setStrokeWidth(1.05f);
            ink.setColor(0x90d9ebe3);
            c.drawArc(-34, -2f, 32, 14f, 18, 128, false, ink);
            ink.setStrokeWidth(.75f);
            ink.setColor(0x60c9e2db);
            c.drawArc(-37, -1f, 35, 17.5f, 28, 96, false, ink);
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
