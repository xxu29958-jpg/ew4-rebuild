package org.ew4.rebuild;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.res.AssetManager;
import android.graphics.*;
import android.os.*;
import android.view.*;
import android.view.accessibility.*;
import android.widget.*;
import java.util.*;
import java.util.concurrent.*;
import org.json.*;

public final class MainActivity extends Activity {
    private WorldConquestMenu worldMenu;
    private WorldConquestMenu theaterMenu;
    private WorldConquestMenu menuForSession(String session) {
        return session.startsWith(WorldConquestMenu.THEATER + "-") ? theaterMenu : worldMenu;
    }
    static boolean hasGlobalExpansion(android.content.Context context) {
        try (java.io.InputStream ignored = context.getAssets().open("global/opening.json")) {
            return true;
        } catch (java.io.IOException missing) {
            return false;
        }
    }
    static String lastWorldSlot(android.content.Context context) {
        while (!(context instanceof Activity) && context instanceof android.content.ContextWrapper)
            context = ((android.content.ContextWrapper)context).getBaseContext();
        if (!(context instanceof Activity)) return "";
        Activity activity = (Activity)context;
        String recent = activity.getPreferences(0).getString("lastSlot", "");
        if (!WorldConquestMenu.isWorld(recent) || !hasGlobalExpansion(context)) return "";
        return new java.io.File(context.getFilesDir(), "independent-saves/" + recent).isDirectory() ? recent : "";
    }
    static { System.loadLibrary("ew4_android"); }
    private static native String nativeInitialize(AssetManager assets, String files);
    private static native String nativeCountries(String file);
    private static native String nativeStartMode(String file, int player, boolean development, boolean domination);
    private static String nativeStart(String file, int player, boolean development) {
        return nativeStartMode(file, player, development, false);
    }
    private static native String nativeResume(String slot);
    private static native String nativeSavedGames(int mode);
    private static native String nativeSaveBattle(int index, long expectedGeneration);
    private static native String nativeCaptureViewport(long scene, float x, float y, float scale);
    private static native String nativeBattleAction(int action, int value, int left, int top, int right, int bottom, int focus);
    private static String nativeAction(int action, int value) {
        return nativeBattleAction(action,value,0,0,-1,-1,-1);
    }
    private static native String nativeTutorial(String event, String target, int value);
    private static native String nativeAcademy(int group, int slot, int id, int currency);
    // Owner-approved offline grants; this is not a payment callback.
    private static native String nativeGrantProduct(int product);
    private static native String nativePromotion(int id, int kind);
    private static native String nativeRegroup(int id, int donor, boolean atHome);
    private static native String nativeSnapshot();
    private static native String nativeDisplaySnapshot(long previousRevision);
    private final DisplaySnapshot displaySnapshot = new DisplaySnapshot();
    private static native String nativeItem(int action, int a, int b);
    private static native String nativeBattleShop(int tile, int offer, int item, boolean selling);
    private static native String nativeConquest(int action, int value);
    private static native String nativeCampaignComplete();
    private static final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final Handler handler = new Handler(Looper.getMainLooper());
    private JSONObject snapshot = new JSONObject();
    private JSONArray scenarios = new JSONArray();
    private JSONObject labels = new JSONObject();
    private TextView status, detail;
    private MapView map;
    private BattleHud hud;
    private BattleAudio audio;
    private GameOptions options, displayedOptions;
    private OptionsMenu optionsMenu;
    private String optionsLoadError = "";
    private String artworkNotice = "";
    private ScenarioMenu homeMenu;
    private TechnologyMenu technologyMenu;
    private static native String nativeTechnology(int line, int type);
    private PromotionMenu promotionMenu;
    private AcademyMenu academyMenu;
    private HeadquartersMenu headquartersMenu;
    private BattlePurchaseMenu purchaseMenu;
    private BattleItemMenu itemMenu;
    private BattleInspection inspectionMenu;
    private HeadquartersMenu commanderInspection;
    private CompletionMenu completionMenu;
    private SaveMenu saveMenu;
    private OutcomePresentation outcomePresentation;
    private BattleMessage battleMessage;
    private TutorialOverlay tutorialOverlay;
    private String pendingTutorial;
    private int pendingTutorialRow, tutorialFocusSequence = -1;
    private boolean tutorialGestureAllowed, tutorialExitQueued;
    private boolean starting = true;
    private boolean busy, visible, dialogShowing, aiPaused;
    private String lastSlot = "";
    private String shownResult = "";
    private String shownOutcomeTalk = "";
    private String shownVictory = "";
    private volatile String lifecycleSaveError = "";
    private boolean fastEnemyTurn;
    private final Runnable aiStep = () -> {
        if (visible && !busy && !map.presenting() && !aiPaused &&
            (snapshot.optBoolean("ai") || snapshot.optBoolean("eliminationPending")) &&
            snapshot.optInt("prompt") == 0) {
            final int aiPolicy = options.enhancedAi ? 1 : 0;
            final int action = fastEnemyTurn ? 14 : 5;
            if (action == 5 && WorldConquestMenu.isWorld(snapshot.optString("session")) && map.getWidth() > 0) {
                // Keep the player's camera fixed as the observation area, even while an animation pans away.
                final float x = map.aiViewSaved ? map.playerViewX : map.offsetX;
                final float y = map.aiViewSaved ? map.playerViewY : map.offsetY;
                final float zoom = (map.aiViewSaved ? map.playerViewRadius : map.radius) / 36f;
                final int left = (int)Math.floor(-x/zoom)-32, top = (int)Math.floor(-y/zoom)-36;
                final int right = (int)Math.ceil((map.getWidth()-x)/zoom)+32;
                final int bottom = (int)Math.ceil((map.getHeight()-y)/zoom)+36;
                final int focus = getPreferences(0).getInt("priority:" + lastSlot,-1);
                submit(() -> nativeBattleAction(action,aiPolicy,left,top,right,bottom,focus),true);
            } else {
                submit(() -> nativeAction(action,aiPolicy),true);
            }
        }
    };
    private interface NativeCall {
        String run();
    }

