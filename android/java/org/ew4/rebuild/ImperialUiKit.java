package org.ew4.rebuild;

import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Shader;

/**
 * Consumer-grade vector Imperial Engraving UI Kit.
 * Replaces blurry or oversaturated 2014 bitmap boxes, markers, buttons, dividers,
 * sliders, checkboxes, and attribute icons with crisp resolution-independent geometry.
 * Strictly Java 8 compatible and zero per-frame allocations.
 */
final class ImperialUiKit {
    static final int PARCHMENT_BG = 0xfff3ebd3;
    static final int PARCHMENT_INSET = 0x1641301b;
    static final int OBSIDIAN = 0xff162636;
    static final int BRASS = 0xffcfa862;
    static final int BRASS_DARK = 0xff70562b;
    static final int BRASS_LIGHT = 0xfff5de9e;
    static final int INK = 0xff22282d;

    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint iconFill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint iconStroke = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF r = new RectF();
    private final RectF r2 = new RectF();
    private final Path path = new Path();
    private final Matrix gradMatrix = new Matrix();

    private final LinearGradient blueGrad = new LinearGradient(
            0f, 0f, 0f, 1f, 0xff284d72, 0xff12273e, Shader.TileMode.CLAMP);
    private final LinearGradient greenGrad = new LinearGradient(
            0f, 0f, 0f, 1f, 0xff2f764e, 0xff163f28, Shader.TileMode.CLAMP);
    private final LinearGradient redGrad = new LinearGradient(
            0f, 0f, 0f, 1f, 0xff922f26, 0xff521510, Shader.TileMode.CLAMP);
    private final LinearGradient brassGrad = new LinearGradient(
            0f, 0f, 0f, 1f, 0xfff1d893, 0xff9e7a3c, Shader.TileMode.CLAMP);

    ImperialUiKit() {
        fill.setStyle(Paint.Style.FILL);
        stroke.setStyle(Paint.Style.STROKE);
        stroke.setStrokeCap(Paint.Cap.ROUND);
        stroke.setStrokeJoin(Paint.Join.ROUND);
        iconFill.setStyle(Paint.Style.FILL);
        iconStroke.setStyle(Paint.Style.STROKE);
        iconStroke.setStrokeCap(Paint.Cap.ROUND);
        iconStroke.setStrokeJoin(Paint.Join.ROUND);
    }

    boolean drawBox(Canvas c, String name, RectF b) {
        if (name == null || b == null || b.width() <= 0.5f || b.height() <= 0.5f) return false;
        switch (name) {
            case "common_lineframe_bold.png":
            case "framebox_thin.png":
            case "framebox_bold.png":
                drawParchmentFrame(c, b, "common_lineframe_bold.png".equals(name));
                return true;
            case "gray_board.png":
                drawVellumBoard(c, b);
                return true;
            case "item_selected_ex.png":
            case "button_upgrade_selbox.png":
                drawSelectionFrame(c, b);
                return true;
            case "btn_common_blue.png":
                drawBevelButton(c, b, blueGrad, 0xffd7b66e, 0x30ffffff);
                return true;
            case "btn_common_green.png":
                drawBevelButton(c, b, greenGrad, 0xffe0c276, 0x2cffffff);
                return true;
            case "btn_common_red.png":
                drawBevelButton(c, b, redGrad, 0xffe2bc6e, 0x28ffffff);
                return true;
            case "infomarker_board.png":
            case "Board_generalinfomarker.png":
                drawInfoPill(c, b);
                return true;
            case "build_frame.png":
                drawShowcaseFrame(c, b);
                return true;
            default:
                return false;
        }
    }

