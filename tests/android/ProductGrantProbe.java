package org.ew4.rebuild;

import android.app.Instrumentation;
import android.content.res.AssetManager;
import android.os.Bundle;
import java.io.*;
import java.lang.reflect.Method;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.util.*;
import org.json.JSONObject;

/** Exercises only the isolated grant transaction; no payment or player UI. */
public final class ProductGrantProbe extends Instrumentation {
    private Bundle arguments;
    private static String call(String name, Class<?>[] types, Object... args) throws Exception {
        Method method = MainActivity.class.getDeclaredMethod(name, types);
        method.setAccessible(true);
        return (String)method.invoke(null, args);
    }
    private static void require(boolean condition, String message) {
        if (!condition) throw new AssertionError(message);
    }
    private static String grant(int product) throws Exception {
        return call("nativeGrantProduct", new Class<?>[]{int.class}, product);
    }
    private static String snapshot() throws Exception {
        return call("nativeSnapshot", new Class<?>[]{});
    }
    private static Map<String, byte[]> slots(File career) throws Exception {
        Map<String, byte[]> result = new TreeMap<>();
        for (String name : new String[]{"slot-a.ew4save", "slot-b.ew4save"}) {
            File file = new File(career, name);
            if (file.isFile()) result.put(name, Files.readAllBytes(file.toPath()));
        }
        return result;
    }
    private static void sameSlots(Map<String, byte[]> before, File career) throws Exception {
        Map<String, byte[]> after = slots(career);
        require(before.keySet().equals(after.keySet()), "Rejected transaction changed slot membership");
        for (String name : before.keySet())
            require(Arrays.equals(before.get(name), after.get(name)), "Rejected transaction changed " + name);
    }
    private static byte[] latest(File career) throws Exception {
        byte[] result = null;
        long newest = -1;
        for (byte[] bytes : slots(career).values()) {
            long generation = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN).getLong(12);
            if (generation > newest) { newest = generation; result = bytes; }
        }
        require(result != null, "No saved career");
        return result;
    }
    @Override public void onCreate(Bundle args) { arguments=args; super.onCreate(args); start(); }
    @Override public void onStart() {
        Bundle result = new Bundle();
        try {
            require(getTargetContext().getPackageName().equals("org.ew4.rebuild.artgrants76"),
                    "Grant probe requires its dedicated QA package");
            File files=getTargetContext().getFilesDir(), run=new File(files,"grant-run");
            File career=new File(run,"career");
            String mode=arguments.getString("mode", "apply");
            if (mode.equals("apply")) {
                require(!run.exists() && career.mkdirs(), "Grant probe output must be new");
                require(!grant(0).isEmpty(), "Grant without initialized career succeeded");
                Files.copy(new File(files,"grant-seed.ew4save").toPath(), new File(career,"slot-a.ew4save").toPath());
            } else require(mode.equals("reload") && career.isDirectory(), "Expected prior grant run");
            Map<String, byte[]> beforeLoad=slots(career);
            require(call("nativeInitialize", new Class<?>[]{AssetManager.class,String.class},
                    getTargetContext().getAssets(),run.getAbsolutePath()).isEmpty(), "Initialization failed");
            sameSlots(beforeLoad,career);
            if (mode.equals("apply")) {
                for (int invalid : new int[]{-1,8}) {
                    String before=snapshot(); Map<String,byte[]> durable=slots(career);
                    require(!grant(invalid).isEmpty(), "Invalid product was accepted");
                    require(before.equals(snapshot()), "Invalid product changed published state");
                    sameSlots(durable,career);
                }
                for (int product=0;product<8;++product) {
                    String before=snapshot(); Map<String,byte[]> durable=slots(career);
                    File blocked=new File(career,"slot.pending");
                    require(blocked.mkdir(), "Cannot create owned save-failure fixture");
                    require(!grant(product).isEmpty(), "Failed save reported success");
                    require(before.equals(snapshot()), "Failed save changed published state");
                    sameSlots(durable,career);
                    require(blocked.delete(), "Cannot remove owned empty save-failure fixture");
                    require(grant(product).isEmpty(), "Retry failed");
                    Files.write(new File(run,"product-"+product+".ew4save").toPath(),latest(career));
                }
            } else {
                require(Arrays.equals(latest(career),Files.readAllBytes(new File(run,"product-7.ew4save").toPath())),
                        "Cold process did not restore final granted career");
                File resumedGrant=new File(run,"reloaded-product-0.ew4save");
                require(!resumedGrant.exists(), "Reload consumer output must be new");
                require(grant(0).isEmpty(), "Cold-loaded career could not consume another grant");
                Files.write(resumedGrant.toPath(),latest(career));
            }
            JSONObject report=new JSONObject();
            report.put("mode",mode); report.put("pid",android.os.Process.myPid());
            report.put("eightSaveFailuresAndRetries",mode.equals("apply"));
            report.put("fullHostComparisonRequired",true);
            Files.write(new File(run,"report-"+mode+".json").toPath(),report.toString(2).getBytes("UTF-8"));
            result.putString("result","PASS: "+mode+" grant transactions; host whole-career comparison required");
            finish(-1,result);
        } catch (Throwable failure) {
            StringWriter trace=new StringWriter();failure.printStackTrace(new PrintWriter(trace));
            result.putString("failure",trace.toString());finish(0,result);
        }
    }
}
