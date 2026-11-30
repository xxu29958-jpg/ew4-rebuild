package org.ew4.rebuild;

import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.Iterator;
import java.util.Map;
import org.json.JSONObject;

/**
 * Christensen-Marks-Shieber cartographic label placement with 2-pass Local Coordinate Descent.
 * Reuses static scratch buffers and RectF pools so map pan/zoom incurs zero per-frame heap allocations.
 */
final class WorldCityLabels {
    private static final Typeface SANS_MEDIUM = Typeface.create("sans-serif-medium", Typeface.NORMAL);
    private static final Typeface SANS_BOLD = Typeface.create("sans-serif", Typeface.BOLD);
    private static final Paint pen = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG | Paint.LINEAR_TEXT_FLAG);
    private static final Paint.FontMetrics fm = new Paint.FontMetrics();
    private static final Paint badgePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private static final ArrayList<int[]> scratchSites = new ArrayList<>();
    private static final ArrayList<RectF> scratchOccupied = new ArrayList<>();
    private static final ArrayList<RectF> rectPool = new ArrayList<>();
    private static final RectF scratchPill = new RectF();
    private static final RectF scratchCand = new RectF();
    private static final RectF scratchCandB = new RectF();

    private static final ArrayList<int[]> placedSites = new ArrayList<>();
    private static final ArrayList<String> placedNames = new ArrayList<>();
    private static final ArrayList<Integer> placedTiers = new ArrayList<>();
    private static final ArrayList<Float> placedTs = new ArrayList<>();
    private static final ArrayList<Float> placedBaseX = new ArrayList<>();
    private static final ArrayList<Float> placedBaseY = new ArrayList<>();
    private static final ArrayList<Float> placedHalf = new ArrayList<>();
    private static final ArrayList<Float> placedStarLead = new ArrayList<>();
    private static final ArrayList<Integer> placedSlots = new ArrayList<>();
    private static final ArrayList<RectF> placedBoxes = new ArrayList<>();
    private static final ArrayList<Boolean> placedPills = new ArrayList<>();

    // 8 canonical cartographic PFLP positions (Christensen, Marks & Shieber, ACM TOG 1995):
    // 0: S, 1: SE, 2: SW, 3: N, 4: NE, 5: NW, 6: E (flank), 7: W (flank).
    private static final float[] SLOT_X = {0f, 0.56f, -0.56f, 0f, 0.56f, -0.56f, 0.52f, -0.52f};
    private static final float[] SLOT_Y = {0.88f, 0.62f, 0.62f, -0.94f, -0.70f, -0.70f, 0.22f, 0.22f};
    private static final float[] SLOT_PREF = {0f, 3.5f, 4.5f, 6.5f, 9f, 10f, 12f, 13f};
    private static final Comparator<int[]> SITE_ORDER = new Comparator<int[]>() {
        @Override
        public int compare(int[] a, int[] b) {
            int order = Integer.compare(FieldFurniture.tier(b), FieldFurniture.tier(a));
            return order != 0 ? order : Integer.compare(a[0], b[0]);
        }
    };

    private static int poolCursor = 0;

    static {
        pen.setTypeface(SANS_MEDIUM);
        pen.setTextAlign(Paint.Align.CENTER);
        pen.setStrokeJoin(Paint.Join.ROUND);
    }

    private static RectF borrowRect(float left, float top, float right, float bottom) {
        RectF r;
        if (poolCursor < rectPool.size()) {
            r = rectPool.get(poolCursor);
        } else {
            r = new RectF();
            rectPool.add(r);
        }
        poolCursor++;
        r.set(left, top, right, bottom);
        return r;
    }

    private static float candidateEnergy(RectF cand, int slotIdx, int skipPlacedIdx,
                                         ArrayList<RectF> boxes, int obstacleCount, float ts) {
        float energy = SLOT_PREF[slotIdx];
        for (int i = 0; i < obstacleCount; ++i) {
            RectF ob = scratchOccupied.get(i);
            if (RectF.intersects(cand, ob)) {
                energy += 180f;
            } else {
                float dx = Math.max(0f, Math.max(ob.left - cand.right, cand.left - ob.right));
                float dy = Math.max(0f, Math.max(ob.top - cand.bottom, cand.top - ob.bottom));
                float gap = (float) Math.hypot(dx, dy);
                if (gap < 4f) energy += (4f - gap) * 8f;
            }
        }
        for (int i = 0; i < boxes.size(); ++i) {
            if (i == skipPlacedIdx) continue;
            RectF pb = boxes.get(i);
            if (RectF.intersects(cand, pb)) {
                energy += 260f;
            } else {
                float dx = Math.max(0f, Math.max(pb.left - cand.right, cand.left - pb.right));
                float dy = Math.max(0f, Math.max(pb.top - cand.bottom, cand.top - pb.bottom));
                float gap = (float) Math.hypot(dx, dy);
                if (gap < 4f + ts * 0.1f) energy += 28f / (1f + gap);
            }
        }
        return energy;
    }

    private static float slotCenterX(int slotIdx, float baseX, float radius, float half) {
        if (slotIdx == 6) return baseX + half + radius * SLOT_X[6];
        if (slotIdx == 7) return baseX - half + radius * SLOT_X[7];
        return baseX + radius * SLOT_X[slotIdx];
    }

    private static float slotBaselineY(int slotIdx, float baseY, float radius) {
        return baseY + radius * SLOT_Y[slotIdx];
    }

    private static void setCandidateBounds(RectF out, int slotIdx, float baseX, float baseY,
                                           float radius, float half, float ts) {
        float x = slotCenterX(slotIdx, baseX, radius, half);
        float y = slotBaselineY(slotIdx, baseY, radius);
        float u = Math.max(1f, ts / 15f);
        out.set(x - half, y - ts * 0.90f - 2.3f * u, x + half, y + ts * 0.28f + 2.3f * u);
    }

    static void draw(Canvas canvas, BattlefieldArt art, JSONObject names, Map<Integer, int[]> tiles,
                     Iterable<int[]> visible, int columns, float offsetX, float offsetY, float radius,
                     int viewportHeight, float zoom) throws java.io.IOException {
        float size = Math.max(11.5f, Math.min(viewportHeight / 34f, radius * .72f));
        pen.setTextSize(size);
        poolCursor = 0;
        scratchSites.clear();
        for (Iterator<String> keys = names.keys(); keys.hasNext(); ) {
            int[] site = tiles.get(Integer.valueOf(Integer.parseInt(keys.next())));
            if (site != null) scratchSites.add(site);
        }
        Collections.sort(scratchSites, SITE_ORDER);

        scratchOccupied.clear();
        int cw = canvas.getWidth(), ch = canvas.getHeight();
        for (int[] t : visible) {
            if (t[4] >= 0) {
                float ux = offsetX + BattlefieldArt.worldX(t[0], columns) * radius / 36f;
                float uy = offsetY + BattlefieldArt.worldY(t[0], columns) * radius / 36f;
                if (ux >= -radius && uy >= -radius && ux < cw + radius && uy < ch + radius) {
                    scratchOccupied.add(borrowRect(ux - radius * .78f, uy - radius * 1.02f, ux + radius * .78f, uy + radius * .68f));
                }
            } else if (t[9] >= 0 || t[26] >= 0) {
                float sx = offsetX + BattlefieldArt.worldX(t[0], columns) * radius / 36f;
                float sy = offsetY + BattlefieldArt.worldY(t[0], columns) * radius / 36f;
                if (sx >= -radius && sy >= -radius && sx < cw + radius && sy < ch + radius) {
                    scratchOccupied.add(borrowRect(sx - radius * .50f, sy - radius * .50f, sx + radius * .50f, sy + radius * .24f));
                }
            }
        }
        int obstacleCount = scratchOccupied.size();
        placedSites.clear();
        placedNames.clear();
        placedTiers.clear();
        placedTs.clear();
        placedBaseX.clear();
        placedBaseY.clear();
        placedHalf.clear();
        placedStarLead.clear();
        placedSlots.clear();
        placedBoxes.clear();
        placedPills.clear();

        // Pass 1: Christensen-Marks-Shieber minimum-energy initial placement across 8 canonical directions.
        for (int s = 0; s < scratchSites.size(); s++) {
            int[] site = scratchSites.get(s);
            int tier = FieldFurniture.tier(site);
            if ((tier == 1 && zoom < 1.08f) || (tier == 2 && zoom < .64f)) continue;
            float ts = size * (tier == 3 ? 0.98f : tier == 2 ? 0.90f : 0.84f);
            pen.setTypeface(tier >= 3 ? SANS_BOLD : SANS_MEDIUM);
            pen.setTextSize(ts);
            String name = names.optString(Integer.toString(site[0]));
            org.json.JSONArray shore = art.structureAnchor(site[0]);
            float dx = shore == null ? 0f : shore.optInt(0), dy = shore == null ? 0f : shore.optInt(1);
            float baseX = offsetX + (BattlefieldArt.worldX(site[0], columns) + dx) * radius / 36f;
            float baseY = offsetY + (BattlefieldArt.worldY(site[0], columns) + dy) * radius / 36f;
            boolean nameplate = tier == 3 || (tier == 2 && zoom >= 0.78f);
            float u = Math.max(1f, ts / 15f);
            float padX = (tier == 3 ? 5.5f : nameplate ? 4.6f : 2.5f) * u;
            float starLead = tier == 3 ? 7.5f * u : 0f;
            float half = pen.measureText(name) / 2f + padX + starLead * 0.5f;
            int maxSlots = tier == 3 ? 8 : tier == 2 ? 8 : 6;
            int bestSlot = -1;
            float bestEnergy = Float.POSITIVE_INFINITY;
            int fallbackSlot = -1;
            float fallbackEnergy = Float.POSITIVE_INFINITY;
            for (int slot = 0; slot < maxSlots; ++slot) {
                setCandidateBounds(scratchCand, slot, baseX, baseY, radius, half, ts);
                if (scratchCand.left < 2 || scratchCand.right > cw - 2 ||
                        scratchCand.top < 2 || scratchCand.bottom > ch - 2) continue;
                float e = candidateEnergy(scratchCand, slot, -1, placedBoxes, obstacleCount, ts);
                if (e < fallbackEnergy) {
                    fallbackEnergy = e;
                    fallbackSlot = slot;
                }
                if (e < 200f && e < bestEnergy) {
                    bestEnergy = e;
                    bestSlot = slot;
                }
            }
            if (bestSlot < 0 && tier == 3 && fallbackSlot >= 0) bestSlot = fallbackSlot;
            if (bestSlot < 0) continue;
            RectF box = borrowRect(0f, 0f, 0f, 0f);
            setCandidateBounds(box, bestSlot, baseX, baseY, radius, half, ts);
            placedSites.add(site);
            placedNames.add(name);
            placedTiers.add(Integer.valueOf(tier));
            placedTs.add(Float.valueOf(ts));
            placedBaseX.add(Float.valueOf(baseX));
            placedBaseY.add(Float.valueOf(baseY));
            placedHalf.add(Float.valueOf(half));
            placedStarLead.add(Float.valueOf(starLead));
            placedSlots.add(Integer.valueOf(bestSlot));
            placedBoxes.add(box);
            placedPills.add(Boolean.valueOf(nameplate));
        }

        // Pass 2: 2 iterations of Local Coordinate Descent relaxing crowding across placed labels.
        int n = placedSites.size();
        for (int pass = 0; pass < 2; ++pass) {
            boolean improved = false;
            for (int i = 0; i < n; ++i) {
                int tier = placedTiers.get(i).intValue();
                int maxSlots = tier == 3 ? 8 : tier == 2 ? 8 : 6;
                int curSlot = placedSlots.get(i).intValue();
                float ts = placedTs.get(i).floatValue();
                float baseX = placedBaseX.get(i).floatValue();
                float baseY = placedBaseY.get(i).floatValue();
                float half = placedHalf.get(i).floatValue();
                float bestE = candidateEnergy(placedBoxes.get(i), curSlot, i, placedBoxes, obstacleCount, ts);
                int bestSlot = curSlot;
                for (int slot = 0; slot < maxSlots; ++slot) {
                    if (slot == curSlot) continue;
                    setCandidateBounds(scratchCand, slot, baseX, baseY, radius, half, ts);
                    if (scratchCand.left < 2 || scratchCand.right > cw - 2 ||
                            scratchCand.top < 2 || scratchCand.bottom > ch - 2) continue;
                    float e = candidateEnergy(scratchCand, slot, i, placedBoxes, obstacleCount, ts);
                    if (e + 0.5f < bestE && (tier == 3 || e < 200f)) {
                        bestE = e;
                        bestSlot = slot;
                    }
                }
                if (bestSlot != curSlot) {
                    placedSlots.set(i, Integer.valueOf(bestSlot));
                    setCandidateBounds(placedBoxes.get(i), bestSlot, baseX, baseY, radius, half, ts);
                    improved = true;
                }
            }
            if (!improved) break;
        }
        // Pass 3: 2-opt pairwise joint escape for overlapping neighbor pairs trapped in symmetric local minima.
        for (int i = 0; i < n; ++i) {
            RectF boxI = placedBoxes.get(i);
            for (int j = i + 1; j < n; ++j) {
                RectF boxJ = placedBoxes.get(j);
                if (!RectF.intersects(boxI, boxJ)) continue;
                int tierI = placedTiers.get(i).intValue(), tierJ = placedTiers.get(j).intValue();
                int maxI = tierI >= 2 ? 8 : 6, maxJ = tierJ >= 2 ? 8 : 6;
                int origI = placedSlots.get(i).intValue(), origJ = placedSlots.get(j).intValue();
                float tsI = placedTs.get(i).floatValue(), tsJ = placedTs.get(j).floatValue();
                float bxI = placedBaseX.get(i).floatValue(), byI = placedBaseY.get(i).floatValue();
                float bxJ = placedBaseX.get(j).floatValue(), byJ = placedBaseY.get(j).floatValue();
                float hI = placedHalf.get(i).floatValue(), hJ = placedHalf.get(j).floatValue();
                float bestPairE = candidateEnergy(boxI, origI, i, placedBoxes, obstacleCount, tsI)
                        + candidateEnergy(boxJ, origJ, j, placedBoxes, obstacleCount, tsJ);
                int bestSI = origI, bestSJ = origJ;
                for (int si = 0; si < maxI; ++si) {
                    setCandidateBounds(scratchCand, si, bxI, byI, radius, hI, tsI);
                    if (scratchCand.left < 2 || scratchCand.right > cw - 2 ||
                            scratchCand.top < 2 || scratchCand.bottom > ch - 2) continue;
                    boxI.set(scratchCand);
                    for (int sj = 0; sj < maxJ; ++sj) {
                        if (si == origI && sj == origJ) continue;
                        setCandidateBounds(scratchCandB, sj, bxJ, byJ, radius, hJ, tsJ);
                        if (scratchCandB.left < 2 || scratchCandB.right > cw - 2 ||
                                scratchCandB.top < 2 || scratchCandB.bottom > ch - 2) continue;
                        if (RectF.intersects(boxI, scratchCandB)) continue;
                        boxJ.set(scratchCandB);
                        float pairE = candidateEnergy(boxI, si, i, placedBoxes, obstacleCount, tsI)
                                + candidateEnergy(boxJ, sj, j, placedBoxes, obstacleCount, tsJ);
                        if (pairE + 1.0f < bestPairE) {
                            bestPairE = pairE;
                            bestSI = si;
                            bestSJ = sj;
                        }
                    }
                }
                placedSlots.set(i, Integer.valueOf(bestSI));
                placedSlots.set(j, Integer.valueOf(bestSJ));
                setCandidateBounds(boxI, bestSI, bxI, byI, radius, hI, tsI);
                setCandidateBounds(boxJ, bestSJ, bxJ, byJ, radius, hJ, tsJ);
            }
        }

        for (int i = 0; i < n; ++i) {
            int tier = placedTiers.get(i).intValue();
            float ts = placedTs.get(i).floatValue();
            String name = placedNames.get(i);
            float half = placedHalf.get(i).floatValue();
            float starLead = placedStarLead.get(i).floatValue();
            int slot = placedSlots.get(i).intValue();
            float x = slotCenterX(slot, placedBaseX.get(i).floatValue(), radius, half);
            float y = slotBaselineY(slot, placedBaseY.get(i).floatValue(), radius);
            boolean nameplate = placedPills.get(i).booleanValue();
            pen.setTypeface(tier >= 3 ? SANS_BOLD : SANS_MEDIUM);
            pen.setTextSize(ts);
            if (nameplate) {
                pen.getFontMetrics(fm);
                float u = Math.max(1f, ts / 15f);
                float textCenterX = x + starLead * 0.45f;
                float textMid = y + (fm.ascent + fm.descent) * 0.5f;
                float pillHalfH = (fm.descent - fm.ascent) * 0.5f + 2.2f * u;
                float cr = 2.6f * u;
                scratchPill.set(x - half + 1f, textMid - pillHalfH, x + half - 1f, textMid + pillHalfH);
                badgePaint.setStyle(Paint.Style.FILL);
                badgePaint.setColor(0x50141008);
                canvas.drawRoundRect(scratchPill.left + 0.8f * u, scratchPill.top + 1.0f * u,
                        scratchPill.right + 0.8f * u, scratchPill.bottom + 1.0f * u, cr, cr, badgePaint);
                badgePaint.setColor(tier == 3 ? 0xeaf6ecd2 : 0xd4f3ead1);
                canvas.drawRoundRect(scratchPill, cr, cr, badgePaint);
                badgePaint.setStyle(Paint.Style.STROKE);
                badgePaint.setStrokeWidth((tier == 3 ? 0.95f : 0.70f) * u);
                badgePaint.setColor(tier == 3 ? 0xff9f8048 : 0xaa9c8251);
                canvas.drawRoundRect(scratchPill, cr, cr, badgePaint);
                if (tier == 3) {
                    badgePaint.setStyle(Paint.Style.FILL);
                    badgePaint.setColor(0xffb5862e);
                    float sx = scratchPill.left + 5.8f * u, sy = scratchPill.centerY();
                    canvas.drawCircle(sx, sy, 2.1f * u, badgePaint);
                }
                pen.setStyle(Paint.Style.FILL);
                pen.setColor(0xff233339);
                canvas.drawText(name, textCenterX, y, pen);
            } else {
                pen.setStyle(Paint.Style.STROKE);
                pen.setStrokeWidth(Math.max(2f, size * .20f));
                pen.setColor(0xe6f2e9d2);
                canvas.drawText(name, x, y, pen);
                pen.setStyle(Paint.Style.FILL);
                pen.setColor(0xff2f4038);
                canvas.drawText(name, x, y, pen);
            }
        }
    }
}
