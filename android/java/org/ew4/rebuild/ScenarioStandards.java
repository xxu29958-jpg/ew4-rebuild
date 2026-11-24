package org.ew4.rebuild;

import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;

/** Data-driven scenario standards rendered from nation_visuals.json custom_standard specs. */
final class ScenarioStandards {
    private final Paint ink = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path cloth = new Path();
    private ArtInterfaces interfaces;

    void setInterfaces(ArtInterfaces interfaces) {
        this.interfaces = interfaces;
    }

    boolean draw(Canvas canvas, String tag, RectF bounds) {
        if (interfaces == null) return false;
        ArtInterfaces.NationSpec nation = interfaces.nationByTag(tag);
        if (nation == null || nation.customStandard == null) return false;
        ArtInterfaces.CustomStandardSpec cs = nation.customStandard;

        int save = canvas.save();
        canvas.translate(bounds.left, bounds.top);
        canvas.scale(bounds.width() / 40f, bounds.height() / 24f);
        ink.setStyle(Paint.Style.FILL);
        ink.setColor(cs.fieldColor);
        cloth.rewind();
        cloth.moveTo(0, 0);
        cloth.lineTo(40, "swallowtail".equals(cs.shape) ? 9 : 0);
        if ("notched_pennant".equals(cs.shape)) cloth.lineTo(26, 12);
        if (!"swallowtail".equals(cs.shape)) cloth.lineTo(40, 24);
        cloth.lineTo(0, 24);
        cloth.close();
        canvas.drawPath(cloth, ink);

        String motif = cs.motif;
        if ("bicolor_vertical".equals(motif)) {
            ink.setColor(cs.secondaryColor);
            canvas.drawRect(20, 0, 40, 24, ink);
        } else if ("mitsudomoe".equals(motif)) {
            ink.setColor(cs.secondaryColor);
            canvas.drawCircle(20, 12, 7.2f, ink);
            ink.setColor(cs.fieldColor);
            canvas.drawCircle(20, 12, 6, ink);
            ink.setColor(cs.secondaryColor);
            for (int i = 0; i < 3; i++) {
                canvas.drawOval(18, 6.5f, 22, 12, ink);
                canvas.rotate(120, 20, 12);
            }
        } else if ("chakra".equals(motif)) {
            ink.setColor(cs.secondaryColor);
            ink.setStyle(Paint.Style.STROKE);
            ink.setStrokeWidth(1.5f);
            canvas.drawCircle(20, 12, 6, ink);
            for (int i = 0; i < 4; i++) {
                canvas.drawLine(14, 12, 26, 12, ink);
                canvas.rotate(45, 20, 12);
            }
            canvas.rotate(-180, 20, 12);
        } else if ("chakkar_sabers".equals(motif)) {
            ink.setColor(cs.secondaryColor);
            ink.setStrokeWidth(2.4f);
            canvas.drawLine(14, 18, 24, 6, ink);
            canvas.drawLine(14, 6, 24, 18, ink);
            ink.setStyle(Paint.Style.STROKE);
            canvas.drawCircle(19, 13, 3.6f, ink);
        } else if ("peacock".equals(motif)) {
            ink.setColor(cs.secondaryColor);
            canvas.drawOval(12, 4, 28, 16, ink);
            ink.setColor(0xff294f6b);
            canvas.drawOval(18, 10, 22, 20, ink);
            ink.setColor(0xffc0a154);
            canvas.drawCircle(20, 9, 2.4f, ink);
        } else if ("character".equals(motif) && !cs.symbol.isEmpty()) {
            ink.setColor(cs.secondaryColor);
            ink.setTypeface(Typeface.DEFAULT_BOLD);
            ink.setTextSize(15);
            canvas.drawText(cs.symbol, "swallowtail".equals(cs.shape) ? 4 : 13, 17, ink);
        }

        ink.setStyle(Paint.Style.STROKE);
        ink.setColor(0xff67543d);
        ink.setStrokeWidth(1);
        canvas.drawPath(cloth, ink);
        canvas.restoreToCount(save);
        return true;
    }
}