    boolean drawImage(Canvas c, String name, RectF b) {
        if (name == null || b == null || b.width() <= 0.5f || b.height() <= 0.5f) return false;
        switch (name) {
            case "infomarker_attack.png":
                drawIconAttack(c, b);
                return true;
            case "infomarker_hp.png":
                drawIconHp(c, b);
                return true;
            case "infomarker_food.png":
            case "marker_food.png":
                drawIconFood(c, b);
                return true;
            case "infomarker_range.png":
                drawIconRange(c, b);
                return true;
            case "infomarker_move.png":
                drawIconMove(c, b);
                return true;
            case "infomarker_soldiernumber.png":
            case "button_upgrade_line.png":
                drawRankPip(c, b);
                return true;
            case "resource_small_money.png":
            case "marker_money.png":
                drawIconMoney(c, b);
                return true;
            case "resource_small_industry.png":
            case "marker_industry.png":
                drawIconIndustry(c, b);
                return true;
            case "medals.png":
                drawIconMedal(c, b);
                return true;
            case "common_boldline.png":
                drawFiligreeRule(c, b);
                return true;
            case "volume_bar.png":
                drawVolumeTrack(c, b);
                return true;
            case "slider_gray.png":
                drawSliderThumb(c, b, false);
                return true;
            case "slider_press.png":
                drawSliderThumb(c, b, true);
                return true;
            case "speed_bar.png":
                drawSpeedTrack(c, b);
                return true;
            case "speed_brick.png":
                drawSpeedBrick(c, b);
                return true;
            case "grid_box.png":
                drawCheckbox(c, b, false);
                return true;
            case "grid_box_tick.png":
                drawCheckbox(c, b, true);
                return true;
            default:
                return drawBox(c, name, b);
        }
    }

    void drawInnerDialogTrim(Canvas c, RectF b, boolean isTitleBar) {
        if (b == null || b.width() < 20f) return;
        if (isTitleBar) {
            stroke.setStrokeWidth(1.05f);
            stroke.setColor(0xd8cfa75e);
            c.drawLine(b.left + 3f, b.bottom - 0.8f, b.right - 3f, b.bottom - 0.8f, stroke);
        } else {
            r.set(b.left + 3.2f, b.top + 3.2f, b.right - 3.2f, b.bottom - 3.2f);
            stroke.setStrokeWidth(0.75f);
            stroke.setColor(0x558d7244);
            c.drawRoundRect(r, 3.5f, 3.5f, stroke);
        }
    }

    private void drawParchmentFrame(Canvas c, RectF b, boolean bold) {
        r.set(b.left + 0.5f, b.top + 0.5f, b.right - 0.5f, b.bottom - 0.5f);
        fill.setColor(PARCHMENT_INSET);
        c.drawRoundRect(r, 3.2f, 3.2f, fill);

        r2.set(r.left + 1.1f, r.top + 1.1f, r.right - 1.1f, r.bottom - 1.1f);
        stroke.setStrokeWidth(0.7f);
        stroke.setColor(0x60fff8e6);
        c.drawRoundRect(r2, 2.4f, 2.4f, stroke);

        stroke.setStrokeWidth(bold ? 1.15f : 0.8f);
        stroke.setColor(bold ? 0xc09b804e : 0x8c9b804e);
        c.drawRoundRect(r, 3.2f, 3.2f, stroke);
    }

    private void drawVellumBoard(Canvas c, RectF b) {
        r.set(b.left + 0.6f, b.top + 0.6f, b.right - 0.6f, b.bottom - 0.6f);
        fill.setColor(0x28403424);
        c.drawRoundRect(r, 3.5f, 3.5f, fill);
        stroke.setStrokeWidth(0.85f);
        stroke.setColor(0x988e764a);
        c.drawRoundRect(r, 3.5f, 3.5f, stroke);
    }

    private void drawSelectionFrame(Canvas c, RectF b) {
        r.set(b.left + 0.8f, b.top + 0.8f, b.right - 0.8f, b.bottom - 0.8f);
        fill.setColor(0x22ffd86e);
        c.drawRoundRect(r, 3.2f, 3.2f, fill);
        stroke.setStrokeWidth(2.6f);
        stroke.setColor(0xaa3b290e);
        c.drawRoundRect(r, 3.2f, 3.2f, stroke);
        stroke.setStrokeWidth(1.35f);
        stroke.setColor(0xffffdb75);
        c.drawRoundRect(r, 3.2f, 3.2f, stroke);
    }

