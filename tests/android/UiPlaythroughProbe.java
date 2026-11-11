package org.ew4.rebuild;

import android.app.*;
import android.content.*;
import android.graphics.*;
import android.os.*;
import android.view.*;
import android.view.accessibility.*;
import java.io.*;
import java.lang.reflect.*;
import java.nio.file.*;
import java.util.*;
import org.json.*;

/** Drives real controls. Optional test timing only expedites already scheduled display callbacks. */
public final class UiPlaythroughProbe extends Instrumentation {
    private Activity activity;
    private File directory;
    private boolean fastDisplay;
    private Handler timingHandler;
    private Runnable timingPump;
    private long shortenedAnimations, shortenedAiDelays;
    private RoundMeasurement roundMeasurement;

    /** Read-only frame observer. All fields except the click timestamp live on the UI thread. */
    private final class RoundMeasurement implements Choreographer.FrameCallback {
        final int round, country;
        final Field snapshotField, busyField, visibleField, pausedField, presentationField;
        final Object map;
        final Method presenting;
        final JSONArray transitions = new JSONArray();
        volatile long start;
        long previous, maxGap, firstReady, finished;
        int frames, readyFrames;
        String phase = "input_delivery", error = "";
        final Map<String, Long> durations = new LinkedHashMap<>();

        RoundMeasurement() throws Exception {
            if (fastDisplay || shortenedAnimations != 0 || shortenedAiDelays != 0)
                throw new IOException("Ordinary timing requires an unaccelerated session");
            snapshotField = accessible(activity, "snapshot");
            busyField = accessible(activity, "busy");
            visibleField = accessible(activity, "visible");
            pausedField = accessible(activity, "aiPaused");
            map = field(activity, "map");
            presentationField = accessible(map, "actionPresentation");
            presenting = map.getClass().getDeclaredMethod("presenting");
            presenting.setAccessible(true);
            JSONObject snapshot = (JSONObject)snapshotField.get(activity);
            if (busyField.getBoolean(activity) || !(Boolean)visibleField.get(activity) ||
                    (Boolean)presenting.invoke(map) || snapshot.optBoolean("ai") ||
                    snapshot.optInt("prompt") != 0 || snapshot.optInt("ended", -1) >= 0)
                throw new IOException("Measurement requires a ready human turn");
            round = snapshot.getInt("round");
            country = snapshot.getInt("countryId");
        }

        @Override public void doFrame(long frameTimeNanos) {
            if (finished != 0 || start == 0) return;
            long now = SystemClock.elapsedRealtimeNanos();
            try {
                long elapsed = now - (previous == 0 ? start : previous);
                durations.put(phase, durations.getOrDefault(phase, 0L) + elapsed);
                maxGap = Math.max(maxGap, elapsed);
                previous = now;
                ++frames;
                JSONObject snapshot = (JSONObject)snapshotField.get(activity);
                boolean busy = busyField.getBoolean(activity);
                boolean animating = (Boolean)presenting.invoke(map);
                if (!visibleField.getBoolean(activity) || pausedField.getBoolean(activity) || fastDisplay)
                    throw new IOException("Measurement interrupted or accelerated");
                boolean ready = snapshot.optInt("round") == round + 1 &&
                    snapshot.optInt("countryId", -1) == country && !snapshot.optBoolean("ai") &&
                    !busy && !animating && snapshot.optInt("ended", -1) < 0;
                String next = busy ? "submitted_transaction" : animating ? "presentation" :
                    snapshot.optInt("prompt") != 0 ? "prompt_wait" : "scheduled_or_idle";
                if (!next.equals(phase)) {
                    transitions.put(new JSONObject().put("atNs", now - start).put("phase", next)
                        .put("round", snapshot.optInt("round")).put("country", snapshot.optInt("countryId"))
                        .put("prompt", snapshot.optInt("prompt"))
                        .put("actionAnimation", presentationField.get(map) != null));
                    phase = next;
                }
                if (ready) {
                    if (readyFrames++ == 0) firstReady = now;
                    if (readyFrames >= 2) finished = now;
                } else { readyFrames = 0; firstReady = 0; }
                if (now - start > 10L * 60 * 1000000000)
                    throw new IOException("Measurement timed out; inspect current process before resuming");
            } catch (Throwable failure) {
                error = android.util.Log.getStackTraceString(failure);
                finished = now;
            }
            if (finished == 0) Choreographer.getInstance().postFrameCallback(this);
        }

