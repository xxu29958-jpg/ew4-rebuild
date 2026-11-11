package org.ew4.rebuild;

import android.app.Instrumentation;
import android.content.res.AssetManager;
import android.graphics.*;
import android.os.Bundle;
import android.util.LruCache;
import java.io.*;
import java.lang.reflect.*;
import java.nio.file.*;
import java.util.*;
import org.json.*;

/** Tests presentation against the unchanged component path, without submitting game actions. */
public final class UnitFrameProbe extends Instrumentation {
    private boolean fractional;
    private static Object field(Object target, String name) throws Exception {
        Field field = target.getClass().getDeclaredField(name);
        field.setAccessible(true);
        return field.get(target);
    }
    private static Object nativeCall(String name, Class<?>[] types, Object... values) throws Exception {
        Method method = MainActivity.class.getDeclaredMethod(name, types);
        method.setAccessible(true);
        return method.invoke(null, values);
    }
    private static void ok(Object value) throws Exception {
        if (!"".equals(value)) throw new IOException(String.valueOf(value));
    }
    private static void require(boolean value, String message) {
        if (!value) throw new AssertionError(message);
    }
    private Bitmap draw(BattlefieldArt art, int[] tile, String country, long time, float scale, boolean cached)
        throws Exception {
        Bitmap image = Bitmap.createBitmap(256, 256, Bitmap.Config.ARGB_8888);
        image.setDensity(Bitmap.DENSITY_NONE);
        Canvas canvas = new Canvas(image);
        float originX = fractional ? 128.25f : 128, originY = fractional ? 128.75f : 128;
        canvas.translate(originX, originY);
        canvas.scale(scale, scale);
        require(cached ? art.unit(canvas, tile, country, time, scale, originX, originY)
                       : art.unit(canvas, tile, country, "ready", time), "Unit must render");
        return image;
    }
    private static int[] pixels(Bitmap image) {
        int[] result = new int[image.getWidth() * image.getHeight()];
        image.getPixels(result, 0, image.getWidth(), 0, 0, image.getWidth(), image.getHeight());
        return result;
    }
    private static Rect visible(int[] data) {
        Rect bounds = new Rect(256, 256, 0, 0);
        for (int i = 0; i < data.length; ++i) if (Color.alpha(data[i]) > 8) {
            bounds.left = Math.min(bounds.left, i % 256);
            bounds.top = Math.min(bounds.top, i / 256);
            bounds.right = Math.max(bounds.right, i % 256 + 1);
            bounds.bottom = Math.max(bounds.bottom, i / 256 + 1);
        }
        return bounds;
    }
    @Override public void onCreate(Bundle arguments) {
        super.onCreate(arguments);
        fractional = arguments != null && Boolean.parseBoolean(arguments.getString("fractional", "false"));
        start();
    }
    @Override public void onStart() {
        Bundle result = new Bundle();
        try {
            require(getTargetContext().getPackageName().equals("org.ew4.rebuild.aiperf68"), "QA package required");
            String prefix = fractional ? "unit-frame-fractional" : "unit-frame";
            File files = getTargetContext().getFilesDir(), directory = new File(files, prefix + "-check");
            require(directory.mkdir(), "Fresh isolated frame-check directory required");
            File career = new File(directory, "career");
            require(career.mkdir(), "Career directory required");
            byte[] seed = Files.readAllBytes(new File(files, "unit-frame-seed.ew4save").toPath());
            Files.write(new File(career, "slot-a.ew4save").toPath(), seed);
            Files.write(new File(career, "slot-b.ew4save").toPath(), seed);
            ok(nativeCall("nativeInitialize", new Class<?>[]{AssetManager.class,String.class},
                getTargetContext().getAssets(), directory.getAbsolutePath()));
            ok(nativeCall("nativeResume", new Class<?>[]{String.class}, "@career"));
            String snapshot = (String)nativeCall("nativeSnapshot", new Class<?>[]{});
            JSONObject state = new JSONObject(snapshot), countries = state.getJSONObject("visualCountries");
            BattlefieldArt art = new BattlefieldArt(getTargetContext().getAssets());
            art.prepareAnimations(state);
            Method definition = BattlefieldArt.class.getDeclaredMethod("unitDefinition", int[].class, String.class);
            definition.setAccessible(true);
            Method motion = BattlefieldArt.class.getDeclaredMethod("motion", JSONObject.class, int[].class, String.class);
            motion.setAccessible(true);
            JSONArray rows = state.getJSONArray("tiles"), comparisons = new JSONArray();
            Set<String> unique = new HashSet<>();
            int cases = 0, changedFrames = 0;
            double worstError = -1;
            for (int i = 0; i < rows.length(); ++i) {
                JSONArray row = rows.getJSONArray(i);
                if (row.getInt(4) < 0 || row.getInt(20) != 0) continue;
                int[] tile = new int[row.length()];
                for (int j = 0; j < tile.length; ++j) tile[j] = row.getInt(j);
                String country = countries.optString(Integer.toString(tile[2]), "");
                JSONObject unit = (JSONObject)definition.invoke(art, tile, country);
                if (unit == null) continue;
                String resource = unit.getString("resource");
                JSONObject clip = (JSONObject)motion.invoke(art, unit, tile, "ready");
                if (clip == null || !unique.add(resource + ":" + clip.getString("name"))) continue;
                float[] scales = fractional ? new float[]{.18f, .65f} : new float[]{.18f, .65f, 1.5f, 2.5f};
                long[] times = fractional ? new long[]{113, 619} : new long[]{0, 113, 619, 1000, 2431};
                for (int facing : new int[]{0, 1}) for (float scale : scales) {
                    tile[19] = facing;
                    int[] previousDirect = null, previousCached = null;
                    for (long time : times) {
                        Bitmap direct = draw(art, tile, country, time, scale, false);
                        Bitmap cached = draw(art, tile, country, time, scale, true);
                        Bitmap hit = draw(art, tile, country, time, scale, true);
                        int[] a = pixels(direct), b = pixels(cached);
                        require(Arrays.equals(b, pixels(hit)), "Cache hit must preserve pixels");
                        if (scale > 2) require(Arrays.equals(a, b), "Enlarged rendering must use unchanged components");
                        Rect x = visible(a), y = visible(b);
                        require(!x.isEmpty() && !y.isEmpty(), "Unit must remain visible");
                        require(Math.abs(x.left-y.left)<=2 && Math.abs(x.top-y.top)<=2 &&
                                Math.abs(x.right-y.right)<=2 && Math.abs(x.bottom-y.bottom)<=2,
                                "Composed frame extent differs: " + resource + " scale=" + scale +
                                " facing=" + facing + " time=" + time + " " + x + " " + y);
                        long error = 0, weight = 0;
                        int different = 0;
                        for (int p = 0; p < a.length; ++p) {
                            if (a[p] != b[p]) ++different;
                            int alpha = Math.max(Color.alpha(a[p]), Color.alpha(b[p]));
                            if (alpha == 0) continue;
                            for (int shift : new int[]{0,8,16,24}) {
                                int d = ((a[p]>>>shift)&255)-((b[p]>>>shift)&255);
                                error += (long)d*d*alpha;
                            }
                            weight += 4L*alpha;
                        }
                        double rms = Math.sqrt(error/(double)Math.max(1,weight));
                        JSONObject item = new JSONObject().put("resource", resource).put("clip", clip.getString("name"))
                            .put("facing", facing).put("scale", scale).put("time", time)
                            .put("differentPixels", different).put("weightedRms", rms)
                            .put("directBounds", x.toShortString()).put("cachedBounds", y.toShortString());
                        comparisons.put(item);
                        if (rms > worstError) {
                            worstError = rms;
                            Bitmap board = Bitmap.createBitmap(512,256,Bitmap.Config.ARGB_8888);
                            Canvas review = new Canvas(board);review.drawColor(0xffd0d0d0);
                            review.drawBitmap(direct,0,0,null);review.drawBitmap(cached,256,0,null);
                            try (FileOutputStream out = new FileOutputStream(new File(files,prefix + "-worst.png"))) {
                                require(board.compress(Bitmap.CompressFormat.PNG,100,out),"Review image write");
                            }
                            Files.write(new File(files,prefix + "-worst.json").toPath(),item.toString(2).getBytes("UTF-8"));
                            board.recycle();
                        }
                        if (previousDirect != null && !Arrays.equals(previousDirect,a)) {
                            require(!Arrays.equals(previousCached,b), "Animated source frame became static");
                            ++changedFrames;
                        }
                        previousDirect=a;previousCached=b;
                        direct.recycle();cached.recycle();hit.recycle();++cases;
                    }
                }
            }
            require(unique.size()>=12 && cases>=unique.size() * (fractional ? 8 : 40) && changedFrames>0,
                "Nonempty varied original-unit coverage required");
            LruCache<?,?> cache=(LruCache<?,?>)field(art,"unitFrames");
            require(cache.size()<=16*1024*1024,"Retained frame bytes exceed budget");
            require(snapshot.equals(nativeCall("nativeSnapshot",new Class<?>[]{})),"Rendering changed native state");
            JSONObject report=new JSONObject().put("fractionalOrigin",fractional).put("cases",cases).put("uniqueClips",unique.size())
                .put("changedFramePairs",changedFrames).put("cacheBytes",cache.size()).put("cacheHits",cache.hitCount())
                .put("cacheMisses",cache.missCount()).put("cacheEvictions",cache.evictionCount())
                .put("maxWeightedRms",worstError).put("comparisons",comparisons);
            Files.write(new File(files,prefix + "-report.json").toPath(),report.toString(2).getBytes("UTF-8"));
            result.putString("result","PASS frame extents, repeated hits, animation changes, enlarged fallback, memory bound and unchanged native state; inspect sampling differences separately");
            result.putInt("cases",cases);finish(-1,result);
        } catch(Throwable failure) {
            StringWriter text=new StringWriter();failure.printStackTrace(new PrintWriter(text));
            result.putString("failure",text.toString());finish(1,result);
        }
    }
}
