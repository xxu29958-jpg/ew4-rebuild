package org.ew4.rebuild;

import android.graphics.*;
import java.io.IOException;
import org.json.*;

/** The world uses the same painted formation for a purchase, an inspection and a command. */
final class CampaignForces {
    static final int TRANSPORT = 22;
    private static final int GRID = 6;
    private final BattlefieldArt art;
    private final Frame ferry;
    private final Frame[] types = new Frame[TRANSPORT+1], action = new Frame[TRANSPORT+1];
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final float[] mesh = new float[(GRID+1)*(GRID+1)*2];

    private static final class Frame {
        final String sheet,cutout;
        final Rect source;
        final RectF local;
        final float width,height,muzzleX,muzzleY;
        Frame(String name, JSONArray rect, float maxWidth, float maxHeight) throws JSONException {
            sheet="forces-"+name;
            int x=rect.getInt(0), y=rect.getInt(1), w=rect.getInt(2), h=rect.getInt(3);
            source=new Rect(x,y,x+w,y+h);
            cutout=sheet+":"+x+","+y;
            float fit=Math.min(maxWidth/w,maxHeight/h);
            width=w*fit; height=h*fit;
            local=new RectF(-width/2,-height,width/2,0);
            muzzleX=(float)rect.getDouble(4);
            muzzleY=(float)rect.getDouble(5);
        }
        void paint(Canvas canvas,BattlefieldArt art,Paint brush,float x,float footY,float scale) throws IOException {
            canvas.save();
            canvas.translate(x,footY);
            canvas.scale(scale,scale);
            canvas.drawBitmap(art.bitmap(sheet),source,local,brush);
            canvas.restore();
        }
    }

    CampaignForces(BattlefieldArt art,JSONObject catalog,String country) throws JSONException {
        this.art=art;
        String region=catalog.getJSONObject("regions").getString(country);
        JSONObject plates=catalog.getJSONObject("plates"), nation=plates.getJSONObject(country), local=plates.getJSONObject(region);
        JSONObject field=plates.getJSONObject(country+"-field");
        String boat=Integer.toString(catalog.getJSONObject("ferries").getInt(country));
        ferry=new Frame("ferries",plates.getJSONObject("ferries").getJSONArray(boat),38,19);
        for (int type=0;type<types.length;++type) {
            String id=Integer.toString(type);
            boolean national=nation.has(id);
            JSONArray box=(national ? nation : local).getJSONArray(id);
            float width,height;
            if (type<5) { width=29; height=38; }
            else if (type>=6 && type<=8) { width=43; height=40; }
            else if (type>=14 && type<=17) { width=53+3*(type-14); height=44+3*(type-14); }
            else if (type>=18 && type<=21) { width=54; height=44; }
            else { width=49; height=38; }
            types[type]=new Frame(national ? country : region,box,width,height);
            if (field.has(id)) {
                Frame rest=types[type];
                float maxWidth=type<5 ? 50 : type<=8 ? 56 : 53;
                float maxHeight=rest.height*(type<5 ? .92f : 1);
                action[type]=new Frame(country+"-field",field.getJSONArray(id),maxWidth,maxHeight);
            } else action[type]=types[type];
        }
    }

    private static int count(int type,int grade) {
        if (type<5) return 3+grade;
        if (type>=6 && type<=8) return 1+grade;
        return 1;
    }
    static int visibleCount(int type,int grade,int strength,int maximum) {
        int full=count(type,grade);
        return maximum>0 ? Math.max(1,Math.min(full,(int)Math.ceil((double)full*strength/maximum))) : full;
    }
    static float x(int type,int i,int count) {
        if (type<5) return (i%3-1)*(type==2 ? 16 : 13)+(count>3 ? 5*(i/3)-2 : 0);
        return (i-(count-1)*.5f)*16;
    }
    static float y(int type,int i) {
        if (type<5) return 11-5*(i%3)-10*(i/3);
        return 9-i*6;
    }
    private static boolean hasGarrison(int type) { return type==5 || type==9 || (type>=17 && type<=21); }
    private float crewX(int type){ return -types[type].width*.30f; }
    private float crewFeet(int type) { return type>=17 ? 8-types[type].height*.42f : 9; }
    private float crewScale(int type) { return type==17 ? .27f : type>=18 ? .42f : .60f; }
    private void crew(Canvas canvas,int type,int grade) throws IOException {
        Frame person=types[type>=18 ? 4 : 1];
        person.paint(canvas,art,paint,crewX(type),crewFeet(type),crewScale(type));
        if (grade>0 && type!=9)
            person.paint(canvas,art,paint,crewX(type)+4+grade,crewFeet(type)-1,crewScale(type)*.9f);
    }

    void lakeFerry(Canvas canvas,int army,boolean right) throws IOException {
        int saved=canvas.save();
        if (!right) canvas.scale(-1,1);
        Frame passenger=types[army<5 ? army : 1];
        passenger.paint(canvas,art,paint,2,5,.42f);
        ferry.paint(canvas,art,paint,0,8,1);
        canvas.restoreToCount(saved);
    }

