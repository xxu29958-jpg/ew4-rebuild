package org.ew4.rebuild;

import android.graphics.*;

/** Transparent print plates rest on the foot of the cell or the original landform anchor. */
final class FieldIllustrations {
    private final Paint brush = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Rect crop = new Rect();
    private final RectF bounds = new RectF();
    private final Bitmap plates, landmarks, capitals, woods, stages;
    private final Path pin=new Path();
    private final Paint engraving=new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Bitmap[] parapets=new Bitmap[2];
    private ArtInterfaces interfaces;

    FieldIllustrations(Bitmap plates,Bitmap landmarks,Bitmap capitals,Bitmap woods,Bitmap stages) {
        this.plates=plates; this.landmarks=landmarks; this.capitals=capitals; this.woods=woods; this.stages=stages;
        // Keep the gun's existing action frames between the far and near
        // earthworks. Both walls come from the same painted plan.
        int cell=plates.getWidth()/4;
        Paint fade=new Paint();
        fade.setShader(new LinearGradient(0,cell*.78f,0,cell*.91f,0x00ffffff,Color.WHITE,Shader.TileMode.CLAMP));
        fade.setXfermode(new PorterDuffXfermode(PorterDuff.Mode.DST_IN));
        for (int i=0;i<parapets.length;i++) {
            parapets[i]=Bitmap.createBitmap(cell,cell,Bitmap.Config.ARGB_8888);
            Canvas bank=new Canvas(parapets[i]);
            Rect src=new Rect(i*cell,cell,(i+1)*cell,2*cell);
            bank.drawBitmap(plates,src,new Rect(0,0,cell,cell),null);
            bank.drawRect(0,0,cell,cell,fade);
        }
        pin.moveTo(-3.2f, -13.5f); pin.lineTo(0f, -6.5f); pin.lineTo(3.2f, -13.5f); pin.close();
    }

    void setInterfaces(ArtInterfaces interfaces) {
        this.interfaces = interfaces;
    }

    private void print(Canvas c, int plate, float x, float foot, float span, int opacity) {
        print(c,plates,plate,x,foot,span,opacity);
    }
    private void print(Canvas c,Bitmap sheet,int plate,float x,float foot,float span,int opacity) {
        int cell=sheet.getWidth()/4;
        int left=cell*(plate%4),top=cell*(plate/4);
        crop.set(left,top,left+cell,top+cell);
        bounds.set(x - span / 2, foot - span, x + span / 2, foot);
        brush.setAlpha(opacity);
        c.drawBitmap(sheet,crop,bounds,brush);
    }

    boolean landmark(Canvas c,String site,int kind,int level) {
        if(kind!=0 && kind!=3)return false;
        int plate = interfaces != null ? interfaces.landmarkPlate(site) : -1;
        if (plate < 0) return false;
        float span = level >= 3 ? 48f : 42f;
        print(c,landmarks,plate,0,14,span,255);
        return true;
    }
    void capital(Canvas c,int id) {
        int remap = interfaces != null ? interfaces.capitalLandmarkRemap(id) : -1;
        if (remap >= 0) {
            print(c,landmarks,remap,0,14,48f,255);
        } else {
            print(c,capitals,id,0,14,48f,255);
        }
    }
    void harborTrees(Canvas c,String site,int tile) {
        // Shrubs offset on landward edge only, strictly small and below rooftop exclusion.
        boolean tropical = interfaces != null && interfaces.isTropicalHarbor(site);
        if (tropical) print(c,woods,8+(tile%3),-16,3,13,180);
    }
    void town(Canvas c,int kind,int level) {
        if(kind==3) print(c,3,0,13,44f,255);
        else print(c,stages,Math.max(0,Math.min(5,level-1)),0,14,Math.min(48f, 36f+level*2.5f),255);
    }
    void commanderFrame(Canvas c,float x,float y) {
        int saved=c.save();c.translate(x,y);
        engraving.setStyle(Paint.Style.FILL);
        engraving.setColor(0x66120d07);
        c.drawCircle(0.6f, -21.0f, 10.6f, engraving);
        engraving.setColor(0xff4c3d29);
        c.drawPath(pin,engraving);c.drawCircle(0f,-22.0f,10.2f,engraving);
        engraving.setColor(0xffe5ca8e);c.drawCircle(0f,-22.0f,9.4f,engraving);
        engraving.setColor(0xff23333d);c.drawCircle(0f,-22.0f,8.4f,engraving);
        engraving.setStyle(Paint.Style.STROKE);engraving.setStrokeWidth(.8f);
        engraving.setColor(0xfffae5b5);c.drawArc(-9.2f,-31.2f,9.2f,-12.8f,192,110,false,engraving);
        c.restoreToCount(saved);
    }
    boolean facility(Canvas c, int kind, int level) {
        int plate;
        switch (kind) {
        case 1: plate = 9; break;
        case 2: plate = 10; break;
        case 4: plate = 8; break;
        default: return false;
        }
        if (kind==4) print(c,plate,0,13,Math.min(46f, 38f+2*level),255);
        else print(c,plate,0,12,Math.min(44f, 36f+2*level),255);
        return true;
    }

    void bridge(Canvas c,float x,float y,int axis,boolean pontoon) {
        int save=c.save();c.translate(x,y);
        float angle=axis==0?0:axis==1?59:-59;
        c.rotate(angle);
        if(pontoon) {
            engraving.setStyle(Paint.Style.FILL);
            for(int i=-2;i<=2;i++) {
                engraving.setColor(0xff655943);
                c.drawOval(i*5-2,-5,i*5+2,6,engraving);
            }
            engraving.setColor(0xffb39467);c.drawRect(-16,-2.5f,16,2.5f,engraving);
            engraving.setStrokeWidth(.6f);engraving.setColor(0xff776346);
            for(int i=-14;i<16;i+=3)c.drawLine(i,-2.5f,i,2.5f,engraving);
        } else print(c,11,0,9,36,255);
        c.restoreToCount(save);
    }
    void installation(Canvas c, int kind) {
        // The original fence is a low anti-cavalry obstacle rather than a blockhouse.
        if (kind == 0) print(c, 7, 0, 14, 48, 255);
        if (kind == 1) {
            engraving.setStyle(Paint.Style.STROKE);
            engraving.setStrokeCap(Paint.Cap.ROUND);
            engraving.setColor(0xff685a44); engraving.setStrokeWidth(1.7f);
            c.drawLine(-18,5,17,-1,engraving);
            for (int x=-15;x<=15;x+=5) {
                float y=3-x*.16f;
                c.drawLine(x-2,y+3,x+1,y-4,engraving);
                c.drawLine(x+2,y+2,x-2,y-3,engraving);
            }
            engraving.setColor(0xffbcaa82); engraving.setStrokeWidth(.8f);
            c.drawLine(-18,4,17,-2,engraving);
            engraving.setStrokeCap(Paint.Cap.BUTT);
        }
        if (kind == 2) print(c, 6, 0, 12, 42, 255);
    }

    void emplacement(Canvas c,int kind,boolean foreground) {
        int bank=(kind==18 || kind==21) ? 1 : 0;
        float span=kind==18 ? 46 : kind==19 ? 54 : 63;
        if (foreground) {
            bounds.set(-span/2,16-span,span/2,16);
            brush.setAlpha(255);
            c.drawBitmap(parapets[bank],null,bounds,brush);
        } else print(c,4+bank,0,16,span,255);
    }


}

