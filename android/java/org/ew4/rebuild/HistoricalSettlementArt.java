package org.ew4.rebuild;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.drawable.Drawable;
import android.util.LongSparseArray;
import android.util.SparseIntArray;
import java.io.IOException;
import java.util.Iterator;
import org.json.*;

/** The operating system draws the town's traced paths at the current battlefield zoom. */
final class HistoricalSettlementArt {
    private final SparseIntArray sites = new SparseIntArray();
    private final LongSparseArray<Drawable> drawings = new LongSparseArray<>();
    private final Context context;
    private final int ottoman, stoneQuay, european;
    private ArtInterfaces interfaces;

    HistoricalSettlementArt(Context context, JSONObject mapping) throws IOException, JSONException {
        this.context = context;
        european = required("town_european");
        ottoman = required("town_ottoman");
        stoneQuay = required("town_stone_quay");
        for (Iterator<String> keys = mapping.keys(); keys.hasNext();) {
            String key = keys.next();
            String name = mapping.getString(key);
            int id = required(name);
            sites.put(Integer.parseInt(key),id);
        }
    }
    void setInterfaces(ArtInterfaces interfaces) {
        this.interfaces = interfaces;
    }
    private int optionalDrawable(String name) {
        return name == null || name.isEmpty() ? 0 : context.getResources().getIdentifier(name, "drawable", context.getPackageName());
    }
    private int required(String name) throws IOException {
        int id = context.getResources().getIdentifier(name,"drawable",context.getPackageName());
        if (id==0) throw new IOException("Missing settlement drawing "+name);
        return id;
    }

    void classicVariant(Canvas canvas,int[] tile) {
        draw(canvas,tile[9]==3 ? stoneQuay : ottoman,tile);
    }

    boolean draw(Canvas canvas, int[] tile) {
        return draw(canvas, tile, "");
    }

    boolean draw(Canvas canvas, int[] tile, String nationTag) {
        if (tile[9] != 0 && tile[9] != 3) return false;
        int id = sites.get(tile[0]);
        if (id == 0 && interfaces != null && nationTag != null && !nationTag.isEmpty()) {
            ArtInterfaces.CultureSpec c = interfaces.cultureForNation(nationTag);
            if ("eastern_europe".equals(c.id)) id = optionalDrawable("town_russian");
            else if ("mediterranean_ottoman".equals(c.id)) id = ottoman;
            else if ("east_asia".equals(c.id)) id = optionalDrawable("town_qing");
            else if ("south_southeast_asia".equals(c.id)) id = optionalDrawable("town_indian");
        }
        if (id == 0 || id == european) return false;
        draw(canvas,id,tile);
        return true;
    }

    private void draw(Canvas canvas, int id, int[] tile) {
        int width = tile[21]>=0 ? 48 : tile[9]==3 ? 44 : Math.min(48, 34+Math.min(4,tile[10])*3);
        long key = ((long)id<<8) | width;
        Drawable town = drawings.get(key);
        if (town == null) {
            town = context.getDrawable(id).mutate();
            int height = Math.round(width * (float)town.getIntrinsicHeight()/town.getIntrinsicWidth());
            int clampedW = width;
            if (height > 40) {
                clampedW = Math.max(16, Math.round(width * 40f / height));
                height = 40;
            }
            town.setBounds(0,0,clampedW,height);
            drawings.put(key,town);
        }
        float base = tile[9] == 3 ? 10 : 14;
        int saved = canvas.save();
        canvas.translate(-town.getBounds().width()/2f,base-town.getBounds().height());
        town.draw(canvas);
        canvas.restoreToCount(saved);
    }
}

