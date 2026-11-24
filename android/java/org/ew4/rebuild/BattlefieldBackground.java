package org.ew4.rebuild;

import android.graphics.*;
import android.os.SystemClock;
import android.util.Log;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.NavigableMap;
import org.json.JSONObject;

final class BattlefieldBackground {
    private static final Paint cityType=new Paint(Paint.ANTI_ALIAS_FLAG);
    static {
        cityType.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        cityType.setTextAlign(Paint.Align.CENTER);
        cityType.setStrokeJoin(Paint.Join.ROUND);
    }
    private Bitmap background, areaLabels;
    private boolean dirty = true;
    private boolean partialDirty;
    private boolean labelsDirty;
    private boolean titlesDirty = true;
    private List<PoliticalMap.PlacedTitle> placedTitles = Collections.emptyList();
    private PoliticalMap lastCountries;
    private final Rect cachedWorldBounds = new Rect();
    private final Rect dirtyWorldBounds = new Rect();
    private final Path borderBand = new Path();
    private final int[] borderColors = new int[3];
    private final float[] borderStops = new float[]{0f, .34f, 1f};
    private final android.util.SparseArray<LinearGradient> borderGradients = new android.util.SparseArray<>();
    private final Matrix borderShaderMatrix = new Matrix();
    private final float[] borderSrcPts = new float[]{0f, 0f, 1f, 0f};
    private final float[] borderDstPts = new float[4];
    private final Paint coastMaskPaint = new Paint(Paint.FILTER_BITMAP_FLAG);
    private int rebuildCount, fastRefreshCount, rebuildsOver100Ms;
    private long maxRebuildMs;
    private float backgroundX, backgroundY, backgroundRadius, drawX, drawY;
    private int padX,padY;

    boolean hasTerrain() { return background != null; }
    void invalidate() {
        dirty = true;
        partialDirty = false;
        dirtyWorldBounds.setEmpty();
        labelsDirty = true;
        titlesDirty = true;
    }
    void invalidateLabels() { labelsDirty = true; }
    void invalidateFieldTile(int id, int width, boolean terrainChanged) {
        invalidateFieldTile(id, width, terrainChanged, terrainChanged);
    }
    void invalidateFieldTile(int id, int width, boolean terrainChanged, boolean titlesChanged) {
        // The cache includes camera overscan. Border strokes and title placement
        // also read nearby hexes. City anchors, names, and country titles invalidate independently.
        if (dirty) return;
        int x = (int)BattlefieldArt.worldX(id,width), y = (int)BattlefieldArt.worldY(id,width);
        if (cachedWorldBounds.intersects(x-150,y-150,x+150,y+150)) {
            if (terrainChanged) {
                dirtyWorldBounds.union(x-160,y-160,x+160,y+160);
                partialDirty = true;
                titlesDirty = true;
            } else {
                labelsDirty = true;
                if (titlesChanged) titlesDirty = true;
            }
        }
    }

    // Preserve the board's paint order, including the overscan used while the camera pans.
    // Read current rows each time because a display delta replaces the tile's array.
    private static List<int[]> visibleTiles(NavigableMap<Integer,int[]> tiles,int width,Rect clip) {
        List<int[]> visible=new ArrayList<>();
        int firstRow=Math.max(0,Math.floorDiv(clip.top-150,54)+1);
        int lastRow=Math.min(tiles.lastKey()/width,Math.floorDiv(clip.bottom+150,54)+1);
        for (int row=firstRow;row<=lastRow;row++) {
            int shift=(row&1)==0 ? 32 : 0;
            int left=Math.max(0,Math.floorDiv(clip.left-150+shift,64));
            int right=Math.min(width-1,Math.floorDiv(clip.right+150+shift,64));
            if (left<=right) visible.addAll(tiles.subMap(row*width+left,true,row*width+right,true).values());
        }
        return visible;
    }
    void drawTerrain(Canvas canvas) {
        canvas.drawBitmap(background, drawX, drawY, null);
    }
    void drawPlacedTitles(Canvas canvas) {
        drawPlacedTitles(canvas, 1.0f);
    }
    void drawPlacedTitles(Canvas canvas, float zoom) {
        if (lastCountries != null && !placedTitles.isEmpty()) {
            lastCountries.drawPlacedTitles(canvas, placedTitles, drawX + padX, drawY + padY, zoom);
        }
    }
    void drawLabels(Canvas canvas) { canvas.drawBitmap(areaLabels, drawX, drawY, null); }