    private void drawBevelButton(Canvas c, RectF b, LinearGradient grad, int rimColor, int sheen) {
        r.set(b.left + 1.2f, b.top + 1.6f, b.right - 0.2f, b.bottom + 0.6f);
        fill.setShader(null);
        fill.setColor(0x4a0c1015);
        c.drawRoundRect(r, 3.6f, 3.6f, fill);

        r.set(b.left + 0.7f, b.top + 0.7f, b.right - 0.7f, b.bottom - 0.7f);
        gradMatrix.reset();
        gradMatrix.setScale(1f, Math.max(1f, r.height()));
        gradMatrix.postTranslate(0f, r.top);
        grad.setLocalMatrix(gradMatrix);
        fill.setColor(0xffffffff);
        fill.setShader(grad);
        c.drawRoundRect(r, 3.5f, 3.5f, fill);
        fill.setShader(null);

        r2.set(r.left + 1.2f, r.top + 1.0f, r.right - 1.2f, r.top + Math.max(4f, r.height() * 0.36f));
        fill.setColor(sheen);
        c.drawRoundRect(r2, 2.2f, 2.2f, fill);

        stroke.setStrokeWidth(1.1f);
        stroke.setColor(rimColor);
        c.drawRoundRect(r, 3.5f, 3.5f, stroke);

        r2.set(r.left + 2.2f, r.top + 2.2f, r.right - 2.2f, r.bottom - 2.2f);
        stroke.setStrokeWidth(0.45f);
        stroke.setColor(0x48ffffff);
        c.drawRoundRect(r2, 2.2f, 2.2f, stroke);
    }

    private void drawInfoPill(Canvas c, RectF b) {
        r.set(b.left + 0.5f, b.top + 0.5f, b.right - 0.5f, b.bottom - 0.5f);
        fill.setColor(0xe0162535);
        c.drawRoundRect(r, 3.0f, 3.0f, fill);
        stroke.setStrokeWidth(0.85f);
        stroke.setColor(0xc8c7a35f);
        c.drawRoundRect(r, 3.0f, 3.0f, stroke);
    }

    private void drawShowcaseFrame(Canvas c, RectF b) {
        r.set(b.left + 0.8f, b.top + 0.8f, b.right - 0.8f, b.bottom - 0.8f);
        stroke.setStrokeWidth(1.1f);
        stroke.setColor(0xc0967b48);
        c.drawRoundRect(r, 3.2f, 3.2f, stroke);

        // Subtle antique brass corner accents
        float leg = Math.min(5.5f, Math.min(r.width(), r.height()) * 0.16f);
        stroke.setStrokeWidth(1.3f);
        stroke.setColor(0xe6d4af65);
        // Top-left
        c.drawLine(r.left, r.top + leg, r.left, r.top, stroke);
        c.drawLine(r.left, r.top, r.left + leg, r.top, stroke);
        // Top-right
        c.drawLine(r.right - leg, r.top, r.right, r.top, stroke);
        c.drawLine(r.right, r.top, r.right, r.top + leg, stroke);
        // Bottom-left
        c.drawLine(r.left, r.bottom - leg, r.left, r.bottom, stroke);
        c.drawLine(r.left, r.bottom, r.left + leg, r.bottom, stroke);
        // Bottom-right
        c.drawLine(r.right - leg, r.bottom, r.right, r.bottom, stroke);
        c.drawLine(r.right, r.bottom - leg, r.right, r.bottom, stroke);
    }

    private int beginIcon(Canvas c, RectF b) {
        float size = Math.min(b.width(), b.height());
        int saved = c.save();
        c.translate(b.centerX(), b.centerY());
        c.scale(size / 20f, size / 20f);
        return saved;
    }

