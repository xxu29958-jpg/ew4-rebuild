package org.ew4.rebuild;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.LightingColorFilter;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.RectF;

/** Ground, outbuildings and foreground vegetation around the authoritative structure anchor. */
final class SettlementLandscape {
    private static final int ORCHARD=4, CROPS=5, TIMBER=6, PADDOCK=7;
    private static final int JETTY=8, QUAY=9, EARTHWORK=10, HEDGE=11;
    private final Bitmap sheet;
    private final Paint pigment = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Paint ambient = new Paint();
    private final android.util.SparseArray<LightingColorFilter> reflections = new android.util.SparseArray<>();
    private final Paint ironAndStone = new Paint();
    private final Rect source = new Rect();
    private final RectF destination = new RectF();

    private final Bitmap disturbedSoil = soilMask();

    SettlementLandscape(Bitmap sheet) {
        this.sheet=sheet;
        ironAndStone.setColorFilter(new LightingColorFilter(0xffbbc0b8,0xff302c22));
    }

    int beginFort(Canvas c) {
        return c.saveLayer(-64,-72,64,46,ironAndStone);
    }

    private static Bitmap soilMask() {
        // Broken margins and unpainted gaps leave the map's own paper and relief visible.
        int width=112,height=72;
        int[] alpha=new int[width*height];
        for (int y=0;y<height;y++) {
            for (int x=0;x<width;x++) {
                double u=(x+.5-width*.5)/(width*.5),v=(y+.5-height*.5)/(height*.5);
                double drift=.11*Math.sin(5*u)+.08*Math.cos(6*v+u);
                double rim=1-u*u-(v-drift)*(v-drift)+.12*Math.sin(10*u+4*v);
                double grain=.77+.14*Math.sin(17*u-9*v)+.09*Math.cos(19*v+3*u);
                int opacity=(int)(255*Math.max(0,Math.min(1,rim))*grain);
                alpha[y*width+x]=(opacity<<24)|0xffffff;
            }
        }
        return Bitmap.createBitmap(alpha,width,height,Bitmap.Config.ARGB_8888).extractAlpha();
    }

    void courtyard(Canvas c,BoardReliefTiles relief,float wx,float wy,float scale,int soil,int kind) {
        float width=kind==4?31:28;
        if (!relief.dry(wx-width*scale,wy+4*scale) || !relief.dry(wx+width*scale,wy+4*scale)
                || !relief.dry(wx,wy+17*scale) || !relief.dry(wx,wy-8*scale)) return;
        // A little exposed earth below the eaves, mixed with the local ground colour.
        int r=Math.min(255,Color.red(soil)+19),g=Math.max(0,Color.green(soil)-13);
        int b=Math.max(0,Color.blue(soil)-22);
        pigment.setColor(Color.argb(163,r,g,b));
        destination.set(-width,-12,width+3,20);
        c.drawBitmap(disturbedSoil,null,destination,pigment);
        pigment.setColor(Color.WHITE);
    }

    int begin(Canvas c, int soil) {
        // Diffuse reflected light from the actual shaded terrain. The palette of the roofs survives.
        int reflected = Color.rgb(Math.round(Color.red(soil)*.09f), Math.round(Color.green(soil)*.09f),
                                  Math.round(Color.blue(soil)*.09f));
        LightingColorFilter filter = reflections.get(reflected);
        if (filter==null) {
            filter = new LightingColorFilter(0xffe4e4e4,reflected);
            reflections.put(reflected,filter);
        }
        ambient.setColorFilter(filter);
        return c.saveLayer(-65,-87,65,43,ambient);
    }

    private void plate(Canvas c,int id,float x,float foot,float span,int alpha) {
        int cell=sheet.getWidth()/4;
        int left=(id%4)*cell,top=(id/4)*cell;
        source.set(left,top,left+cell,top+cell);
        destination.set(x-span/2,foot-span,x+span/2,foot);
        pigment.setAlpha(alpha);
        c.drawBitmap(sheet,source,destination,pigment);
    }

    private void landDetail(Canvas c,BoardReliefTiles relief,float wx,float wy,float scale,
                           int id,float x,float foot,float span,int alpha) {
        // Only the footprint touches soil. A tree crown is free to hang over a river.
        float mx=wx+x*scale,my=wy+(foot-span*.09f)*scale,side=span*.40f*scale;
        if (relief.dry(mx,my) && relief.dry(mx-side,my) && relief.dry(mx+side,my)
                && relief.dry(mx,my-span*.14f*scale)) {
            plate(c,id,x,foot,span,alpha);
        }
    }

    private int housing(String style, boolean america) {
        switch (style) {
        case "town_maritime_java": case "town_tropical_quay": return 3;
        case "town_georgian": return 2;
        case "town_spanish_american": return 1;
        case "town_russian": case "town_european": case "town_stone_quay": return 0;
        case "": return america ? 2 : 0;
        default: return -1;
        }
    }

    void behind(Canvas c,BoardReliefTiles relief,int[] tile,float wx,float wy,float scale,String style,
                boolean america,int shoreX,int shoreY) {
        int kind=tile[9],tier=FieldFurniture.tier(tile);
        int direction=((tile[0]*1103515245)>>>28)%2==0 ? 1 : -1;
        switch(kind) {
        case 0:
            landDetail(c,relief,wx,wy,scale,ORCHARD,direction*19,1,tier==3?22:15,185);
            break;
        case 1:
            landDetail(c,relief,wx,wy,scale,TIMBER,-direction*17,11,29,232);
            break;
        case 2:
            landDetail(c,relief,wx,wy,scale,PADDOCK,-direction*19,12,35,228);
            break;
        case 3:
            float length=(float)Math.hypot(shoreX,shoreY);
            float inlandX=length>0 ? shoreX/length : direction;
            float inlandY=length>0 ? shoreY/length : 0;
            int waterfront=housing(style,america);
            if (waterfront>=0) {
                landDetail(c,relief,wx,wy,scale,waterfront,inlandX*20,inlandY*12+3,28,220);
            }
            if (length>0) {
                plate(c,waterfront==3?JETTY:QUAY,-inlandX*14,10-inlandY*9,25,222);
            }
            break;
        case 4:
            landDetail(c,relief,wx,wy,scale,CROPS,-direction*19,11,30,215);
            break;
        default: break;
        }
    }

    void foreground(Canvas c,BoardReliefTiles relief,int[] tile,float wx,float wy,float scale) {
        if (tile[9]==3 || tile[9]==4) return;
        float side=(tile[0]%3==0 ? -1 : 1);
        landDetail(c,relief,wx,wy,scale,HEDGE,side*13,15,20,205);
    }

    void obstacle(Canvas c,int kind,boolean front) {
        if (front) plate(c,HEDGE,11,13,16,184);
        else if (kind==2) plate(c,EARTHWORK,0,10,36,215);
    }

}
