package org.ew4.rebuild;
import org.json.*;
import java.util.Iterator;

final class SnapshotChecks {
    static void equal(Object left,Object right,String path) throws Exception {
        if(left instanceof JSONObject && right instanceof JSONObject) {
            JSONObject a=(JSONObject)left,b=(JSONObject)right;
            if(a.length()!=b.length())throw new AssertionError(path+" key count differs");
            for(Iterator<String> it=a.keys();it.hasNext();) {
                String key=it.next();if(!b.has(key))throw new AssertionError(path+" missing "+key);
                equal(a.get(key),b.get(key),path+"."+key);
            }
        } else if(left instanceof JSONArray && right instanceof JSONArray) {
            JSONArray a=(JSONArray)left,b=(JSONArray)right;
            if(a.length()!=b.length())throw new AssertionError(path+" array count differs");
            for(int i=0;i<a.length();i++)equal(a.get(i),b.get(i),path+"["+i+"]");
        } else if(!left.equals(right))throw new AssertionError(path+" differs: "+left+" / "+right);
    }
    static JSONArray row(int id,int strength)throws Exception {
        JSONArray row = new JSONArray();
        for (int i = 0; i < DisplaySnapshot.TILE_FIELDS; i++) row.put(0);
        row.put(0, id);
        row.put(5, strength);
        row.put(25, id == 2 ? 1 : 0);
        return row;
    }
    static JSONObject packet(long base,long revision)throws Exception {
        return new JSONObject().put("slot","@career").put("session","test-session").put("width",10)
            .put("tileBaseRevision",base).put("tileRevision",revision).put("tileCount",2);
    }
    static JSONObject full()throws Exception {
        return packet(0,1).put("tiles",new JSONArray().put(row(2,10)).put(row(7,20)));
    }
    static JSONObject delta()throws Exception {
        return packet(1,2).put("tileUpdates",new JSONArray().put(new JSONArray().put(0).put(row(2,9))));
    }
    static void rejects(DisplaySnapshot cache,JSONObject input)throws Exception {
        long previous=cache.revision();boolean rejected=false;
        try {cache.apply(input.toString());}catch(JSONException expected){rejected=true;}
        if(!rejected || cache.revision()!=previous)throw new AssertionError("Invalid display patch accepted or changed cache");
    }
    static JSONArray run()throws Exception {
        DisplaySnapshot cache=new DisplaySnapshot();JSONArray passed=new JSONArray();
        rejects(cache,delta());passed.put("patch_without_baseline_rejected");
        JSONArray shortRow = row(2, 10);
        shortRow.remove(25);
        rejects(cache, full().put("tiles", new JSONArray().put(shortRow).put(row(7, 20))));
        passed.put("full_missing_unit_objective_rejected");
        JSONObject before=cache.apply(full().toString());String frozen=before.toString();
        if (before.getJSONArray("tiles").getJSONArray(0).getInt(25) != 1)
            throw new AssertionError("Full display lost the unit objective");
        rejects(cache, delta().put("tileUpdates", new JSONArray().put(new JSONArray().put(0).put(shortRow))));
        passed.put("patch_missing_unit_objective_rejected");
        rejects(cache,delta().put("tileBaseRevision",8));passed.put("stale_revision_rejected");
        rejects(cache,delta().put("session","different"));passed.put("wrong_session_rejected");
        rejects(cache,delta().put("tileUpdates",new JSONArray().put(new JSONArray().put(0).put(row(99,9)))));
        passed.put("wrong_tile_identity_rejected");
        JSONObject duplicate=delta();duplicate.getJSONArray("tileUpdates").put(duplicate.getJSONArray("tileUpdates").get(0));
        rejects(cache,duplicate);passed.put("duplicate_index_rejected");
        rejects(cache,full().put("tileCount",3));passed.put("incomplete_full_rejected");
        JSONObject after=cache.apply(delta().toString());
        if(after.getJSONArray("tiles").getJSONArray(0).getInt(5)!=9 || !before.toString().equals(frozen))
            throw new AssertionError("Patch incorrect or old snapshot mutated");
        passed.put("patch_correct_and_old_snapshot_immutable");
        JSONObject unchanged=cache.apply(packet(2,3).put("tileUpdates",new JSONArray()).toString());
        equal(after,unchanged,"unchanged");passed.put("empty_patch_preserves_rows");
        JSONObject resynced=cache.apply(full().put("tileRevision",4).toString());
        if(resynced.getJSONArray("tiles").getJSONArray(0).getInt(5)!=10)throw new AssertionError("Full resync failed");
        passed.put("full_resync_replaces_rows");
        cache.apply(new JSONObject().put("headquarters",new JSONObject()).toString());
        if(cache.revision()!=0)throw new AssertionError("No-battle snapshot kept transport baseline");
        rejects(cache,delta());passed.put("no_battle_clears_baseline");
        return passed;
    }
}
