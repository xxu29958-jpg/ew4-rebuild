package org.ew4.rebuild;

import android.graphics.Canvas;
import android.graphics.Paint;
import org.json.*;

/** Screen coordinates sampled from an already committed map command. */
final class FieldMotion {
    /** Individual foot anchors for a moving or breaking formation, in figure-local coordinates. */
    static final class Files {
        float[] x=new float[8], y=new float[8];
        void place(int type,int count,float obstacleX,float obstacleY,float clearance,float retreat) {
            if (count>x.length) {x=new float[count]; y=new float[count];}
            for (int i=0;i<count;i++) {
                x[i]=CampaignForces.x(type,i,count);
                y[i]=CampaignForces.y(type,i);
                // The rear rank breaks away first. The status marker remains on the board hex.
                x[i]-=retreat*(5+(i%3)*4);
                y[i]+=retreat*((i%3)-1)*5;
            }
            if (clearance<=0) return;
            float spacing=type>=6 ? 13 : 9;
            for (int iteration=0;iteration<4;iteration++) for (int i=0;i<count;i++) {
                for (int j=0;j<i;j++) {
                    float dx=x[i]-x[j], dy=y[i]-y[j], distance=(float)Math.hypot(dx,dy);
                    if (distance>=spacing) continue;
                    if (distance<.001f) {dx=1;dy=0;distance=1;}
                    float correction=(spacing-distance)/distance*.5f;
                    x[i]+=dx*correction; y[i]+=dy*correction;
                    x[j]-=dx*correction; y[j]-=dy*correction;
                }
                float dx=x[i]-obstacleX,dy=y[i]-obstacleY,distance=(float)Math.hypot(dx,dy);
                if (distance>=clearance) continue;
                if (distance<.001f) {dx=0;dy=i%2==0 ? 1 : -1;distance=1;}
                x[i]+=dx*(clearance-distance)/distance; y[i]+=dy*(clearance-distance)/distance;
            }
        }
    }
    static final class Track {
        private final float[] x, y, roll;
        Track(JSONArray data) throws JSONException {
            if (data.length()<2) throw new JSONException("Incomplete movement track");
            x=new float[data.length()]; y=new float[x.length]; roll=new float[x.length];
            for (int i=0;i<x.length;i++) {
                JSONArray point=data.getJSONArray(i);
                x[i]=(float)point.getDouble(0);
                y[i]=(float)point.getDouble(1);
                roll[i]=(float)point.getDouble(2);
            }
        }
        private float sample(float[] data,float phase) {
            float t = Math.max(0f, Math.min(1f, phase));
            float smooth = t * t * (3f - 2f * t);
            float eased = t * 0.60f + smooth * 0.40f;
            float at = eased * (data.length - 1);
            int i = Math.min(data.length - 2, (int) at);
            return data[i] + (data[i + 1] - data[i]) * (at - i);
        }
        float x(float f) {return sample(x,f);}
        float y(float f) {return sample(y,f);}
        float roll(float f) {return sample(roll,f);}
    }

