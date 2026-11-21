package org.ew4.rebuild;

import android.app.Activity;
import android.app.Instrumentation;
import android.content.Context;
import android.graphics.*;
import android.os.Bundle;
import java.io.*;

/** Runs the production battlefield painter on a deterministic fixture, outside the game APK. */
public final class FormationProbe extends Instrumentation {
    private static final String[] LABELS = {"法国线列步兵","英国线列步兵","法国轻骑兵","法国轻炮"};
    private static final String[] NATIONS = {"fra","gbr","fra","fra"};
    private static final int[] TYPES = {1,1,6,10}, GRADES = {3,3,2,2};
    private static final int[][] MAX = {{80,120,145},{80,120,145},{75,115},{60,90}};
    private BattlefieldArt art;
    private File output;
    private final Paint ink = new Paint(Paint.ANTI_ALIAS_FLAG);
    @Override public void onCreate(Bundle args) { super.onCreate(args); start(); }

    private int[] tile(int row,int grade,boolean full) {
        int[] t=new int[27];
        t[4]=row<2?0:row==2?1:2;
        t[6]=MAX[row][grade];
        t[5]=full?t[6]:1;
        t[11]=-1; t[17]=TYPES[row]; t[18]=grade; t[19]=1; t[21]=-1; t[26]=-1;
        return t;
    }
    private Bitmap unit(int row,int grade,String kind,boolean full) throws Exception {
        Bitmap b=Bitmap.createBitmap(460,330,Bitmap.Config.ARGB_8888);
        Canvas c=new Canvas(b);
        c.translate(190,140); c.scale(2.25f,2.25f);
        int[] t=tile(row,grade,full);
        long duration=art.motionDuration(t,NATIONS[row],kind);
        if(duration<=0) throw new IOException("Expected motion: "+row+"/"+grade+"/"+kind);
        if(!art.unit(c,t,NATIONS[row],kind,kind.equals("attack")?duration*2/5:0))
            throw new IOException("Missing formation "+row+"/"+grade+"/"+kind);
        if (row == 3 && grade == 0 && kind.equals("ready")) {
            int minX=b.getWidth(), maxX=-1;
            for (int y=0;y<b.getHeight();y++) {
                for(int x=0;x<b.getWidth();x++) {
                    if(Color.alpha(b.getPixel(x,y))<110) continue;
                    minX=Math.min(minX,x); maxX=Math.max(maxX,x);
                }
            }
            // In the source pose the wheel and barrel overlap. Reversing the signed leaf
            // origin moves the wheel ~139 local pixels, beyond even the whole gun crew.
            if (maxX-minX > 200 || maxX-minX < 70)
                throw new IOException("Disconnected gun carriage, opaque span "+(maxX-minX));
        }
        return b;
    }
    private void label(Canvas c,String text,float x,float y,int size,int color) {
        ink.setColor(color); ink.setTextSize(size);
        c.drawText(text,x,y,ink);
    }
    private void sheet(String kind,String title) throws Exception {
        Bitmap page=Bitmap.createBitmap(1152,863,Bitmap.Config.ARGB_8888);
        Canvas c=new Canvas(page);
        c.drawColor(0xffece6d5);
        label(c,title,24,47,33,0xff263f34);
        String[] columns={"一档","二档","三档"};
        for(int col=0;col<3;col++) label(c,columns[col],320+col*284,90,23,0xff514b39);
        for(int row=0;row<LABELS.length;row++) {
            int top=100+row*187;
            ink.setColor(0xffc8bea5);c.drawLine(20,top,1125,top,ink);
            label(c,LABELS[row],24,top+96,24,0xff263f34);
            Bitmap previous=null;
            for(int grade=0;grade<3;grade++) {
                if(grade>=GRADES[row]) {
                    label(c,"原版无此编制",242+grade*284,top+96,19,0xff756d5b);
                    continue;
                }
                Bitmap image=unit(row,grade,kind,true);
                Bitmap wounded=unit(row,grade,kind,false);
                if(!image.sameAs(wounded)) throw new IOException("HP unexpectedly chose another formation");
                if(previous!=null && previous.sameAs(image)) throw new IOException("Formation collapsed "+row+"/"+grade);
                Rect source = new Rect(45,44,375,285);
                RectF destination = new RectF(180+grade*284,top+2,430+grade*284,top+185);
                c.drawBitmap(image,source,destination,null);
                previous=image;
                wounded.recycle();
            }
        }
        try(FileOutputStream out=new FileOutputStream(new File(output,kind+".png"))) {
            if(!page.compress(Bitmap.CompressFormat.PNG,100,out)) throw new IOException("PNG encode failed");
        }
        page.recycle();
    }
    @Override public void onStart() {
        Bundle result=new Bundle();
        try {
            Class.forName(MainActivity.class.getName());
            Context context=getTargetContext();
            output=new File(context.getCacheDir(),"formation-proof");
            if(!output.isDirectory() && !output.mkdir())throw new IOException("Cannot save proof");
            art=new BattlefieldArt(context);
            sheet("ready","原版编制  ·  战场待机首帧");
            sheet("attack","原版编制  ·  战场进攻动作 40%");
            result.putString("result","PASS 10 formed units x 2 actions x full / 1 HP");
            finish(Activity.RESULT_OK,result);
        } catch(Throwable e) {
            result.putString("error",android.util.Log.getStackTraceString(e));
            finish(Activity.RESULT_CANCELED,result);
        }
    }
}