    static void tileShape(Path hex, float px, float py) {
        hex.reset();
        hex.moveTo(px, py - 36);
        hex.lineTo(px + 32, py - 18);
        hex.lineTo(px + 32, py + 18);
        hex.lineTo(px, py + 36);
        hex.lineTo(px - 32, py + 18);
        hex.lineTo(px - 32, py - 18);
        hex.close();
    }
    private static final int[] DX={32,32,0,-32,-32,0,32}, DY={-18,18,36,18,-18,-36,-18};

    static int neighbor(int id,int side,int width) {
        int row=id/width, col=id%width, offset=row&1;
        int nc=col+(side==0?1:side==3?-1:side==1||side==5?offset:offset-1);
        int nr=row+(side==1||side==2?1:side==4||side==5?-1:0);
        return nc<0 || nc>=width || nr<0 ? -1 : nr*width+nc;
    }

    static void appendSide(Path path,float x,float y,int side) {
        path.moveTo(x+DX[side],y+DY[side]);
        path.lineTo(x+DX[side+1],y+DY[side+1]);
    }
    private void boundaries(Canvas c,Map<Integer,int[]> tiles,List<int[]> visible,int width,Rect clip,
                            PoliticalMap countries,float zoom,boolean grid,boolean borders,Paint pen) throws Exception {
        float fade=Math.max(0,Math.min(1,(zoom-.42f)/.71f));
        for(int[] t:visible) {
            int id=t[0];
            float x=BattlefieldArt.worldX(id,width),y=BattlefieldArt.worldY(id,width);
            if(x<clip.left-34 || x>clip.right+34 || y<clip.top-38 || y>clip.bottom+38)continue;
            for(int side=0;side<6;side++) {
                int[] n=tiles.get(neighbor(id,side,width));
                float ax=x+DX[side],ay=y+DY[side], bx=x+DX[side+1],by=y+DY[side+1];
                if(t[1]!=1 && n!=null && n[1]!=1 && t[2]!=n[2]) {
                    if (!borders) continue;
                    int tint=countries.nation(t[2]).color;
                    if(t[2]>=0 && Color.alpha(tint)>0) {
                        float mx = (ax+bx)*.5f, my = (ay+by)*.5f;
                        float innerX = (x-mx)/32f, innerY = (y-my)/32f;
                        LinearGradient fadeIn = borderGradients.get(tint);
                        if (fadeIn == null) {
                            borderColors[0] = (tint & 0xffffff)|0xc4000000;
                            borderColors[1] = (tint & 0xffffff)|0x46000000;
                            borderColors[2] = tint & 0xffffff;
                            fadeIn = new LinearGradient(0f, 0f, 1f, 0f, borderColors, borderStops, Shader.TileMode.CLAMP);
                            borderGradients.put(tint, fadeIn);
                        }
                        borderDstPts[0] = mx;
                        borderDstPts[1] = my;
                        borderDstPts[2] = mx + innerX * 11f;
                        borderDstPts[3] = my + innerY * 11f;
                        borderShaderMatrix.setPolyToPoly(borderSrcPts, 0, borderDstPts, 0, 2);
                        fadeIn.setLocalMatrix(borderShaderMatrix);
                        borderBand.reset();
                        borderBand.moveTo(ax,ay);
                        borderBand.lineTo(bx,by);
                        borderBand.lineTo(x+.69f*(bx-x),y+.69f*(by-y));
                        borderBand.lineTo(x+.69f*(ax-x),y+.69f*(ay-y));
                        borderBand.close();
                        pen.setColor(Color.WHITE);
                        pen.setShader(fadeIn);
                        c.drawPath(borderBand,pen);
                        pen.setShader(null);
                    }
                    if(id<n[0]) {pen.setColor(0xff4a4233);pen.setStrokeWidth(1.9f);c.drawLine(ax,ay,bx,by,pen);
                        pen.setColor(0xfff7ebd0);pen.setStrokeWidth(.72f);c.drawLine(ax,ay,bx,by,pen);}
                } else if(grid && fade>0 && (n==null||id<n[0])) {
                    pen.setColor(0xff665f50);
                    pen.setAlpha(Math.round((t[1]==1?10:28)*fade));pen.setStrokeWidth(.55f);
                    c.drawLine(ax,ay,bx,by,pen);
                }
            }
        }
        pen.setColor(Color.WHITE);
    }

