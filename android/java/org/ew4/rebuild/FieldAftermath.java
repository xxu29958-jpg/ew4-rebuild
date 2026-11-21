package org.ew4.rebuild;

import android.graphics.*;

/** A brief cloud of spent powder or displaced water after removal of a committed unit. */
final class FieldAftermath {
    private final Paint paint=new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RadialGradient smoke=new RadialGradient(0,0,1,new int[]{0xffe1d6b9,0xd6b1a691,0x00757868},new float[]{0,.61f,1},Shader.TileMode.CLAMP);
    private final RadialGradient spray=new RadialGradient(0,0,1,new int[]{0xfffaf2df,0xb7c3d9d1,0x007a9b99},new float[]{0,.51f,1},Shader.TileMode.CLAMP);
    void draw(Canvas c,float x,float y,long age,boolean water){
        if(age<0 || age>650)return;
        float t=age/650f;
        paint.setShader(water?spray:smoke);
        paint.setAlpha((int)(195*(1-t)));
        for(int i=0;i<8;i++){
            float spread=(i-3.5f)*(1.4f+3.8f*t);
            float rise=(water?22:16)*(1-Math.abs(i-3.5f)/6);
            int save=c.save();
            c.translate(x+spread+4*t,y+7-(3+i%3)*t-rise*t);
            float size=(water?2.4f:4.2f)+(3+i%3)*t;
            c.scale(size,water?size*(1.8f-t):size*.82f);
            c.drawCircle(0,0,1,paint);c.restoreToCount(save);
        }
        paint.setShader(null);
    }
}