        JSONObject report() throws Exception {
            JSONObject result = new JSONObject().put("startNs", start).put("finishedNs", finished)
                .put("firstReadyNs", firstReady).put("framesObserved", frames).put("maxObserverGapNs", maxGap)
                .put("initialRound", round).put("playerCountry", country).put("error", error)
                .put("ordinaryTiming", !fastDisplay && shortenedAnimations == 0 && shortenedAiDelays == 0)
                .put("phaseDurationsNs", new JSONObject(durations));
            if (finished != 0) result.put("wallNs", finished - start).put("transitions", transitions);
            return result;
        }
    }

    private static Field accessible(Object target, String name) throws Exception {
        Field value = target.getClass().getDeclaredField(name);
        value.setAccessible(true);
        return value;
    }
    private static Object field(Object target, String name) throws Exception {
        Field value = target.getClass().getDeclaredField(name);
        value.setAccessible(true);
        return value.get(target);
    }
    private void configureTiming(boolean enabled) throws Exception {
        Throwable[] failure = {null};
        runOnMainSync(() -> {
            try {
                if (timingPump != null) timingHandler.removeCallbacks(timingPump);
                fastDisplay = enabled;
                if (!enabled) return;
                // Requeue only callbacks the production activity already scheduled.
                // Their normal guards, rendering, persistence and AI submission remain intact.
                Handler handler = (Handler)field(activity, "handler");
                Runnable animation = (Runnable)field(field(activity, "map"), "presentationFinished");
                Runnable aiDelay = (Runnable)field(activity, "aiStep");
                timingHandler = handler;
                timingPump = new Runnable() {
                    @Override public void run() {
                        if (!fastDisplay) return;
                        if (handler.hasCallbacks(animation)) {
                            handler.removeCallbacks(animation);
                            handler.post(animation);
                            ++shortenedAnimations;
                        }
                        if (handler.hasCallbacks(aiDelay)) {
                            handler.removeCallbacks(aiDelay);
                            handler.post(aiDelay);
                            ++shortenedAiDelays;
                        }
                        handler.postDelayed(this, 4);
                    }
                };
                handler.post(timingPump);
            } catch (Throwable error) { failure[0] = error; }
        });
        if (failure[0] != null) throw new IOException("Cannot configure test display timing", failure[0]);
    }
    private JSONObject state() throws Exception {
        JSONObject result = new JSONObject();
        Throwable[] failure = {null};
        runOnMainSync(() -> {
            try {
                JSONObject source = (JSONObject)field(activity, "snapshot");
                for (String key : new String[]{"slot", "round", "countryId", "country", "ai", "prompt",
                        "ended", "selected", "money", "industry", "food", "moves", "targets", "cards",
                        "tavern", "eliminationPending", "campaignResult", "conquestResult", "battleShop", "headquarters", "notice"})
                    if (source.has(key)) result.put(key, source.get(key));
                for (String key : new String[]{"busy", "visible", "starting", "aiPaused", "dialogShowing"})
                    result.put(key, field(activity, key));
                Object map = field(activity, "map");
                result.put("artFailure", field(map, "artFailure"));
                Method presenting = map.getClass().getDeclaredMethod("presenting");
                presenting.setAccessible(true);
                result.put("presenting", presenting.invoke(map));
                View view = (View)map;
                float radius = (Float)field(map, "radius");
                android.animation.ValueAnimator camera =
                    (android.animation.ValueAnimator)field(map, "cameraAnimation");
                result.put("camera", new JSONObject()
                    .put("x", (view.getWidth() / 2f - (Float)field(map, "offsetX")) * 36 / radius)
                    .put("y", (view.getHeight() / 2f - (Float)field(map, "offsetY")) * 36 / radius)
                    .put("scale", radius / 36).put("moving", camera != null && camera.isRunning()));
                Object presentation = field(map, "actionPresentation");
                if (presentation != null)
                    result.put("actionView", new JSONObject().put("sequence", field(presentation, "sequence"))
                        .put("source", field(presentation, "source")).put("target", field(presentation, "target"))
                        .put("startsInMs", (Long)field(presentation, "started") - SystemClock.uptimeMillis()));
                result.put("fastDisplay", fastDisplay);
                result.put("shortenedAnimations", shortenedAnimations);
                result.put("shortenedAiDelays", shortenedAiDelays);
            } catch (Throwable e) { failure[0] = e; }
        });
        if (failure[0] != null) throw new IOException("Cannot read display state", failure[0]);
        return result;
    }
    private void collect(AccessibilityNodeInfo node, List<AccessibilityNodeInfo> nodes) {
        if (node == null) return;
        nodes.add(node);
        for (int i = 0; i < node.getChildCount(); i++) collect(node.getChild(i), nodes);
    }
    private static String label(AccessibilityNodeInfo node) {
        CharSequence text = node.getContentDescription();
        if (text == null || text.length() == 0) text = node.getText();
        return text == null ? "" : text.toString();
    }
    private static JSONObject describe(AccessibilityNodeInfo node) throws Exception {
        Rect bounds = new Rect();
        node.getBoundsInScreen(bounds);
        return new JSONObject().put("label", label(node)).put("enabled", node.isEnabled())
            .put("clickable", node.isClickable()).put("visible", node.isVisibleToUser())
            .put("selected", node.isSelected()).put("package", node.getPackageName())
            .put("bounds", new JSONArray(new int[]{bounds.left, bounds.top, bounds.right, bounds.bottom}));
    }
    private JSONObject execute(JSONObject command) throws Exception {
        String op = command.getString("op");
        JSONObject result = new JSONObject();
        if (op.equals("timing")) {
            configureTiming(command.getBoolean("fastDisplay"));
            return result.put("state", state());
        }
        if (op.equals("state")) return result.put("state", state());
        if (op.equals("round-report")) {
            Throwable[] failure = {null};
            runOnMainSync(() -> {
                try {
                    if (roundMeasurement == null) throw new IOException("No measured click in this session");
                    result.put("measurement", roundMeasurement.report());
                } catch (Throwable e) { failure[0] = e; }
            });
            if (failure[0] != null) throw new IOException("Cannot read round measurement", failure[0]);
            return result;
        }
        if (op.equals("screenshot")) {
            String name = command.getString("name");
            if (!name.matches("[a-zA-Z0-9_-]+")) throw new IOException("Invalid screenshot name");
            Bitmap bitmap = getUiAutomation().takeScreenshot();
            if (bitmap == null) throw new IOException("Screenshot unavailable");
            try (FileOutputStream out = new FileOutputStream(new File(directory, name + ".png"))) {
                if (!bitmap.compress(Bitmap.CompressFormat.PNG, 100, out)) throw new IOException("Screenshot failed");
            } finally { bitmap.recycle(); }
            return result.put("screenshot", name + ".png").put("state", state());
        }
        getUiAutomation().clearCache();
        List<AccessibilityNodeInfo> nodes = new ArrayList<>();
        AccessibilityNodeInfo root = getUiAutomation().getRootInActiveWindow();
        if (op.equals("click") && root != null) {
            nodes.add(root);
            // Query the provider directly instead of round-tripping every map tile through Binder.
            for (AccessibilityNodeInfo node : root.findAccessibilityNodeInfosByText(command.getString("label")))
                if (!node.equals(root)) nodes.add(node);
        } else collect(root, nodes);
        try {
            if (nodes.isEmpty()) throw new IOException("No active accessibility window");
            if (!getTargetContext().getPackageName().contentEquals(nodes.get(0).getPackageName()))
                throw new IOException("Unexpected foreground package: " + nodes.get(0).getPackageName());
            if (op.equals("dump")) {
                JSONArray rows = new JSONArray();
                for (AccessibilityNodeInfo node : nodes)
                    if (!label(node).isEmpty()) rows.put(describe(node));
                return result.put("nodes", rows).put("state", state());
            }
            if (op.equals("click")) {
                String text = command.getString("label");
                boolean prefix = command.optBoolean("prefix");
                List<AccessibilityNodeInfo> matches = new ArrayList<>();
                for (AccessibilityNodeInfo node : nodes)
                    if (node.isVisibleToUser() && (prefix ? label(node).startsWith(text) : label(node).equals(text)))
                        matches.add(node);
                if (matches.size() != 1) throw new IOException("Expected one visible node: " + text + "; found " + matches.size());
                AccessibilityNodeInfo node = matches.get(0);
                if (!node.isEnabled() || !node.isClickable()) throw new IOException("Control disabled: " + text);
                result.put("clicked", describe(node));
                if (command.optBoolean("measureRound")) {
                    if (!text.equals("结束回合") || prefix)
                        throw new IOException("Only an exact end-turn control can start measurement");
                    Throwable[] failure = {null};
                    runOnMainSync(() -> {
                        try {
                            if (roundMeasurement != null)
                                throw new IOException("A session can measure only one round");
                            roundMeasurement = new RoundMeasurement();
                        } catch (Throwable e) { failure[0] = e; }
                    });
                    if (failure[0] != null) throw new IOException("Cannot start round measurement", failure[0]);
                    roundMeasurement.start = SystemClock.elapsedRealtimeNanos();
                }
                if (!node.performAction(AccessibilityNodeInfo.ACTION_CLICK)) throw new IOException("Click rejected: " + text);
                if (command.optBoolean("measureRound"))
                    runOnMainSync(() -> Choreographer.getInstance().postFrameCallback(roundMeasurement));
                return result;
            }
            if (op.equals("swipe")) {
                AccessibilityNodeInfo map = null;
                for (AccessibilityNodeInfo node : nodes) if (label(node).equals("战场地图")) map = node;
                if (map == null) throw new IOException("Visible map required for panning");
                Rect bounds = new Rect(); map.getBoundsInScreen(bounds);
                float x = bounds.exactCenterX(), y = bounds.exactCenterY();
                float dx = (float)command.getDouble("dx"), dy = (float)command.getDouble("dy");
                float endX = Math.max(bounds.left + 24, Math.min(bounds.right - 24, x + dx));
                float endY = Math.max(bounds.top + 40, Math.min(bounds.bottom - 60, y + dy));
                long start = SystemClock.uptimeMillis();
                for (int i = 0; i <= 12; ++i) {
                    int action = i == 0 ? MotionEvent.ACTION_DOWN : i == 12 ? MotionEvent.ACTION_UP : MotionEvent.ACTION_MOVE;
                    MotionEvent event = MotionEvent.obtain(start, SystemClock.uptimeMillis(), action,
                        x + (endX - x) * i / 12, y + (endY - y) * i / 12, 0);
                    event.setSource(InputDevice.SOURCE_TOUCHSCREEN);
                    try { if (!getUiAutomation().injectInputEvent(event, true)) throw new IOException("Swipe rejected"); }
                    finally { event.recycle(); }
                    SystemClock.sleep(20);
                }
                return result.put("map", describe(map));
            }
            throw new IOException("Unknown UI operation: " + op);
        } finally { for (AccessibilityNodeInfo node : nodes) node.recycle(); }
    }
    @Override public void onCreate(Bundle arguments) {
        super.onCreate(arguments);
        fastDisplay = arguments != null && Boolean.parseBoolean(arguments.getString("fastDisplay", "false"));
        start();
    }
    @Override public void onStart() {
        Bundle result = new Bundle();
        try {
            String pkg = getTargetContext().getPackageName();
            if (!pkg.equals("org.ew4.rebuild.aiperf68")) throw new IOException("Only the isolated QA package is allowed");
            directory = getTargetContext().getFilesDir();
            File request = new File(directory, "ui-request.json"), response = new File(directory, "ui-response.json");
            // A cold restart must never replay the preceding session's last click or stop request.
            long lastId = request.isFile()
                ? new JSONObject(new String(Files.readAllBytes(request.toPath()), "UTF-8")).getLong("id") : -1;
            activity = startActivitySync(new Intent().setClassName(pkg, "org.ew4.rebuild.MainActivity")
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
            long attachDeadline = SystemClock.uptimeMillis() + 15000;
            boolean attached = false;
            while (SystemClock.uptimeMillis() < attachDeadline) {
                getUiAutomation().clearCache();
                AccessibilityNodeInfo root = getUiAutomation().getRootInActiveWindow();
                if (root != null) {
                    attached = pkg.contentEquals(root.getPackageName());
                    root.recycle();
                    if (attached) break;
                }
                SystemClock.sleep(50);
            }
            if (!attached) throw new IOException("Target accessibility window did not attach");
            configureTiming(fastDisplay);
            Bundle ready = new Bundle();
            ready.putString("ui_driver_ready", "pid=" + android.os.Process.myPid() + "; fastDisplay=" + fastDisplay);
            sendStatus(0, ready);
            long lastRequest = SystemClock.uptimeMillis();
            while (SystemClock.uptimeMillis() - lastRequest < 20 * 60 * 1000) {
                if (!request.isFile()) { SystemClock.sleep(50); continue; }
                JSONObject command = new JSONObject(new String(Files.readAllBytes(request.toPath()), "UTF-8"));
                long id = command.getLong("id");
                if (id == lastId) { SystemClock.sleep(50); continue; }
                lastId = id; lastRequest = SystemClock.uptimeMillis();
                JSONObject reply;
                try { reply = command.getString("op").equals("stop") ? new JSONObject().put("stopped", true) : execute(command); }
                catch (Throwable e) { reply = new JSONObject().put("error", android.util.Log.getStackTraceString(e)); }
                reply.put("id", id);
                File temporary = new File(directory, "ui-response.tmp");
                Files.write(temporary.toPath(), reply.toString().getBytes("UTF-8"));
                Files.move(temporary.toPath(), response.toPath(), StandardCopyOption.REPLACE_EXISTING);
                if (command.getString("op").equals("stop")) {
                    runOnMainSync(() -> {
                        if (roundMeasurement != null && roundMeasurement.finished == 0) {
                            Choreographer.getInstance().removeFrameCallback(roundMeasurement);
                            roundMeasurement.error = "Stopped before measured round completed";
                            roundMeasurement.finished = SystemClock.elapsedRealtimeNanos();
                        }
                    });
                    configureTiming(false);
                    result.putLong("shortenedAnimations", shortenedAnimations);
                    result.putLong("shortenedAiDelays", shortenedAiDelays);
                    result.putString("result", "UI driver stopped; inspect accepted inputs and game outcomes separately");
                    finish(Activity.RESULT_OK, result); return;
                }
            }
            throw new IOException("UI driver idle timeout; no playthrough completion implied");
        } catch (Throwable e) {
            result.putString("error", android.util.Log.getStackTraceString(e));
            try { configureTiming(false); }
            catch (Throwable stopError) { result.putString("timing_stop_error", android.util.Log.getStackTraceString(stopError)); }
            finish(Activity.RESULT_CANCELED, result);
        }
    }
}