    void portrait(Canvas canvas,int type,int grade,RectF box) throws IOException {
        Frame f=types[type];
        float left=Float.POSITIVE_INFINITY,top=left,right=Float.NEGATIVE_INFINITY,bottom=right;
        int count=count(type,grade);
        for (int i=0;i<count;++i) {
            float cx=x(type,i,count),feet=y(type,i);
            left=Math.min(left,cx-f.width/2); right=Math.max(right,cx+f.width/2);
            top=Math.min(top,feet-f.height); bottom=Math.max(bottom,feet);
        }
        if (hasGarrison(type)) {
            Frame g=types[type>=18 ? 4 : 1]; float scale=crewScale(type);
            left=Math.min(left,crewX(type)-g.width*scale/2);
            top=Math.min(top,crewFeet(type)-g.height*scale);
        }
        float fit=Math.min(box.width()/(right-left),box.height()/(bottom-top));
        int saved=canvas.save();
        canvas.translate(box.centerX(),box.centerY()); canvas.scale(fit,fit);
        canvas.translate(-(left+right)*.5f,-(top+bottom)*.5f);
        draw(canvas,type,grade,count,true,"ready",0);
        canvas.restoreToCount(saved);
    }

    void gunfire(PointF point,int type,int count,boolean right,int file) {
        Frame f=action[type]; int i=file%count;
        float partX=f.muzzleX;
        // Ship guns fire along the battery as the recorded broadside advances.
        if (type>=14 && type<=17) partX=.22f+.14f*(file%5);
        point.set((x(type,i,count)+(partX-.5f)*f.width)*(right ? 1 : -1),
                  y(type,i)-(1-f.muzzleY)*f.height);
    }

    void draw(Canvas canvas,int type,int grade,int count,boolean right,String motion,long time) throws IOException {
        draw(canvas,type,grade,count,right,motion,time,null);
    }
    void draw(Canvas canvas,int type,int grade,int count,boolean right,String motion,long time,FieldMotion.Files files) throws IOException {
        Frame f=motion.equals("attack") || motion.equals("reload") ? action[type] : types[type];
        int saved=canvas.save();
        if (!right) canvas.scale(-1,1);
        boolean march=motion.equals("move");
        for (int i=count-1;i>=0;--i) {
            float cx=files==null ? x(type,i,count) : files.x[i], feet=files==null ? y(type,i) : files.y[i];
            if (march && (type<5 || (type>=6 && type<=8))) {
                double phase=time*(type<5 ? .018 : .022)+i*1.6;
                stride(canvas,f,type,cx,feet,phase);
            } else if (march && ((type>=14 && type<=17) || type==TRANSPORT)) {
                billow(canvas,f,cx,feet,time);
            } else {
                f.paint(canvas,art,paint,cx,feet,1);
            }
        }
        if (hasGarrison(type)) crew(canvas,type,grade);
        canvas.restoreToCount(saved);
    }

    private void billow(Canvas canvas,Frame f,float x,float feet,long time) throws IOException {
        for (int row=0;row<=GRID;++row) for (int col=0;col<=GRID;++col) {
            float u=col/(float)GRID,v=row/(float)GRID;
            int k=2*(row*(GRID+1)+col);
            float sail=Math.max(0,1-v/.70f)*(float)Math.sin(Math.PI*u);
            mesh[k]=x+(u-.5f)*f.width+sail*(float)Math.sin(time*.006+v*3)*.8f;
            mesh[k+1]=feet+(v-1)*f.height;
        }
        canvas.drawBitmapMesh(art.figureCutout(f.cutout,f.sheet,f.source),GRID,GRID,mesh,0,null,0,paint);
    }

    /** Redistribute the lower silhouette about the pelvis while the authoritative path moves under it. */
    private void stride(Canvas canvas,Frame f,int type,float x,float feet,double phase) throws IOException {
        boolean mounted=type>=6;
        for (int row=0;row<=GRID;++row) for (int col=0;col<=GRID;++col) {
            float u=col/(float)GRID,v=row/(float)GRID;
            float step=Math.max(0,(v-(mounted ? .57f : .62f))/(mounted ? .43f : .38f));
            double leg=Math.sin(phase+(u<.5f ? 0 : Math.PI));
            int k=2*(row*(GRID+1)+col);
            mesh[k]=x+(u-.5f)*f.width+(float)leg*step*(mounted ? 2.8f : 1.8f);
            mesh[k+1]=feet+(v-1)*f.height-step*(float)Math.max(0,leg)*(mounted ? 1.5f : 1.0f);
        }
        Bitmap cutout=art.figureCutout(f.cutout,f.sheet,f.source);
        canvas.drawBitmapMesh(cutout,GRID,GRID,mesh,0,null,0,paint);
    }
}