    static final class Shot {
        final Track track;
        final int flight;
        final boolean hit, broadside;
        final float recoil;
        final Paint paint=new Paint(Paint.ANTI_ALIAS_FLAG);
        final long sequence;
        boolean displayed, arrived;
        Shot(JSONObject data,long sequence) throws JSONException {
            this.sequence=sequence;
            track=new Track(data.getJSONArray("track"));
            flight=data.getInt("flight");
            hit=data.getBoolean("hit");
            broadside=data.getBoolean("broadside");
            recoil=(float)data.optDouble("recoil", 1.0);
        }
        long drawableTime(long elapsed,long launch) {
            if (!displayed) return Math.min(elapsed,launch+Math.max(1,flight/2));
            if (!arrived) return Math.min(elapsed,launch+flight);
            return elapsed;
        }
        float impactShake(long age) {
            if (!hit || age < flight || age > flight + 130) return 0f;
            float decay = 1f - (age - flight) / 130f;
            return 2.2f * decay * (float) Math.sin(age * 0.28);
        }
        void draw(Canvas c,long age,boolean water) {
            if (age<0 || age>flight+260) return;
            if (age < 65) {
                float glow = 1f - age / 65f;
                float mx = track.x(0f), my = track.y(0f);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(0xffff9e44);
                paint.setAlpha(Math.round(185f * glow));
                c.drawCircle(mx, my, 2.0f + 7.2f * glow, paint);
                paint.setColor(0xfffff4bc);
                paint.setAlpha(Math.round(240f * glow));
                c.drawCircle(mx, my, 1.2f + 3.2f * glow, paint);
                paint.setAlpha(255);
            }
            float f=Math.min(1,(float)age/flight);
            float x=track.x(f), y=track.y(f);
            if (age<flight) {
                float tail=Math.max(0,f-.085f);
                paint.setStrokeCap(Paint.Cap.ROUND);
                paint.setColor(0xb8e4c18a);
                paint.setStrokeWidth(2.4f);
                c.drawLine(track.x(tail),track.y(tail),x,y,paint);
                paint.setColor(0xffffe59d);
                paint.setStrokeWidth(1.1f);
                c.drawLine(track.x((f+tail)*.5f),track.y((f+tail)*.5f),x,y,paint);
                paint.setColor(0xff2c2118);
                c.drawCircle(x,y,2.7f,paint);
                paint.setColor(0xffffcf75);
                c.drawCircle(x-0.4f,y-0.4f,1.2f,paint);
                if (!displayed && age>0) {
                    android.util.Log.i("EW4Presentation","projectile sequence="+sequence+" frame="+age+" flight="+flight);
                    displayed=true;
                }
                if (broadside) {
                    float spread=3.8f*(float)Math.sin(Math.PI*f);
                    paint.setColor(0xff2c2118);
                    c.drawCircle(x-spread,y+spread,1.7f,paint);
                    c.drawCircle(x+spread,y+spread,1.7f,paint);
                }
                return;
            }
            float decay=1-(age-flight)/260f;
            paint.setColor(water ? 0xffe3f4f6 : hit ? 0xffffc376 : 0xffbfa983);
            paint.setAlpha((int)(195*decay));
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.2f+2.2f*decay);
            c.drawCircle(x,y,3.5f+11f*(1-decay),paint);
            paint.setColor(water ? 0x99ffffff : hit ? 0xaaef6c3f : 0x888f7958);
            paint.setAlpha((int)(145*decay));
            paint.setStrokeWidth(0.9f+1.2f*decay);
            c.drawCircle(x,y,1.5f+16f*(1-decay),paint);
            paint.setStyle(Paint.Style.FILL);
            if (!arrived) {
                android.util.Log.i("EW4Presentation","impact sequence="+sequence+" age="+age+" hit="+hit);
                arrived=true;
            }
        }
    }
    static float spring(long age) {
        if (age < 0 || age > 510) return 0;
        double phase=age/80.0;
        return (float)(Math.exp(-.72*phase)*Math.sin(1.85*phase));
    }
    // A four-point cloth strip. Fixed visual ticks give the same folds when
    // frames are skipped. The pole and all displacements stay in sprite space.
    static final class Pennant {
        final float[] x={0,-3,-6,-9}, y={0,0,0,0}, oldX=x.clone(), oldY=y.clone();
        final android.graphics.Path cloth=new android.graphics.Path();
        final Paint paint=new Paint(Paint.ANTI_ALIAS_FLAG);
        long tick;
        void draw(Canvas canvas,long elapsed,float roll,int facing,int color) {
            long target=elapsed/20;
            if (target-tick>32) tick=target-32;
            while (tick<target) {
                ++tick;
                for (int i=1;i<x.length;i++) {
                    float px=x[i],py=y[i];
                    x[i]+=(px-oldX[i])*.86f-.38f;
                    y[i]+=(py-oldY[i])*.86f+(float)Math.sin(tick*.31f-i*.8f)*.36f+roll*.012f;
                    oldX[i]=px;oldY[i]=py;
                }
                for (int i=1;i<x.length;i++) {
                    float dx=x[i]-x[i-1],dy=y[i]-y[i-1];
                    float length=(float)Math.hypot(dx,dy);
                    if (length>.001f) {x[i]=x[i-1]+dx*3/length;y[i]=y[i-1]+dy*3/length;}
                }
            }
            int save=canvas.save();
            canvas.scale(facing,1);
            canvas.translate(-3,-26);
            paint.setColor(0xff62482e);paint.setStrokeWidth(1.2f);
            canvas.drawLine(0,0,0,10,paint);
            cloth.rewind();cloth.moveTo(0,0);
            for (int i=1;i<x.length;i++) cloth.lineTo(x[i],y[i]);
            cloth.lineTo(x[1],y[1]+3.5f);cloth.lineTo(0,4);cloth.close();
            paint.setColor(color);canvas.drawPath(cloth,paint);
            canvas.restoreToCount(save);
        }
    }
    private FieldMotion() {}
}