    private void drawIconAttack(Canvas c, RectF b) {
        int s = beginIcon(c, b);
        // Crossed saber + scabbard glint
        iconStroke.setStrokeWidth(1.8f);
        iconStroke.setColor(0xff9b2f24);
        c.drawLine(-5.5f, 5.5f, 5.8f, -5.8f, iconStroke);
        iconStroke.setColor(0xff3c4c5c);
        c.drawLine(5.5f, 5.5f, -5.8f, -5.8f, iconStroke);
        iconStroke.setColor(BRASS_DARK);
        iconStroke.setStrokeWidth(2.0f);
        c.drawLine(-4.8f, 2.2f, -2.0f, 5.0f, iconStroke);
        c.drawLine(4.8f, 2.2f, 2.0f, 5.0f, iconStroke);
        iconFill.setColor(0xffe8c166);
        c.drawCircle(-5.5f, 5.5f, 1.4f, iconFill);
        c.drawCircle(5.5f, 5.5f, 1.4f, iconFill);
        c.restoreToCount(s);
    }

    private void drawIconHp(Canvas c, RectF b) {
        int s = beginIcon(c, b);
        path.reset();
        path.moveTo(0f, -7.2f);
        path.lineTo(6.2f, -5.2f);
        path.quadTo(6.2f, 3.0f, 0f, 7.6f);
        path.quadTo(-6.2f, 3.0f, -6.2f, -5.2f);
        path.close();
        iconFill.setColor(0xff2c6d49);
        c.drawPath(path, iconFill);
        iconStroke.setStrokeWidth(1.25f);
        iconStroke.setColor(BRASS_LIGHT);
        c.drawPath(path, iconStroke);
        iconFill.setColor(0xfff7eed6);
        c.drawRect(-1.1f, -3.8f, 1.1f, 3.6f, iconFill);
        c.drawRect(-3.6f, -1.2f, 3.6f, 1.0f, iconFill);
        c.restoreToCount(s);
    }

    private void drawIconFood(Canvas c, RectF b) {
        int s = beginIcon(c, b);
        iconStroke.setStrokeWidth(1.5f);
        iconStroke.setColor(0xff7d5c24);
        c.drawLine(-4.5f, 6.2f, 5.0f, -5.2f, iconStroke);
        iconFill.setColor(0xffdfb048);
        for (int i = 0; i < 3; i++) {
            float t = i * 2.6f;
            c.drawOval(-3.5f + t, 1.5f - t, -0.4f + t, 3.6f - t, iconFill);
            c.drawOval(-0.5f + t, -1.6f - t, 2.6f + t, 0.5f - t, iconFill);
        }
        c.restoreToCount(s);
    }

    private void drawIconRange(Canvas c, RectF b) {
        int s = beginIcon(c, b);
        iconStroke.setStrokeWidth(1.35f);
        iconStroke.setColor(0xff2b4764);
        c.drawCircle(0f, 0f, 5.6f, iconStroke);
        c.drawCircle(0f, 0f, 2.2f, iconStroke);
        c.drawLine(-7.5f, 0f, -3.5f, 0f, iconStroke);
        c.drawLine(3.5f, 0f, 7.5f, 0f, iconStroke);
        c.drawLine(0f, -7.5f, 0f, -3.5f, iconStroke);
        c.drawLine(0f, 3.5f, 0f, 7.5f, iconStroke);
        iconFill.setColor(0xffbd3a2d);
        c.drawCircle(0f, 0f, 1.4f, iconFill);
        c.restoreToCount(s);
    }

    private void drawIconMove(Canvas c, RectF b) {
        int s = beginIcon(c, b);
        iconStroke.setStrokeWidth(1.85f);
        iconStroke.setColor(0xff235273);
        path.reset();
        path.moveTo(-4.8f, -4.5f);
        path.lineTo(0.2f, 0f);
        path.lineTo(-4.8f, 4.5f);
        path.moveTo(0.6f, -4.5f);
        path.lineTo(5.6f, 0f);
        path.lineTo(0.6f, 4.5f);
        c.drawPath(path, iconStroke);
        c.restoreToCount(s);
    }

