package org.ew4.rebuild;

import android.app.*;
import android.content.res.AssetManager;
import android.os.Bundle;
import java.io.*;
import java.lang.reflect.*;
import java.nio.file.*;
import org.json.*;

/** Measures the actual JNI action/snapshot chain in this phase's isolated package. */
public final class AiRoundProbe extends Instrumentation {
    Bundle arguments;
    static Object call(String name, Class<?>[] types, Object... args) throws Exception {
        Method method = MainActivity.class.getDeclaredMethod(name, types);
        method.setAccessible(true);
        return method.invoke(null, args);
    }
    static void ok(Object result) { if (!result.equals("")) throw new AssertionError(result); }
    static JSONArray verifyTransitions(DisplaySnapshot display) throws Exception {
        JSONArray checks = new JSONArray();
        call("nativeDisplaySnapshot", new Class<?>[]{long.class}, display.revision()); // Deliberately lost response.
        String repaired = (String)call("nativeDisplaySnapshot", new Class<?>[]{long.class}, display.revision());
        if (new JSONObject(repaired).getLong("tileBaseRevision") != 0)
            throw new AssertionError("Lost packet did not trigger full resync");
        SnapshotChecks.equal(display.apply(repaired), new JSONObject((String)call("nativeSnapshot", new Class<?>[]{})), "resync");
        checks.put("lost_packet_full_resync");
        DisplaySnapshot recreated = new DisplaySnapshot();
        SnapshotChecks.equal(recreated.apply((String)call("nativeDisplaySnapshot", new Class<?>[]{long.class}, 0L)),
            new JSONObject((String)call("nativeSnapshot", new Class<?>[]{})), "new_receiver");
        checks.put("new_receiver_full_snapshot");
        ok(call("nativeStart", new Class<?>[]{String.class,int.class,boolean.class}, "campaign1_01.btl", -1, true));
        String changed = (String)call("nativeDisplaySnapshot", new Class<?>[]{long.class}, recreated.revision());
        if (new JSONObject(changed).getLong("tileBaseRevision") != 0)
            throw new AssertionError("Map/session change did not replace baseline");
        SnapshotChecks.equal(recreated.apply(changed), new JSONObject((String)call("nativeSnapshot", new Class<?>[]{})), "new_map");
        checks.put("new_map_full_snapshot");
        ok(call("nativeResume", new Class<?>[]{String.class}, "@career"));
        SnapshotChecks.equal(recreated.apply((String)call("nativeDisplaySnapshot", new Class<?>[]{long.class}, recreated.revision())),
            new JSONObject((String)call("nativeSnapshot", new Class<?>[]{})), "resume_map");
        checks.put("resume_previous_map");
        return checks;
    }
    @Override public void onCreate(Bundle args) { arguments=args; super.onCreate(args); start(); }
    @Override public void onStart() {
        Bundle result = new Bundle();
        try {
            if (!getTargetContext().getPackageName().equals("org.ew4.rebuild.aiperf68"))
                throw new AssertionError("Only the isolated phase68 package may be measured");
            File files=getTargetContext().getFilesDir(), run=new File(files,"perf-run"), career=new File(run,"career");
            if (!career.mkdirs() && !career.isDirectory()) throw new IOException("Cannot create isolated career");
            File seed=new File(files,"perf-seed.ew4save");
            int count=Integer.parseInt(arguments.getString("samples","1"));
            boolean compact=arguments.getString("compact","false").equals("true");
            boolean verify=arguments.getString("verify","false").equals("true");
            JSONArray protocolChecks=compact?SnapshotChecks.run():new JSONArray();
            if(count<1 || count>30) throw new AssertionError("Sample count outside explicit bound");
            JSONArray samples=new JSONArray();
            for(int sample=0;sample<count;sample++) {
                DisplaySnapshot display=new DisplaySnapshot();
                // These two slots belong exclusively to this benchmark, never the main career.
                for(String name:new String[]{"slot-a.ew4save","slot-b.ew4save"}) {
                    File slot=new File(career,name);
                    if(slot.exists() && !slot.delete()) throw new IOException("Cannot reset owned test slot");
                }
                Files.copy(seed.toPath(),new File(career,"slot-a.ew4save").toPath());
                ok(call("nativeInitialize",new Class<?>[]{AssetManager.class,String.class},getTargetContext().getAssets(),run.getAbsolutePath()));
                ok(call("nativeResume",new Class<?>[]{String.class},"@career"));
                String initial=compact?(String)call("nativeDisplaySnapshot",new Class<?>[]{long.class},display.revision()):
                    (String)call("nativeSnapshot",new Class<?>[]{});
                JSONObject state=compact?display.apply(initial):new JSONObject(initial);
                if(verify)SnapshotChecks.equal(state,new JSONObject((String)call("nativeSnapshot",new Class<?>[]{})),"initial");
                int initialAcknowledgements = 0;
                while (arguments.getString("acknowledgeStart", "false").equals("true") && state.getInt("prompt") != 0) {
                    if (++initialAcknowledgements > 8) throw new AssertionError("Initial prompts did not finish");
                    ok(call("nativeAction", new Class<?>[]{int.class,int.class}, 3, 0));
                    String acknowledged = compact ? (String)call("nativeDisplaySnapshot", new Class<?>[]{long.class}, display.revision()) :
                        (String)call("nativeSnapshot", new Class<?>[]{});
                    state = compact ? display.apply(acknowledged) : new JSONObject(acknowledged);
                    if (verify) SnapshotChecks.equal(state, new JSONObject((String)call("nativeSnapshot", new Class<?>[]{})), "initial_ack");
                }
                if(state.getBoolean("ai") || state.getInt("prompt")!=0 || state.getInt("ended")>=0)
                    throw new AssertionError("Seed must start at a ready player turn: round=" + state.getInt("round") + " country=" + state.getInt("countryId") + " ai=" + state.getBoolean("ai") + " prompt=" + state.getInt("prompt") + " ended=" + state.getInt("ended"));
                int round=state.getInt("round"),country=state.getInt("countryId"),steps=0,prompts=0;
                JSONArray timings=new JSONArray();
                long start=System.nanoTime();
                int action=2;
                do {
                    long before=System.nanoTime();
                    ok(call("nativeAction",new Class<?>[]{int.class,int.class},action,0));
                    long executed=System.nanoTime();
                    String snapshot=compact?(String)call("nativeDisplaySnapshot",new Class<?>[]{long.class},display.revision()):
                        (String)call("nativeSnapshot",new Class<?>[]{});
                    long serialized=System.nanoTime();
                    state=compact?display.apply(snapshot):new JSONObject(snapshot);
                    long parsed=System.nanoTime();
                    timings.put(new JSONArray().put(action).put((executed-before)/1e6)
                        .put((serialized-executed)/1e6).put((parsed-serialized)/1e6).put(snapshot.length()));
                    if(verify)SnapshotChecks.equal(state,new JSONObject((String)call("nativeSnapshot",new Class<?>[]{})),"step"+steps);
                    if(++steps>20000) throw new AssertionError("AI round failed to reach a player boundary");
                    if(state.getInt("ended")>=0) break;
                    if(!state.getBoolean("ai") && !state.optBoolean("eliminationPending") && state.getInt("prompt")==0) break;
                    action=state.getInt("prompt")!=0?3:5;
                    if(action==3)prompts++;
                } while(true);
                double elapsed=(System.nanoTime()-start)/1e6;
                if(state.getInt("ended")<0 && (state.getInt("round")!=round+1 || state.getInt("countryId")!=country))
                    throw new AssertionError("Unexpected player boundary");
                JSONObject row=new JSONObject().put("sample",sample).put("elapsed_ms",elapsed)
                    .put("start_round",round).put("end_round",state.getInt("round"))
                    .put("country",country).put("ended",state.getInt("ended")).put("steps",steps)
                    .put("compact",compact).put("verification_included",verify)
                    .put("initial_acknowledgements",initialAcknowledgements).put("acknowledgements",prompts).put("timings_action_native_snapshot_parse_bytes",timings);
                samples.put(row);
                JSONObject report=new JSONObject().put("scope","Complete JNI AI round with real saves/snapshots; no rendering, animation or user acknowledgement wait")
                    .put("samples",samples).put("protocol_checks",protocolChecks).put("final_snapshot",state);
                if (arguments.getString("transitions", "false").equals("true")) {
                    if (!compact || !verify || count != 1)
                        throw new AssertionError("Transition checks require one verified compact sample");
                    report.put("transition_checks", verifyTransitions(display));
                }
                try(FileOutputStream out=new FileOutputStream(new File(files,"ai-native-report.json"))) {
                    out.write(report.toString().getBytes("UTF-8"));
                }
                android.util.Log.i("EW4AiPerf","sample="+sample+" round="+round+" steps="+steps+" elapsed_ms="+elapsed);
            }
            result.putString("result","PASS complete JNI AI rounds; report and authoritative final slots written");
            finish(Activity.RESULT_OK,result);
        } catch(Throwable e) {
            result.putString("error",android.util.Log.getStackTraceString(e));
            finish(Activity.RESULT_CANCELED,result);
        }
    }
}
