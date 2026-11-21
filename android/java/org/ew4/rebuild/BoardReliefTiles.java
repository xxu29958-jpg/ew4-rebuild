package org.ew4.rebuild;

import android.content.res.AssetManager;
import android.graphics.*;
import android.util.LruCache;
import java.io.*;
import org.json.*;

/** Draw only the visible part of the high-resolution geographic plate. */
final class BoardReliefTiles {
    private final AssetManager assets;
    private final String directory;
    private final int width, height, step;
    private final float unit;
    private final Paint ink = new Paint(Paint.FILTER_BITMAP_FLAG);
    private final LruCache<String,Bitmap> cache = new LruCache<String,Bitmap>(20*1024*1024) {
        @Override protected int sizeOf(String key, Bitmap image) { return image.getByteCount(); }
    };

    BoardReliefTiles(AssetManager assets, int columns) throws IOException {
        this.assets = assets;
        switch (columns) {
            case 216: directory="global/relief/"; break;
            case 79: directory="relief/europe/"; break;
            case 55: directory="relief/america/"; break;
            default: throw new IOException("未知战场宽度 " + columns);
        }
        try (BufferedReader input = new BufferedReader(new InputStreamReader(assets.open(directory+"index.json"),"UTF-8"))) {
            JSONObject index = new JSONObject(input.readLine());
            width = index.getInt("width");
            height = index.getInt("height");
            step = index.getInt("step");
            unit = (float)index.getDouble("worldPerPixel");
        } catch (JSONException failure) { throw new IOException("无效的战场地貌图",failure); }
    }

    private JSONObject structureAnchors;
    JSONArray structureAnchor(int tile) throws IOException {
        if (structureAnchors == null) {
            try (BufferedReader reader = new BufferedReader(new InputStreamReader(
                    assets.open(directory+"structure-anchors.json"),"UTF-8"))) {
                structureAnchors = new JSONObject(reader.readLine());
            } catch (JSONException bad) { throw new IOException("海岸建筑坐标损坏",bad); }
        }
        return structureAnchors.optJSONArray(Integer.toString(tile));
    }

    private Bitmap landMask;
    void mask(Canvas canvas,Paint composite) throws IOException {
        if(landMask==null) {
            try(InputStream source=assets.open(directory+"land-mask.png")){
                BitmapFactory.Options options=new BitmapFactory.Options();
                if(width*unit>9000)options.inSampleSize=2;
                Bitmap image=BitmapFactory.decodeStream(source,null,options);
                if(image==null)throw new IOException("无法读取陆地边缘 "+directory);
                landMask=image.extractAlpha();
                image.recycle();
            }
        }
        canvas.drawBitmap(landMask,null,new RectF(-64,-90,-64+width*unit,-90+height*unit),composite);
    }
    private Bitmap reliefTile(int x, int y) throws IOException {
        String key = x + "-" + y;
        Bitmap tile = cache.get(key);
        if (tile == null) {
            try (InputStream input = assets.open(directory + key + ".jpg")) {
                tile = BitmapFactory.decodeStream(input);
            }
            if (tile == null) throw new IOException("无效的地貌图块 " + key);
            cache.put(key, tile);
        }
        return tile;
    }

    boolean dry(float worldX, float worldY) {
        // The mask shares its origin with the relief plate at every sample size.
        int x = (int)Math.floor((worldX + 64) * landMask.getWidth() / (width * unit));
        int y = (int)Math.floor((worldY + 90) * landMask.getHeight() / (height * unit));
        return x >= 0 && y >= 0 && x < landMask.getWidth() && y < landMask.getHeight()
            && Color.alpha(landMask.getPixel(x,y)) >= 214;
    }

    private final android.util.LongSparseArray<Integer> soilAtAnchor = new android.util.LongSparseArray<>();

    int soil(float worldX, float worldY) throws IOException {
        long key = ((long)Float.floatToIntBits(worldX) << 32) | (Float.floatToIntBits(worldY) & 0xffffffffL);
        Integer known = soilAtAnchor.get(key);
        if (known != null) return known;
        int red = 0, green = 0, blue = 0, samples = 0;
        for (int dy = -6; dy <= 6; dy += 6) {
            for (int dx = -9; dx <= 9; dx += 9) {
                float wx = worldX + dx, wy = worldY + dy;
                if (!dry(wx, wy)) continue;
                int x = Math.min(width-1, Math.max(0, (int)((wx+64)/unit)));
                int y = Math.min(height-1, Math.max(0, (int)((wy+90)/unit)));
                int tint = reliefTile(x/step, y/step).getPixel(x%step,y%step);
                red += Color.red(tint);
                green += Color.green(tint);
                blue += Color.blue(tint);
                samples++;
            }
        }
        int colour = samples == 0 ? Color.rgb(164,164,137) : Color.rgb(red/samples,green/samples,blue/samples);
        soilAtAnchor.put(key,colour);
        return colour;
    }

    void draw(Canvas canvas) throws IOException {
        Rect clip = canvas.getClipBounds();
        float span = step*unit;
        int x0 = Math.max(0,(int)Math.floor((clip.left+64)/span));
        int y0 = Math.max(0,(int)Math.floor((clip.top+90)/span));
        for (int y=y0; y*step<height && y*span<clip.bottom+90; ++y) {
            for (int x=x0; x*step<width && x*span<clip.right+64; ++x) {
                Bitmap tile = reliefTile(x,y);
                float left=x*span-64, top=y*span-90;
                canvas.drawBitmap(tile,null,new RectF(left,top,left+tile.getWidth()*unit,top+tile.getHeight()*unit),ink);
            }
        }
    }
}