    private void renderTerrainSlice(Canvas canvas, int width, float zoom, BattlefieldArt art,
                                    NavigableMap<Integer, int[]> tiles, List<int[]> visible, Rect clip,
                                    String session, JSONObject visualCountries, PoliticalMap countries,
                                    boolean showGrid, Paint paint) throws Exception {
        canvas.drawColor(0xff446889);
        paint.setStyle(Paint.Style.FILL);
        paint.setAntiAlias(false);
        art.drawLandscape(canvas,width);
        paint.setShader(null);
        paint.setAntiAlias(true);
        art.washTerritory(canvas,visible,width,clip,countries);
        if (showGrid) boundaries(canvas,tiles,visible,width,clip,countries,zoom,true,false,paint);
        RectF borders=new RectF();
        for (int[] tile : visible) {
            if (tile[1]==1) continue;
            for (int side=0;side<6;side++) {
                int[] other=tiles.get(neighbor(tile[0],side,width));
                if (other==null || other[1]==1 || other[2]==tile[2]) continue;
                float x=BattlefieldArt.worldX(tile[0],width), y=BattlefieldArt.worldY(tile[0],width);
                borders.union(x-40,y-44,x+40,y+44);
                break;
            }
        }
        if (!borders.isEmpty()) {
            int borderLayer=canvas.saveLayer(borders,null);
            boundaries(canvas,tiles,visible,width,clip,countries,zoom,false,true,paint);
            if (coastMaskPaint.getXfermode() == null) {
                coastMaskPaint.setXfermode(new PorterDuffXfermode(PorterDuff.Mode.DST_IN));
            }
            art.clipToLand(canvas, coastMaskPaint);
            canvas.restoreToCount(borderLayer);
        }
        // LAYER 2: Ground modification, foundation darkening, vegetation exclusion, crossings & craters/scars.
        for (int[] tile : visible) {
            float x = BattlefieldArt.worldX(tile[0], width), y = BattlefieldArt.worldY(tile[0], width);
            if (!clip.intersects((int) x - 80, (int) y - 80, (int) x + 80, (int) y + 80)) continue;
            if (tile[9] >= 0) {
                org.json.JSONArray shore = art.structureAnchor(tile[0]);
                int dx = shore == null ? 0 : shore.getInt(0);
                int dy = shore == null ? 0 : shore.getInt(1);
                int tier = FieldFurniture.tier(tile);
                float scale = (tile[9] != 0 && tile[9] != 3) ? .86f : (tier == 3 ? .94f : tier == 2 ? .87f : .76f);
                int save = canvas.save();
                canvas.translate(x + dx, y + dy);
                art.settlementFoundationL2(canvas, scale);
                canvas.restoreToCount(save);
            }
            if (tile[1] != 1) {
                boolean hasScars = (tile.length > 35 && (tile[35] & 3) != 0) || tile[14] > 0;
                int save = canvas.save();
                canvas.translate(x, y);
                art.terrain(canvas, tile[0], width, tile[9] >= 0 || tile[26] >= 0);
                if (hasScars) art.decals.drawScarsL2(canvas, tile);
                canvas.restoreToCount(save);
            }
        }
        art.drawCrossings(canvas, width, session);

        // LAYER 3: Excavated fighting platforms, rear/lateral parapets & flanked 6-bit corridors.
        for (int[] tile : visible) {
            if (tile[1] == 1 || tile[26] < 0) continue;
            float x = BattlefieldArt.worldX(tile[0], width), y = BattlefieldArt.worldY(tile[0], width);
            if (!clip.intersects((int) x - 70, (int) y - 70, (int) x + 70, (int) y + 70)) continue;
            int mask = TrenchRenderer.trenchMask(tile, tiles, width);
            int soil = art.soilColor(x, y);
            int ownerCol = tile[2] >= 0 ? countries.nation(tile[2]).color : 0;
            int save = canvas.save();
            canvas.translate(x, y);
            art.trenches.drawL3(canvas, tile, mask, soil, ownerCol);
            canvas.restoreToCount(save);
        }

        // LAYER 4: Settlement structures, plinths, piers, SE 38% shadows & 3-tier prosperity components.
        // Flags and state badges are strictly deferred to Layer 7 in MapView.onDraw.
        for (int[] t : visible) {
            if (t[9] < 0) continue;
            float px = BattlefieldArt.worldX(t[0], width), py = BattlefieldArt.worldY(t[0], width);
            if (px < clip.left - 150 || px > clip.right + 150 || py < clip.top - 150 || py > clip.bottom + 150)
                continue;
            int tileSave = canvas.save();
            canvas.translate(px, py);
            org.json.JSONArray shore = art.structureAnchor(t[0]);
            int dx = 0, dy = 0, nxMilli = 0, nyMilli = 0;
            if (shore != null) {
                dx = shore.getInt(0);
                dy = shore.getInt(1);
                if (shore.length() >= 4) {
                    nxMilli = shore.getInt(2);
                    nyMilli = shore.getInt(3);
                }
                if (t[9] == 3) art.furniture.mooring(canvas, dx, dy);
                canvas.translate(dx, dy);
            }
            int tier = FieldFurniture.tier(t);
            float scale = tier == 3 ? .94f : tier == 2 ? .87f : .76f;
            if (t[9] != 0 && t[9] != 3) scale = .86f;
            art.settlementL4(canvas, t, session, width, px + dx, py + dy, scale, dx, dy, nxMilli, nyMilli, visualCountries);
            canvas.restoreToCount(tileSave);
        }

        // LAYER 5: Protruding fortifications (sandbags/stakes/gun-pits) & building damage/smoke overlays.
        for (int[] tile : visible) {
            if (tile[26] >= 0 && tile[1] != 1) {
                float x = BattlefieldArt.worldX(tile[0], width), y = BattlefieldArt.worldY(tile[0], width);
                if (clip.intersects((int) x - 70, (int) y - 70, (int) x + 70, (int) y + 70)) {
                    int mask = TrenchRenderer.trenchMask(tile, tiles, width);
                    int soil = art.soilColor(x, y);
                    int save = canvas.save();
                    canvas.translate(x, y);
                    art.trenches.drawL5(canvas, tile, mask, soil);
                    canvas.restoreToCount(save);
                }
            }
            if (tile[9] >= 0) {
                float px = BattlefieldArt.worldX(tile[0], width), py = BattlefieldArt.worldY(tile[0], width);
                if (clip.intersects((int) px - 90, (int) py - 90, (int) px + 90, (int) py + 90)) {
                    org.json.JSONArray shore = art.structureAnchor(tile[0]);
                    int dx = shore == null ? 0 : shore.getInt(0);
                    int dy = shore == null ? 0 : shore.getInt(1);
                    int tier = FieldFurniture.tier(tile);
                    float scale = (tile[9] != 0 && tile[9] != 3) ? .86f : (tier == 3 ? .94f : tier == 2 ? .87f : .76f);
                    int save = canvas.save();
                    canvas.translate(px + dx, py + dy);
                    art.settlementDamageL5(canvas, tile, scale);
                    canvas.restoreToCount(save);
                }
            }
        }
    }

