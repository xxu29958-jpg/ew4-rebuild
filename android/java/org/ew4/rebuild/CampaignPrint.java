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
        Paint type = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
        type.setTypeface(Typeface.create("serif",Typeface.BOLD));
        type.setTextSize(35);
        String title = "欧陆战争";
        type.setColor(0x481a140d);
        canvas.drawText(title, x + 1.1f, y + 33.2f, type);
        type.setColor(0xff1c3634);
        canvas.drawText(title,x,y+32,type);
        float numberX = x+type.measureText(title)+9;
        type.setColor(0x481a140d);
        canvas.drawText("IV", numberX + 1.1f, y + 33.2f, type);
        type.setColor(0xff9a4b25);
        canvas.drawText("IV",numberX,y+32,type);
        type.setColor(0xff9f824a);
        type.setStrokeWidth(1.1f);
        canvas.drawLine(x, y + 42, x + 42, y + 42, type);
        type.setColor(0x88d4b779);
        type.setStrokeWidth(0.55f);
        canvas.drawLine(x, y + 44, x + 42, y + 44, type);
        type.setColor(0xff4c422c);
        type.setTextSize(12);
        canvas.drawText("1805 · 拿破仑时代", x + 48, y + 47, type);
    }

    void menuEntry(Canvas canvas, String label, RectF box, boolean small) {
        Paint type = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
        type.setStyle(Paint.Style.FILL);
        type.setColor(0x52100d09);
        canvas.drawRoundRect(box.left + 1.2f, box.top + 1.8f, box.right + 1.2f, box.bottom + 1.8f, 3f, 3f, type);
        cover(canvas, box);
        type.setStyle(Paint.Style.STROKE);
        type.setColor(0xffc9ab6b);
        type.setStrokeWidth(1.05f);
        canvas.drawRect(box.left + 0.5f, box.top + 0.5f, box.right - 0.5f, box.bottom - 0.5f, type);
        type.setColor(0x70f0d696);
        type.setStrokeWidth(0.55f);
        canvas.drawRect(box.left + 2.4f, box.top + 2.4f, box.right - 2.4f, box.bottom - 2.4f, type);
        type.setStyle(Paint.Style.FILL);
        type.setColor(0xffd9bc7a);
        float rx1 = box.left + 4.4f, rx2 = box.right - 4.4f, ry1 = box.top + 4.4f, ry2 = box.bottom - 4.4f;
        canvas.drawCircle(rx1, ry1, 0.9f, type);
        canvas.drawCircle(rx2, ry1, 0.9f, type);
        canvas.drawCircle(rx1, ry2, 0.9f, type);
        canvas.drawCircle(rx2, ry2, 0.9f, type);

        type.setTextSize(small ? 12.6f : 15.6f);
        type.setTypeface(Typeface.create("serif", Typeface.BOLD));
        type.setTextAlign(Paint.Align.CENTER);
        float baseline = box.centerY() - (type.ascent() + type.descent()) / 2f;
        type.setColor(0x900a1418);
        canvas.drawText(label, box.centerX() + 0.7f, baseline + 0.8f, type);
        type.setColor(0xfffff2d2);
        canvas.drawText(label, box.centerX(), baseline, type);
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