    @Override
    public void onCreate(Bundle saved) {
        super.onCreate(saved);
        setVolumeControlStream(android.media.AudioManager.STREAM_MUSIC);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(Color.rgb(29, 38, 41));
        status = text(14, Color.WHITE);
        detail = text(12, Color.WHITE);
        // Status strings remain available to menus and accessibility; the battle uses original HUD artwork.
        map = new MapView(this);
        root.addView(map, new FrameLayout.LayoutParams(-1, -1));
        setContentView(root);
        hideSystemBars();
        if (Build.VERSION.SDK_INT >= 33)
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                android.window.OnBackInvokedDispatcher.PRIORITY_DEFAULT, this::showBattleMenu);
        lastSlot = getPreferences(0).getString("lastSlot", "");
        try {
            scenarios = new JSONArray(readTextAsset("scenarios.json"));
            labels = new JSONObject(readTextAsset("ui-labels.json"));
            map.art = new BattlefieldArt(this);
            if (hasGlobalExpansion(this)) {
                worldMenu = loadWorldMenu(WorldConquestMenu.SCENARIO, "global");
                theaterMenu = loadWorldMenu(WorldConquestMenu.THEATER, "theater");
            }
            boolean originalTheme = getIntent().getBooleanExtra("original_art", getPreferences(0).getBoolean("originalArt", false));
            if (originalTheme && !map.art.hasOriginalArt()) {
                originalTheme = false;
                getPreferences(0).edit().putBoolean("originalArt", false).apply();
                artworkNotice = "当前安装包未包含原创主题，已使用经典主题。";
                android.util.Log.w("EW4OriginalArt", artworkNotice);
            }
            map.art.useOriginalArt(originalTheme);
            hud = new BattleHud(this, map.art, this::hudAction);
            FrameLayout.LayoutParams hudBounds=new FrameLayout.LayoutParams(-1,-1);
            // Shell accessibility uses the non-immersive display width on legacy Android.
            // Reserve the system rail before attaching the HUD, even when decor consumes all insets.
            int legacyRail=legacyHudRail();
            hudBounds.rightMargin=legacyRail;
            root.addView(hud,hudBounds);
            root.setOnApplyWindowInsetsListener((view,insets)->{
                int left=0,top=0,right=0,bottom=0;
                if(Build.VERSION.SDK_INT>=28 && insets.getDisplayCutout()!=null){
                    DisplayCutout cut=insets.getDisplayCutout();
                    left=cut.getSafeInsetLeft();right=cut.getSafeInsetRight();
                    top=cut.getSafeInsetTop();bottom=cut.getSafeInsetBottom();
                }
                // A three-button navigation strip can still clip touch exploration in immersive mode.
                if (Build.VERSION.SDK_INT >= 30) {
                    // Decor can consume the dispatched insets even while the accessibility window
                    // still ends at the navigation strip. Read unconsumed window metrics.
                    Insets navigation = getWindowManager().getCurrentWindowMetrics().getWindowInsets()
                        .getInsetsIgnoringVisibility(WindowInsets.Type.navigationBars());
                    left = Math.max(left, navigation.left);
                    right = Math.max(right, navigation.right);
                    bottom = Math.max(bottom, navigation.bottom);
                } else {
                    left = Math.max(left, insets.getStableInsetLeft());
                    right = Math.max(right, insets.getStableInsetRight());
                    bottom = Math.max(bottom, insets.getStableInsetBottom());
                }
                if (Build.VERSION.SDK_INT <= 30 && getResources().getConfiguration().orientation ==
                    android.content.res.Configuration.ORIENTATION_LANDSCAPE) {
                    // UiAutomator on Android 11 clips its accessible screen to Display.getSize()
                    // even for a full-width immersive window. Keep the HUD inside that viewport.
                    Point usable = new Point();
                    getWindowManager().getDefaultDisplay().getSize(usable);
                    Point physical = new Point();
                    getWindowManager().getDefaultDisplay().getRealSize(physical);
                    int strip = Math.max(legacyRail,physical.x-usable.x);
                    right=Math.max(right,strip);
                    if (getWindowManager().getDefaultDisplay().getRotation()==Surface.ROTATION_270)
                        left=Math.max(left,strip);
                }
                if(Build.VERSION.SDK_INT>=31){
                    for(int pos=0;pos<4;pos++){
                        RoundedCorner corner=insets.getRoundedCorner(pos);
                        if(corner==null)continue;
                        int margin=(int)Math.ceil(corner.getRadius()*.30);
                        if(pos==0||pos==3)left=Math.max(left,margin);else right=Math.max(right,margin);
                        if(pos<2)top=Math.max(top,margin);else bottom=Math.max(bottom,margin);
                    }
                }
                FrameLayout.LayoutParams lp=(FrameLayout.LayoutParams)hud.getLayoutParams();
                if(lp.leftMargin!=left||lp.topMargin!=top||lp.rightMargin!=right||lp.bottomMargin!=bottom){
                    lp.setMargins(left,top,right,bottom);hud.setLayoutParams(lp);
                }
                return insets;
            });
            root.requestApplyInsets();
            tutorialOverlay = new TutorialOverlay(this, map.art, true);
            root.addView(tutorialOverlay, new FrameLayout.LayoutParams(-1, -1));
            hud.update(snapshot, null, false);
            options = map.art.defaultOptions();
            try {
                options = GameOptions.load(getFilesDir(), options);
            } catch (Exception failure) {
                optionsLoadError = "读取设置失败，原文件已保留：" + failure.getMessage();
                error(optionsLoadError);
            }
            displayedOptions = options;
            audio = new BattleAudio(this, map.art.soundFiles());
            audio.volumes(options.music, options.sound);
        } catch (Exception e) {
            error(e.getMessage());
        }
        aiPaused = true;
        submit(() -> nativeInitialize(getAssets(), getFilesDir().getAbsolutePath()), false, () -> {
            starting = false;
            if (!openDevelopmentPreview(getIntent()) && !openLocalChallenge()) showMainMenu();
            if (!artworkNotice.isEmpty())
                error(artworkNotice);
        });
    }

    // Only the isolated development package carries a local starting position.
    // The native two-slot reader validates the full snapshot before play.
    private boolean openLocalChallenge() {
        if (!"org.ew4.rebuild.art.candidate1805".equals(getPackageName())) return false;
        final String slot = "world1805-theater.btl-1805";
        // The startup snapshot can show headquarters and update the transient
        // lastSlot to @career. Only the persisted choice identifies a prior game.
        final String recent = getPreferences(0).getString("lastSlot", "");
        if (!recent.isEmpty() && !recent.equals(slot)) return false;
        final java.io.File dir = new java.io.File(getFilesDir(), "independent-saves/" + slot);
        final java.io.File first = new java.io.File(dir, "slot-a.ew4save");
        final java.io.File second = new java.io.File(dir, "slot-b.ew4save");
        if (!first.exists() && !second.exists()) {
            if (!recent.isEmpty()) return false;
            final String[] existing = dir.list();
            if (dir.exists() && (existing == null || existing.length != 0)) return false;
            try (java.io.InputStream input = getAssets().open("challenge.ew4save")) {
                java.nio.file.Files.createDirectories(dir.toPath());
                java.io.File temp = java.io.File.createTempFile("challenge-", ".tmp", dir);
                try {
                    try (java.io.FileOutputStream stream = new java.io.FileOutputStream(temp)) {
                        byte[] buffer = new byte[32768];
                        int n;
                        while ((n = input.read(buffer)) > 0) stream.write(buffer, 0, n);
                        stream.getFD().sync();
                    }
                    java.nio.file.Files.move(temp.toPath(), first.toPath());
                } finally {
                    java.nio.file.Files.deleteIfExists(temp.toPath());
                }
            } catch (java.io.IOException failure) {
                android.util.Log.w("EW4Challenge", "Local challenge unavailable", failure);
                return false;
            }
        }
        resumeBattle(slot, () -> android.util.Log.i("EW4Challenge", "ready " + slot));
        return true;
    }

    @Override protected void onNewIntent(android.content.Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        if (!starting) openDevelopmentPreview(intent);
    }

    /** The shell must stage a slot in app-private storage using run-as on a development build. */
    private boolean openDevelopmentPreview(android.content.Intent intent) {
        if (!"org.ew4.rebuild.PREVIEW".equals(intent.getAction()) ||
            (getApplicationInfo().flags & android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE)==0) return false;
        java.io.File request=new java.io.File(getCacheDir(),"world-preview.slot");
        if (!request.isFile()) return false;
        try {
            String slot;
            try (java.io.BufferedReader reader=new java.io.BufferedReader(new java.io.FileReader(request))) {
                slot=reader.readLine();
            }
            if (!request.delete() || slot==null || !slot.matches("world1805-(?:v3|theater)\\.btl-[0-9]{1,20}") ||
                !new java.io.File(getFilesDir(),"independent-saves/"+slot).isDirectory())
                throw new java.io.IOException("Invalid development preview slot");
            resumeBattle(slot,() -> map.postOnAnimation(() ->
                android.util.Log.i("EW4Preview","ready "+slot)));
        } catch (java.io.IOException failure) {
            android.util.Log.e("EW4Preview","Could not open development preview",failure);
            error(failure.getMessage());
        }
        return true;
    }
    private WorldConquestMenu loadWorldMenu(String scenario, String directory) throws Exception {
        return new WorldConquestMenu(this, scenario, new JSONArray(readTextAsset(directory+"/opening.json")),
                new JSONObject(readTextAsset(directory+"/operations/index.json")), map.art.campaignPrint);
    }

    private String readTextAsset(String name) throws java.io.IOException {
        try (java.io.InputStream input = getAssets().open(name);
             java.io.ByteArrayOutputStream output = new java.io.ByteArrayOutputStream()) {
            byte[] buffer = new byte[8192];
            int count;
            while ((count = input.read(buffer)) != -1)
                output.write(buffer, 0, count);
            byte[] bytes = output.toByteArray();
            return new String(bytes, java.nio.charset.StandardCharsets.UTF_8);
        }
    }
    private String label(String group, String key, String fallback) {
        JSONObject values = labels.optJSONObject(group);
        return values == null ? fallback : values.optString(key, fallback);
    }
    private int dp(float n) { return Math.round(n * getResources().getDisplayMetrics().density); }
    private void chooseDevelopment(JSONArray routes) {
        String[] effects = {"首级开放城市征轻骑，逐级提升新兵经验","制造军械节省工业，新建要塞经验提高",
            "提高新舰经验和配发速度，逐级为陆军配船","每回合增收 10 金、6 工业、6 粮"};
        GameDialog.development(this,map.art,tutorialScale(),routes,effects,index -> {
            JSONArray route=routes.optJSONArray(index);
            if (route.optInt(2)==0) {
                GameDialog.message(this,map.art,tutorialScale(),"国家发展",
                    "当前无法投资。请检查国库余额、所在城市及路线等级。","返回",null,null);
                return;
            }
            submit(() -> nativeAction(15,route.optInt(0)),false,null);
        });
    }
    private void hideSystemBars() {
        if (Build.VERSION.SDK_INT >= 30 && getWindow().getInsetsController() != null) {
            getWindow().getInsetsController().hide(WindowInsets.Type.systemBars());
            getWindow().getInsetsController().setSystemBarsBehavior(
                WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        } else {
            getWindow().getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN |
                View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN |
                View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
        }
    }
    @Override
    public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus)
            hideSystemBars();
    }
    @Override
    public void onBackPressed() {
        showBattleMenu();
    }

    JSONObject tutorialState() { return snapshot.optJSONObject("tutorial"); }
    float tutorialScale() { return Math.min(map.getWidth() / 480f, map.getHeight() / 320f); }

    // A matching UI operation and the script acknowledgement share one native
    // queue task. Failed purchases cannot advance the guide past their result.
    void guided(String target, int row, Runnable action) {
        if (busy || map.presenting())
            return;
        JSONObject guide = tutorialState();
        if (guide == null) {
            action.run();
            return;
        }
        String wait = guide.optString("wait");
        if (wait.equals("wait touch")) {
            tutorialTouch();
            return;
        }
        boolean accepted = target.equals("area")
                               ? wait.equals("wait area") && guide.optInt("id") == row
                               : wait.equals("wait ui") && target.equals(guide.optString("target")) &&
                                     row == guide.optInt("row", -1);
        if (!accepted)
            return;
        pendingTutorial = target;
        pendingTutorialRow = row;
        action.run();
        // Presentation-only actions (open, select, close) also acknowledge on C++.
        if (pendingTutorial != null)
            submit(() -> "", false);
    }
    void tutorialTouch() {
        JSONObject guide = tutorialState();
        if (!busy && !map.presenting() && guide != null && guide.optString("wait").equals("wait touch"))
            submit(() -> nativeTutorial("touch", "", -1), false);
    }
    void attachTutorial(android.app.Dialog dialog) {
        if (tutorialState() == null)
            return;
        FrameLayout decor = (FrameLayout)dialog.getWindow().getDecorView();
        decor.addView(new TutorialOverlay(this, map.art, false), new FrameLayout.LayoutParams(-1, -1));
    }
    private void exitTutorial() {
        if (busy || tutorialState() == null)
            return;
        if (purchaseMenu != null)
            purchaseMenu.dismiss();
        if (itemMenu != null)
            itemMenu.dismiss();
        if (headquartersMenu != null)
            headquartersMenu.dismiss();
        submit(() -> nativeTutorial("exit", "", -1), false, () -> {
            tutorialExitQueued = false;
            tutorialFocusSequence = -1;
            if (tutorialOverlay != null)
                tutorialOverlay.invalidate();
            showMainMenu();
        });
    }
    private void refreshTutorial() {
        JSONObject guide = tutorialState();
        if (tutorialOverlay != null)
            tutorialOverlay.invalidate();
        if (guide == null) {
            tutorialFocusSequence = -1;
            return;
        }
        int sequence = guide.optInt("focusSequence");
        if (sequence != tutorialFocusSequence && guide.optInt("focus", -1) >= 0) {
            tutorialFocusSequence = sequence;
            final int tile = guide.optInt("focus");
            map.post(() -> {
                if (tutorialState() == null)
                    return;
                if (map.cameraAnimation != null)
                    map.cameraAnimation.cancel();
                map.needsInitialView = false;
                map.radius = 36 * tutorialScale();
                map.offsetX = map.getWidth() / 2f - BattlefieldArt.worldX(tile, map.width) * map.radius / 36;
                map.offsetY = map.getHeight() / 2f - BattlefieldArt.worldY(tile, map.width) * map.radius / 36;
                map.invalidate();
            });
        }
        if (guide.optBoolean("finished") && !tutorialExitQueued) {
            tutorialExitQueued = true;
            handler.post(this::exitTutorial);
        } else if (guide.optString("wait").equals("wait action") && !map.presenting() && !dialogShowing) {
            final int cursor = guide.optInt("cursor");
            handler.post(() -> {
                JSONObject current = tutorialState();
                if (!busy && visible && !dialogShowing && !map.presenting() && current != null &&
                    current.optInt("cursor") == cursor)
                    submit(() -> nativeTutorial("ready", "", -1), false);
            });
        }
    }
    static RectF screenBounds(View view) {
        if (view == null || view.getVisibility() != View.VISIBLE || view.getWidth() == 0)
            return null;
        int[] p = new int[2];
        view.getLocationOnScreen(p);
        return new RectF(p[0], p[1], p[0] + view.getWidth(), p[1] + view.getHeight());
    }
    RectF tutorialBounds(String target, int row) {
        if (target.equals("area")) {
            int[] p = new int[2];
            map.getLocationOnScreen(p);
            float x = map.x(row) + p[0], y = map.y(row) + p[1], r = map.radius * .8f;
            return new RectF(x - r, y - r, x + r, y + r);
        }
        for (android.app.Dialog dialog :
             new android.app.Dialog[] {itemMenu, purchaseMenu, headquartersMenu}) {
            if (dialog != null && dialog.isShowing()) {
                View view =
                    dialog.getWindow().getDecorView().findViewWithTag("tutorial:" + target + ":" + row);
                if (view != null)
                    return screenBounds(view);
            }
        }
        return hud == null ? null : hud.tutorialBounds(target);
    }
    RectF tutorialHighlight(JSONObject mark) {
        String target = mark.optString("target");
        if (target.isEmpty()) {
            int id = mark.optInt("id");
            int[] p = new int[2];
            map.getLocationOnScreen(p);
            float scale = map.radius / 36;
            float x = p[0] + map.x(id) + mark.optInt("x") * scale;
            float y = p[1] + map.y(id) + mark.optInt("y") * scale;
            return new RectF(x, y, x + mark.optInt("w") * scale, y + mark.optInt("h") * scale);
        }
        RectF bounds = tutorialBounds(target, mark.optInt("row", -1));
        if (bounds != null) {
            // The old close/confirm widgets include transparent padding; our
            // actual buttons already use the visible sprite bounds.
            if (!target.startsWith("winbtn_")) {
                bounds.right += mark.optInt("w") * tutorialScale();
                bounds.bottom += mark.optInt("h") * tutorialScale();
            }
            bounds.offset(mark.optInt("x") * tutorialScale(), mark.optInt("y") * tutorialScale());
        }
        return bounds;
    }
    boolean tutorialIntercept(MotionEvent event) {
        JSONObject guide = tutorialState();
        if (guide == null || dialogShowing || homeMenu != null)
            return false;
        RectF pause = tutorialBounds("btn_pause", -1);
        if (pause != null && pause.contains(event.getRawX(), event.getRawY()))
            return false;
        if (busy || map.presenting())
            return true;
        String wait = guide.optString("wait");
        if (wait.equals("wait touch")) {
            if (event.getActionMasked() == MotionEvent.ACTION_UP)
                tutorialTouch();
            return true;
        }
        RectF target = wait.equals("wait area") ? tutorialBounds("area", guide.optInt("id"))
                       : wait.equals("wait ui")
                           ? tutorialBounds(guide.optString("target"), guide.optInt("row", -1))
                           : null;
        if (event.getActionMasked() == MotionEvent.ACTION_DOWN)
            tutorialGestureAllowed = target != null && target.contains(event.getRawX(), event.getRawY());
        return !tutorialGestureAllowed;
    }
    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        return tutorialIntercept(event) || super.dispatchTouchEvent(event);
    }

    private int readyCycleCursor = 0;

    private void hudAction(String action) {
        if (busy)
            return;
        String target = action.startsWith("confirm:") ? "btn_done"
                        : action.equals("结束回合")   ? "btn_next"
                                                      : "btn_" + action;
        if (!action.equals("pause")) {
            guided(target, -1, () -> performHudAction(action));
            return;
        }
        performHudAction(action);
    }
    private void performHudAction(String action) {
        if (action.equals("fastTurn")) {
            fastEnemyTurn = true;
            aiPaused = false;
            hud.setPaused(false);
            toolbar("结束回合");
        } else if (action.equals("supply")) {
            JSONObject supply = snapshot.optJSONObject("supply");
            if (supply == null) return;
            JSONArray orders = supply.optJSONArray("orders");
            String status = supply.optString("status");
            JSONArray development = supply.optJSONArray("development");
            int offset = development == null ? 0 : 1;
            if (orders.length() + offset == 0) {
                String message = status.isEmpty() ? "请在本国有生产能力的城市或港口制造军械，再从有可用库存的陆路或港口向匹配部队配发。" : status;
                GameDialog.message(this,map.art,tutorialScale(),"军需",message,"返回",null,null);
                return;
            }
            String[] choices = new String[orders.length()+offset];
            if (development != null) choices[0]="国家发展";
            for (int i=0;i<orders.length();i++) choices[i+offset]=orders.optJSONArray(i).optString(2);
            GameDialog.choices(this,map.art,tutorialScale(),status.isEmpty() ? "军需订单" : status,choices,index -> {
                if (development != null && index == 0) {
                    chooseDevelopment(development);
                    return;
                }
                JSONArray order=orders.optJSONArray(index-offset);
                submit(() -> nativeAction(order.optInt(0),order.optInt(1)),false,null);
            });
        } else if (action.equals("operations")) {
            try {
                WorldConquestMenu activeMap = menuForSession(snapshot.optString("session"));
                if (activeMap.liveAtlas == null)
                    activeMap.liveAtlas = new JSONObject(readTextAsset(activeMap.directory+"/operations/live.json"));
                new BattleAtlas(this,activeMap.directory,activeMap.liveAtlas,labels.getJSONObject("commanders"),map.tiles,map.playerCountry,map.playerGroup,
                    snapshot.optJSONArray("fronts"),map.areaNames,snapshot,map.art,tutorialScale(),map::focusTile, tile -> {
                        getPreferences(0).edit().putInt("priority:" + snapshot.optString("slot"), tile).apply();
                        renderAfterMessage();
                        if (tile >= 0) map.focusTile(tile);
                    });
            } catch(Exception failure){error("战区图无法打开："+failure.getMessage());}
        } else if (action.equals("pause"))
            showBattleMenu();
        else if (action.equals("undo"))
            submit(() -> nativeAction(8, 0), false);
        else if (action.equals("info"))
            showUnitInfo();
        else if (action.equals("general"))
            showHeadquarters();
        else if (action.equals("upgrade") || action.equals("training") || action.equals("ship"))
            hud.previewCard(action.equals("upgrade") ? 44 : action.equals("training") ? 45 : 46);
        else if (action.equals("repair"))
            submit(() -> nativeAction(17, snapshot.optInt("selected", -1)), false);
        else if (action.equals("toggleLens")) {
            map.toggleTacticalLens();
            if (hud != null) {
                hud.setLensActive(map.isTacticalLens());
                hud.update(snapshot, map.tiles.get(map.selected), busy);
            }
        } else if (action.equals("nextReady")) {
            JSONObject brief = snapshot.optJSONObject("advisorBrief");
            if (brief != null) {
                JSONArray list = brief.optJSONArray("readyTiles");
                if (list == null || list.length() == 0) list = brief.optJSONArray("repairTiles");
                if (list != null && list.length() > 0) {
                    int idx = Math.floorMod(readyCycleCursor, list.length());
                    int tid = list.optInt(idx, -1);
                    if (list.length() > 1 && tid == snapshot.optInt("selected", -1)) {
                        idx = Math.floorMod(readyCycleCursor + 1, list.length());
                        tid = list.optInt(idx, -1);
                    }
                    readyCycleCursor = idx + 1;
                    if (tid >= 0) {
                        final int targetTile = tid;
                        map.focusTile(targetTile);
                        submit(() -> nativeAction(1, targetTile), false);
                    }
                }
            }
        } else if (action.startsWith("confirm:")) {
            int card = Integer.parseInt(action.substring(8));
            submit(() -> nativeAction(4, card), false, () -> hud.clearPreview());
        }
        else if (action.equals("结束回合")) {
            fastEnemyTurn = false;
            aiPaused = false;
            if (hud != null)
                hud.setPaused(false);
            toolbar(action);
        } else if (action.equals("关卡") || action.equals("总部"))
            toolbar(action);
        else
            showActions(action);
    }

    private void showUnitInfo() {
        if (snapshot.has("unitInfo")) showInspection(false);
    }
    private void showInspection(boolean tavern) {
        try {
            if (inspectionMenu != null) inspectionMenu.dismiss();
            inspectionMenu = new BattleInspection(this, map.art, tutorialScale(), snapshot, tavern,
                id -> label("commanders", Integer.toString(id), "将领 " + id), this::inspectCommander,
                index -> submit(() -> nativeAction(6, index), false, () -> inspectionMenu.dismiss()));
            inspectionMenu.setOnDismissListener(d -> hideSystemBars());
            inspectionMenu.show();
        } catch (Exception e) { error("打开部队或酒馆信息失败：" + e.getMessage()); }
    }
    private void inspectCommander(JSONArray commander) {
        if (commanderInspection != null) commanderInspection.dismiss();
        commanderInspection = HeadquartersMenu.inspection(this, map.art, snapshot, tutorialScale(),
            id -> label("commanders", Integer.toString(id), "将领 " + id), commander);
        commanderInspection.setOnDismissListener(d -> hideSystemBars());
        commanderInspection.show();
    }

    private void showBattleMenu() {
        if (busy || dialogShowing || map.art == null)
            return;
        if (!snapshot.has("slot")) {
            showMainMenu();
            return;
        }
        boolean previousPause = aiPaused;
        aiPaused = true;
        map.removeCallbacks(aiStep);
        map.discardPresentation();
        if (hud != null)
            hud.setPaused(true);
        dialogShowing = true;
        android.app.Dialog dialog = new android.app.Dialog(this);
        dialog.requestWindowFeature(Window.FEATURE_NO_TITLE);
        float scale = Math.min(map.getWidth() / 480f, map.getHeight() / 320f);
        FrameLayout panel = new FrameLayout(this);
        View background = new View(this) {
            @Override
            protected void onDraw(Canvas canvas) {
                int saved = canvas.save();
                canvas.scale(scale, scale);
                try {
                    map.art.uiBox(canvas, "form_back.png", new RectF(0, 0, 186, 286), 18);
                    map.art.uiBox(canvas, "form_title.png", new RectF(0, 0, 186, 31), 12);
                    map.art.text(canvas, "font_text_3", "暂停", 75, 8, Color.WHITE);
                    map.art.text(canvas, "font_text_2", "第 " + snapshot.optInt("round") + " 回合", 64, 37,
                                 Color.DKGRAY);
                } catch (Exception failure) {
                    android.util.Log.e("EW4Hud", "Menu failed", failure);
                } finally {
                    canvas.restoreToCount(saved);
                }
            }
        };
        panel.addView(background, new FrameLayout.LayoutParams(-1, -1));
        boolean[] resumeOnClose = {true};
        String[] labels = tutorialState() == null
                              ? new String[] {"保存", "总部", "关卡", "设定", "视野", "继续"}
                              : new String[] {"退出教程", "设定", "继续"};
        for (int i = 0; i < labels.length; i++) {
            String label = labels[i];
            BattleHud.Icon button = new BattleHud.Icon(this, map.art, "btn_common_blue.png", label, label);
            FrameLayout.LayoutParams layout =
                new FrameLayout.LayoutParams(Math.round(100 * scale), Math.round(35 * scale));
            layout.leftMargin = Math.round(43 * scale);
            layout.topMargin = Math.round((50 + i * 38) * scale);
            button.setEnabled(!label.equals("保存") || snapshot.has("slot"));
            button.setOnClickListener(v -> {
                resumeOnClose[0] = WorldConquestMenu.isWorld(snapshot.optString("session")) &&
                        (label.equals("视野") || label.equals("保存"));
                dialog.dismiss();
                if (label.equals("继续")) {
                    aiPaused = false;
                    if (hud != null)
                        hud.setPaused(false);
                    scheduleAI();
                } else if (label.equals("保存")) {
                    if (WorldConquestMenu.isWorld(snapshot.optString("session"))) {
                        submit(() -> nativeAction(0, 0), false, () -> GameDialog.message(this, map.art,
                                tutorialScale(), "已保存", "从世界征服入口可以继续这盘棋。", "继续", null, null));
                    } else {
                        showSavedGames(snapshot.optInt("gameMode"), true);
                    }
                } else if (label.equals("退出教程")) {
                    exitTutorial();
                } else if (label.equals("设定")) {
                    showOptions(this::showBattleMenu);
                } else if (label.equals("视野")) {
                    ArrayList<String> options = new ArrayList<>(Arrays.asList("定位己方部队", "缩小", "放大"));
                    if (WorldConquestMenu.isWorld(snapshot.optString("session")))
                        Collections.addAll(options, "全球总览", "战区视角", "近景作战");
                    if (map.art.hasOriginalArt()) Collections.addAll(options, "使用原创主题", "使用经典主题");
                    if (WorldConquestMenu.isWorld(snapshot.optString("session"))) options.add("定位城市与港口");
                    GameDialog.choices(this, map.art, tutorialScale(), "视野", options.toArray(new String[0]),
                                  index -> {
                                      String picked = options.get(index);
                                      if (picked.equals("定位城市与港口"))
                                          map.chooseWorldSite();
                                      else if (picked.equals("定位己方部队"))
                                          map.focusUnit();
                                      else if (picked.equals("缩小"))
                                          map.zoomBy(.8f);
                                      else if (picked.equals("放大"))
                                          map.zoomBy(1.25f);
                                      else if (picked.equals("全球总览"))
                                          map.setZoom(0.55f);
                                      else if (picked.equals("战区视角"))
                                          map.setZoom(1.0f);
                                      else if (picked.equals("近景作战"))
                                          map.setZoom(1.55f);
                                      else {
                                          boolean original = picked.equals("使用原创主题");
                                          map.art.useOriginalArt(original);
                                          getPreferences(0).edit().putBoolean("originalArt", original).apply();
                                          map.background.invalidate();
                                          map.invalidate();
                                          hud.invalidate();
                                      }
                                  });
                } else
                    toolbar(label);
            });
            panel.addView(button, layout);
        }
        BattleHud.Icon close = new BattleHud.Icon(this, map.art, "button_close.png", "关闭暂停菜单", "");
        FrameLayout.LayoutParams closeLayout =
            new FrameLayout.LayoutParams(Math.round(23 * scale), Math.round(23 * scale));
        closeLayout.leftMargin = closeLayout.topMargin = Math.round(4 * scale);
        close.setOnClickListener(v -> dialog.dismiss());
        panel.addView(close, closeLayout);
        dialog.setContentView(panel);
        dialog.getWindow().setBackgroundDrawableResource(android.R.color.transparent);
        dialog.getWindow().setLayout(Math.round(186 * scale), Math.round(286 * scale));
        dialog.setOnDismissListener(d -> {
            dialogShowing = false;
            if (resumeOnClose[0])
                aiPaused = previousPause;
            if (hud != null)
                hud.setPaused(aiPaused);
            hideSystemBars();
            scheduleAI();
            refreshTutorial();
        });
        dialog.show();
        dialog.getWindow().setLayout(Math.round(186 * scale), Math.round(286 * scale));
    }
    private TextView text(int size, int color) {
        TextView view = new TextView(this);
        view.setTextSize(size);
        view.setTextColor(color);
        view.setPadding(dp(10), dp(4), dp(10), dp(4));
        return view;
    }
    private void toolbar(String title) {
        if (busy)
            return;
        switch (title) {
        case "总部":
            showHeadquarters();
            break;
        case "关卡":
            showMainMenu();
            break;
        case "继续":
            if (lastSlot.isEmpty()) {
                error("还没有独立版进度，请先选择关卡。");
                return;
            }
            resumeBattle(lastSlot);
            break;
        case "结束回合":
            submit(() -> nativeAction(2, 0), true);
            break;
        case "保存":
            showSavedGames(snapshot.optInt("gameMode"), true);
            break;
        case "行动":
            showActions();
            break;
        case "定位":
            map.focusUnit();
            break;
        case "−":
            map.zoomBy(0.8f);
            break;
        case "＋":
            map.zoomBy(1.25f);
            break;
        }
    }
    private void submit(NativeCall call, boolean runAI) { submit(call, runAI, null); }
    private void resumeBattle(String slot) {
        resumeBattle(slot,null);
    }
    private void resumeBattle(String slot,Runnable ready) {
        fastEnemyTurn = false;
        // Keep the original menu available until the loaded battle is saved.
        // Failure must not expose a battle whose entry conversion was rejected.
        aiPaused = true;
        if (hud != null)
            hud.setPaused(true);
        submit(() -> nativeResume(slot), true, () -> {
            if (saveMenu != null)
                saveMenu.dismiss();
            if (homeMenu != null)
                homeMenu.dismiss();
            // Dialog's dismissal listener clears homeMenu/dialogShowing on
            // the next UI message. Show the battle prompt only after that.
            handler.post(() -> {
                if (isDestroyed())
                    return;
                aiPaused = false;
                if (hud != null)
                    hud.setPaused(false);
                try {
                    render(snapshot);
                    scheduleAI();
                    if (ready!=null) ready.run();
                } catch (JSONException failure) {
                    aiPaused = true;
                    error("读取显示状态失败：" + failure.getMessage());
                }
            });
        });
    }
    private void submit(NativeCall call, boolean runAI, Runnable after) {
        if (busy)
            return;
        busy = true;
        final String guideTarget = pendingTutorial;
        final int guideRow = pendingTutorialRow;
        pendingTutorial = null;
        if (technologyMenu != null && technologyMenu.isShowing())
            technologyMenu.setBusy(true);
        if (headquartersMenu != null && headquartersMenu.isShowing())
            headquartersMenu.setBusy(true);
        if (purchaseMenu != null && purchaseMenu.isShowing())
            purchaseMenu.update(snapshot, true);
        if (itemMenu != null && itemMenu.isShowing())
            itemMenu.update(snapshot, true);
        if (inspectionMenu != null && inspectionMenu.isShowing())
            inspectionMenu.busy(true);
        if (saveMenu != null && saveMenu.isShowing())
            saveMenu.busy(true);
        if (hud != null)
            hud.update(snapshot, map.tiles.get(snapshot.optInt("selected", -1)), true);
        final boolean prepareBattle = !starting;
        final ViewportCapture viewport = map.captureViewport();
        worker.execute(() -> {
            String failure;
            JSONObject data;
            try {
                failure = viewport == null ? "" : viewport.publish();
                if (failure.isEmpty())
                    failure = call.run();
                if (failure.isEmpty() && guideTarget != null)
                    failure =
                        nativeTutorial(guideTarget.equals("area") ? "area" : "ui", guideTarget, guideRow);
                data = displaySnapshot.apply(nativeDisplaySnapshot(displaySnapshot.revision()));
                if (prepareBattle && data.has("slot") && map.art != null)
                    map.art.prepareAnimations(data);
            } catch (Throwable e) {
                failure = e.toString();
                data = new JSONObject();
            }
            final String message = failure;
            final JSONObject next = data;
            runOnUiThread(() -> {
                if (isDestroyed())
                    return;
                busy = false;
                try {
                    if (next.has("error"))
                        throw new JSONException(next.getString("error"));
                    if (next.has("slot"))
                        render(next);
                    else if (next.has("headquarters")) {
                        snapshot = next;
                        lastSlot = "@career";
                        status.setText("总部 · 选择关卡开始作战");
                        detail.setText(next.optString("notice"));
                        map.tiles.clear();
                        map.activeOverlayTiles.clear();
                        map.renderedRows = null;
                        map.invalidate();
                        if (hud != null)
                            hud.update(next, null, false);
                    }
                    if (homeMenu != null)
                        homeMenu.updateState(snapshot);
                } catch (Exception e) {
                    error("读取显示状态失败：" + e.getMessage());
                }
                if (headquartersMenu != null && headquartersMenu.isShowing())
                    headquartersMenu.update(snapshot, message);
                if (technologyMenu != null && technologyMenu.isShowing())
                    technologyMenu.update(snapshot);
                if (purchaseMenu != null && purchaseMenu.isShowing())
                    purchaseMenu.update(snapshot, false);
                if (itemMenu != null && itemMenu.isShowing())
                    itemMenu.update(snapshot, false);
                if (battleMessage != null && battleMessage.isShowing())
                    battleMessage.busy(false);
                if (inspectionMenu != null && inspectionMenu.isShowing())
                    inspectionMenu.busy(false);
                if (completionMenu != null && completionMenu.isShowing())
                    completionMenu.busy(false);
                if (saveMenu != null && saveMenu.isShowing())
                    saveMenu.busy(false);
                if (!message.isEmpty()) {
                    if (runAI && snapshot.optBoolean("ai"))
                        aiPaused = true;
                    error(message);
                    if (!runAI)
                        scheduleAI();
                } else {
                    if (runAI || snapshot.optBoolean("ai") || snapshot.optBoolean("eliminationPending"))
                        scheduleAI();
                    if (after != null)
                        after.run();
                }
            });
        });
    }
    private int legacyHudRail() {
        if (Build.VERSION.SDK_INT > 30 || getResources().getConfiguration().orientation !=
            android.content.res.Configuration.ORIENTATION_LANDSCAPE) return 0;
        int dimension=getResources().getIdentifier("navigation_bar_width","dimen","android");
        int standardWidth=Math.round(48*getResources().getDisplayMetrics().density);
        return dimension==0 ? standardWidth : Math.max(standardWidth,getResources().getDimensionPixelSize(dimension));
    }

    private void scheduleAI() {
        map.removeCallbacks(aiStep);
        if (!visible || busy || map.presenting() || aiPaused ||
            !(snapshot.optBoolean("ai") || snapshot.optBoolean("eliminationPending")) ||
            snapshot.optInt("prompt") != 0 || snapshot.optInt("ended", -1) >= 0)
            return;
        // The original scene advances ready AI on the next frame; action
        // presentation already owns its timed wait. Do not add a per-step delay.
        map.postOnAnimation(aiStep);
    }
    private void error(String message) {
        pendingTutorial = null;
        if (!visible || isFinishing()) {
            detail.setText(message);
            return;
        }
        if (map.art != null && map.getWidth() > 0 && map.getHeight() > 0) {
            GameDialog.message(this, map.art, tutorialScale(), "操作未完成", message, "知道了", null, null);
            return;
        }
        // Resource initialization failures must remain readable before artwork exists.
        new AlertDialog.Builder(this)
            .setTitle("操作未完成")
            .setMessage(message)
            .setPositiveButton("知道了", (d, w) -> {})
            .show();
    }
    private void render(JSONObject next) throws JSONException {
        String previous = snapshot.optString("session", snapshot.optString("slot"));
        boolean reentered = snapshot.optLong("musicSequence", -1) != next.optLong("musicSequence", -1);
        if (reentered) {
            // A real battle re-entry must reopen its committed result, even
            // when the Activity and battle session have not changed.
            shownResult = "";
            shownOutcomeTalk = "";
            shownVictory = "";
        }
        snapshot = next;
        lastSlot = next.getString("slot");
        if (!starting && !next.has("tutorial"))
            getPreferences(0).edit().putString("lastSlot", lastSlot).apply();
        String phase = next.optBoolean("delegatedTurn") ? "　本国其他战区行动中" :
                next.getBoolean("ai") ? "　电脑回合" : "　玩家回合";
        status.setText("第 " + next.getInt("round") + " 回合　" + next.getString("country") +
                       (next.optBoolean("cityIndustry") && !next.getBoolean("ai") ? "　战区金币 " : "　金币 ") +
                       next.getInt("money") + "　工业 " + next.getInt("industry") + "　粮食 " +
                       next.getInt("food") + phase);
        map.update(next, reentered || !previous.equals(next.optString("session", lastSlot)));
        if (worldMenu != null && WorldConquestMenu.isWorld(next.getString("session"))) {
            int id = getPreferences(0).getInt("priority:" + lastSlot, -1);
            JSONObject goal = id < 0 ? null : WorldConquestMenu.priorityGoal(menuForSession(next.getString("session")).goals(map.playerCountry), id);
            if (goal != null) {
                String status = goal.getString("name") + " · " + WorldConquestMenu.control(map.tiles.get(id), map.playerCountry, map.playerGroup);
                next.put("priorityStatus", status);
            } else {
                next.remove("priorityStatus");
            }
        }
        if (audio != null && !starting && homeMenu == null)
            audio.scene(next.optString("session", lastSlot), next.optInt("ended", -1),
                        next.optString("music"), next.optLong("musicSequence"));
        int selected = next.getInt("selected");
        int[] tile = map.tiles.get(selected);
        if (next.optInt("playerSector", -1) >= 0 && map.playerCountry >= 0) {
            JSONObject opening = menuForSession(next.getString("session")).openings.getJSONObject(map.playerCountry);
            String caption = next.optBoolean("delegatedTurn") ? "友邻战区调度中" : opening.getString("commandName");
            next.put("commandCaption", caption);
            if (tile != null && BattlefieldArt.forceCountry(tile) == map.playerCountry
                    && next.optInt("selectedUnitSector", -1) >= 0
                    && next.getInt("selectedUnitSector") != next.getInt("playerSector")) {
                next.put("unitSectorScope", "友邻战区辖部");
            } else {
                next.remove("unitSectorScope");
            }
        } else {
            next.remove("commandCaption");
            next.remove("unitSectorScope");
        }
        if (hud != null)
            hud.update(next, tile, false);
        String info = next.optString("notice");
        if (tile != null)
            info = "地块 " + selected + "　" + map.describe(tile) + "　" + info;
        if (!next.optString("commanderInfo").isEmpty())
            info += "　" + next.optString("commanderInfo");
        detail.setText(info);
        refreshTutorial();
        if (next.has("tutorial"))
            return;
        if (map.presenting() || starting || homeMenu != null)
            return;
        // A capture/death dialogue can accompany the final action. It must be
        // acknowledged before showing the already committed battle result.
        if (next.getInt("prompt") != 0) {
            showBattlePrompt(next);
            return;
        }
        if (next.getInt("ended") >= 0) {
            status.append(next.getInt("ended") == 1 ? "　胜利" : "　战败");
            JSONObject result = next.optJSONObject("campaignResult");
            String session = next.optString("session");
            if (WorldConquestMenu.isWorld(session) && visible && !dialogShowing && !shownResult.equals(session)) {
                shownResult = session;
                boolean won = next.getInt("ended") == 1;
                JSONObject hegemony = next.optJSONObject("hegemony");
                boolean canContinueHegemony = won && "hegemony".equals(next.optString("entryMode")) &&
                    hegemony != null && hegemony.optBoolean("achieved") && !hegemony.optBoolean("continuing");
                if (canContinueHegemony) {
                    String summary = "第 " + next.optInt("round") + " 回合 · " + BattleMessage.mission(next)
                        + (next.has("priorityStatus") ? "\n重点 " + next.optString("priorityStatus") : "")
                        + "\n已获国家勋章「霸权桂冠」，可保留当前战果继续向全球征服推进。";
                    dialogShowing = true;
                    GameDialog d = GameDialog.message(this, map.art, tutorialScale(), "霸权目标达成", summary,
                        "继续游玩", () -> {
                            dialogShowing = false;
                            shownResult = "";
                            submit(() -> nativeAction(16, 0), true, this::renderAfterMessage);
                        },
                        "返回主菜单", () -> {
                            dialogShowing = false;
                            showMainMenu();
                        });
                    d.setOnDismissListener(ignored -> dialogShowing = false);
                } else {
                    String winTitle = "global_conquest".equals(next.optString("entryMode")) ||
                        (hegemony != null && hegemony.optBoolean("continuing")) ? "全球征服胜利" : "征服胜利";
                    GameDialog.message(this, map.art, tutorialScale(), won ? winTitle : "征服战败",
                            "第 " + next.optInt("round") + " 回合 · " + BattleMessage.mission(next)
                            + (next.has("priorityStatus") ? "\n重点 " + next.optString("priorityStatus") : ""),
                            "返回主菜单", this::showMainMenu, null);
                }
                return;
            }
            if (result != null) {
                String summary = "本次 " + result.optInt("stars") + " 星 · 历史最佳 " +
                                 Math.max(result.optInt("stars"), result.optInt("previousBest")) + " 星 · 获得 " +
                                 result.optInt("medals") + " 勋章";
                detail.setText(summary + "　总部进度已保存");
                if (visible && !dialogShowing && !shownResult.equals(session)) {
                    showCampaignResult(next, session);
                }
            }
            JSONObject conquest = next.optJSONObject("conquestResult");
            if (conquest != null) {
                int chosen = conquest.optInt("selected", -1);
                String key = session + ":conquest:" + chosen;
                String summary = chosen < 0 ? "征服胜利 · 请选择统治本洲或挑战亚洲"
                                            : continentName(chosen) + "统治值 " +
                                                  Math.min(999, conquest.optInt(chosen == 2 ? "asia" : "normal"));
                int princess = conquest.optInt("unlocked", -1);
                if (princess >= 0) {
                    boolean claimed = false;
                    JSONArray entries = next.getJSONObject("conquest").getJSONArray("princesses");
                    for (int i = 0; i < entries.length(); ++i) {
                        JSONArray p = entries.getJSONArray(i);
                        if (p.optInt(1) == princess)
                            claimed = p.optInt(5) != 0;
                    }
                    summary += "\n" + label("commanders", Integer.toString(princess), "公主") +
                               (claimed ? "已加入总部" : "已解锁，可到征服记录领取");
                }
                detail.setText(summary + "　进度已保存");
                if (visible && !dialogShowing && !shownResult.equals(key)) {
                    if (showOutcomeTalk(next, session)) return;
                    if (next.optInt("ended") == 1 && !shownVictory.equals(session)) {
                        showVictoryBanner(session);
                        return;
                    }
                    shownResult = key;
                    dialogShowing = true;
                    completionMenu = new CompletionMenu(this, map.art, tutorialScale(), next, "",
                        choice -> submit(() -> nativeConquest(0, choice), false, () -> {
                            dismissCompletion();
                            try { render(snapshot); }
                            catch (JSONException error) { error(error.getMessage()); }
                        }), () -> {
                            dismissCompletion();
                            if (conquest.optInt("unlocked", -1) >= 0)
                                showPrincessNotice(conquest.optInt("unlocked"));
                            else showMainMenu();
                        });
                    completionMenu.show();
                }
            }
            return;
        }
    }
    private void showVictoryBanner(String session) throws JSONException {
        outcomePresentation = new OutcomePresentation(this, map.art, tutorialScale(), -1, "", () -> {
            outcomePresentation = null;
            dialogShowing = false;
            shownVictory = session;
            renderAfterMessage();
        });
        dialogShowing = true;
        outcomePresentation.show();
        if (audio != null) {
            audio.beginAction();
            audio.play("sfx_celebrate.wav", -1, 0);
        }
    }
    private void showPrincessNotice(int commander) {
        try {
            outcomePresentation = new OutcomePresentation(this, map.art, tutorialScale(), commander,
                label("commanders", Integer.toString(commander), "公主"), () -> {
                    outcomePresentation = null;
                    dialogShowing = false;
                    showMainMenu();
                });
            dialogShowing = true;
            outcomePresentation.show();
            if (audio != null) {
                audio.beginAction();
                audio.play("sfx_lvup2.wav", -1, 0);
            }
        } catch (JSONException failure) { error(failure.getMessage()); }
    }
    private void dismissBattleMessage() {
        if (battleMessage != null) {
            battleMessage.dismiss();
            battleMessage = null;
        }
        dialogShowing = false;
    }
    private void dismissCompletion() {
        if (completionMenu != null) {
            completionMenu.dismiss();
            completionMenu = null;
        }
        dialogShowing = false;
        hideSystemBars();
    }
    private void renderAfterMessage() {
        dismissBattleMessage();
        try { render(snapshot); }
        catch (JSONException error) { error(error.getMessage()); }
        scheduleAI();
    }
    private void showBattlePrompt(JSONObject next) throws JSONException {
        if (!visible || dialogShowing) return;
        battleMessage = new BattleMessage(this, map.art, tutorialScale(), next,
            id -> label("commanders", Integer.toString(id), "将领 " + id), "", () -> {
                if (busy) return;
                battleMessage.busy(true);
                // A failed user acknowledgement keeps this prompt retryable;
                // it must not latch the automatic AI failure pause flag.
                submit(() -> nativeAction(3, 0), false, this::renderAfterMessage);
            }, null);
        dialogShowing = true;
        battleMessage.show();
    }
    private void showCampaignResult(JSONObject next, String session) throws JSONException {
        JSONObject reward = next.getJSONObject("campaignResult");
        if (reward.has("completion")) {
            int line = reward.getJSONObject("completion").getInt("line");
            completionMenu = new CompletionMenu(this, map.art, tutorialScale(), next,
                label("campaignLines", Integer.toString(line), "战役"), null, () -> {
                    dismissCompletion();
                    showMainMenu();
                });
            shownResult = session;
            dialogShowing = true;
            completionMenu.show();
            return;
        }
        if (showOutcomeTalk(next, session)) return;
        if (next.optInt("ended") == 1 && !shownVictory.equals(session)) {
            showVictoryBanner(session);
            return;
        }
        String file = next.getJSONObject("battleReport").getString("file");
        battleMessage = new BattleMessage(this, map.art, tutorialScale(), next,
            id -> label("commanders", Integer.toString(id), "将领 " + id),
            label("scenarios", file, file), () -> {
                if (busy) return;
                if (next.optInt("ended") == 1) {
                    finishCampaignResult(next, this::showCampaignLines);
                } else {
                    battleMessage.busy(true);
                    submit(() -> nativeStart(file, -1, false), true, this::renderAfterMessage);
                }
            }, () -> finishCampaignResult(next, this::showMainMenu));
        shownResult = session;
        dialogShowing = true;
        battleMessage.show();
    }
    private boolean showOutcomeTalk(JSONObject next, String session) throws JSONException {
        if (!next.has("resultDialogue") || shownOutcomeTalk.equals(session)) return false;
        battleMessage = new BattleMessage(this, map.art, tutorialScale(), next,
            id -> label("commanders", Integer.toString(id), "将领 " + id), "", () -> {
                shownOutcomeTalk = session;
                renderAfterMessage();
            }, null, true);
        dialogShowing = true;
        battleMessage.show();
        return true;
    }
    private void finishCampaignResult(JSONObject state, Runnable nextScreen) {
        if (busy) return;
        JSONObject result = state.optJSONObject("campaignResult");
        if (result != null && result.optBoolean("completionAvailable")) {
            battleMessage.busy(true);
            submit(() -> nativeCampaignComplete(), false, () -> {
                shownResult = "";
                renderAfterMessage();
            });
        } else {
            dismissBattleMessage();
            nextScreen.run();
        }
    }
    private void showMainMenu() {
        if (busy || homeMenu != null || map.art == null)
            return;
        JSONObject pending = snapshot.optJSONObject("conquestResult");
        if (pending != null && pending.optInt("selected", -1) < 0) {
            // A failed write keeps the pending choice; the mode entry lets the
            // player retry without discarding the result or restarting the app.
            shownResult = "";
            try {
                render(snapshot);
            } catch (JSONException e) {
                error(e.getMessage());
            }
            return;
        }
        aiPaused = true;
        map.removeCallbacks(aiStep);
        map.discardPresentation();
        if (hud != null)
            hud.setPaused(true);
        if (audio != null)
            audio.scene("", -1, "", 0);
        homeMenu = new ScenarioMenu(this, map.art, snapshot, labels, new ScenarioMenu.Actions() {
            public void start(String file, int country) { MainActivity.this.start(file, country); }
            public void countries(String file, ScenarioMenu target) { chooseCountry(file, target); }
            public void load(int mode) { showSavedGames(mode, false); }
            public void error(String message) { MainActivity.this.error(message); }
            public void home(String action) { homeAction(action); }
            public void world(ScenarioMenu menu) { showWorldConquest(menu); }
        });
        dialogShowing = true;
        homeMenu.setOnDismissListener(d -> {
            homeMenu = null;
            dialogShowing = false;
            map.invalidate();
            hideSystemBars();
        });
        homeMenu.home(!getPreferences(0).getBoolean("instructionsRead", false));
        homeMenu.show();
    }

    private void homeAction(String action) {
        if (busy)
            return;
        if (action.startsWith("technology:")) {
            final int line = Integer.parseInt(action.substring("technology:".length()));
            technologyMenu = new TechnologyMenu(this, map.art, snapshot, line,
                Math.min(map.getWidth() / 640f, map.getHeight() / 320f),
                type -> submit(() -> nativeTechnology(line, type), false));
            technologyMenu.setOnDismissListener(d -> hideSystemBars());
            technologyMenu.show();
            return;
        }
        switch (action) {
        case "notice-read":
            getPreferences(0).edit().putBoolean("instructionsRead", true).apply();
            break;
        case "continue": {
            String recent = lastWorldSlot(this);
            resumeBattle(recent.isEmpty() ? "@career" : recent);
            break;
        }
        case "hq":
            showHeadquarters();
            break;
        case "princesses":
            showConquestRecords();
            break;
        case "tutorials": {
            android.app.Dialog selector = new android.app.Dialog(this);
            selector.requestWindowFeature(Window.FEATURE_NO_TITLE);
            float scale = tutorialScale();
            FrameLayout panel = new FrameLayout(this);
            View background = new View(this) {
                @Override
                protected void onDraw(Canvas canvas) {
                    int saved = canvas.save();
                    canvas.scale(scale, scale);
                    try {
                        map.art.uiBox(canvas, "form_back.png", new RectF(0, 0, 250, 200), 18);
                        map.art.uiBox(canvas, "form_title.png", new RectF(0, 0, 250, 28), 12);
                        map.art.text(canvas, "font_text_3", "教程", 110, 7, Color.WHITE);
                    } catch (Exception error) {
                        android.util.Log.e("EW4Tutorial", "Selector drawing failed", error);
                    } finally {
                        canvas.restoreToCount(saved);
                    }
                }
            };
            panel.addView(background, new FrameLayout.LayoutParams(-1, -1));
            String[] titles = {"基础教程", "高级教程", "玩法说明"};
            for (int i = 0; i < 3; ++i) {
                final int index = i;
                BattleHud.Icon button =
                    new BattleHud.Icon(this, map.art, "btn_common_blue.png", titles[i], titles[i]);
                FrameLayout.LayoutParams bounds =
                    new FrameLayout.LayoutParams(Math.round(145 * scale), Math.round(40 * scale));
                bounds.leftMargin = Math.round(53 * scale);
                bounds.topMargin = Math.round((40 + i * 45) * scale);
                panel.addView(button, bounds);
                button.setOnClickListener(v -> {
                    selector.dismiss();
                    if (index == 2) {
                        if (homeMenu != null)
                            homeMenu.home(true);
                        return;
                    }
                    if (homeMenu != null)
                        homeMenu.dismiss();
                    tutorialFocusSequence = -1;
                    start("tutorials" + (index + 1) + ".btl", -1);
                });
            }
            BattleHud.Icon close = new BattleHud.Icon(this, map.art, "button_close.png", "关闭教程", "");
            FrameLayout.LayoutParams bounds =
                new FrameLayout.LayoutParams(Math.round(23 * scale), Math.round(23 * scale));
            bounds.leftMargin = bounds.topMargin = Math.round(4 * scale);
            panel.addView(close, bounds);
            close.setOnClickListener(v -> selector.dismiss());
            selector.setContentView(panel);
            selector.getWindow().setBackgroundDrawableResource(android.R.color.transparent);
            selector.show();
            selector.getWindow().setLayout(Math.round(250 * scale), Math.round(200 * scale));
            break;
        }
        case "options":
            showOptions(null);
            break;
        case "exit":
            finish();
            break;
        }
    }
    private void applyOptionsPreview(GameOptions next) {
        displayedOptions = next;
        if (audio != null)
            audio.volumes(next.music, next.sound);
        map.background.invalidate();
        map.invalidate();
    }

    private void showOptions(Runnable after) {
        if (options == null || !optionsLoadError.isEmpty()) {
            error(optionsLoadError.isEmpty() ? "设置尚未加载" : optionsLoadError);
            return;
        }
        if (optionsMenu != null && optionsMenu.isShowing())
            return;
        optionsMenu = new OptionsMenu(this, map.art,
            Math.min(map.getWidth() / 640f, map.getHeight() / 320f), options, this::applyOptionsPreview, next -> {
                try {
                    next.save(getFilesDir());
                    options = next;
                    applyOptionsPreview(next);
                    android.util.Log.i("EW4Options", "Saved music=" + next.music + " sound=" + next.sound +
                        " speed=" + next.speed + " grid=" + next.grid);
                    return true;
                } catch (Exception failure) {
                    error("保存设置失败：" + failure.getMessage());
                    return false;
                }
            });
        optionsMenu.setOnDismissListener(d -> {
            optionsMenu = null;
            hideSystemBars();
            if (after != null && !isDestroyed() && !isFinishing())
                after.run();
        });
        optionsMenu.show();
    }

    private String continentName(int continent) {
        return continent == 0 ? "欧洲" : continent == 1 ? "美洲" : "亚洲";
    }
    private void showConquestRecords() {
        if (busy)
            return;
        if (snapshot.optJSONObject("conquest") == null) {
            error("征服记录尚未加载");
            return;
        }
        if (headquartersMenu == null || !headquartersMenu.isShowing())
            showHeadquarters();
        if (headquartersMenu != null && headquartersMenu.isShowing())
            headquartersMenu.openPrincesses();
    }
    private void showCampaignLines() { showScenarioMenu(true); }
    private void showScenarioMenu(boolean campaigns) {
        if (map.art == null || busy)
            return;
        boolean previousPause = aiPaused;
        aiPaused = true;
        map.removeCallbacks(aiStep);
        map.discardPresentation();
        if (hud != null)
            hud.setPaused(true);
        ScenarioMenu menu = new ScenarioMenu(this, map.art, snapshot, labels, new ScenarioMenu.Actions() {
            public void start(String file, int country) { MainActivity.this.start(file, country); }
            public void countries(String file, ScenarioMenu target) { chooseCountry(file, target); }
            public void load(int mode) { showSavedGames(mode, false); }
            public void error(String message) { MainActivity.this.error(message); }
            public void home(String action) { homeAction(action); }
            public void world(ScenarioMenu menu) { showWorldConquest(menu); }
        });
        dialogShowing = true;
        menu.setOnDismissListener(d -> {
            dialogShowing = false;
            aiPaused = previousPause;
            if (hud != null)
                hud.setPaused(aiPaused);
            hideSystemBars();
            scheduleAI();
        });
        if (campaigns)
            menu.campaigns();
        else
            menu.conquests();
        menu.show();
    }
    private void showSavedGames(int mode, boolean saving) {
        if (busy || map.art == null) return;
        if (saving && !snapshot.optString("slot").equals("@career")) {
            submit(() -> nativeAction(0, 0), false, () -> {
                Toast.makeText(this, "历史战斗已单独保存", Toast.LENGTH_SHORT).show();
                showBattleMenu();
            });
            return;
        }
        boolean previousPause = aiPaused;
        aiPaused = true;
        map.removeCallbacks(aiStep);
        if (hud != null) hud.setPaused(true);
        readSavedGames(mode, data -> {
            try {
                saveMenu = new SaveMenu(this, map.art, tutorialScale(), saving, data,
                    file -> label("scenarios", file, file), slot -> {
                        if (busy) return;
                        if (slot.has("error")) { error(slot.optString("error")); return; }
                        int index = slot.optInt("index", -1);
                        Runnable action = saving
                            ? () -> submit(() -> nativeSaveBattle(index, slot.optLong("generation")), false,
                                () -> readSavedGames(mode, next -> {
                                    try {
                                        if (saveMenu != null) saveMenu.update(next);
                                        Toast.makeText(this, "已保存到槽 " + index, Toast.LENGTH_SHORT).show();
                                    } catch (JSONException e) { error(e.getMessage()); }
                                }))
                            : () -> resumeBattle("@slot:" + mode + ":" + index);
                        if (saving && slot.optBoolean("occupied"))
                            GameDialog.message(this, map.art, tutorialScale(), "覆盖存档 " + index,
                                "替换此槽保存的战场？", "覆盖", action, "取消");
                        else if (!saving && slot.has("warning"))
                            GameDialog.message(this, map.art, tutorialScale(), "恢复存档",
                                slot.optString("warning"), "读取", action, "取消");
                        else action.run();
                    }, saving ? null : this::showHistoricalGames);
                dialogShowing = true;
                saveMenu.setOnDismissListener(d -> {
                    saveMenu = null;
                    dialogShowing = homeMenu != null;
                    hideSystemBars();
                    aiPaused = previousPause;
                    if (hud != null) hud.setPaused(aiPaused);
                    if (saving) handler.post(this::showBattleMenu);
                });
                saveMenu.show();
            } catch (JSONException e) { error(e.getMessage()); }
        });
    }
    private void readSavedGames(int mode, java.util.function.Consumer<JSONObject> after) {
        if (busy) return;
        busy = true;
        if (saveMenu != null) saveMenu.busy(true);
        worker.execute(() -> {
            String data = nativeSavedGames(mode);
            runOnUiThread(() -> {
                if (isDestroyed()) return;
                busy = false;
                if (saveMenu != null) saveMenu.busy(false);
                try {
                    JSONObject records = new JSONObject(data);
                    if (records.has("error")) error(records.getString("error"));
                    else after.accept(records);
                } catch (JSONException e) { error(e.getMessage()); }
            });
        });
    }
    private void showWorldConquest(ScenarioMenu menu) {
        showWorldConquest(menu, theaterMenu != null ? theaterMenu : worldMenu);
    }
    private void showWorldConquest(ScenarioMenu menu, WorldConquestMenu selectedMap) {
        try {
            menu.worldCountries(selectedMap, (country, domination, priority) -> {
                aiPaused = false;
                submit(() -> nativeStartMode(selectedMap.scenario, country, false, domination), true, () -> {
                    String label = selectedMap.openings.optJSONObject(country).optString("label");
                    boolean isTheater = selectedMap.scenario.equals(WorldConquestMenu.THEATER);
                    String modeTag = isTheater ? (domination ? " · 全球征服" : " · 霸权目标")
                                               : (domination ? " · 全图" : " · 战区");
                    String title = label.split(" · ")[0] + modeTag;
                    String slot = snapshot.optString("slot");
                    getPreferences(0).edit().putString(slot, title).putInt("priority:" + slot, priority).apply();
                    menu.dismiss();
                    handler.post(() -> {
                        aiPaused = false;
                        if (hud != null) hud.setPaused(false);
                        renderAfterMessage();
                        if (priority >= 0) map.focusTile(priority);
                    });
                });
            }, () -> selectedMap.savedGames(this,map.art,tutorialScale(),slot -> {
                if (menu != homeMenu) menu.dismiss();
                resumeBattle(slot);
            }), () -> showWorldConquest(menu, selectedMap == worldMenu ? theaterMenu : worldMenu));
        } catch (Exception error) {
            error("读取世界征服失败：" + error.getMessage());
        }
    }
    private void showHistoricalGames() {
        java.io.File directory = new java.io.File(getFilesDir(), "independent-saves");
        java.io.File[] slots = directory.listFiles(java.io.File::isDirectory);
        if (slots == null) {
            error("无法读取存档目录");
            return;
        }
        if (slots.length == 0) {
            error("还没有独立版进度");
            return;
        }
        Arrays.sort(slots, (a, b) -> Long.compare(b.lastModified(), a.lastModified()));
        String[] names = new String[slots.length];
        java.text.SimpleDateFormat date = new java.text.SimpleDateFormat("MM-dd HH:mm:ss", Locale.getDefault());
        for (int i = 0; i < slots.length; i++) {
            String slot = slots[i].getName();
            int suffix = slot.indexOf(".btl-");
            String file = suffix < 0 ? slot : slot.substring(0, suffix + 4);
            String title = file;
            for (int j = 0; j < scenarios.length(); j++) {
                JSONObject scenario = scenarios.optJSONObject(j);
                if (file.equals(scenario.optString("file")))
                    title = scenario.optString("title", file);
            }
            names[i] = label("scenarios", file, title) + " · " + date.format(new Date(slots[i].lastModified()));
        }
        GameDialog.choices(this, map.art, tutorialScale(), "历史战斗 · 与当前总部进度独立",
                           names, index -> resumeBattle(slots[index].getName()));
    }
    private void chooseCountry(String file, ScenarioMenu menu) {
        busy = true;
        if (hud != null)
            hud.update(snapshot, map.tiles.get(snapshot.optInt("selected", -1)), true);
        worker.execute(() -> {
            String data = nativeCountries(file);
            runOnUiThread(() -> {
                busy = false;
                if (hud != null)
                    hud.update(snapshot, map.tiles.get(snapshot.optInt("selected", -1)), false);
                try {
                    menu.countries(file, new JSONArray(data));
                } catch (Exception e) {
                    menu.conquests();
                    error(e.getMessage());
                }
                scheduleAI();
            });
        });
    }
    private void start(String file, int player) { start(file, player, false); }
    private void start(String file, int player, boolean development) {
        aiPaused = false;
        submit(() -> nativeStart(file, player, development), true);
    }
    private void showHeadquarters() {
        JSONObject hq = snapshot.optJSONObject("headquarters");
        if (hq == null)
            return;
        if (hq.optBoolean("legacy") && tutorialState() == null) {
            GameDialog.message(this, map.art, tutorialScale(), "当前总部",
                "正在查看历史战斗。历史战斗的资源与成长单独保存，返回当前进度可继续使用总部。",
                "返回当前进度", () -> resumeBattle("@career"), "返回");
            return;
        }
        if (busy || map.art == null)
            return;
        if (headquartersMenu != null)
            headquartersMenu.dismiss();
        headquartersMenu = new HeadquartersMenu(this, map.art, snapshot, homeMenu != null,
            Math.min(map.getWidth() / 640f, map.getHeight() / 320f),
            id -> label("commanders", Integer.toString(id), "将领 " + id),
            file -> label("scenarios", file, file), new HeadquartersMenu.Actions() {
                public void academy() { showRecruitment(); }
                public void inventory() { submit(() -> nativeItem(0, 0, 0), false, MainActivity.this::showInventory); }
                public void princesses() { showConquestRecords(); }
                public void grant(int product) {
                    if (homeMenu != null && tutorialState() == null)
                        submit(() -> nativeGrantProduct(product), false);
                }
                public void promotion(int commander) { showPromotion(commander); }
                public void deploy(int commander) {
                    submit(() -> nativeAction(7, commander), false, () -> headquartersMenu.dismiss());
                }
                public void equip(int commander, int item) { submit(() -> nativeItem(3, commander, item), false); }
                public void unequip(int commander, int slot) { submit(() -> nativeItem(4, commander, slot), false); }
                public void buy(int slot, int item) { submit(() -> nativeItem(1, slot, item), false); }
                public void sell(int item) { submit(() -> nativeItem(2, item, 0), false); }
                public void claimPrincess(int id) { submit(() -> nativeConquest(1, id), false); }
                public void regroup(int id, int donor) {
                    final boolean atHome = homeMenu != null;
                    submit(() -> nativeRegroup(id, donor, atHome), false);
                }
            });
        headquartersMenu.setOnDismissListener(d -> hideSystemBars());
        headquartersMenu.show();
    }
    private String itemName(int id) {
        return id < 0 ? "空位" : label("items", Integer.toString(id), "物品 " + id);
    }
    private void showPromotion(int id) {
        JSONObject hq = snapshot.optJSONObject("headquarters");
        if (busy || hq == null || hq.optBoolean("legacy") || map.art == null)
            return;
        JSONArray roster = hq.optJSONArray("roster"), commander = null;
        for (int i = 0; roster != null && i < roster.length(); i++)
            if (roster.optJSONArray(i).optInt(0) == id)
                commander = roster.optJSONArray(i);
        if (commander == null)
            return;
        if (optionsMenu != null) {
            optionsMenu.setOnDismissListener(null);
            optionsMenu.dismiss();
        }
        if (promotionMenu != null)
            promotionMenu.dismiss();
        promotionMenu = new PromotionMenu(
            this, map.art, commander, hq.optInt("medals"), label("commanders", Integer.toString(id), "将领"),
            Math.min(map.getWidth() / 480f, map.getHeight() / 320f), kind -> {
                promotionMenu.dismiss();
                submit(() -> nativePromotion(id, kind), false, () -> showPromotion(id));
            });
        promotionMenu.setOnDismissListener(d -> hideSystemBars());
        promotionMenu.show();
    }
    private void showInventory() {
        if (busy)
            return;
        if (headquartersMenu == null || !headquartersMenu.isShowing())
            showHeadquarters();
        if (headquartersMenu != null && headquartersMenu.isShowing())
            headquartersMenu.openInventory();
    }
    private void showRecruitment() { showAcademy(0); }
    private void showAcademy(int group) {
        JSONObject hq = snapshot.optJSONObject("headquarters");
        if (busy || hq == null || hq.optBoolean("legacy") || map.art == null)
            return;
        if (academyMenu != null)
            academyMenu.dismiss();
        academyMenu = new AcademyMenu(this, map.art, hq, group,
            Math.min(map.getWidth() / 640f, map.getHeight() / 320f),
            id -> label("commanders", Integer.toString(id), "将领 " + id),
            this::showAcademy, (slot, id, currency) -> {
                academyMenu.dismiss();
                submit(() -> nativeAcademy(group, slot, id, currency), false, () -> showAcademy(group));
            });
        academyMenu.setOnDismissListener(d -> hideSystemBars());
        academyMenu.show();
    }
    private void showActions() { showActions(""); }
    private void showPurchase(String group) {
        try {
            if (purchaseMenu != null) purchaseMenu.dismiss();
            purchaseMenu = new BattlePurchaseMenu(this, map.art,
                Math.min(map.getWidth() / 480f, map.getHeight() / 320f), snapshot, group,
                (id, trade) -> submit(() -> nativeAction(trade ? 9 : 4, id), false, () -> {
                    if (!trade && purchaseMenu != null) purchaseMenu.dismiss();
                }));
            purchaseMenu.show();
        } catch (Exception e) { error("打开购买界面失败：" + e.getMessage()); }
    }
    private void showActions(String group) {
        if (!snapshot.has("slot"))
            return;
        if (group.equals("shop")) {
            if (busy || map.art == null || snapshot.optJSONObject("battleShop") == null) return;
            final int tile = snapshot.optJSONObject("battleShop").optInt("tile");
            if (headquartersMenu != null) headquartersMenu.dismiss();
            headquartersMenu = HeadquartersMenu.battleShop(this, map.art, snapshot, tutorialScale(),
                id -> label("commanders", Integer.toString(id), "将领 " + id), new HeadquartersMenu.ShopActions() {
                    public void buy(int offer, int item) {
                        submit(() -> nativeBattleShop(tile, offer, item, false), false);
                    }
                    public void sell(int item) {
                        submit(() -> nativeBattleShop(tile, -1, item, true), false);
                    }
                });
            headquartersMenu.setOnDismissListener(d -> hideSystemBars());
            headquartersMenu.show();
            return;
        }
        if (group.equals("item")) {
            itemMenu = new BattleItemMenu(this, map.art, tutorialScale(), snapshot,
                                          id
                                          -> submit(()
                                                        -> nativeItem(5, snapshot.optInt("selected", -1), id),
                                                    false, () -> itemMenu.dismiss()));
            itemMenu.show();
            return;
        }
        if (snapshot.optBoolean("ai")) {
            aiPaused = !aiPaused;
            detail.setText(aiPaused ? "敌军行动已暂停，可保存进度" : "继续敌军行动");
            scheduleAI();
            return;
        }
        if (group.equals("city") || group.equals("stable") || group.equals("factory") ||
            group.equals("port") || group.equals("defense") || group.equals("fortress") || group.equals("trading")) {
            showPurchase(group);
            return;
        }
        if (group.equals("bar")) {
            showInspection(true);
            return;
        }
        JSONArray cards = snapshot.optJSONArray("cards");
        ArrayList<String> names = new ArrayList<>();
        ArrayList<int[]> actions = new ArrayList<>();
        if (cards != null)
            for (int i = 0; i < cards.length(); i++) {
                JSONArray card = cards.optJSONArray(i);
                if (!group.isEmpty() && !BattleHud.cardGroup(card).equals(group))
                    continue;
                int id = card.optInt(0);
                String name = label("cards", Integer.toString(id), "行动 " + id);
                names.add(name + "　金币 " + card.optInt(3) + " / 工业 " + card.optInt(4));
                actions.add(new int[] {4, id});
            }
        JSONArray consumables = snapshot.optJSONArray("consumables");
        for (int i = 0;
             consumables != null && (group.isEmpty() || group.equals("item")) && i < consumables.length(); ++i) {
            JSONArray item = consumables.optJSONArray(i);
            String effect = item.optInt(2) == 8   ? "恢复 " + item.optInt(3) + " 兵力"
                            : item.optInt(2) == 6 ? "提升士气"
                                                  : "恢复士气";
            names.add("使用 " + itemName(item.optInt(0)) + " ×1（库存 " + item.optInt(1) + "）· " + effect);
            actions.add(new int[] {8, item.optInt(0)});
        }
        if (names.isEmpty()) {
            detail.setText("当前没有可用行动或物品；请选择己方城市或部队查看。");
            return;
        }
        GameDialog.choices(this, map.art, tutorialScale(), "可用行动", names.toArray(new String[0]),
                      i -> {
                          int[] action = actions.get(i);
                          if (action[0] == 8) {
                              final int tile = snapshot.optInt("selected", -1);
                              GameDialog.message(this, map.art, tutorialScale(), "使用 " + itemName(action[1]),
                                  "使用后本部队本回合不能再移动或攻击。", "使用并保存",
                                  () -> submit(() -> nativeItem(5, tile, action[1]), false), "返回");
                          } else
                              submit(() -> nativeAction(action[0], action[1]), false);
                      });
    }
    @Override
    protected void onResume() {
        super.onResume();
        visible = true;
        if (outcomePresentation != null) outcomePresentation.foreground(true);
        if (audio != null)
            audio.foreground(true);
        hideSystemBars();
        map.invalidate();
        if (snapshot.has("slot"))
            submit(() -> {
                String failure = lifecycleSaveError;
                lifecycleSaveError = "";
                return failure;
            }, true);
        else
            scheduleAI();
    }
    @Override
    protected void onPause() {
        visible = false;
        if (outcomePresentation != null) outcomePresentation.foreground(false);
        if (audio != null)
            audio.foreground(false);
        map.removeCallbacks(aiStep);
        map.discardPresentation();
        handler.removeCallbacksAndMessages(null);
        super.onPause();
        final ViewportCapture viewport = map.captureViewport();
        if (snapshot.has("slot"))
            worker.execute(() -> {
                String error = viewport == null ? "" : viewport.publish();
                if (error.isEmpty())
                    error = nativeAction(0, 0);
                if (!error.isEmpty()) {
                    lifecycleSaveError = "离开应用时保存失败：" + error;
                    android.util.Log.e("EW4Rebuild", lifecycleSaveError);
                }
            });
    }

    @Override
    protected void onDestroy() {
        if (outcomePresentation != null) outcomePresentation.dismiss();
        if (completionMenu != null) completionMenu.dismiss();
        if (inspectionMenu != null) inspectionMenu.dismiss();
        if (commanderInspection != null) commanderInspection.dismiss();
        if (optionsMenu != null) {
            optionsMenu.setOnDismissListener(null);
            optionsMenu.dismiss();
        }
        if (promotionMenu != null)
            promotionMenu.dismiss();
        if (homeMenu != null)
            homeMenu.dismiss();
        if (purchaseMenu != null)
            purchaseMenu.dismiss();
        if (itemMenu != null)
            itemMenu.dismiss();
        dismissBattleMessage();
        map.discardPresentation();
        if (audio != null)
            audio.release();
        super.onDestroy();
    }

    // Capture on the UI thread, then publish on the same worker that commits
    // the associated battle. The scene token rejects stale lifecycle callbacks.
    private static final class ViewportCapture {
        final long scene;
        final float x, y, scale;
        ViewportCapture(long scene, float x, float y, float scale) {
            this.scene = scene;
            this.x = x;
            this.y = y;
            this.scale = scale;
        }
        String publish() { return nativeCaptureViewport(scene, x, y, scale); }
    }
    private final class MapView extends View implements BattlefieldAccessibility.Tiles {
        private final BattlefieldAccessibility accessibility = new BattlefieldAccessibility(this, this);
        @Override public Iterable<Integer> ids() { return tiles.keySet(); }
        @Override public boolean visible(int id) { return tiles.containsKey(id) && shown(id); }
        @Override public boolean hasPreview(int id) { return moves.contains(id) || counterattackPreviews.has(Integer.toString(id)); }
        @Override public String description(int id) { return "地块 " + id + " " + describe(tiles.get(id)); }
        @Override public Rect tileBounds(int id) {
            int half = (int)(radius * .7f);
            return new Rect((int)x(id) - half, (int)y(id) - half, (int)x(id) + half, (int)y(id) + half);
        }

        final TreeMap<Integer, int[]> tiles = new TreeMap<>();
        final TreeMap<Integer, int[]> activeOverlayTiles = new TreeMap<>();
        private JSONArray renderedRows;
        final HashSet<Integer> moves = new HashSet<>(), targets = new HashSet<>();
        final Paint paint = new Paint(3);
        final Path hex = new Path();
        BattlefieldArt art;
        JSONObject visualCountries = new JSONObject();
        JSONObject areaNames = new JSONObject();
        private final FieldOrders orders = new FieldOrders();
        private final TheaterOverlay theaterOverlay = new TheaterOverlay();
        void toggleTacticalLens() { theaterOverlay.toggleLens(); invalidate(); }
        boolean isTacticalLens() { return theaterOverlay.isLensActive(); }
        JSONObject counterattackPreviews = new JSONObject();
        final java.util.HashSet<Integer> steadyTargets = new java.util.HashSet<>();
        String artFailure = "";
        final BattlefieldBackground background = new BattlefieldBackground();
        int[][] overlays = new int[0][];
        private int keyLeft=Integer.MIN_VALUE,keyTop,keyRight,keyBottom;
        private void updateTerritoryKey(Rect clip) {
            int left=Math.floorDiv(clip.left,64),right=Math.floorDiv(clip.right,64);
            int top=Math.floorDiv(clip.top,54),bottom=Math.floorDiv(clip.bottom,54);
            if(left==keyLeft && right==keyRight && top==keyTop && bottom==keyBottom)return;
            keyLeft=left;keyRight=right;keyTop=top;keyBottom=bottom;
            Map<Integer,Integer> counts=new HashMap<>();
            for(int row=Math.max(0,top+1);row<=bottom+1;row++){
                for(int col=Math.max(0,left);col<=Math.min(width-1,right+1);col++){
                    int[] t=tiles.get(row*width+col);
                    if(t!=null && (t[1]!=1||t[9]==3))counts.merge(t[2],1,Integer::sum);
                }
            }
            ArrayList<Integer> owners=new ArrayList<>(counts.keySet());
            owners.sort((a,b)->Integer.compare(counts.get(b),counts.get(a)));
            int[] ids=new int[owners.size()];for(int i=0;i<ids.length;i++)ids[i]=owners.get(i);
            if(hud!=null)hud.territoryKey(ids);
        }
        final long animationStart = SystemClock.uptimeMillis();
        float radius = 20, offsetX, offsetY, downX, downY, lastX, lastY;
        android.animation.ValueAnimator cameraAnimation;
        private final android.widget.OverScroller scroller = new android.widget.OverScroller(MainActivity.this);
        private android.view.VelocityTracker velocityTracker;
        private long lastInteractionMs = SystemClock.uptimeMillis();
        private final android.view.animation.DecelerateInterpolator cameraInterpolator =
                new android.view.animation.DecelerateInterpolator(2.0f);
        boolean aiViewSaved;
        float playerViewX, playerViewY, playerViewRadius;
        int width = 1, selected = -1, country = 0, playerCountry = -1, playerGroup = -1;
        long presentationSequence;
        BattlePresentation actionPresentation;
        final Runnable presentationFinished = this::finishPresentation;
        private void finishPresentation() {
            if (actionPresentation != null) {
                if (visible && isShown() && !starting && homeMenu==null && !tiles.isEmpty() && artFailure.isEmpty()) {
                    long remaining=actionPresentation.remainingDisplayTime();
                    if (remaining>0) {
                        invalidate();
                        handler.postDelayed(presentationFinished,remaining);
                        return;
                    }
                }
                android.util.Log.i("EW4Presentation", "finished sequence=" + actionPresentation.sequence);
                actionPresentation.stop();
            }
            actionPresentation = null;
            if (hud != null)
                hud.setAnimating(false);
            try {
                render(snapshot);
            } catch (JSONException failure) {
                error(failure.getMessage());
            }
            scheduleAI();
        }
        boolean presenting() { return actionPresentation != null; }
        void discardPresentation() {
            if (cameraAnimation != null)
                cameraAnimation.cancel();
            if (actionPresentation != null) {
                android.util.Log.i("EW4Presentation", "discarded sequence=" + actionPresentation.sequence);
                actionPresentation.stop();
            }
            actionPresentation = null;
            handler.removeCallbacks(presentationFinished);
            if (hud != null) {
                hud.setAnimating(false);
                hud.update(snapshot, tiles.get(selected), busy);
            }
            invalidate();
        }

        JSONObject restoredViewport;
        boolean moved, needsInitialView = true;
        int[] bounds = {0, 0, 1, 1};
        final ScaleGestureDetector scale;
        final GestureDetector longPress;
        final android.util.SparseArray<Float> trenchAttackAngles = new android.util.SparseArray<>();
        final android.util.SparseArray<Float> trenchAnimFrom = new android.util.SparseArray<>();
        final android.util.SparseArray<Long> trenchAnimStartMs = new android.util.SparseArray<>();
        int pressedSource = -1;
        boolean openedPreview;
        MapView(Context context) {
            super(context);
            setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);
            setFocusable(true);
            longPress = new GestureDetector(context, new GestureDetector.SimpleOnGestureListener() {
                @Override public boolean onDown(MotionEvent event) { return true; }
                @Override public void onLongPress(MotionEvent event) {
                    if (!moved && pressedSource >= 0 && pressedSource == selected)
                        openedPreview = previewOrder(hit(event.getX(), event.getY()));
                }
            });
            scale = new ScaleGestureDetector(context, new ScaleGestureDetector.SimpleOnScaleGestureListener() {
                @Override
                public boolean onScale(ScaleGestureDetector d) {
                    zoomAt(d.getScaleFactor(), d.getFocusX(), d.getFocusY());
                    moved = true;
                    return true;
                }
            });
        }
        private void updateTiles(JSONArray rows, boolean newMap) throws JSONException {
            boolean replace = newMap || renderedRows == null || tiles.size() != rows.length();
            if (!replace && rows == renderedRows) return;
            ArrayList<int[]> changes = new ArrayList<>();
            ArrayList<Integer> removed = new ArrayList<>();
            // DisplaySnapshot keeps unchanged rows immutable across commands. Decode all
            // changes before publishing so a malformed packet cannot leave half a map.
            for (int i = 0; i < rows.length(); i++) {
                JSONArray row = rows.getJSONArray(i);
                JSONArray previous = replace ? null : renderedRows.getJSONArray(i);
                if (row == previous) continue;
                int[] values = new int[row.length()];
                for (int j = 0; j < values.length; j++) values[j] = row.getInt(j);
                if (previous != null && previous.getInt(0) != values[0]) removed.add(previous.getInt(0));
                changes.add(values);
            }
            if (replace) {
                tiles.clear();
                activeOverlayTiles.clear();
            }
            for (int id : removed) {
                tiles.remove(id);
                activeOverlayTiles.remove(id);
            }
            if (replace || !removed.isEmpty()) background.invalidate();
            for (int[] tile : changes) {
                if (tile[4] >= 0 || tile[12] == 1 || tile[9] >= 0 || tile[26] >= 0) activeOverlayTiles.put(tile[0], tile);
                else activeOverlayTiles.remove(tile[0]);
                int[] old = tiles.put(tile[0], tile);
                if (old == null) {
                    background.invalidate();
                    continue;
                }
                boolean dynamicChanged = old.length != tile.length ||
                    (tile.length > 35 && (old[31] != tile[31] || old[32] != tile[32] ||
                                          old[33] != tile[33] || old[34] != tile[34] || old[35] != tile[35]));
                if (dynamicChanged || old[1] != tile[1] || (old[2] != tile[2] && (tile[1] != 1 || tile[9] >= 0)) ||
                    old[9] != tile[9] || old[10] != tile[10] ||
                    old[21] != tile[21] || old[12] != tile[12] || old[26] != tile[26] ||
                    old[13] != tile[13] || old[14] != tile[14]) {
                    background.invalidateFieldTile(tile[0], width, true, true);
                    // A coastal city's label may be displaced from its board
                    // hex. Reconsider label placement even outside terrain overscan.
                    if (tile[9]>=0 || old[9]>=0 || areaNames.has(Integer.toString(tile[0])))
                        background.invalidateLabels();
                } else if ((old[4] < 0) != (tile[4] < 0)) {
                    // A ship, city garrison, or trench garrison changes baked foreground cover or country title visibility.
                    background.invalidateFieldTile(tile[0], width, tile[26] >= 0, tile[1]!=1 && tile[2]>=0 && tile[9]<0);
                }
            }
            renderedRows = rows;
        }
        void update(JSONObject data, boolean newMap) throws JSONException {
            JSONObject nextCountries = data.getJSONObject("visualCountries");
            art.selectBoard(data.getString("session"));
            JSONObject nextAreaNames = art.areaNames(data.getString("session"));
            if (newMap || width != data.getInt("width") ||
                !visualCountries.toString().equals(nextCountries.toString()) || areaNames != nextAreaNames) background.invalidate();
            areaNames = nextAreaNames;
            width = data.getInt("width");
            visualCountries = nextCountries;
            selected = data.getInt("selected");
            counterattackPreviews = data.getJSONObject("counterattackPreviews");
            orders.load(data.getJSONArray("moveParents"));
            orders.loadForecasts(data.optJSONObject("tacticalForecasts"));
            steadyTargets.clear();
            JSONArray steady = data.optJSONArray("steadyTargets");
            if (steady != null)
                for (int i = 0; i < steady.length(); i++) steadyTargets.add(steady.getInt(i));
            country = data.getInt("countryId");
            playerCountry = data.getInt("playerCountry");
            playerGroup = data.getInt("playerGroup");
            JSONArray b = data.getJSONArray("bounds");
            for (int i = 0; i < 4; i++)
                bounds[i] = b.getInt(i);
            updateTiles(data.getJSONArray("tiles"), newMap);
            keyLeft=Integer.MIN_VALUE;
            moves.clear();
            targets.clear();
            for (int i = 0; i < data.getJSONArray("moves").length(); i++)
                moves.add(data.getJSONArray("moves").getInt(i));
            for (int i = 0; i < data.getJSONArray("targets").length(); i++)
                targets.add(data.getJSONArray("targets").getInt(i));
            orders.setDestinations(moves,targets,width);
            if (selected < 0 && moves.isEmpty() && targets.isEmpty()) {
                overlays = activeOverlayTiles.values().toArray(new int[0][]);
            } else {
                TreeMap<Integer, int[]> combined = new TreeMap<>(activeOverlayTiles);
                if (selected >= 0) {
                    int[] sel = tiles.get(selected);
                    if (sel != null) combined.put(selected, sel);
                }
                for (int id : moves) {
                    int[] cell = tiles.get(id);
                    if (cell != null) combined.put(id, cell);
                }
                for (int id : targets) {
                    int[] cell = tiles.get(id);
                    if (cell != null) combined.put(id, cell);
                }
                overlays = combined.values().toArray(new int[0][]);
            }
            if (newMap) {
                discardPresentation();
                trenchAttackAngles.clear();
                trenchAnimFrom.clear();
                trenchAnimStartMs.clear();
                aiViewSaved = false;
                restoredViewport = data.optJSONObject("viewport");
            }
            needsInitialView |= newMap;
            if (needsInitialView && getWidth() > 0 && getHeight() > 0)
                initializeView();
            if (data.getBoolean("ai") && !aiViewSaved && !needsInitialView) {
                playerViewX = offsetX;
                playerViewY = offsetY;
                playerViewRadius = radius;
                aiViewSaved = true;
            } else if (!data.getBoolean("ai") && aiViewSaved && !presenting()) {
                radius = playerViewRadius;
                panTo(playerViewX, playerViewY);
                aiViewSaved = false;
            }
            JSONObject event = data.optJSONObject("presentation");
            if (event != null && event.optLong("sequence") > presentationSequence) {
                presentationSequence = event.getLong("sequence");
                if (!"move".equals(event.optString("kind"))) {
                    int atkFrom = event.optInt("source", -1);
                    int atkTo = event.optInt("target", -1);
                    int[] dstTile = tiles.get(atkTo);
                    if (atkFrom >= 0 && atkTo >= 0 && dstTile != null && dstTile[26] >= 0) {
                        long nowMs = SystemClock.uptimeMillis();
                        float prevPhi = TrenchRenderer.resolveDefenseAngle(
                                dstTile, tiles, width, trenchAttackAngles, trenchAnimFrom, trenchAnimStartMs, nowMs);
                        float hitPhi = TrenchRenderer.groundAngleBetween(atkTo, atkFrom, width);
                        trenchAnimFrom.put(atkTo, prevPhi);
                        trenchAnimStartMs.put(atkTo, nowMs);
                        trenchAttackAngles.put(atkTo, hitPhi);
                        lastInteractionMs = nowMs;
                    }
                }
                if (visible) {
                    try {
                        boolean computer = event.getJSONArray("actor").getInt(2) != playerCountry;
                        float rate = displayedOptions == null ? 1 : displayedOptions.animationRate(computer);
                        long cameraDelay = 0;
                        if (computer && !needsInitialView) {
                            int from = event.getInt("source"), to = event.getInt("target");
                            if (art.tacticalOcean(width)) {
                                cameraDelay = followWorldAction(from, to, event.optJSONArray("path"));
                            } else {
                                float centerX = (BattlefieldArt.worldX(from, width) +
                                                 BattlefieldArt.worldX(to, width)) / 2f;
                                float centerY = (BattlefieldArt.worldY(from, width) +
                                                 BattlefieldArt.worldY(to, width)) / 2f;
                                cameraDelay = panTo(getWidth() / 2f - centerX * radius / 36,
                                                    getHeight() / 2f - centerY * radius / 36);
                            }
                        }
                        actionPresentation = new BattlePresentation(art, audio, event, visualCountries, width,
                                                                    rate, cameraDelay);
                        handler.removeCallbacks(presentationFinished);
                        handler.postDelayed(presentationFinished, actionPresentation.duration);
                    } catch (java.io.IOException failure) {
                        throw new JSONException("行动画面加载失败：" + failure.getMessage());
                    }
                }
            }
            if (hud != null)
                hud.setAnimating(presenting());
            invalidate();
            sendAccessibilityEvent(AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
        }
        float x(int id) { return offsetX + BattlefieldArt.worldX(id, width) * radius / 36; }
        float y(int id) { return offsetY + BattlefieldArt.worldY(id, width) * radius / 36; }
        int playerFocusTile() {
            if (WorldConquestMenu.isWorld(snapshot.optString("session")) && worldMenu != null) {
                JSONObject opening = menuForSession(snapshot.optString("session")).openings.optJSONObject(playerCountry);
                if (opening != null && tiles.containsKey(opening.optInt("tile"))) return opening.optInt("tile");
            }
            int unit = -1, territory = -1;
            for (int[] tile : tiles.values()) {
                if (tile[2] != playerCountry)
                    continue;
                if (tile[21] >= 0)
                    return tile[0];
                if (unit < 0 && tile[4] >= 0)
                    unit = tile[0];
                if (territory < 0)
                    territory = tile[0];
            }
            return unit >= 0 ? unit : territory;
        }
        void initializeView() {
            // Original battle entry uses normal artwork scale, not a world overview.
            // Focus is local presentation only; tutorial scripts may replace it.
            radius = 36 * tutorialScale();
            int id = playerFocusTile();
            float centerX = id >= 0 ? BattlefieldArt.worldX(id, width)
                                   : (bounds[0] + bounds[2] - 1) * 32 - 16;
            float centerY = id >= 0 ? BattlefieldArt.worldY(id, width)
                                   : (bounds[1] + bounds[3] - 1) * 27 - 54;
            if (restoredViewport != null) {
                centerX = (float)restoredViewport.optDouble("x");
                centerY = (float)restoredViewport.optDouble("y");
                radius = Math.max(dp(5), Math.min(dp(70),
                    (float)restoredViewport.optDouble("scale") * 36 * tutorialScale()));
                restoredViewport = null;
            }
            offsetX = getWidth() / 2f - centerX * radius / 36;
            offsetY = getHeight() / 2f - centerY * radius / 36;
            needsInitialView = false;
            syncZoomTier();
        }
        ViewportCapture captureViewport() {
            if (needsInitialView || tiles.isEmpty() || !snapshot.has("slot") || snapshot.has("tutorial") ||
                getWidth() <= 0 || getHeight() <= 0)
                return null;
            float centerX = (getWidth() / 2f - offsetX) * 36 / radius;
            float centerY = (getHeight() / 2f - offsetY) * 36 / radius;
            return new ViewportCapture(snapshot.optLong("musicSequence", -1), centerX, centerY,
                                       radius / (36 * tutorialScale()));
        }
        void focusUnit() {
            int id = tiles.containsKey(selected) ? selected : playerFocusTile();
            focusTile(id);
        }
        void chooseWorldSite() {
            ArrayList<Integer> sites = new ArrayList<>();
            ArrayList<String> labels = new ArrayList<>();
            for (int[] tile : tiles.values()) {
                String name = areaNames.optString(Integer.toString(tile[0]));
                if (name.isEmpty()) continue;
                sites.add(tile[0]);
                String owner = WorldConquestMenu.control(tile, playerCountry, playerGroup);
                labels.add(name + " · " + owner + (tile[12] != 0 ? "目标旗" : ""));
            }
            String[] options = labels.toArray(new String[0]);
            String[] terms = new String[options.length];
            for (int i=0; i<terms.length; i++) terms[i] = options[i] + " " + sites.get(i);
            GameDialog.choices(MainActivity.this, art, tutorialScale(), "定位城市与港口",
                    options, terms, i -> focusTile(sites.get(i)));
        }
        void focusTile(int id) {
            if (id >= 0) {
                radius = 36 * tutorialScale();
                needsInitialView = false;
                float hudScale = Math.min(getWidth() / 480f, getHeight() / 320f);
                panTo(getWidth() / 2f - BattlefieldArt.worldX(id, width) * radius / 36,
                      getHeight() / 2f - BattlefieldArt.worldY(id, width) * radius / 36 - 18f * hudScale);
            }
        }
        long followWorldAction(int from, int to, JSONArray path) throws JSONException {
            if (cameraAnimation != null)
                cameraAnimation.cancel();
            // Include bends in the commanded route, formations, and the HUD at the screen edges.
            float left = Math.min(x(from), x(to)), right = Math.max(x(from), x(to));
            float top = Math.min(y(from), y(to)), bottom = Math.max(y(from), y(to));
            for (int i = 0; path != null && i < path.length(); i++) {
                int tile = path.getInt(i);
                left = Math.min(left, x(tile));
                right = Math.max(right, x(tile));
                top = Math.min(top, y(tile));
                bottom = Math.max(bottom, y(tile));
            }
            float hudScale = Math.min(getWidth() / 480f, getHeight() / 320f);
            float side = Math.max(radius * 1.4f, 55 * hudScale);
            float vertical = Math.max(radius * 1.8f, 64 * hudScale);
            boolean underReport = left < 229 * hudScale + radius && top < 118 * hudScale + radius;
            if (!underReport && left >= side && right <= getWidth() - side &&
                top >= vertical && bottom <= getHeight() - Math.max(vertical, 78f * hudScale))
                return 0;

            float dx = getWidth() / 2f - (left + right) / 2f;
            float dy = (getHeight() - 28f * hudScale) / 2f - (top + bottom) / 2f;
            // Distant theaters have disjoint viewports. Put the camera on the new action immediately.
            if (Math.abs(dx) >= getWidth() || Math.abs(dy) >= getHeight()) {
                offsetX += dx;
                offsetY += dy;
                invalidate();
                return 0;
            }
            return panTo(offsetX + dx, offsetY + dy);
        }
        long panTo(float toX, float toY) {
            if (cameraAnimation != null)
                cameraAnimation.cancel();
            scroller.forceFinished(true);
            lastInteractionMs = SystemClock.uptimeMillis();
            if (Math.abs(toX - offsetX) < .5f && Math.abs(toY - offsetY) < .5f)
                return 0;
            final float fromX = offsetX, fromY = offsetY;
            long duration = displayedOptions == null ? 1111 : displayedOptions.cameraDuration();
            cameraAnimation = android.animation.ValueAnimator.ofFloat(0, 1);
            cameraAnimation.setDuration(duration);
            cameraAnimation.setInterpolator(cameraInterpolator);
            cameraAnimation.addUpdateListener(animation -> {
                float fraction = (float)animation.getAnimatedValue();
                offsetX = fromX + (toX - fromX) * fraction;
                offsetY = fromY + (toY - fromY) * fraction;
                postInvalidateOnAnimation();
            });
            cameraAnimation.start();
            sendAccessibilityEvent(AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
            return duration;
        }
        void zoomBy(float factor) { zoomAt(factor, getWidth() / 2f, getHeight() / 2f); }
        float currentZoom() {
            if (getWidth() <= 0 || getHeight() <= 0) return 1f;
            return radius / (36f * Math.min(getWidth() / 640f, getHeight() / 320f));
        }
        void syncZoomTier() {
            if (hud != null) hud.setZoomTier(TheaterOverlay.zoomTier(currentZoom()));
        }
        void setZoom(float targetZoom) {
            if (getWidth() <= 0 || getHeight() <= 0) return;
            float targetRadius = targetZoom * 36f * Math.min(getWidth() / 640f, getHeight() / 320f);
            zoomAt(targetRadius / radius, getWidth() / 2f, getHeight() / 2f);
        }
        void zoomAt(float factor, float focusX, float focusY) {
            float next = Math.max(dp(5), Math.min(dp(70), radius * factor));
            factor = next / radius;
            offsetX = focusX + (offsetX - focusX) * factor;
            offsetY = focusY + (offsetY - focusY) * factor;
            radius = next;
            if (cameraAnimation != null)
                cameraAnimation.cancel();
            scroller.forceFinished(true);
            lastInteractionMs = SystemClock.uptimeMillis();
            syncZoomTier();
            postInvalidateOnAnimation();
            sendAccessibilityEvent(AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
        }
        boolean shown(int id) {
            float px = x(id), py = y(id);
            return px > 0 && px < getWidth() && py > 0 && py < getHeight();
        }
        String describe(int[] t) {
            String[] names = {"步兵", "骑兵", "炮兵", "海军", "要塞"};
            String areaName = areaNames.optString(Integer.toString(t[0]));
            return (areaName.isEmpty() ? "" : areaName + " ") + (t[4] >= 0
                        ? (BattlefieldArt.embarked(t) ? "运输船上的" : "") + names[t[4]] + " 兵力 " + t[5] + "/" + t[6] + " 移动 " + t[7] + " 士气 " + t[15] +
                              (t[8] != 0 ? " 本回合不可攻击" : "") +
                              (t[11] >= 0 ? " " + label("commanders", Integer.toString(t[11]), "将领 " + t[11])
                                          : "")
                    : t[9] >= 0 ? "建筑 " + t[10] + " 级"
                                : "空地") +
                (t.length >= 38 && t[9] >= 0 && t[31] >= 0
                    ? " 人口 " + t[36] + " 繁荣 " + t[37] + " 耐久 " + t[32] + "%" : "") +
                (t.length >= 34 && t[26] >= 0 ? " 工事耐久 " + t[33] + "%" : "") +
                " 国家 " + t[2] + (t[4] >= 0 && BattlefieldArt.forceCountry(t) != t[2]
                        ? " 驻军所属国 " + BattlefieldArt.forceCountry(t) : "") + (t[12] == 1 ? " 目标地块" : "") +
                (t[25] == 1 ? " 目标部队" : "") + (moves.contains(t[0]) ? " 可移动" : "") +
                (targets.contains(t[0]) ? " 可攻击" : "");
        }
        @Override
        protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            canvas.drawColor(0xff446889);
            if (tiles.isEmpty() || art == null || starting || homeMenu != null || !visible ||
                (busy && !background.hasTerrain()))
                return;
            if (needsInitialView)
                initializeView();
            if (scroller.computeScrollOffset()) {
                offsetX = scroller.getCurrX();
                offsetY = scroller.getCurrY();
                lastInteractionMs = SystemClock.uptimeMillis();
            }
            int saved = canvas.save();
            try {
                String session = snapshot.optString("session");
                android.os.Trace.beginSection("EW4 map background");
                try {
                    background.prepare(getWidth(), getHeight(), width, offsetX, offsetY, radius, art, tiles,
                                       session, visualCountries, areaNames,
                                       displayedOptions != null && displayedOptions.grid, paint, hex);
                } finally {
                    android.os.Trace.endSection();
                }
                // LAYERS 1-5: Baked landscape, ground decals, L3 trenches, L4 settlements, L5 parapets/damage.
                float impactOffset = presenting() ? actionPresentation.currentShake() : 0f;
                if (impactOffset != 0f) canvas.translate(impactOffset, impactOffset * 0.55f);
                background.drawTerrain(canvas);

                int worldSave = canvas.save();
                canvas.translate(offsetX, offsetY);
                canvas.scale(radius / 36, radius / 36);
                Rect clip = canvas.getClipBounds();
                updateTerritoryKey(clip);
                long elapsed = SystemClock.uptimeMillis() - animationStart;
                boolean world = art.tacticalOcean(width);
                float formationScale = world ? BattlefieldArt.WORLD_FORMATION_SCALE : 1;
                float displayScale = formationScale * radius / 36;
                float zoomNow = currentZoom();
                PoliticalMap countries = art.politics(session);

                // Floor reach zone & selected hex border beneath units and portraits.
                if (!presenting()) {
                    orders.drawReach(canvas);
                    if (selected >= 0 && tiles.containsKey(selected)) {
                        float spx = BattlefieldArt.worldX(selected, width), spy = BattlefieldArt.worldY(selected, width);
                        BattlefieldBackground.tileShape(hex, spx, spy);
                        paint.setStyle(Paint.Style.STROKE);
                        paint.setStrokeJoin(Paint.Join.ROUND);
                        paint.setStrokeCap(Paint.Cap.ROUND);
                        paint.setStrokeWidth(3.2f);
                        paint.setColor(0x88221608);
                        canvas.drawPath(hex, paint);
                        paint.setStrokeWidth(1.8f);
                        paint.setColor(0xfff0ce78);
                        canvas.drawPath(hex, paint);
                        paint.setStrokeWidth(0.85f);
                        paint.setColor(0xfffff4cb);
                        canvas.drawPath(hex, paint);
                        paint.setStyle(Paint.Style.FILL);
                    }
                }

                // LAYER 6: Unit bodies, muster tents & dynamic attack-facing fieldworks sorted top-to-bottom by Y.
                long nowUptime = SystemClock.uptimeMillis();
                for (int[] t : overlays) {
                    float px = BattlefieldArt.worldX(t[0], width), py = BattlefieldArt.worldY(t[0], width);
                    if (px < clip.left - 150 || px > clip.right + 150 || py < clip.top - 150 || py > clip.bottom + 150)
                        continue;
                    if (t[9] >= 0 && (t[14] > 0 || (t.length > 32 && t[32] < 60))) {
                        int smokeSave = canvas.save();
                        canvas.translate(px, py);
                        int durTier = t.length > 32 ? ArtInterfaces.durabilityTier(t[32]) : 2;
                        art.decals.drawLiveBattleSmoke(canvas, durTier, t[14] > 0, elapsed, t[0]);
                        canvas.restoreToCount(smokeSave);
                    }
                    boolean fieldFort = t[9] < 0 && t[26] >= 0 && t[1] != 1;
                    boolean replacedByCombatAnim = presenting() && !actionPresentation.moving && actionPresentation.replaces(t[0]);
                    boolean replacedByMoveAnim = presenting() && actionPresentation.moving && actionPresentation.replaces(t[0]);

                    if (fieldFort && !replacedByCombatAnim) {
                        float fortPhi = TrenchRenderer.resolveDefenseAngle(
                                t, tiles, width, trenchAttackAngles, trenchAnimFrom, trenchAnimStartMs, nowUptime);
                        int soil = art.soilColor(px, py);
                        int ownerCol = (t[4] < 0 && t[2] >= 0) ? countries.nation(t[2]).color : 0;
                        if (t[4] < 0 || replacedByMoveAnim) {
                            int fortSave = canvas.save();
                            canvas.translate(px, py);
                            art.trenches.drawDirectionalParapet(canvas, t, soil, fortPhi, true, true, ownerCol);
                            canvas.restoreToCount(fortSave);
                            continue;
                        }
                        int backSave = canvas.save();
                        canvas.translate(px, py);
                        art.trenches.drawDirectionalParapet(canvas, t, soil, fortPhi, true, false, 0);
                        canvas.restoreToCount(backSave);

                        int savedFacing = t[19];
                        if (Math.abs(Math.cos(fortPhi)) > 0.20) {
                            t[19] = Math.cos(fortPhi) >= 0.0 ? 1 : 0;
                        }
                        int tileSave = canvas.save();
                        canvas.translate(px, py + 4.2f);
                        String nation = visualCountries.optString(Integer.toString(BattlefieldArt.forceCountry(t)), "");
                        canvas.scale(formationScale * 0.88f, formationScale * 0.88f);
                        if (t.length > 35 && (t[35] & 4) != 0) art.decals.drawMusterCampL6(canvas);
                        if (!art.unit(canvas, t, nation, elapsed, displayScale, x(t[0]), y(t[0]), world)) {
                            paint.setColor(Color.MAGENTA);
                            paint.setTextSize(20);
                            canvas.drawText("?", 0, 0, paint);
                        }
                        canvas.restoreToCount(tileSave);
                        t[19] = savedFacing;

                        int frontSave = canvas.save();
                        canvas.translate(px, py);
                        art.trenches.drawDirectionalParapet(canvas, t, soil, fortPhi, false, true, 0);
                        canvas.restoreToCount(frontSave);
                        continue;
                    }

                    if (t[4] < 0 || (presenting() && actionPresentation.replaces(t[0]))) continue;
                    boolean garrisoned = t[9] >= 0 && t[1] != 1;
                    float garrisonScale = garrisoned ? ((t[9] == 0 || t[9] == 3) ? 0.72f : 0.78f) : 1.0f;
                    float gx = garrisoned ? 5.5f : 0f;
                    float gy = garrisoned ? 7.2f : 0f;
                    int tileSave = canvas.save();
                    canvas.translate(px + gx, py + gy);
                    String nation = visualCountries.optString(Integer.toString(BattlefieldArt.forceCountry(t)), "");
                    canvas.scale(formationScale * garrisonScale, formationScale * garrisonScale);
                    if (t.length > 35 && (t[35] & 4) != 0) art.decals.drawMusterCampL6(canvas);
                    if (!art.unit(canvas, t, nation, elapsed, displayScale, x(t[0]), y(t[0]), world)) {
                        paint.setColor(Color.MAGENTA);
                        paint.setTextSize(20);
                        canvas.drawText("?", 0, 0, paint);
                    }
                    canvas.restoreToCount(tileSave);
                }

                // LAYER 7 (world-space): Settlement flags/seals/pips, unit HP/commander badges, objective pins.
                for (int[] t : overlays) {
                    float px = BattlefieldArt.worldX(t[0], width), py = BattlefieldArt.worldY(t[0], width);
                    if (px < clip.left - 150 || px > clip.right + 150 || py < clip.top - 150 || py > clip.bottom + 150)
                        continue;
                    if (t[9] >= 0) {
                        art.drawSettlementStatusL7(canvas, t, session, countries, visualCountries, zoomNow, width);
                    }
                    if (t[4] >= 0 && (!presenting() || !actionPresentation.replaces(t[0]))) {
                        String nation = visualCountries.optString(Integer.toString(BattlefieldArt.forceCountry(t)), "");
                        boolean garrisoned = t[9] >= 0 && t[1] != 1;
                        float gy = garrisoned ? 3.2f : 0f;
                        int tileSave = canvas.save();
                        canvas.translate(px, py + gy);
                        canvas.scale(formationScale, formationScale);
                        art.unitStatus(canvas, t, playerCountry, playerGroup, t[0] == selected, world, nation);
                        canvas.restoreToCount(tileSave);
                    }
                    if (t[12] == 1) {
                        paint.setColor(0xff745f3d);
                        canvas.drawCircle(px - 18, py - 14, 3.8f, paint);
                        paint.setColor(0xffead4a0);
                        canvas.drawCircle(px - 18, py - 14, 2.8f, paint);
                        paint.setColor(0xff795e37);
                        canvas.drawLine(px - 19, py - 13, px - 17, py - 15, paint);
                    }
                }
                canvas.restoreToCount(worldSave);

                // LAYER 7 (screen-space): Settlement & city labels and nation titles above terrain and units.
                background.drawLabels(canvas);
                background.drawPlacedTitles(canvas, zoomNow);

                // LAYER 8: Interactive highlights (targets, march route arrows, tactical lens, combat effects).
                canvas.translate(offsetX, offsetY);
                canvas.scale(radius / 36, radius / 36);
                if (!presenting()) {
                    for (int tid : targets) {
                        if (tiles.containsKey(tid)) {
                            orders.attackTargetSight(canvas, tid, BattlefieldArt.worldX(tid, width),
                                                     BattlefieldArt.worldY(tid, width));
                        }
                    }
                    orders.draw(canvas);
                    theaterOverlay.draw(canvas, snapshot, tiles, width, zoomNow);
                    for (int tid : targets) {
                        if (tiles.containsKey(tid)) {
                            orders.attackTargetFloat(canvas, tid, BattlefieldArt.worldX(tid, width),
                                                     BattlefieldArt.worldY(tid, width), tiles.get(tid));
                        }
                    }
                } else {
                    actionPresentation.draw(canvas, tiles, playerCountry, playerGroup);
                }
                canvas.restoreToCount(saved);
                saved = canvas.save();
            } catch (Exception failure) {
                if (artFailure.isEmpty()) {
                    artFailure = failure.toString();
                    android.util.Log.e("EW4Art", "Battlefield rendering failed", failure);
                    handler.post(() -> error("原版素材绘制失败：" + artFailure));
                }
            } finally {
                paint.setShader(null);
                paint.setColorFilter(null);
                canvas.restoreToCount(saved);
            }
            if (visible && artFailure.isEmpty()) {
                boolean activeMotion = presenting()
                        || (cameraAnimation != null && cameraAnimation.isRunning())
                        || !scroller.isFinished()
                        || scale.isInProgress()
                        || (SystemClock.uptimeMillis() - lastInteractionMs < 1600L);
                if (activeMotion) {
                    postInvalidateOnAnimation();
                } else {
                    postInvalidateDelayed(90);
                }
            }
        }
        int hit(float px, float py) {
            float best = radius * radius;
            int found = -1;
            for (int id : tiles.keySet()) {
                float dx = px - x(id), dy = py - y(id), distance = dx * dx + dy * dy;
                if (distance < best) {
                    best = distance;
                    found = id;
                }
            }
            return found;
        }
        @Override public void clickTile(int id) {
            if (!busy && !presenting() && id >= 0)
                guided("area", id, () -> submit(() -> nativeAction(1, id), false));
        }
        @Override public boolean previewOrder(int target) {
            if (busy || presenting()) return false;
            if (moves.contains(target) && orders.preview(target,width)) {
                announceForAccessibility("行军路线 · "+orders.steps()+" 格");
                invalidate();
                return true;
            }
            String message = counterattackPreviews.optString(Integer.toString(target));
            if (message.isEmpty() || busy || !visible || starting || presenting() || dialogShowing ||
                tutorialState() != null || homeMenu != null || !targets.contains(target))
                return false;
            final int source = selected;
            int[] atkTile = tiles.get(source);
            int[] defTile = tiles.get(target);
            if (atkTile == null || defTile == null) return false;
            String atkNat = visualCountries.optString(Integer.toString(BattlefieldArt.forceCountry(atkTile)), "");
            int defCid = defTile[4] >= 0 ? BattlefieldArt.forceCountry(defTile) : defTile[2];
            String defNat = visualCountries.optString(Integer.toString(defCid), "");
            boolean worldBoard = WorldConquestMenu.isWorld(snapshot.optString("session"));
            Runnable attackCmd = () -> {
                if (selected == source && !busy && !presenting()) {
                    submit(() -> nativeAction(1, target), false);
                }
            };
            Runnable steadyCmd = steadyTargets.contains(target) ? () -> {
                if (selected == source && !busy && !presenting()) {
                    submit(() -> nativeAction(10, target), false);
                }
            } : null;
            dialogShowing = true;
            GameDialog previewDlg = GameDialog.combatPreview(
                    MainActivity.this, art, tutorialScale(), atkTile, defTile, atkNat, defNat,
                    orders.forecast(target), message, worldBoard, attackCmd, steadyCmd);
            previewDlg.setOnDismissListener(d -> dialogShowing = false);
            return true;
        }
        @Override
        public boolean onTouchEvent(android.view.MotionEvent e) {
            if (velocityTracker == null) velocityTracker = android.view.VelocityTracker.obtain();
            velocityTracker.addMovement(e);
            scale.onTouchEvent(e);
            longPress.onTouchEvent(e);
            lastInteractionMs = SystemClock.uptimeMillis();
            switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                if (cameraAnimation != null)
                    cameraAnimation.cancel();
                scroller.forceFinished(true);
                downX = lastX = e.getX();
                downY = lastY = e.getY();
                moved = false;
                openedPreview = false;
                pressedSource = busy || presenting() ? -1 : selected;
                return true;
            case MotionEvent.ACTION_POINTER_DOWN:
                scroller.forceFinished(true);
                moved = true;
                pressedSource = -1;
                return true;
            case MotionEvent.ACTION_MOVE:
                if (!scale.isInProgress() && e.getPointerCount() == 1) {
                    if (Math.hypot(e.getX() - downX, e.getY() - downY) > dp(5))
                        moved = true;
                    if (moved) {
                        offsetX += e.getX() - lastX;
                        offsetY += e.getY() - lastY;
                        postInvalidateOnAnimation();
                    }
                    lastX = e.getX();
                    lastY = e.getY();
                }
                return true;
            case MotionEvent.ACTION_UP:
                if (!moved && !openedPreview && !scale.isInProgress()) {
                    performClick();
                    clickTile(hit(e.getX(), e.getY()));
                } else if (moved && !scale.isInProgress() && velocityTracker != null) {
                    velocityTracker.computeCurrentVelocity(1000);
                    float vx = velocityTracker.getXVelocity();
                    float vy = velocityTracker.getYVelocity();
                    if (Math.hypot(vx, vy) > dp(140)) {
                        scroller.fling(Math.round(offsetX), Math.round(offsetY),
                                Math.round(vx), Math.round(vy),
                                -100000, 100000, -100000, 100000);
                        postInvalidateOnAnimation();
                    }
                }
                if (velocityTracker != null) {
                    velocityTracker.recycle();
                    velocityTracker = null;
                }
                sendAccessibilityEvent(AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
                return true;
            case MotionEvent.ACTION_CANCEL:
                scroller.forceFinished(true);
                if (velocityTracker != null) {
                    velocityTracker.recycle();
                    velocityTracker = null;
                }
                return true;
            }
            return true;
        }
        @Override
        public boolean performClick() {
            super.performClick();
            return true;
        }
        @Override
        public AccessibilityNodeProvider getAccessibilityNodeProvider() {
            return accessibility;
        }
    }
}
