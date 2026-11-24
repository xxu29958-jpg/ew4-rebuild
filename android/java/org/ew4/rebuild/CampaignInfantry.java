package org.ew4.rebuild;

import android.graphics.*;
import org.json.*;

/** Whole figures with a common foot anchor across the four painted poses. */
final class CampaignInfantry {
    private static final int CELL = 224, FOOT_X = 82, FOOT_Y = 213;
    private static final float SCALE = .205f;
    private final Bitmap sheet;
    private final Rect[] frames = new Rect[4];
    private final RectF[] local = new RectF[4];
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final RectF portraitArea = new RectF();
    private final float muzzleX, muzzleY;

    CampaignInfantry(Bitmap sheet, JSONObject layout) throws JSONException {
        this.sheet = sheet;
        if (sheet.getWidth()!=4*CELL || sheet.getHeight()!=CELL)
            throw new JSONException("Unexpected historical figure sheet dimensions");
        // Gentle warm tonal integration onto the 1805 paper palette.
        paint.setColorFilter(new LightingColorFilter(0xfff5f1e6, 0x050504));
        JSONArray boxes=layout.getJSONArray("poses");
        for (int i=0;i<4;++i) {
            JSONArray box=boxes.getJSONArray(i);
            int l=box.getInt(0), t=box.getInt(1), r=box.getInt(2), b=box.getInt(3);
            frames[i]=new Rect(i*CELL+l,t,i*CELL+r,b);
            local[i]=new RectF((l-FOOT_X)*SCALE,(t-FOOT_Y)*SCALE,(r-FOOT_X)*SCALE,(b-FOOT_Y)*SCALE);
        }
        JSONArray muzzle=layout.getJSONArray("muzzle");
        muzzleX=((float)muzzle.getDouble(0)-FOOT_X)*SCALE;
        muzzleY=((float)muzzle.getDouble(1)-FOOT_Y)*SCALE;
    }

    private static float footX(int i,int type,int count) {
        if (count == 1) return 0.5f;
        if (count == 2) return i == 0 ? -6.5f : 6.5f;
        if (count == 3) return i == 0 ? -10.5f : (i == 1 ? 1.5f : 10.5f);
        // Full 4+ formation: staggered two-rank line or light skirmish line.
        int file=i%3, rank=i/3;
        return (file-1)*(type==2 ? 15 : 12) + (count>3 ? 4.5f*rank-2 : 0);
    }
    private static float footY(int i, int count) {
        if (count == 1) return -2.5f;
        if (count == 2) return i == 0 ? -3.5f : -4.2f;
        if (count == 3) return i == 1 ? -4.8f : -3.2f;
        return 9-(i%3)*4.5f-(i/3)*9f;
    }

    void gunfire(PointF point,int type,int count,boolean right,int file) {
        int i=file%count;
        point.set((footX(i,type,count)+muzzleX)*(right ? 1 : -1),footY(i,count)+muzzleY);
    }

    void portrait(Canvas canvas, int type, int grade, RectF box) throws JSONException {
        portraitArea.setEmpty();
        int count=Math.max(4, 3+grade);
        for (int i=0;i<count;++i) {
            RectF pose=local[0];
            float x=footX(i,type,count),y=footY(i,count);
            portraitArea.union(pose.left+x,pose.top+y,pose.right+x,pose.bottom+y);
        }
        int saved=canvas.save();
        canvas.translate(box.centerX(),box.centerY());
        float fit=Math.min(box.width()/portraitArea.width(),box.height()/portraitArea.height());
        canvas.scale(fit,fit);
        canvas.translate(-portraitArea.centerX(),-portraitArea.centerY());
        draw(canvas,type,count,true,"ready",0,null,null,null);
        canvas.restoreToCount(saved);
    }

    void draw(Canvas canvas,int type,int count,boolean right,String motion,long time,JSONArray cues) throws JSONException {
        draw(canvas,type,count,right,motion,time,cues,null,null);
    }
    void draw(Canvas canvas,int type,int count,boolean right,String motion,long time,JSONArray cues,FieldMotion.Files files) throws JSONException {
        draw(canvas,type,count,right,motion,time,cues,files,null);
    }
    void draw(Canvas canvas,int type,int count,boolean right,String motion,long time,JSONArray cues,FieldMotion.Files files,UniversalDecals decals) throws JSONException {
        // Draw per-soldier SE 38% contact shadows BEFORE facing mirror so shadow direction remains consistent.
        if (decals != null) {
            for (int i=count-1;i>=0;--i) {
                float sx=files==null ? footX(i,type,count) : files.x[i];
                float sy=files==null ? footY(i,count) : files.y[i];
                decals.drawContactShadow(canvas, right ? sx : -sx, sy - 5f, 13f, 5.5f, 97);
            }
        }
        int saved=canvas.save();
        if (!right) canvas.scale(-1,1);
        for (int i=count-1;i>=0;--i) {
            int pose=0;
            float x=files==null ? footX(i,type,count) : files.x[i];
            float y=files==null ? footY(i,count) : files.y[i];
            if (motion.equals("move")) {
                long step=(time+i*65)%640;
                if (step<226) pose=1;
                else if (step>=320 && step<546) pose=2;
                y-=.8f*(float)Math.abs(Math.sin(step*Math.PI/320));
            } else if (motion.equals("attack") && cues!=null && cues.length()>0) {
                long cue=Math.round(cues.getJSONObject(i%cues.length()).getDouble("at")*1000);
                if (time>=cue-350) {
                    pose=3;
                    if (time>=cue) x-=.8f*(float)Math.exp(-(time-cue)/80.0);
                }
            }
            int figure=canvas.save();
            canvas.translate(x,y);
            canvas.drawBitmap(sheet,frames[pose],local[pose],paint);
            canvas.restoreToCount(figure);
        }
        canvas.restoreToCount(saved);
    }
}
