package org.ew4.rebuild;

import android.content.res.AssetManager;
import android.graphics.*;
import java.io.*;

/** Printed surfaces. Text, badges and input bounds belong to their own controls. */
final class CampaignPrint {
    private final Bitmap plate, front;
    private final Rect cover, blank, engraving;
    private final Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG);

    CampaignPrint(AssetManager assets) throws IOException {
        try (InputStream stream = assets.open("visual/campaign-print.jpg")) {
            plate = BitmapFactory.decodeStream(stream);
        }
        try (InputStream stream = assets.open("visual/frontispiece.jpg")) {
            front = BitmapFactory.decodeStream(stream);
        }
        if (front == null) throw new IOException("Cannot load the campaign frontispiece");
        if (plate == null) throw new IOException("Cannot load the campaign print plate");
        int w=plate.getWidth(), h=plate.getHeight()/2;
        cover = new Rect(0,2,w,h-2);
        blank = new Rect(4,h+4,w/2,h*2-5);
        engraving = new Rect(0,h+2,w,h*2-2);
    }

    void title(Canvas canvas, float x, float y) {
        Paint type = new Paint(Paint.ANTI_ALIAS_FLAG);
        type.setTypeface(Typeface.create("serif",Typeface.BOLD));
        type.setColor(0xff203b38);
        type.setTextSize(35);
        String title = "欧陆战争";
        canvas.drawText(title,x,y+32,type);
        float numberX = x+type.measureText(title)+9;
        type.setColor(0xff9b542e);
        canvas.drawText("IV",numberX,y+32,type);
        type.setColor(0xff756745);
        type.setStrokeWidth(.9f);
        canvas.drawLine(x,y+40,x+39,y+40,type);
        type.setTextSize(12);
        canvas.drawText("拿破仑",x+46,y+44,type);
    }

    void menuEntry(Canvas canvas, String label, RectF box, boolean small) {
        cover(canvas,box);
        Paint type = new Paint(Paint.ANTI_ALIAS_FLAG);
        type.setColor(0xffb8a077);
        type.setStrokeWidth(.65f);
        canvas.drawLine(box.left+7,box.bottom-1,box.right-7,box.bottom-1,type);
        type.setTextSize(small ? 13 : 16);
        type.setColor(0xfff3e8c6);
        type.setTypeface(Typeface.create("serif",Typeface.NORMAL));
        type.setTextAlign(Paint.Align.CENTER);
        canvas.drawText(label,box.centerX(),box.centerY()-(type.ascent()+type.descent())/2,type);
    }

    void frontispiece(Canvas canvas, RectF box) { canvas.drawBitmap(front,null,box,paint); }
    void cover(Canvas canvas, RectF box) { canvas.drawBitmap(plate,cover,box,paint); }
    void paper(Canvas canvas, RectF box) { canvas.drawBitmap(plate,blank,box,paint); }

    void orders(Canvas canvas, RectF box) {
        paper(canvas,box);
        float width = Math.min(box.width(),box.height()*engraving.width()/engraving.height());
        RectF right = new RectF(box.right-width,box.top,box.right,box.bottom);
        canvas.drawBitmap(plate,engraving,right,paint);
    }
}

