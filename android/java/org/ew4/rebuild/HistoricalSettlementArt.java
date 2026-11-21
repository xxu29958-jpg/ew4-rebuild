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
    private int required(String name) throws IOException {
        int id = context.getResources().getIdentifier(name,"drawable",context.getPackageName());
        if (id==0) throw new IOException("Missing settlement drawing "+name);
        return id;
    }

    void classicVariant(Canvas canvas,int[] tile) {
        draw(canvas,tile[9]==3 ? stoneQuay : ottoman,tile);
    }

    boolean draw(Canvas canvas, int[] tile) {
        int id = sites.get(tile[0]);
        if (id == 0 || id == european || (tile[9] != 0 && tile[9] != 3)) return false;
        draw(canvas,id,tile);
        return true;
    }

    private void draw(Canvas canvas, int id, int[] tile) {
        int width = tile[21]>=0 ? 65 : tile[9]==3 ? 50 : 40+Math.min(4,tile[10])*3;
        long key = ((long)id<<8) | width;
        Drawable town = drawings.get(key);
        if (town == null) {
            town = context.getDrawable(id).mutate();
            int height = Math.round(width * (float)town.getIntrinsicHeight()/town.getIntrinsicWidth());
            town.setBounds(0,0,width,height);
            drawings.put(key,town);
        }
        float base = tile[9] == 3 ? 10 : 15;
        int saved = canvas.save();
        canvas.translate(-width/2f,base-town.getBounds().height());
        town.draw(canvas);
        canvas.restoreToCount(saved);
    }
}

