package org.ew4.rebuild;

import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Shader;
import java.io.IOException;
import org.json.JSONException;

/**
 * Consumer-grade vector Imperial Corps medallions, crisp branch silhouettes,
 * graduated vitality arcs, action jewels, and selected-unit strength cartouches.
 * Strictly zero per-frame object allocations and Java 8 compatible.
 */
final class UnitInsignia {
    private static final float CAP_CY = 15.6f;
    private static final float CAP_HALF_H = 5.1f;
    private static final float BADGE_R = 4.1f;

    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint text = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG | Paint.LINEAR_TEXT_FLAG);
    private final Paint.FontMetrics fm = new Paint.FontMetrics();
    private final RectF flagRect = new RectF();
    private final RectF pillBox = new RectF();
    private final RectF hpTrack = new RectF();
    private final Path capsuleClip = new Path();

    private final int[] factionFills = {0xff2668ab, 0xff2b8454, 0xffbd3a32, 0xff6e634f};

    private final Path[] fillGlyphs = new Path[23];
    private final Path[] lineGlyphs = new Path[23];

    UnitInsignia() {
        fill.setStyle(Paint.Style.FILL);
        stroke.setStyle(Paint.Style.STROKE);
        stroke.setStrokeCap(Paint.Cap.ROUND);
        stroke.setStrokeJoin(Paint.Join.ROUND);
        text.setTypeface(android.graphics.Typeface.create("sans-serif", android.graphics.Typeface.BOLD));
        text.setFontFeatureSettings("tnum");
        text.setTextAlign(Paint.Align.CENTER);
        text.setTextSize(7.4f);
        buildGlyphs();
    }

    private void buildGlyphs() {
        // Every branch icon sits in a normalized [-10, +10] x [-10, +10] frame.
        Path musketCrossFill = new Path();
        Path musketCrossLine = new Path();
        musketCrossLine.moveTo(-6.2f, 6.2f);
        musketCrossLine.lineTo(5.8f, -5.8f);
        musketCrossLine.moveTo(6.2f, 6.2f);
        musketCrossLine.lineTo(-5.8f, -5.8f);
        // Bayonet points
        musketCrossFill.moveTo(4.2f, -4.2f);
        musketCrossFill.lineTo(7.4f, -7.4f);
        musketCrossFill.lineTo(5.9f, -3.5f);
        musketCrossFill.close();
        musketCrossFill.moveTo(-4.2f, -4.2f);
        musketCrossFill.lineTo(-7.4f, -7.4f);
        musketCrossFill.lineTo(-5.9f, -3.5f);
        musketCrossFill.close();
        musketCrossFill.addCircle(0f, 0.5f, 1.5f, Path.Direction.CW);

        // 0: Militia (single pike + diagonal musket)
        fillGlyphs[0] = new Path();
        lineGlyphs[0] = new Path();
        lineGlyphs[0].moveTo(-5.5f, 6.5f);
        lineGlyphs[0].lineTo(5.5f, -5.0f);
        lineGlyphs[0].moveTo(-1.8f, 6.5f);
        lineGlyphs[0].lineTo(2.4f, -6.5f);
        fillGlyphs[0].moveTo(2.4f, -7.8f);
        fillGlyphs[0].lineTo(0.8f, -4.4f);
        fillGlyphs[0].lineTo(4.0f, -4.4f);
        fillGlyphs[0].close();

        // 1: Line Infantry (crossed muskets & center emblem)
        fillGlyphs[1] = musketCrossFill;
        lineGlyphs[1] = musketCrossLine;

        // 2: Light Infantry / Voltigeur (curved hunting bugle horn)
        fillGlyphs[2] = new Path();
        lineGlyphs[2] = new Path();
        fillGlyphs[2].moveTo(4.6f, -4.4f);
        fillGlyphs[2].lineTo(7.4f, -1.8f);
        fillGlyphs[2].lineTo(6.4f, 0.6f);
        fillGlyphs[2].lineTo(3.4f, -2.0f);
        fillGlyphs[2].close();
        lineGlyphs[2].moveTo(-6.2f, -2.0f);
        lineGlyphs[2].quadTo(-5.5f, 4.8f, 0.6f, 4.8f);
        lineGlyphs[2].quadTo(5.0f, 4.8f, 5.2f, -1.4f);
        lineGlyphs[2].moveTo(-5.2f, -2.0f);
        lineGlyphs[2].lineTo(4.6f, -2.0f);
        lineGlyphs[2].addCircle(0.0f, 0.6f, 2.2f, Path.Direction.CW);

        // 3: Grenadiers (flaming grenade)
        fillGlyphs[3] = new Path();
        lineGlyphs[3] = new Path();
        fillGlyphs[3].addCircle(0f, 3.0f, 4.4f, Path.Direction.CW);
        fillGlyphs[3].addRect(-1.8f, -2.3f, 1.8f, -0.7f, Path.Direction.CW);
        fillGlyphs[3].moveTo(0f, -2.2f);
        fillGlyphs[3].lineTo(-3.6f, -5.6f);
        fillGlyphs[3].lineTo(-1.3f, -4.6f);
        fillGlyphs[3].lineTo(0f, -7.6f);
        fillGlyphs[3].lineTo(1.3f, -4.6f);
        fillGlyphs[3].lineTo(3.6f, -5.6f);
        fillGlyphs[3].close();

        // 4: Guard Infantry (Napoleonic imperial eagle / star crown)
        fillGlyphs[4] = new Path();
        lineGlyphs[4] = new Path();
        fillGlyphs[4].moveTo(-7.2f, -3.0f);
        fillGlyphs[4].lineTo(-2.2f, -1.4f);
        fillGlyphs[4].lineTo(0f, -6.8f);
        fillGlyphs[4].lineTo(2.2f, -1.4f);
        fillGlyphs[4].lineTo(7.2f, -3.0f);
        fillGlyphs[4].lineTo(3.6f, 2.0f);
        fillGlyphs[4].lineTo(4.8f, 6.4f);
        fillGlyphs[4].lineTo(0f, 4.0f);
        fillGlyphs[4].lineTo(-4.8f, 6.4f);
        fillGlyphs[4].lineTo(-3.6f, 2.0f);
        fillGlyphs[4].close();

        // 5: Machine/Heavy guard infantry (crossed muskets + top chevron)
        fillGlyphs[5] = musketCrossFill;
        lineGlyphs[5] = new Path(musketCrossLine);
        lineGlyphs[5].moveTo(-4.6f, -4.2f);
        lineGlyphs[5].lineTo(0f, -7.2f);
        lineGlyphs[5].lineTo(4.6f, -4.2f);

        // 6: Light Cavalry (sweeping curved hussar sabre)
        fillGlyphs[6] = new Path();
        lineGlyphs[6] = new Path();
        fillGlyphs[6].moveTo(-6.2f, 5.2f);
        fillGlyphs[6].quadTo(0.8f, 2.8f, 6.8f, -5.6f);
        fillGlyphs[6].quadTo(3.0f, 3.8f, -4.6f, 6.2f);
        fillGlyphs[6].close();
        lineGlyphs[6].moveTo(-6.4f, 3.2f);
        lineGlyphs[6].lineTo(-3.4f, 6.8f);
        lineGlyphs[6].moveTo(-5.2f, 5.2f);
        lineGlyphs[6].lineTo(-7.2f, 7.2f);

        // 7: Heavy Cavalry (crossed cavalry sabres)
        fillGlyphs[7] = new Path();
        lineGlyphs[7] = new Path();
        lineGlyphs[7].moveTo(-5.8f, 5.8f);
        lineGlyphs[7].quadTo(-0.5f, 1.0f, 6.2f, -6.2f);
        lineGlyphs[7].moveTo(5.8f, 5.8f);
        lineGlyphs[7].quadTo(0.5f, 1.0f, -6.2f, -6.2f);
        lineGlyphs[7].moveTo(-6.4f, 2.8f);
        lineGlyphs[7].lineTo(-3.2f, 6.4f);
        lineGlyphs[7].moveTo(6.4f, 2.8f);
        lineGlyphs[7].lineTo(3.2f, 6.4f);
        fillGlyphs[7].addCircle(0f, 0f, 1.6f, Path.Direction.CW);

        // 8: Guard / Lancer Cavalry (tall lance + swallowtail pennant + sabre)
        fillGlyphs[8] = new Path();
        lineGlyphs[8] = new Path();
        lineGlyphs[8].moveTo(-3.0f, 7.0f);
        lineGlyphs[8].lineTo(3.6f, -7.0f);
        lineGlyphs[8].moveTo(-6.0f, 4.0f);
        lineGlyphs[8].lineTo(5.8f, -2.2f);
        fillGlyphs[8].moveTo(2.8f, -5.4f);
        fillGlyphs[8].lineTo(7.4f, -4.8f);
        fillGlyphs[8].lineTo(4.6f, -3.2f);
        fillGlyphs[8].lineTo(6.6f, -1.6f);
        fillGlyphs[8].lineTo(1.8f, -2.8f);
        fillGlyphs[8].close();

        // 9: Armored car / special support
        fillGlyphs[9] = new Path();
        lineGlyphs[9] = new Path();
        fillGlyphs[9].addRect(-5.6f, -2.5f, 5.6f, 2.8f, Path.Direction.CW);
        fillGlyphs[9].addCircle(-3.0f, 4.2f, 2.0f, Path.Direction.CW);
        fillGlyphs[9].addCircle(3.0f, 4.2f, 2.0f, Path.Direction.CW);
        lineGlyphs[9].moveTo(1.5f, -3.0f);
        lineGlyphs[9].lineTo(6.8f, -4.6f);

        // 10: Field Artillery (napoleonic barrel on carriage wheel)
        fillGlyphs[10] = new Path();
        lineGlyphs[10] = new Path();
        fillGlyphs[10].moveTo(-5.8f, -1.0f);
        fillGlyphs[10].lineTo(6.6f, -4.8f);
        fillGlyphs[10].lineTo(7.2f, -2.2f);
        fillGlyphs[10].lineTo(-5.0f, 1.8f);
        fillGlyphs[10].close();
        lineGlyphs[10].addCircle(-1.2f, 3.0f, 3.3f, Path.Direction.CW);
        lineGlyphs[10].moveTo(-1.2f, 0f);
        lineGlyphs[10].lineTo(-1.2f, 6.0f);
        lineGlyphs[10].moveTo(-4.2f, 3.0f);
        lineGlyphs[10].lineTo(1.8f, 3.0f);
        lineGlyphs[10].moveTo(-7.2f, 6.2f);
        lineGlyphs[10].lineTo(-1.2f, 3.0f);

        // 11: Heavy Artillery / Howitzer (cannon + 3 stacked shot balls)
        fillGlyphs[11] = new Path(fillGlyphs[10]);
        lineGlyphs[11] = new Path(lineGlyphs[10]);
        fillGlyphs[11].addCircle(4.4f, 5.2f, 1.4f, Path.Direction.CW);
        fillGlyphs[11].addCircle(6.8f, 5.2f, 1.4f, Path.Direction.CW);
        fillGlyphs[11].addCircle(5.6f, 3.2f, 1.4f, Path.Direction.CW);

        // 12: Siege Artillery (steep siege mortar + bomb)
        fillGlyphs[12] = new Path();
        lineGlyphs[12] = new Path();
        fillGlyphs[12].moveTo(-4.8f, 1.8f);
        fillGlyphs[12].lineTo(2.4f, -6.0f);
        fillGlyphs[12].lineTo(5.6f, -3.0f);
        fillGlyphs[12].lineTo(-1.8f, 4.4f);
        fillGlyphs[12].close();
        fillGlyphs[12].addRect(-6.2f, 3.8f, 4.4f, 6.2f, Path.Direction.CW);
        fillGlyphs[12].addCircle(6.0f, -6.2f, 1.6f, Path.Direction.CW);

        // 13: Rocket Artillery (twin Congreve rockets on tripod)
        fillGlyphs[13] = new Path();
        lineGlyphs[13] = new Path();
        lineGlyphs[13].moveTo(-5.8f, 5.8f);
        lineGlyphs[13].lineTo(5.6f, -5.6f);
        lineGlyphs[13].moveTo(-2.6f, 6.2f);
        lineGlyphs[13].lineTo(6.6f, -2.8f);
        lineGlyphs[13].moveTo(-1.0f, 1.0f);
        lineGlyphs[13].lineTo(-1.0f, 6.4f);
        lineGlyphs[13].moveTo(-1.0f, 1.0f);
        lineGlyphs[13].lineTo(3.2f, 6.4f);
        fillGlyphs[13].moveTo(4.2f, -6.2f);
        fillGlyphs[13].lineTo(7.4f, -7.2f);
        fillGlyphs[13].lineTo(6.2f, -3.8f);
        fillGlyphs[13].close();

        // 14..15: Light Warships (fouled Admiralty anchor)
        Path anchorFill = new Path();
        Path anchorLine = new Path();
        anchorLine.addCircle(0f, -5.4f, 1.6f, Path.Direction.CW);
        anchorLine.moveTo(0f, -3.8f);
        anchorLine.lineTo(0f, 5.6f);
        anchorLine.moveTo(-4.0f, -2.0f);
        anchorLine.lineTo(4.0f, -2.0f);
        anchorLine.moveTo(-5.8f, 2.0f);
        anchorLine.quadTo(0f, 7.6f, 5.8f, 2.0f);
        anchorFill.moveTo(-6.6f, 1.2f);
        anchorFill.lineTo(-4.2f, 2.0f);
        anchorFill.lineTo(-5.6f, 3.8f);
        anchorFill.close();
        anchorFill.moveTo(6.6f, 1.2f);
        anchorFill.lineTo(4.2f, 2.0f);
        anchorFill.lineTo(5.6f, 3.8f);
        anchorFill.close();
        fillGlyphs[14] = anchorFill;
        lineGlyphs[14] = anchorLine;
        fillGlyphs[15] = new Path(anchorFill);
        lineGlyphs[15] = new Path(anchorLine);
        lineGlyphs[15].moveTo(-5.2f, 0.2f);
        lineGlyphs[15].lineTo(5.2f, 0.2f);

        // 16..17: Capital Warships (broadside hull + twin/triple square rigged sails)
        Path frigateFill = new Path();
        Path frigateLine = new Path();
        frigateFill.moveTo(-6.6f, 2.4f);
        frigateFill.lineTo(6.8f, 2.4f);
        frigateFill.lineTo(4.6f, 5.8f);
        frigateFill.lineTo(-4.8f, 5.8f);
        frigateFill.close();
        frigateFill.moveTo(-4.2f, 1.2f);
        frigateFill.lineTo(-4.2f, -4.4f);
        frigateFill.lineTo(-0.8f, -3.6f);
        frigateFill.lineTo(-0.8f, 1.2f);
        frigateFill.close();
        frigateFill.moveTo(0.8f, 1.2f);
        frigateFill.lineTo(0.8f, -5.6f);
        frigateFill.lineTo(4.6f, -4.4f);
        frigateFill.lineTo(4.6f, 1.2f);
        frigateFill.close();
        frigateLine.moveTo(-2.4f, -6.2f);
        frigateLine.lineTo(-2.4f, 2.6f);
        frigateLine.moveTo(2.6f, -7.2f);
        frigateLine.lineTo(2.6f, 2.6f);
        fillGlyphs[16] = frigateFill;
        lineGlyphs[16] = frigateLine;

        fillGlyphs[17] = new Path(frigateFill);
        lineGlyphs[17] = new Path(frigateLine);
        fillGlyphs[17].moveTo(-7.0f, 0.8f);
        fillGlyphs[17].lineTo(-7.0f, -2.6f);
        fillGlyphs[17].lineTo(-5.2f, -1.8f);
        fillGlyphs[17].lineTo(-5.2f, 0.8f);
        fillGlyphs[17].close();

        // 18..21: Fixed Bastions (Vauban 6-point star fort silhouette)
        Path starFort = new Path();
        for (int p = 0; p < 12; p++) {
            float angle = (float) (p * Math.PI / 6.0 - Math.PI / 2.0);
            float rad = (p & 1) == 0 ? 7.2f : 4.1f;
            float sx = (float) Math.cos(angle) * rad;
            float sy = (float) Math.sin(angle) * rad;
            if (p == 0) starFort.moveTo(sx, sy);
            else starFort.lineTo(sx, sy);
        }
        starFort.close();
        for (int t = 18; t <= 21; t++) {
            fillGlyphs[t] = starFort;
            lineGlyphs[t] = null;
        }

        // 22: Transport ship (hull + single square sail)
        fillGlyphs[22] = new Path();
        lineGlyphs[22] = new Path();
        fillGlyphs[22].moveTo(-6.2f, 2.6f);
        fillGlyphs[22].lineTo(6.2f, 2.6f);
        fillGlyphs[22].lineTo(4.0f, 5.8f);
        fillGlyphs[22].lineTo(-4.0f, 5.8f);
        fillGlyphs[22].close();
        fillGlyphs[22].moveTo(-3.4f, 1.2f);
        fillGlyphs[22].lineTo(-3.4f, -4.8f);
        fillGlyphs[22].lineTo(3.4f, -4.8f);
        fillGlyphs[22].lineTo(3.4f, 1.2f);
        fillGlyphs[22].close();
        lineGlyphs[22].moveTo(0f, -6.5f);
        lineGlyphs[22].lineTo(0f, 2.8f);
    }

    void drawMedallion(Canvas canvas, int[] tile, int playerCountry, int playerGroup,
                       boolean selected, boolean world, String nation, BattlefieldArt art)
            throws JSONException, IOException {
        int side = BattlefieldArt.side(tile, true, playerCountry, playerGroup);
        int domeIdx = side < 0 || side > 3 ? 3 : side;
        boolean showFlag = world && nation != null && !nation.isEmpty();

        String strength = Integer.toString(tile[5]);
        float tw = text.measureText(strength);
        float flagSpan = showFlag ? 8.4f : 0f;
        float textBoxW = Math.max(13.0f, tw + 4.8f);
        float badgeDiam = BADGE_R * 2f;
        float pillW = flagSpan + badgeDiam + textBoxW + 3.4f;
        float pillLeft = -pillW * 0.5f;
        pillBox.set(pillLeft, CAP_CY - CAP_HALF_H, pillLeft + pillW, CAP_CY + CAP_HALF_H);

        // Soft ambient shadow beneath unified stadium capsule
        fill.setShader(null);
        fill.setColor(0x6c0b1015);
        canvas.drawRoundRect(pillBox.left + 0.6f, pillBox.top + 0.9f,
                pillBox.right + 0.6f, pillBox.bottom + 0.9f, CAP_HALF_H, CAP_HALF_H, fill);

        // Obsidian stadium capsule backing
        fill.setColor(selected ? 0xf5112131 : 0xea121c26);
        canvas.drawRoundRect(pillBox, CAP_HALF_H, CAP_HALF_H, fill);

        // Crisp 2.1px 4-segment notched vitality bar along bottom of capsule
        float portion = tile[6] <= 0 ? 0f : Math.max(0f, Math.min(1f, tile[5] / (float) tile[6]));
        int hpColor = portion >= 0.75f ? 0xff4ed07d
                : portion >= 0.50f ? 0xffebb844
                : portion >= 0.25f ? 0xffe67a38
                : 0xffe0483e;
        int hpSave = canvas.save();
        capsuleClip.rewind();
        capsuleClip.addRoundRect(pillBox, CAP_HALF_H, CAP_HALF_H, Path.Direction.CW);
        canvas.clipPath(capsuleClip);
        float barTop = pillBox.bottom - 2.15f;
        hpTrack.set(pillBox.left, barTop, pillBox.right, pillBox.bottom);
        fill.setColor(0xff080d12);
        canvas.drawRect(hpTrack, fill);
        hpTrack.right = pillBox.left + pillBox.width() * portion;
        fill.setColor(hpColor);
        canvas.drawRect(hpTrack, fill);
        // 3 dark 25% / 50% / 75% tier ticks so 4-tier battle wear is unmistakable
        stroke.setStrokeWidth(0.75f);
        stroke.setColor(0xd80b1117);
        for (int q = 1; q <= 3; q++) {
            float tx = pillBox.left + pillBox.width() * (q * 0.25f);
            canvas.drawLine(tx, barTop, tx, pillBox.bottom, stroke);
        }
        canvas.restoreToCount(hpSave);

        // Target objective double outer halo or crisp brass rim
        if (tile[25] != 0) {
            stroke.setStrokeWidth(2.4f);
            stroke.setColor(0xff3b2610);
            canvas.drawRoundRect(pillBox, CAP_HALF_H, CAP_HALF_H, stroke);
            stroke.setStrokeWidth(1.25f);
            stroke.setColor(0xffffda6e);
            canvas.drawRoundRect(pillBox, CAP_HALF_H, CAP_HALF_H, stroke);
        } else {
            stroke.setStrokeWidth(selected ? 1.3f : 0.85f);
            stroke.setColor(selected ? 0xfff2cf74 : 0xb48f764a);
            canvas.drawRoundRect(pillBox, CAP_HALF_H, CAP_HALF_H, stroke);
        }

        // Inline miniature flag flush inside capsule left end
        if (showFlag) {
            flagRect.set(pillBox.left + 2.2f, CAP_CY - 2.8f, pillBox.left + 9.0f, CAP_CY + 1.7f);
            fill.setColor(0xff524024);
            canvas.drawRect(flagRect.left - 0.5f, flagRect.top - 0.5f,
                    flagRect.right + 0.5f, flagRect.bottom + 0.5f, fill);
            art.flag(canvas, nation, flagRect);
        }

        // Compact circular branch badge inline beside flag / left edge
        float badgeCx = pillBox.left + flagSpan + BADGE_R + 1.1f;
        float badgeCy = CAP_CY - 0.65f;
        fill.setColor(factionFills[domeIdx]);
        canvas.drawCircle(badgeCx, badgeCy, BADGE_R, fill);
        stroke.setStrokeWidth(0.65f);
        stroke.setColor(0xd0ebd296);
        canvas.drawCircle(badgeCx, badgeCy, BADGE_R, stroke);

        int armyType = BattlefieldArt.embarked(tile) ? CampaignForces.TRANSPORT : Math.max(0, Math.min(22, tile[17]));
        int iconSave = canvas.save();
        canvas.translate(badgeCx, badgeCy);
        canvas.scale(0.35f, 0.35f);
        Path fg = fillGlyphs[armyType];
        Path lg = lineGlyphs[armyType];
        if (fg != null) {
            fill.setColor(0xfffff5dc);
            canvas.drawPath(fg, fill);
        }
        if (lg != null) {
            stroke.setStrokeWidth(2.1f);
            stroke.setColor(0xfffff5dc);
            canvas.drawPath(lg, stroke);
        }
        canvas.restoreToCount(iconSave);

        // Optically centered tabular strength readout inside right capsule pocket
        float textCenterX = badgeCx + BADGE_R + textBoxW * 0.5f + 0.4f;
        text.getFontMetrics(fm);
        float textBaseline = badgeCy - (fm.ascent + fm.descent) * 0.5f;
        text.setColor(selected ? 0xfffff6de : 0xf5f2e7ce);
        canvas.drawText(strength, textCenterX, textBaseline, text);

        // Classic EW4 stack-rank pips (1..4编) perched neatly on upper-left crest of capsule
        int stackRank = Math.max(1, Math.min(4, tile[18] + 1));
        if (stackRank > 1) {
            float pipStartX = badgeCx - (stackRank - 1) * 1.35f;
            float pipY = pillBox.top - 0.15f;
            for (int r = 0; r < stackRank; r++) {
                float px = pipStartX + r * 2.7f;
                fill.setColor(0xee121922);
                canvas.drawCircle(px, pipY, 1.45f, fill);
                fill.setColor(0xffffdb78);
                canvas.drawCircle(px, pipY, 0.95f, fill);
            }
        }

        // Single clean status pip at top-right shoulder (isolated / morale / ready)
        int isolatedTurns = tile.length > 38 ? tile[38] : 0;
        if (isolatedTurns > 0) {
            fill.setColor(0xff2c1a0a);
            canvas.drawCircle(pillBox.right - 0.6f, pillBox.top + 0.7f, 2.4f, fill);
            fill.setColor(0xffef8c38);
            canvas.drawCircle(pillBox.right - 0.6f, pillBox.top + 0.7f, 1.7f, fill);
        } else if (tile[15] <= -1) {
            fill.setColor(0xff260d1e);
            canvas.drawCircle(pillBox.right - 0.6f, pillBox.top + 0.7f, 2.4f, fill);
            fill.setColor(tile[15] <= -2 ? 0xffe2463b : 0xffb76be8);
            canvas.drawCircle(pillBox.right - 0.6f, pillBox.top + 0.7f, 1.7f, fill);
        } else if (tile[15] >= 1) {
            fill.setColor(0xff0b2229);
            canvas.drawCircle(pillBox.right - 0.6f, pillBox.top + 0.7f, 2.4f, fill);
            fill.setColor(0xff5ce6d8);
            canvas.drawCircle(pillBox.right - 0.6f, pillBox.top + 0.7f, 1.7f, fill);
        } else if (BattlefieldArt.forceCountry(tile) == playerCountry && (tile[7] > 0 || (tile[22] != 0 && tile[8] == 0))) {
            fill.setColor(0xff2b1f0b);
            canvas.drawCircle(pillBox.right - 0.6f, pillBox.top + 0.7f, 2.2f, fill);
            fill.setColor(0xffffd458);
            canvas.drawCircle(pillBox.right - 0.6f, pillBox.top + 0.7f, 1.55f, fill);
        }

        if (tile[11] >= 0) {
            art.commanderMark(canvas, tile[11], 15.0f, -13.0f);
        }
    }
}