    void prepare(int viewWidth, int viewHeight, int width, float offsetX, float offsetY, float radius,
                 BattlefieldArt art, NavigableMap<Integer, int[]> tiles, String session, JSONObject visualCountries,
                 JSONObject areaNames, boolean showGrid, Paint paint, Path hex) throws Exception {
        padX=Math.min(viewWidth/4,560);padY=Math.min(viewHeight/5,240);
        int fullWidth=viewWidth+2*padX,fullHeight=viewHeight+2*padY;
        if(background==null || background.getWidth()!=fullWidth || background.getHeight()!=fullHeight) {
            background=Bitmap.createBitmap(fullWidth,fullHeight,Bitmap.Config.ARGB_8888);
            areaLabels=Bitmap.createBitmap(fullWidth,fullHeight,Bitmap.Config.ARGB_8888);
            dirty=true;
            partialDirty=false;
            dirtyWorldBounds.setEmpty();
            labelsDirty=true;
            titlesDirty=true;
        }
        drawX=offsetX-backgroundX-padX; drawY=offsetY-backgroundY-padY;
        if(!dirty && backgroundRadius==radius && Math.abs(drawX+padX)<=padX && Math.abs(drawY+padY)<=padY) {
            if (partialDirty) {
                long startNs = SystemClock.elapsedRealtimeNanos();
                Canvas canvas = new Canvas(background);
                canvas.translate(backgroundX + padX, backgroundY + padY);
                canvas.scale(backgroundRadius / 36, backgroundRadius / 36);
                canvas.clipRect(dirtyWorldBounds);
                Rect clip = canvas.getClipBounds();
                List<int[]> visible = visibleTiles(tiles, width, clip);
                float zoom = backgroundRadius / (36 * Math.min(viewWidth / 640f, viewHeight / 320f));
                PoliticalMap countries = art.politics(session);
                renderTerrainSlice(canvas, width, zoom, art, tiles, visible, clip,
                                   session, visualCountries, countries, showGrid, paint);
                if (labelsDirty || titlesDirty) {
                    List<int[]> allVisible = visibleTiles(tiles, width, cachedWorldBounds);
                    if (labelsDirty) {
                        drawLabels(art, areaNames, tiles, allVisible, width,
                                   backgroundX + padX, backgroundY + padY, backgroundRadius, viewWidth, viewHeight);
                    }
                    if (titlesDirty) {
                        placedTitles = countries.layoutTitles(tiles, allVisible, width,
                                                              backgroundX, backgroundY, backgroundRadius, viewWidth, viewHeight);
                        lastCountries = countries;
                        titlesDirty = false;
                    }
                }
                partialDirty = false;
                dirtyWorldBounds.setEmpty();
                long elapsedMs = (SystemClock.elapsedRealtimeNanos() - startNs) / 1000000L;
                rebuildCount++;
                if (elapsedMs > 100L) rebuildsOver100Ms++;
                if (elapsedMs > maxRebuildMs) maxRebuildMs = elapsedMs;
                Log.i("EW4Perf", "bg_partial ms=" + elapsedMs + " over100ms=" + rebuildsOver100Ms +
                      " max_ms=" + maxRebuildMs + " total_rebuilds=" + rebuildCount +
                      " fast_refreshes=" + fastRefreshCount + " visible=" + visible.size());
                return;
            }
            if (labelsDirty || titlesDirty) {
                List<int[]> visible = visibleTiles(tiles, width, cachedWorldBounds);
                if (labelsDirty) {
                    drawLabels(art,areaNames,tiles,visible,width,
                               backgroundX+padX,backgroundY+padY,radius,viewWidth,viewHeight);
                }
                if (titlesDirty) {
                    PoliticalMap countries = art.politics(session);
                    placedTitles = countries.layoutTitles(tiles,visible,width,backgroundX,backgroundY,radius,viewWidth,viewHeight);
                    lastCountries = countries;
                    titlesDirty = false;
                }
                fastRefreshCount++;
                if (fastRefreshCount == 1 || fastRefreshCount % 25 == 0) {
                    Log.i("EW4Perf", "bg_fast total_rebuilds=" + rebuildCount +
                          " fast_refreshes=" + fastRefreshCount + " over100ms=" + rebuildsOver100Ms +
                          " max_ms=" + maxRebuildMs);
                }
            }
            return;
        }
        long startNs = SystemClock.elapsedRealtimeNanos();
        backgroundX=offsetX;backgroundY=offsetY;backgroundRadius=radius;
        drawX=-padX;drawY=-padY;offsetX+=padX;offsetY+=padY;
        Canvas canvas = new Canvas(background);
        canvas.translate(offsetX, offsetY);
        canvas.scale(radius / 36, radius / 36);
        Rect clip = canvas.getClipBounds();
        List<int[]> visible=visibleTiles(tiles,width,clip);
        float zoom=radius/(36*Math.min(viewWidth/640f,viewHeight/320f));
        PoliticalMap countries=art.politics(session);
        renderTerrainSlice(canvas, width, zoom, art, tiles, visible, clip,
                           session, visualCountries, countries, showGrid, paint);
        placedTitles = countries.layoutTitles(tiles,visible,width,backgroundX,backgroundY,radius,viewWidth,viewHeight);
        lastCountries = countries;
        titlesDirty = false;
        drawLabels(art,areaNames,tiles,visible,width,offsetX,offsetY,radius,viewWidth,viewHeight);
        cachedWorldBounds.set(clip);
        dirty = false;
        partialDirty = false;
        dirtyWorldBounds.setEmpty();
        long elapsedMs = (SystemClock.elapsedRealtimeNanos() - startNs) / 1000000L;
        rebuildCount++;
        if (elapsedMs > 100L) rebuildsOver100Ms++;
        if (elapsedMs > maxRebuildMs) maxRebuildMs = elapsedMs;
        Log.i("EW4Perf", "bg_rebuild ms=" + elapsedMs + " over100ms=" + rebuildsOver100Ms +
              " max_ms=" + maxRebuildMs + " total_rebuilds=" + rebuildCount +
              " fast_refreshes=" + fastRefreshCount + " visible=" + visible.size());
    }