    private void drawRankPip(Canvas c, RectF b) {
        int s = beginIcon(c, b);
        path.reset();
        path.moveTo(0f, -7.2f);
        path.lineTo(2.1f, -2.2f);
        path.lineTo(7.3f, -1.8f);
        path.lineTo(3.4f, 1.8f);
        path.lineTo(4.6f, 6.8f);
        path.lineTo(0f, 4.1f);
        path.lineTo(-4.6f, 6.8f);
        path.lineTo(-3.4f, 1.8f);
        path.lineTo(-7.3f, -1.8f);
        path.lineTo(-2.1f, -2.2f);
        path.close();
        iconFill.setColor(0xffeec358);
        c.drawPath(path, iconFill);
        iconStroke.setStrokeWidth(1.05f);
        iconStroke.setColor(BRASS_DARK);
        c.drawPath(path, iconStroke);
        c.restoreToCount(s);
    }

    private void drawIconMoney(Canvas c, RectF b) {
        int s = beginIcon(c, b);
        iconFill.setColor(BRASS_DARK);
        c.drawCircle(0.5f, 0.7f, 6.8f, iconFill);
        iconFill.setColor(0xffebc252);
        c.drawCircle(0f, 0f, 6.5f, iconFill);
        iconStroke.setStrokeWidth(1.1f);
        iconStroke.setColor(0xfffff2be);
        c.drawCircle(0f, 0f, 4.6f, iconStroke);
        iconFill.setColor(0xff9b711c);
        c.drawRect(-1.0f, -3.5f, 1.0f, 3.5f, iconFill);
        c.restoreToCount(s);
    }

    private void drawIconIndustry(Canvas c, RectF b) {
        int s = beginIcon(c, b);
        iconFill.setColor(0xff4a5968);
        c.drawCircle(0f, 0f, 5.2f, iconFill);
        iconStroke.setStrokeWidth(2.4f);
        iconStroke.setColor(0xff4a5968);
        for (int a = 0; a < 4; a++) {
            float rad = (float) (a * Math.PI * 0.25);
            float dx = (float) Math.cos(rad) * 6.8f;
            float dy = (float) Math.sin(rad) * 6.8f;
            c.drawLine(-dx, -dy, dx, dy, iconStroke);
        }
        iconFill.setColor(0xffe6d9bd);
        c.drawCircle(0f, 0f, 2.3f, iconFill);
        c.restoreToCount(s);
    }

    private void drawIconMedal(Canvas c, RectF b) {
        int s = beginIcon(c, b);
        iconFill.setColor(0xff9e2c24);
        c.drawRect(-3.6f, -7.8f, 3.6f, -1.6f, iconFill);
        iconFill.setColor(0xffedd06d);
        c.drawCircle(0f, 2.6f, 5.4f, iconFill);
        iconStroke.setStrokeWidth(1.1f);
        iconStroke.setColor(BRASS_DARK);
        c.drawCircle(0f, 2.6f, 5.4f, iconStroke);
        iconFill.setColor(0xfffff8de);
        c.drawCircle(0f, 2.6f, 2.0f, iconFill);
        c.restoreToCount(s);
    }

    private void drawFiligreeRule(Canvas c, RectF b) {
        float cy = b.centerY();
        float cx = b.centerX();
        stroke.setStrokeWidth(0.95f);
        stroke.setColor(0xaa9c7f48);
        c.drawLine(b.left + 6f, cy, cx - 5f, cy, stroke);
        c.drawLine(cx + 5f, cy, b.right - 6f, cy, stroke);

        path.reset();
        path.moveTo(cx, cy - 2.6f);
        path.lineTo(cx + 3.2f, cy);
        path.lineTo(cx, cy + 2.6f);
        path.lineTo(cx - 3.2f, cy);
        path.close();
        fill.setColor(0xffb89149);
        c.drawPath(path, fill);
    }

