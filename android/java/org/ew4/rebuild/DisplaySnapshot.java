package org.ew4.rebuild;

import org.json.*;

/** Reassembles immutable display rows; C++ remains the only game-state authority. */
final class DisplaySnapshot {
    // VisualTile in native_game.cpp ends with dynamic battlefield + theater fields (index 31..39: 38 = turns_isolated, 39 = command_sector).
    static final int TILE_FIELDS = 40;
    private long revision;
    private String session = "";
    private int width;
    private JSONArray tiles;

    long revision() { return revision; }

    JSONObject apply(String encoded) throws JSONException {
        JSONObject data = new JSONObject(encoded);
        if (data.has("error")) return data;
        if (!data.has("slot")) {
            revision = 0;
            session = "";
            tiles = null;
            return data;
        }
        long base = data.getLong("tileBaseRevision"), nextRevision = data.getLong("tileRevision");
        int count = data.getInt("tileCount");
        String nextSession = data.getString("session");
        int nextWidth = data.getInt("width");
        if (nextRevision <= base || count < 0) throw new JSONException("Invalid display tile revision");
        JSONArray next;
        if (data.has("tiles")) {
            if (base != 0 || data.has("tileUpdates")) throw new JSONException("Invalid full display tiles");
            next = data.getJSONArray("tiles");
            if (next.length() != count) throw new JSONException("Incomplete display tiles");
            int previousId = -1;
            for (int i = 0; i < count; i++) {
                JSONArray row = next.getJSONArray(i);
                if (row.length() != TILE_FIELDS || row.getInt(0) <= previousId)
                    throw new JSONException("Invalid display tile row");
                previousId = row.getInt(0);
            }
        } else {
            if (tiles == null || base != revision || count != tiles.length() ||
                !session.equals(nextSession) || width != nextWidth)
                throw new JSONException("Display tile baseline mismatch");
            JSONArray updates = data.getJSONArray("tileUpdates");
            next = tiles;
            if (updates.length() != 0) {
                next = new JSONArray();
                for (int i = 0; i < count; i++) next.put(tiles.getJSONArray(i));
            }
            int previousIndex = -1;
            for (int i = 0; i < updates.length(); i++) {
                JSONArray update = updates.getJSONArray(i);
                if (update.length() != 2) throw new JSONException("Invalid display tile update");
                int index = update.getInt(0);
                JSONArray row = update.getJSONArray(1);
                if (index <= previousIndex || index >= count || row.length() != TILE_FIELDS ||
                    row.getInt(0) != tiles.getJSONArray(index).getInt(0))
                    throw new JSONException("Display tile identity mismatch");
                next.put(index, row);
                previousIndex = index;
            }
            data.put("tiles", next);
        }
        data.remove("tileUpdates");
        data.remove("tileBaseRevision");
        data.remove("tileRevision");
        data.remove("tileCount");
        tiles = next;
        revision = nextRevision;
        session = nextSession;
        width = nextWidth;
        return data;
    }
}