    private void drawLabels(BattlefieldArt art,JSONObject areaNames,Map<Integer,int[]> tiles,List<int[]> visible,
                            int width,float offsetX,float offsetY,float radius,int viewWidth,int viewHeight) throws Exception {
        areaLabels.eraseColor(Color.TRANSPARENT);
        Canvas labelCanvas = new Canvas(areaLabels);
        if (art.tacticalOcean(width)) {
            float zoom=radius/(36*Math.min(viewWidth/640f,viewHeight/320f));
            WorldCityLabels.draw(labelCanvas,art,areaNames,tiles,visible,width,offsetX,offsetY,radius,viewHeight,zoom);
        } else {
            for (int id : tiles.keySet()) {
                String name = areaNames.optString(Integer.toString(id));
                if (name.isEmpty())
                    continue;
                org.json.JSONArray shore = art.structureAnchor(id);
                float dx=shore==null?0:shore.getInt(0), dy=shore==null?0:shore.getInt(1);
                float labelX = offsetX + (BattlefieldArt.worldX(id,width)+dx)*radius/36;
                float labelY = offsetY + (BattlefieldArt.worldY(id,width)+dy+32)*radius/36;
                float size = Math.max(13,Math.min(viewHeight/37f,radius*.62f));
                if(labelX < -radius || labelX > areaLabels.getWidth()+radius || labelY < -size || labelY > areaLabels.getHeight()+size)continue;
                cityType.setTextSize(size);
                cityType.setStyle(Paint.Style.STROKE);cityType.setStrokeWidth(size*.17f);cityType.setColor(0xff493e32);
                labelCanvas.drawText(name,labelX,labelY,cityType);
                cityType.setStyle(Paint.Style.FILL);cityType.setColor(0xfffff2d3);
                labelCanvas.drawText(name,labelX,labelY,cityType);
            }
        }
        labelsDirty = false;
    }
}
