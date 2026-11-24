package org.ew4.rebuild;

import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;

/** Data-driven uniform headgear attachments and national color filter selection. */
enum CampaignUniform {
    STOCK, MARATHA_RIDER, AKALI;

    static CampaignUniform forArmy(ArtInterfaces interfaces, String country, int army) {
        if (interfaces == null || army < 6 || army > 8) return STOCK;
        ArtInterfaces.NationSpec spec = interfaces.nationByTag(country);
        if (spec == null) return STOCK;
        if ("akali_turban".equals(spec.headgear) && army == 8) return AKALI;
        if ("maratha_turban".equals(spec.headgear) && army == 6) return MARATHA_RIDER;
        return STOCK;
    }

    static boolean headgear(String name) {
        return name.contains("帽") || name.toLowerCase(java.util.Locale.ROOT).contains("hat");
    }

    void headBounds(RectF rect) {
        float width=Math.max(rect.width(),rect.height())*.86f;
        float height=width*(this==AKALI ? 1.12f : .59f);
        float center=rect.centerX(),brim=rect.bottom;
        rect.set(center-width/2,brim-height,center+width/2,brim);
    }

    void drawCap(Canvas canvas,RectF box,Paint ink,Path path) {
        int saved=canvas.save();
        canvas.translate(box.left,box.top);
        canvas.scale(box.width()/32,box.height()/18);
        path.rewind();
        path.moveTo(1,13); path.quadTo(1,5,10,3); path.quadTo(18,-3,24,3);
        path.quadTo(32,6,31,14); path.quadTo(20,21,1,13);
        ink.setColor(this==AKALI ? 0xff263b55 : 0xffead9b0);
        canvas.drawPath(path,ink);
        ink.setColor(this==AKALI ? 0xffa0a2a0 : 0xffb7986f);
        canvas.drawLine(3,12,25,5,ink);
        canvas.drawLine(7,15,29,8,ink);
        if (this==AKALI) canvas.drawLine(4,11,29,11,ink);
        canvas.restoreToCount(saved);
    }
}