    private void drawVolumeTrack(Canvas c, RectF b) {
        float cy = b.centerY();
        r.set(b.left + 4f, cy - 3.2f, b.right - 4f, cy + 3.2f);
        fill.setColor(0xff1e2d3b);
        c.drawRoundRect(r, 3.0f, 3.0f, fill);
        stroke.setStrokeWidth(0.9f);
        stroke.setColor(0xff9c7f49);
        c.drawRoundRect(r, 3.0f, 3.0f, stroke);
    }

    private void drawSliderThumb(Canvas c, RectF b, boolean pressed) {
        float cx = b.centerX(), cy = b.centerY();
        float rad = Math.min(7.5f, Math.min(b.width(), b.height()) * 0.46f);
        fill.setShader(null);
        fill.setColor(0x550b1015);
        c.drawCircle(cx + 0.6f, cy + 1.0f, rad, fill);

        gradMatrix.reset();
        gradMatrix.setScale(1f, rad * 2f);
        gradMatrix.postTranslate(0f, cy - rad);
        brassGrad.setLocalMatrix(gradMatrix);
        fill.setColor(0xffffffff);
        fill.setShader(brassGrad);
        c.drawCircle(cx, cy, rad, fill);
        fill.setShader(null);

        stroke.setStrokeWidth(1.1f);
        stroke.setColor(pressed ? 0xfffff2bd : BRASS_DARK);
        c.drawCircle(cx, cy, rad, stroke);

        fill.setColor(pressed ? 0xffe85f40 : OBSIDIAN);
        c.drawCircle(cx, cy, rad * 0.36f, fill);
    }

    private void drawSpeedTrack(Canvas c, RectF b) {
        r.set(b.left + 1f, b.top + 1f, b.right - 1f, b.bottom - 1f);
        fill.setColor(0xff182634);
        c.drawRoundRect(r, 2.8f, 2.8f, fill);
        stroke.setStrokeWidth(0.95f);
        stroke.setColor(0xffa18248);
        c.drawRoundRect(r, 2.8f, 2.8f, stroke);
    }

    private void drawSpeedBrick(Canvas c, RectF b) {
        r.set(b.left + 2.0f, b.top + 2.2f, b.right - 2.0f, b.bottom - 2.2f);
        gradMatrix.reset();
        gradMatrix.setScale(1f, Math.max(1f, r.height()));
        gradMatrix.postTranslate(0f, r.top);
        brassGrad.setLocalMatrix(gradMatrix);
        fill.setColor(0xffffffff);
        fill.setShader(brassGrad);
        c.drawRoundRect(r, 2.0f, 2.0f, fill);
        fill.setShader(null);
        stroke.setStrokeWidth(0.7f);
        stroke.setColor(0xffe8cb7a);
        c.drawRoundRect(r, 2.0f, 2.0f, stroke);
    }

    private void drawCheckbox(Canvas c, RectF b, boolean checked) {
        r.set(b.left + 1.2f, b.top + 1.2f, b.right - 1.2f, b.bottom - 1.2f);
        fill.setColor(checked ? OBSIDIAN : 0xe0e8dec2);
        c.drawRoundRect(r, 2.8f, 2.8f, fill);
        stroke.setStrokeWidth(1.25f);
        stroke.setColor(checked ? BRASS : BRASS_DARK);
        c.drawRoundRect(r, 2.8f, 2.8f, stroke);
        if (checked) {
            stroke.setStrokeWidth(2.1f);
            stroke.setColor(0xffffdd74);
            path.reset();
            path.moveTo(r.left + r.width() * 0.22f, r.centerY() + r.height() * 0.04f);
            path.lineTo(r.centerX() - r.width() * 0.06f, r.bottom - r.height() * 0.24f);
            path.lineTo(r.right - r.width() * 0.20f, r.top + r.height() * 0.26f);
            c.drawPath(path, stroke);
        }
    }
}
