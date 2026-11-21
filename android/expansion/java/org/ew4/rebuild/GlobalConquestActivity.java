package org.ew4.rebuild;

import static org.ew4.rebuild.WorldDialogTheme.*;
import static org.ew4.rebuild.WorldEquipmentLabels.*;

import org.ew4.rebuild.WorldMapIcons.*;

import android.app.Activity;
import android.app.Dialog;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Typeface;
import android.os.Bundle;
import android.os.SystemClock;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.util.ArrayList;
import java.util.List;

/**
 * Original EW4-styled Android HUD & control shell over the C++20 GlobalWorld + GLES 3.0 engine.
 */
public final class GlobalConquestActivity extends Activity implements Ew4GLSurfaceView.Listener, WorldDialogActions {
    private WorldDialogTheme theme;
    private WorldLogisticsDialogs logistics;
    private WorldDiplomacyDialogs diplomacy;
    static {
        System.loadLibrary("ew4_android");
    }

    private static final String WORLD_ASSET = "global/global_world_768x384.ewg3";
    private static final String SAVE_FILENAME = "global_conquest_v3.ewg3";

    private static final int[] RECRUIT_TYPES = {
        0, 1, 2, 3, 4, 5,
        6, 7, 8, 9,
        10, 11, 12, 13,
        14, 15, 16, 17
    };
    private static final String[] RECRUIT_SPRITES = {
        "recruit_militia.png", "recruit_line.png", "recruit_light.png",
        "recruit_grenadier.png", "recruit_guard.png", "recruit_machinegun.png",
        "recruit_lightcavalry.png", "recruit_heavycavalry.png",
        "recruit_musketcavalry.png", "recruit_armoredcar.png",
        "recruit_lightartillery.png", "recruit_heavyartillery.png",
        "recruit_fortressartillery.png", "recruit_rocket.png",
        "recruit_cruiser.png", "recruit_frigate.png",
        "recruit_battleship.png", "recruit_ironclads.png"
    };
    private static final String[] RECRUIT_ATLAS = {
        "image_recruit2", "image_recruit2", "image_recruit",
        "image_recruit", "image_recruit", "image_recruit2",
        "image_recruit2", "image_recruit2",
        "image_recruit2", "image_recruit",
        "image_recruit2", "image_recruit2",
        "image_recruit", "image_recruit2",
        "image_recruit", "image_recruit",
        "image_recruit", "image_recruit2"
    };
    private static final String[] RECRUIT_LABELS = {
        "民兵", "线列步兵", "轻步兵", "掷弹兵", "近卫步兵", "机枪兵",
        "轻骑兵", "重骑兵", "近卫骑兵", "装甲战车",
        "轻炮兵", "重炮兵", "要塞巨炮", "火箭炮",
        "巡洋舰", "护卫舰", "战列舰", "铁甲主力舰"
    };
    private static final String[] RECRUIT_COSTS = {
        "60金/12工", "60金/12工", "60金/12工", "60金/12工", "60金/12工", "60金/12工",
        "78金/12工", "78金/12工", "78金/12工", "78金/12工",
        "90金/26工", "90金/26工", "90金/26工", "90金/26工",
        "110金/34工", "110金/34工", "110金/34工", "110金/34工"
    };

    private BattlefieldArt art;
    private BattleAudio audio;
    private Bitmap itemAtlas;
    private Ew4GLSurfaceView glView;
    private MapLabelOverlayView labelOverlay;
    private WorldMinimapView modalMinimapView;
    private boolean startPickerShown = false;

    // Top-left 3-resource EW4 bronze HUD
    private Ew4FlagView nationFlagView;
    private TextView dateClockText;
    private TextView moneyText;
    private TextView industryText;
    private TextView foodText;

    // Top-right & notice
    private TextView warBadgeChip;
    private TextView noticeToast;
    private long toastHideAtMs = 0L;

    // Bottom-right controls
    private TextView readyCountBadge;

    // Bottom-left Unit / General / Tactical Card Strip
    private LinearLayout unitCardBar;
    private Ew4PortraitView unitPortraitView;
    private TextView unitNameText;
    private TextView unitStatsText;
    private TextView unitSupplyPill;
    private LinearLayout unitTreasureRow;
    private LinearLayout unitCardButtonsRow;

    // Bottom-center City / Hub EW4 Circular Icon Dock
    private LinearLayout cityDockBar;
    private TextView cityDockTitle;
    private LinearLayout cityDockIconsRow;

    private JSONObject lastState = null;
    private String lastHudSummaryKey = "";
    private String lastSelectionBarKey = "";
    private long lastGlRequestedVersion = -1L;
    private long lastWorldStamp = -1L;
    private boolean marchOrderMode = false;
    private boolean preferCityDock = false;
    private int prevSelectedTileId = -1;
    private int armedCardId = 0;
    private int armedCorpsId = 0;

    private int currentSelectedTileId = -1;
    private int currentSelectedProvinceId = -1;
    private boolean currentGovEnabled = false;
    private int currentGovFocus = 0;
    private int currentHubId = -1;
    private int currentCorpsId = 0;
    private int currentCorpsSupplyState = 0;
    private boolean currentCorpsIsNavy = false;
    private int currentCorpsNavalMission = 0;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        applyImmersiveUi();

        try {
            art = new BattlefieldArt(this);
            art.prewarmAllAnimationsAsync();
            audio = new BattleAudio(this, art.soundFiles());
        } catch (Throwable failure) {
            android.util.Log.e("EW4Global", "Failed to load EW4 visual/audio assets", failure);
        }
        theme = new WorldDialogTheme(this, art);
        logistics = new WorldLogisticsDialogs(theme, this);
        diplomacy = new WorldDiplomacyDialogs(theme, this);
        itemAtlas = GlesGlobalBridge.loadItemAtlasBitmap(getAssets());

        int startCountry = getIntent() != null ? getIntent().getIntExtra("playerCountry", 0) : 0;
        String initJson = GlesGlobalBridge.nativeGlobalStart(getAssets(), WORLD_ASSET, startCountry);

        if (audio != null) {
            int track = (Math.abs(startCountry) % 4) + 1;
            audio.scene("global_1805", 1, "battle" + track + ".mp3", 1L);
        }

        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(0xFF0A141E);

        glView = new Ew4GLSurfaceView(this, this);
        root.addView(glView, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        labelOverlay = new MapLabelOverlayView(this);
        labelOverlay.setClickable(false);
        if (art != null) {
            labelOverlay.setEw4Presentation(art, audio);
        }
        if (itemAtlas != null) {
            labelOverlay.setItemAtlas(itemAtlas);
        }
        root.addView(labelOverlay, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        buildTopLeftResourceHud(root);
        buildTopRightIconCluster(root);
        buildNoticeToast(root);
        buildUnitBottomLeftBar(root);
        buildCityBottomCenterDock(root);
        buildBottomRightTurnControls(root);

        setContentView(root);
        showNoticeFromActionJson(initJson);
        syncUiStateNow();
    }

    @Override
    protected void onResume() {
        super.onResume();
        applyImmersiveUi();
        if (glView != null) {
            glView.onResume();
        }
        if (audio != null) {
            audio.foreground(true);
        }
    }

    @Override
    protected void onPause() {
        if (audio != null) {
            audio.foreground(false);
        }
        if (glView != null) {
            glView.onPause();
        }
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        if (audio != null) {
            audio.release();
        }
        if (glView != null) {
            glView.shutdownGl();
        }
        super.onDestroy();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            applyImmersiveUi();
        }
    }

    @SuppressWarnings("deprecation")
    private void applyImmersiveUi() {
        getWindow().getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                        | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
    }

    // -------------------------------------------------------------------------
    // Top-Left: Authentic EW4 3-Resource Bar + National Flag + Minimap
    // -------------------------------------------------------------------------
    private void buildTopLeftResourceHud(FrameLayout root) {
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);

        // Bronze-framed EW4 3-Resource plate
        LinearLayout resRow = new LinearLayout(this);
        resRow.setOrientation(LinearLayout.HORIZONTAL);
        resRow.setGravity(Gravity.CENTER_VERTICAL);
        resRow.setPadding(theme.dp(6), theme.dp(4), theme.dp(8), theme.dp(4));
        resRow.setBackground(theme.createArtBoxDrawable("board_resources.png", COL_PANEL_TOP, COL_PANEL_BOT));

        nationFlagView = new Ew4FlagView(this, art);
        nationFlagView.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                diplomacy.showCountrySwitcherDialog(false);
            }
        });
        LinearLayout.LayoutParams fLp = new LinearLayout.LayoutParams(theme.dp(26), theme.dp(19));
        fLp.rightMargin = theme.dp(6);
        resRow.addView(nationFlagView, fLp);

        dateClockText = new TextView(this);
        dateClockText.setText("1805年 · 第1回合");
        dateClockText.setTextColor(0xFFFCEBBE);
        dateClockText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
        dateClockText.setTypeface(Typeface.SERIF, Typeface.BOLD);
        LinearLayout.LayoutParams dLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        dLp.rightMargin = theme.dp(8);
        resRow.addView(dateClockText, dLp);

        moneyText = addResourceCounter(resRow, "image_recruit", "resource_small_money.png", 0xFFF7D469);
        industryText = addResourceCounter(resRow, "image_recruit", "resource_small_industry.png", 0xFFA2D6FF);
        foodText = addResourceCounter(resRow, "image_recruit", "resource_small_food.png", 0xFF9EEB9C);

        col.addView(resRow, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        FrameLayout.LayoutParams rootLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                Gravity.TOP | Gravity.START);
        rootLp.leftMargin = theme.dp(8);
        rootLp.topMargin = theme.dp(6);
        root.addView(col, rootLp);
    }

    private TextView addResourceCounter(LinearLayout parent, String atlas, String sprite, int color) {
        Ew4SpriteView icon = new Ew4SpriteView(this, art, atlas, sprite);
        LinearLayout.LayoutParams iLp = new LinearLayout.LayoutParams(theme.dp(14), theme.dp(14));
        iLp.rightMargin = theme.dp(2);
        parent.addView(icon, iLp);

        TextView tv = new TextView(this);
        tv.setText("0");
        tv.setTextColor(color);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
        tv.setTypeface(Typeface.SANS_SERIF, Typeface.BOLD);
        tv.setSingleLine(true);
        LinearLayout.LayoutParams tLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        tLp.rightMargin = theme.dp(7);
        parent.addView(tv, tLp);
        return tv;
    }

    // -------------------------------------------------------------------------
    // Top-Right: Compact Circular EW4 Icons (World Atlas, Diplomacy, Reforms/Treasures, Pause Gear)
    // -------------------------------------------------------------------------
    private void buildTopRightIconCluster(FrameLayout root) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);

        // World Atlas & Zoom Tier Popup button (keeps top-left map completely clear!)
        Ew4SpriteView atlasBtn = new Ew4SpriteView(this, art, "image_recruit2", "button_info.png");
        atlasBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                showWorldAtlasModal();
            }
        });
        row.addView(atlasBtn, new LinearLayout.LayoutParams(theme.dp(28), theme.dp(28)));

        // Diplomacy circular button + war counter dot
        FrameLayout dipWrap = new FrameLayout(this);
        Ew4SpriteView dipBtn = new Ew4SpriteView(this, art, "image_recruit3", "button_trade.png");
        dipBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                diplomacy.showDiplomacyDialog();
            }
        });
        dipWrap.addView(dipBtn, new FrameLayout.LayoutParams(theme.dp(28), theme.dp(28)));

        warBadgeChip = new TextView(this);
        warBadgeChip.setText("1");
        warBadgeChip.setTextColor(Color.WHITE);
        warBadgeChip.setTextSize(TypedValue.COMPLEX_UNIT_SP, 7.5f);
        warBadgeChip.setTypeface(Typeface.SANS_SERIF, Typeface.BOLD);
        warBadgeChip.setGravity(Gravity.CENTER);
        warBadgeChip.setBackground(theme.panelBg(0xFFC82828, 0xFF8C1414, 0xFFF7D572, 6, 0.8f));
        FrameLayout.LayoutParams wbLp = new FrameLayout.LayoutParams(theme.dp(12), theme.dp(12), Gravity.TOP | Gravity.END);
        dipWrap.addView(warBadgeChip, wbLp);

        LinearLayout.LayoutParams cLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        cLp.leftMargin = theme.dp(5);
        row.addView(dipWrap, cLp);

        // State Reforms & General Treasures circular button
        Ew4SpriteView refBtn = new Ew4SpriteView(this, art, "image_recruit2", "button_generals.png");
        refBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                logistics.showReformsAndCommandersDialog();
            }
        });
        LinearLayout.LayoutParams rBtnLp = new LinearLayout.LayoutParams(theme.dp(28), theme.dp(28));
        rBtnLp.leftMargin = theme.dp(5);
        row.addView(refBtn, rBtnLp);

        // Authentic EW4 Gear Pause Button (button_pause.png)
        Ew4SpriteView pauseBtn = new Ew4SpriteView(this, art, "image_recruit2", "button_pause.png");
        pauseBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                showPauseMenuDialog();
            }
        });
        LinearLayout.LayoutParams pBtnLp = new LinearLayout.LayoutParams(theme.dp(30), theme.dp(30));
        pBtnLp.leftMargin = theme.dp(5);
        row.addView(pauseBtn, pBtnLp);

        FrameLayout.LayoutParams rootLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                Gravity.TOP | Gravity.END);
        rootLp.topMargin = theme.dp(6);
        rootLp.rightMargin = theme.dp(10);
        root.addView(row, rootLp);
    }

    private void buildNoticeToast(FrameLayout root) {
        noticeToast = new TextView(this);
        noticeToast.setTextColor(0xFFFAF1D8);
        noticeToast.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
        noticeToast.setTypeface(Typeface.SANS_SERIF, Typeface.BOLD);
        noticeToast.setGravity(Gravity.CENTER);
        noticeToast.setPadding(theme.dp(12), theme.dp(4), theme.dp(12), theme.dp(4));
        noticeToast.setBackground(theme.panelBg(0xDE142130, 0xE60D1622, COL_GOLD, 12, 1.0f));
        noticeToast.setClickable(false);
        noticeToast.setVisibility(View.GONE);

        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        lp.topMargin = theme.dp(42);
        root.addView(noticeToast, lp);
    }

    // -------------------------------------------------------------------------
    // Bottom-Left: Authentic EW4 Commander Portrait + 3 Treasure Slots + Cards
    // -------------------------------------------------------------------------
    private void buildUnitBottomLeftBar(FrameLayout root) {
        unitCardBar = new LinearLayout(this);
        unitCardBar.setOrientation(LinearLayout.HORIZONTAL);
        unitCardBar.setGravity(Gravity.CENTER_VERTICAL);
        unitCardBar.setPadding(theme.dp(6), theme.dp(5), theme.dp(6), theme.dp(5));
        unitCardBar.setBackground(theme.panelBg(0xE614202E, 0xEE0B141E, COL_GOLD, 8, 1.3f));
        unitCardBar.setVisibility(View.GONE);
        unitCardBar.setClickable(true);

        // Portrait frame
        unitPortraitView = new Ew4PortraitView(this, art);
        unitPortraitView.setBackground(theme.panelBg(0xFF1A2838, 0xFF0E1824, 0xFFD9B25F, 6, 1.2f));
        LinearLayout.LayoutParams pLp = new LinearLayout.LayoutParams(theme.dp(38), theme.dp(38));
        pLp.rightMargin = theme.dp(7);
        unitCardBar.addView(unitPortraitView, pLp);

        LinearLayout infoCol = new LinearLayout(this);
        infoCol.setOrientation(LinearLayout.VERTICAL);

        LinearLayout titleRow = new LinearLayout(this);
        titleRow.setOrientation(LinearLayout.HORIZONTAL);
        titleRow.setGravity(Gravity.CENTER_VERTICAL);

        unitNameText = new TextView(this);
        unitNameText.setTextColor(0xFFFFEEBD);
        unitNameText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
        unitNameText.setTypeface(Typeface.SERIF, Typeface.BOLD);
        unitNameText.setSingleLine(true);
        unitNameText.setMaxWidth(theme.dp(150));
        unitNameText.setEllipsize(TextUtils.TruncateAt.END);
        titleRow.addView(unitNameText);

        unitSupplyPill = new TextView(this);
        unitSupplyPill.setTextSize(TypedValue.COMPLEX_UNIT_SP, 8.5f);
        unitSupplyPill.setTypeface(Typeface.SANS_SERIF, Typeface.BOLD);
        unitSupplyPill.setPadding(theme.dp(5), theme.dp(1), theme.dp(5), theme.dp(1));
        LinearLayout.LayoutParams spLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        spLp.leftMargin = theme.dp(5);
        titleRow.addView(unitSupplyPill, spLp);
        infoCol.addView(titleRow);

        unitStatsText = new TextView(this);
        unitStatsText.setTextColor(0xFFBBD0E0);
        unitStatsText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9.0f);
        unitStatsText.setPadding(0, theme.dp(2), 0, theme.dp(3));
        infoCol.addView(unitStatsText);

        // Treasures + Ordnance/Consumable clickable icon strip
        unitTreasureRow = new LinearLayout(this);
        unitTreasureRow.setOrientation(LinearLayout.HORIZONTAL);
        unitTreasureRow.setGravity(Gravity.CENTER_VERTICAL);
        infoCol.addView(unitTreasureRow);

        unitCardBar.addView(infoCol);

        // Original EW4 Tactical Card Icon Buttons (Force March #11, Supply #15, Drill #45, Fort #37, Embark #46, March/Equip)
        HorizontalScrollView btnScroll = new HorizontalScrollView(this);
        btnScroll.setHorizontalScrollBarEnabled(false);
        unitCardButtonsRow = new LinearLayout(this);
        unitCardButtonsRow.setOrientation(LinearLayout.HORIZONTAL);
        unitCardButtonsRow.setGravity(Gravity.CENTER_VERTICAL);
        btnScroll.addView(unitCardButtonsRow);
        LinearLayout.LayoutParams crLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        crLp.leftMargin = theme.dp(6);
        unitCardBar.addView(btnScroll, crLp);

        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                Gravity.BOTTOM | Gravity.START);
        lp.leftMargin = theme.dp(8);
        lp.rightMargin = theme.dp(96);
        lp.bottomMargin = theme.dp(8);
        root.addView(unitCardBar, lp);
    }

    // -------------------------------------------------------------------------
    // Bottom-Center: Original EW4 City/Factory/Port Circular Icon Dock (board_buttons)
    // -------------------------------------------------------------------------
    private void buildCityBottomCenterDock(FrameLayout root) {
        cityDockBar = new LinearLayout(this);
        cityDockBar.setOrientation(LinearLayout.VERTICAL);
        cityDockBar.setGravity(Gravity.CENTER_HORIZONTAL);
        cityDockBar.setPadding(theme.dp(12), theme.dp(6), theme.dp(12), theme.dp(7));
        cityDockBar.setBackground(theme.createArtBoxDrawable("board_buttons.png", COL_PANEL_TOP, COL_PANEL_BOT));
        cityDockBar.setVisibility(View.GONE);
        cityDockBar.setClickable(true);

        LinearLayout header = new LinearLayout(this);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);

        cityDockTitle = new TextView(this);
        cityDockTitle.setTextColor(0xFFF6E4B4);
        cityDockTitle.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.0f);
        cityDockTitle.setTypeface(Typeface.SERIF, Typeface.BOLD);
        header.addView(cityDockTitle);

        TextView closeTv = new TextView(this);
        closeTv.setText(" ✕");
        closeTv.setTextColor(0xFFC0CBD8);
        closeTv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.0f);
        closeTv.setPadding(theme.dp(8), 0, theme.dp(2), 0);
        closeTv.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                GlesGlobalBridge.nativeGlobalAction("select_tile", -1, 0, 0);
                syncUiStateNow();
            }
        });
        header.addView(closeTv);
        cityDockBar.addView(header);

        HorizontalScrollView hsv = new HorizontalScrollView(this);
        hsv.setHorizontalScrollBarEnabled(false);
        cityDockIconsRow = new LinearLayout(this);
        cityDockIconsRow.setOrientation(LinearLayout.HORIZONTAL);
        cityDockIconsRow.setGravity(Gravity.CENTER_VERTICAL);
        cityDockIconsRow.setPadding(0, theme.dp(3), 0, 0);
        hsv.addView(cityDockIconsRow);

        int maxW = Math.round(getResources().getDisplayMetrics().widthPixels * 0.66f);
        cityDockBar.addView(hsv, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        hsv.setLayoutParams(new LinearLayout.LayoutParams(
                Math.min(maxW, theme.dp(480)), ViewGroup.LayoutParams.WRAP_CONTENT));

        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        lp.bottomMargin = theme.dp(8);
        root.addView(cityDockBar, lp);
    }

    // -------------------------------------------------------------------------
    // Bottom-Right: Iconic EW4 Crimson-Gold Hourglass (button_round.png) & Next Unit
    // -------------------------------------------------------------------------
    private void buildBottomRightTurnControls(FrameLayout root) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.BOTTOM | Gravity.END);

        // Compact Next Ready Unit Circular Icon + Count Badge (native EW4 button_skip.png)
        FrameLayout nextWrap = new FrameLayout(this);
        Ew4SpriteView nextIcon = new Ew4SpriteView(this, art, "image_recruit2", "button_skip.png");
        nextIcon.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                marchOrderMode = false;
                armedCardId = 0;
                String res = GlesGlobalBridge.nativeGlobalAction("next_idle_corps", 0, 0, 0);
                showNoticeFromActionJson(res);
                syncUiStateNow();
            }
        });
        nextWrap.addView(nextIcon, new FrameLayout.LayoutParams(theme.dp(34), theme.dp(34)));

        readyCountBadge = new TextView(this);
        readyCountBadge.setText("0");
        readyCountBadge.setTextColor(0xFF101820);
        readyCountBadge.setTextSize(TypedValue.COMPLEX_UNIT_SP, 8.0f);
        readyCountBadge.setTypeface(Typeface.SANS_SERIF, Typeface.BOLD);
        readyCountBadge.setGravity(Gravity.CENTER);
        readyCountBadge.setBackground(theme.panelBg(0xFFF6D66B, 0xFFD2A63C, 0xFF3E2908, 7, 1.0f));
        nextWrap.addView(readyCountBadge, new FrameLayout.LayoutParams(theme.dp(14), theme.dp(14), Gravity.TOP | Gravity.END));

        LinearLayout.LayoutParams nLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        nLp.rightMargin = theme.dp(6);
        nLp.bottomMargin = theme.dp(3);
        row.addView(nextWrap, nLp);

        // Native EW4 Crimson-Gold Hourglass End Turn button (un-boxed button_round.png)
        Ew4SpriteView endTurnIcon = new Ew4SpriteView(this, art, "image_recruit2", "button_round.png");
        endTurnIcon.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                marchOrderMode = false;
                armedCardId = 0;
                playSoundSafe("sfx_celebrate.wav");
                String res = GlesGlobalBridge.nativeGlobalAction("end_turn", 0, 0, 0);
                showNoticeFromActionJson(res);
                syncUiStateNow();
            }
        });
        row.addView(endTurnIcon, new LinearLayout.LayoutParams(theme.dp(42), theme.dp(42)));

        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                Gravity.BOTTOM | Gravity.END);
        lp.rightMargin = theme.dp(10);
        lp.bottomMargin = theme.dp(8);
        root.addView(row, lp);
    }

    // -------------------------------------------------------------------------
    // Map Tap Interaction + Combat VFX & SFX Dispatch
    // -------------------------------------------------------------------------
    @Override
    public void onMapTap(final float px, final float py) {
        if (armedCardId > 0 && armedCorpsId > 0) {
            int cId = armedCardId;
            int uId = armedCorpsId;
            armedCardId = 0;
            armedCorpsId = 0;
            GlesGlobalBridge.nativeGlobalTap(px, py, false);
            int targetTile = -1;
            try {
                String s = GlesGlobalBridge.nativeGlobalStateJson(false);
                if (s != null) {
                    JSONObject obj = new JSONObject(s);
                    JSONObject sel = obj.optJSONObject("selected");
                    if (sel != null) {
                        targetTile = sel.optInt("tile_id", -1);
                    }
                }
            } catch (Throwable ignored) {
            }
            if (targetTile >= 0) {
                String res = GlesGlobalBridge.nativeGlobalAction("play_card", uId, targetTile, cId);
                playSoundSafe(cId == 37 || cId == 43 ? "sfx_lvup2.wav" : "sfx_celebrate.wav");
                showNoticeFromActionJson(res);
            } else {
                showToast("已取消卡牌选定");
            }
            syncUiStateNow();
            return;
        }

        int beforeTileId = currentSelectedTileId;
        String res = GlesGlobalBridge.nativeGlobalTap(px, py, marchOrderMode);
        if (marchOrderMode) {
            marchOrderMode = false;
        }
        try {
            String afterJson = GlesGlobalBridge.nativeGlobalStateJson(false);
            if (afterJson != null) {
                JSONObject stNow = new JSONObject(afterJson);
                JSONObject selNow = stNow.optJSONObject("selected");
                JSONObject plNow = stNow.optJSONObject("player");
                if (selNow != null && plNow != null) {
                    int nowTile = selNow.optInt("tile_id", -1);
                    if (nowTile >= 0 && nowTile == beforeTileId
                            && selNow.optInt("corps_id", 0) > 0
                            && selNow.optInt("hub_id", -1) >= 0
                            && selNow.optInt("controller_id", -1) == plNow.optInt("id", 0)) {
                        preferCityDock = !preferCityDock;
                    }
                }
            }
        } catch (Throwable ignored) {
        }
        try {
            if (res != null && !res.isEmpty()) {
                JSONObject obj = new JSONObject(res);
                if (obj.has("combat")) {
                    JSONObject cb = obj.optJSONObject("combat");
                    if (cb != null && cb.optBoolean("executed", false)) {
                        labelOverlay.triggerCombatFx(cb);
                        int at = cb.optInt("army_type", 1);
                        if (at >= 14) {
                            playSoundSafe("sfx_naval_gun.wav");
                        } else if (at == 13) {
                            playSoundSafe("sfx_rocket.wav");
                        } else if (at >= 6 && at <= 8) {
                            playSoundSafe("sfx_knife1.wav");
                        } else {
                            playSoundSafe("sfx_fire.wav");
                        }
                        if (cb.optBoolean("captured", false)) {
                            playSoundSafe("sfx_celebrate.wav");
                        }
                    }
                }
            }
        } catch (Throwable ignored) {
        }
        showNoticeFromActionJson(res);
        syncUiStateNow();
    }

    @Override
    public void onFrameSynced() {
        long wStamp = GlesGlobalBridge.nativeGlobalWorldStamp();
        if (wStamp != lastWorldStamp) {
            syncUiStateNow();
        } else {
            refreshOverlayOnly();
        }
    }

    private void refreshOverlayOnly() {
        String labelsStr = GlesGlobalBridge.nativeGlobalLabelsJson();
        if (labelsStr == null || labelsStr.isEmpty()) {
            return;
        }
        try {
            JSONObject obj = new JSONObject(labelsStr);
            if (!obj.optBoolean("ok", false)) {
                return;
            }
            if (noticeToast != null && noticeToast.getVisibility() == View.VISIBLE &&
                    SystemClock.uptimeMillis() > toastHideAtMs) {
                noticeToast.setVisibility(View.GONE);
            }
            labelOverlay.updateState(obj);
        } catch (Throwable ignored) {
        }
    }

    @Override public void playSoundSafe(String name) {
        if (audio == null || name == null) {
            return;
        }
        try {
            audio.beginAction();
            audio.play(name, SystemClock.uptimeMillis(), 0L);
        } catch (Throwable ignored) {
        }
    }

    @Override public void showNoticeFromActionJson(String json) {
        if (json == null || json.isEmpty()) {
            return;
        }
        try {
            JSONObject obj = new JSONObject(json);
            String msg = obj.optString("message", "");
            if (!msg.isEmpty()) {
                showToast(msg);
            }
        } catch (Throwable ignored) {
        }
    }

    @Override public void showToast(String msg) {
        if (noticeToast == null || msg == null || msg.isEmpty()) {
            return;
        }
        noticeToast.setText(msg);
        noticeToast.setVisibility(View.VISIBLE);
        toastHideAtMs = SystemClock.uptimeMillis() + 3600L;
    }

    @Override public void syncUiStateNow() {
        lastWorldStamp = GlesGlobalBridge.nativeGlobalWorldStamp();
        String stateStr = GlesGlobalBridge.nativeGlobalStateJson(false);
        if (stateStr == null || stateStr.isEmpty()) {
            return;
        }
        try {
            JSONObject st = new JSONObject(stateStr);
            if (!st.optBoolean("ready", false)) {
                return;
            }
            lastState = st;

            if (noticeToast != null && noticeToast.getVisibility() == View.VISIBLE &&
                    SystemClock.uptimeMillis() > toastHideAtMs) {
                noticeToast.setVisibility(View.GONE);
            }

            labelOverlay.updateState(st);

            long ver = st.optLong("version", 0L);
            if (ver != lastGlRequestedVersion) {
                lastGlRequestedVersion = ver;
                if (glView != null) {
                    glView.requestRender();
                }
            }
            JSONObject cam = st.optJSONObject("cam");
            if (cam != null && modalMinimapView != null) {
                modalMinimapView.updateViewport(
                        ver,
                        (float) cam.optDouble("u", 0.5),
                        (float) cam.optDouble("v", 0.25),
                        (float) cam.optDouble("u_span", 0.3),
                        (float) cam.optDouble("v_span", 0.3),
                        st.optJSONArray("minimap_pins"));
            }

            JSONObject world = st.optJSONObject("world");
            JSONObject pl = st.optJSONObject("player");
            String dStr = "";
            if (world != null) {
                dStr = world.optString("date_zh", "");
                if (dStr.isEmpty()) {
                    dStr = world.optInt("year", 1805) + "年 · 第" + world.optInt("round", 1) + "回合";
                }
            }
            if (pl != null) {
                String tag = pl.optString("tag", "fra");
                int money = pl.optInt("money", 0);
                int ind = pl.optInt("industry", 0);
                int food = pl.optInt("food", 0);
                int wars = pl.optInt("wars", 0);
                int idle = pl.optInt("idle_corps", 0);
                String hudKey = dStr + "|" + tag + "|" + money + "|" + ind + "|" + food + "|" + wars + "|" + idle;
                if (!hudKey.equals(lastHudSummaryKey)) {
                    lastHudSummaryKey = hudKey;
                    if (!dStr.isEmpty()) {
                        dateClockText.setText(dStr);
                    }
                    nationFlagView.setTag(tag);
                    moneyText.setText(Integer.toString(money));
                    industryText.setText(Integer.toString(ind));
                    foodText.setText(Integer.toString(food));

                    warBadgeChip.setText(Integer.toString(wars));
                    warBadgeChip.setVisibility(wars > 0 ? View.VISIBLE : View.GONE);

                    readyCountBadge.setText(Integer.toString(idle));
                    readyCountBadge.setVisibility(idle > 0 ? View.VISIBLE : View.GONE);
                }
            } else if (!dStr.isEmpty() && !dStr.equals(lastHudSummaryKey)) {
                lastHudSummaryKey = dStr;
                dateClockText.setText(dStr);
            }

            updateContextualSelectionBars(st.optJSONObject("selected"), pl != null ? pl.optInt("id", 0) : 0);
        } catch (Throwable ignored) {
        }
    }

    private void updateContextualSelectionBars(final JSONObject sel, final int playerCountryId) {
        final int incomingTileId = (sel != null) ? sel.optInt("tile_id", -1) : -1;
        if (incomingTileId != prevSelectedTileId) {
            preferCityDock = false;
            prevSelectedTileId = incomingTileId;
        }
        final String selKey = (sel != null ? sel.toString() : "none")
                + "|" + preferCityDock + "|" + marchOrderMode + "|" + armedCardId + "|" + playerCountryId;
        if (selKey.equals(lastSelectionBarKey)) {
            return;
        }
        lastSelectionBarKey = selKey;

        if (sel == null || incomingTileId < 0) {
            unitCardBar.setVisibility(View.GONE);
            cityDockBar.setVisibility(View.GONE);
            currentSelectedTileId = -1;
            currentSelectedProvinceId = -1;
            currentHubId = -1;
            currentCorpsId = 0;
            return;
        }

        currentSelectedTileId = incomingTileId;
        currentSelectedProvinceId = sel.optInt("province_id", -1);
        currentGovEnabled = sel.optBoolean("governor_enabled", false);
        currentGovFocus = sel.optInt("governor_focus", 0);
        currentHubId = sel.optInt("hub_id", -1);
        currentCorpsId = sel.optInt("corps_id", 0);
        currentCorpsSupplyState = sel.optInt("corps_supply_state", 0);
        currentCorpsIsNavy = sel.optBoolean("corps_is_navy", false);
        currentCorpsNavalMission = sel.optInt("naval_mission", 0);
        final int ctrl = sel.optInt("controller_id", -1);
        final boolean myTile = (ctrl == playerCountryId);
        final boolean hasOwnedHub = (currentHubId >= 0 && myTile);
        final boolean showCityPanel = hasOwnedHub && (currentCorpsId <= 0 || preferCityDock);

        // 1. Update Bottom-Left Unit / General / Tactical Card Bar (mutually exclusive with City Dock!)
        if (currentCorpsId > 0 && !showCityPanel) {
            final boolean myCorps = sel.optInt("corps_country", -1) == playerCountryId;
            final int cmdId = sel.optInt("cmd_id", -1);
            unitPortraitView.setPortrait(cmdId, sel.optInt("corps_army_type", 1));

            String cmd = sel.optString("corps_commander", "");
            String cTitle = !cmd.isEmpty() ? (cmd + " · " + sel.optString("corps_zh", ""))
                    : sel.optString("corps_zh", "编制单位");
            unitNameText.setText(cTitle);

            int sup = currentCorpsSupplyState;
            unitSupplyPill.setText(sel.optString("corps_supply_zh", sup >= 2 ? "孤立断供" : "补给充足"));
            if (sup >= 2) {
                unitSupplyPill.setTextColor(0xFFFFD8D6);
                unitSupplyPill.setBackground(theme.panelBg(0xFF8A2222, 0xFF5D1313, 0xFFFF7A70, 4, 0.8f));
            } else if (sup == 1) {
                unitSupplyPill.setTextColor(0xFFFFF0C4);
                unitSupplyPill.setBackground(theme.panelBg(0xFF704D12, 0xFF4A310B, 0xFFF2BE54, 4, 0.8f));
            } else {
                unitSupplyPill.setTextColor(0xFFD6FFE4);
                unitSupplyPill.setBackground(theme.panelBg(0xFF174A31, 0xFF0E2F1E, 0xFF66D490, 4, 0.8f));
            }

            unitStatsText.setText("兵力 " + sel.optInt("corps_strength", 0) + "/" + sel.optInt("corps_max_strength", 0)
                    + " · 移动 " + sel.optInt("corps_ap", 0) + "/" + sel.optInt("corps_max_ap", 4)
                    + " · 凝聚 " + sel.optInt("corps_cohesion", 85) + "%");

            unitTreasureRow.removeAllViews();
            JSONArray regArr = sel.optJSONArray("regalia");
            for (int i = 0; i < 3; ++i) {
                JSONObject ro = (regArr != null && i < regArr.length()) ? regArr.optJSONObject(i) : null;
                int ew4Id = ro != null ? ro.optInt("ew4_id", -1) : -1;
                final String desc = (ro != null && ro.optInt("id", 0) > 0)
                        ? ("将领宝物【" + ro.optString("name", "") + "】：" + ro.optString("effect", ""))
                        : "空置将领宝物栏（前往将领名册同战区即时换装 / 跨战区驿运）";
                Ew4ItemIconView iv = new Ew4ItemIconView(this, art, ew4Id, 0xFFD6B25E);
                iv.setOnClickListener(new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        if (myCorps) {
                            logistics.showReformsAndCommandersDialog();
                        }
                        showToast(desc);
                    }
                });
                LinearLayout.LayoutParams tLp = new LinearLayout.LayoutParams(theme.dp(24), theme.dp(24));
                tLp.rightMargin = theme.dp(4);
                unitTreasureRow.addView(iv, tLp);
            }

            JSONArray ordArr = sel.optJSONArray("ordnance");
            JSONObject oo = (ordArr != null && ordArr.length() > 0) ? ordArr.optJSONObject(0) : null;
            int ordEw4Id = oo != null ? oo.optInt("ew4_id", -1) : -1;
            Ew4ItemIconView ordIv = new Ew4ItemIconView(this, art, ordEw4Id, ordEw4Id >= 0 ? 0xFF7AD2A2 : 0x668CA0B4);
            final String ordDesc = ordEw4Id >= 0
                    ? ("战备装备【" + oo.optString("name", "") + "】：" + oo.optString("effect", ""))
                    : "空置战备槽（靠拢通畅兵站可装配仓库现货）";
            ordIv.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    if (myCorps) {
                        logistics.showDepotMountDialog(currentCorpsId, currentCorpsIsNavy);
                    } else {
                        showToast(ordDesc);
                    }
                }
            });
            LinearLayout.LayoutParams oLp = new LinearLayout.LayoutParams(theme.dp(24), theme.dp(24));
            oLp.rightMargin = theme.dp(4);
            unitTreasureRow.addView(ordIv, oLp);

            JSONObject cons = sel.optJSONObject("consumable");
            int consEw4 = (cons != null && cons.optInt("id", 0) > 0) ? cons.optInt("ew4_id", -1) : -1;
            if (consEw4 >= 0) {
                Ew4ItemIconView cIv = new Ew4ItemIconView(this, art, consEw4, 0xFF69B8D8);
                final String cDesc = "战地物资【" + cons.optString("name", "") + " ×"
                        + cons.optInt("charges", 1) + "】：" + cons.optString("effect", "");
                cIv.setOnClickListener(new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        showToast(cDesc);
                    }
                });
                unitTreasureRow.addView(cIv, new LinearLayout.LayoutParams(theme.dp(24), theme.dp(24)));
            }

            // Tactical Cards & Command Buttons (Authentic EW4 Card Row)
            unitCardButtonsRow.removeAllViews();
            if (myCorps) {
                // Card 11: 急行军 (Wine / Forced March)
                addUnitCardTile(11, "急行军", true, new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        String res = GlesGlobalBridge.nativeGlobalAction("play_card", currentCorpsId, -1, 11);
                        playSoundSafe("sfx_celebrate.wav");
                        showNoticeFromActionJson(res);
                        syncUiStateNow();
                    }
                });
                // Card 15: 补给卡 (First Aid Box — allowed whenever money/stock sufficient)
                addUnitCardTile(15, "补给卡", true, new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        String res = GlesGlobalBridge.nativeGlobalAction("play_card", currentCorpsId, -1, 15);
                        if (GlobalActionResult.succeeded(res)) {
                            playSoundSafe("sfx_lvup2.wav");
                        }
                        showNoticeFromActionJson(res);
                        syncUiStateNow();
                    }
                });
                // Card 45: 演练 / Drill
                addUnitSpriteTile("image_recruit3", "button_training.png", "演练", new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        String res = GlesGlobalBridge.nativeGlobalAction("play_card", currentCorpsId, -1, 45);
                        showNoticeFromActionJson(res);
                        syncUiStateNow();
                    }
                });
                // Card 46 / Port Embark or Fortify #37
                if (sel.optBoolean("is_coastal", false) && !currentCorpsIsNavy) {
                    addUnitSpriteTile("image_recruit", "button_buyship.png", "登船", new View.OnClickListener() {
                        @Override
                        public void onClick(View v) {
                            armedCardId = 46;
                            armedCorpsId = currentCorpsId;
                            showToast("请点击邻近沿岸海格执行港口船运登船");
                        }
                    });
                } else {
                    addUnitSpriteTile("image_recruit", "button_buildfortress.png", "筑垒", new View.OnClickListener() {
                        @Override
                        public void onClick(View v) {
                            armedCardId = 37;
                            armedCorpsId = currentCorpsId;
                            showToast("请点击当前或邻近陆地格修筑野战工事");
                        }
                    });
                }
                // Depot Item / Gear button (image_recruit3: button_items.png)
                addUnitSpriteTile("image_recruit3", "button_items.png", "军需", new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        logistics.showDepotMountDialog(currentCorpsId, currentCorpsIsNavy);
                    }
                });
                // Long March / Naval Mission
                addUnitSpriteTile("image_recruit2", "button_ok.png",
                        marchOrderMode ? "取消" : (currentCorpsIsNavy ? "任务" : "行军"),
                        new View.OnClickListener() {
                            @Override
                            public void onClick(View v) {
                                if (currentCorpsIsNavy) {
                                    int nextM = (currentCorpsNavalMission + 1) % NAVAL_MISSIONS.length;
                                    String res = GlesGlobalBridge.nativeGlobalAction(
                                            "set_naval_mission", currentCorpsId, nextM, 0);
                                    showNoticeFromActionJson(res);
                                    syncUiStateNow();
                                } else {
                                    marchOrderMode = !marchOrderMode;
                                    showToast(marchOrderMode ? "请点击行军终点（支持跨太平洋航线）" : "已退出自动行军设置");
                                    syncUiStateNow();
                                }
                            }
                        });
                if (hasOwnedHub) {
                    addUnitSpriteTile("image_recruit", "button_city.png", "城市", new View.OnClickListener() {
                        @Override
                        public void onClick(View v) {
                            preferCityDock = true;
                            syncUiStateNow();
                        }
                    });
                }
            }
            unitCardBar.setVisibility(View.VISIBLE);
        } else {
            unitCardBar.setVisibility(View.GONE);
        }

        // 2. Update Bottom-Center Authentic EW4 City/Factory/Stable/Port Circular Button Dock
        if (showCityPanel) {
            final boolean isPort = sel.optBoolean("hub_is_port", false);
            final int hubKind = sel.optInt("hub_kind", 0);
            final String hubZh = sel.optString("hub_zh", "城市");
            final String kindZh = sel.optString("hub_kind_zh", "城市");
            String title = hubZh + " (" + kindZh + ") Lv." + sel.optInt("hub_level", 1)
                    + " · 城防 " + sel.optInt("hub_hp", 0)
                    + " · 粮" + sel.optInt("local_food", 0)
                    + "/工" + sel.optInt("local_industry", 0)
                    + (sel.optBoolean("blockaded", false) ? " [封锁]" : "");
            cityDockTitle.setText(title);

            cityDockIconsRow.removeAllViews();

            if (currentCorpsId > 0) {
                addCityDockIcon("image_recruit2", "button_generals.png", "切回部队", new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        preferCityDock = false;
                        syncUiStateNow();
                    }
                });
            }

            // Iconic EW4 Circular Recruit Button -> Oil-Painting Recruit Cards Sheet
            String recAtlas = hubKind == 6 ? "image_recruit3" : "image_recruit";
            String recSprite = hubKind == 6 ? "button_stable.png"
                    : (isPort ? "button_dock.png" : "button_city.png");
            String recLabel = hubKind == 6 ? "招募骑兵" : (isPort ? "招募军舰" : "招募部队");
            addCityDockIcon(recAtlas, recSprite, recLabel, new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    showEw4RecruitCardsDialog(currentHubId, hubZh, isPort, hubKind);
                }
            });

            // Upgrade Hub / Arsenal Level (button_buildupgrade.png)
            addCityDockIcon("image_recruit", "button_buildupgrade.png", "扩建 Lv." + sel.optInt("arsenal_level", 1),
                    new View.OnClickListener() {
                        @Override
                        public void onClick(View v) {
                            if (currentSelectedProvinceId >= 0) {
                                String res = GlesGlobalBridge.nativeGlobalAction(
                                        "upgrade_arsenal", currentSelectedProvinceId, 0, 0);
                                showNoticeFromActionJson(res);
                                syncUiStateNow();
                            }
                        }
                    });

            // Depot Manufacture Card (button_factory.png)
            addCityDockIcon("image_recruit2", "button_factory.png", "造军械", new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    logistics.showHubManufacturePopover(currentHubId, isPort);
                }
            });

            // Corridor Transport Slots (button_trade.png)
            addCityDockIcon("image_recruit3", "button_trade.png", "运力调运", new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    logistics.showCorridorAllocatePopover(currentHubId);
                }
            });

            // Governor Automation Toggle (button_build.png)
            addCityDockIcon("image_recruit", "button_build.png",
                    currentGovEnabled ? "总督·开" : "总督·关", new View.OnClickListener() {
                        @Override
                        public void onClick(View v) {
                            if (currentSelectedProvinceId >= 0) {
                                String res = GlesGlobalBridge.nativeGlobalAction(
                                        "toggle_governor", currentSelectedProvinceId,
                                        currentGovEnabled ? 0 : 1, currentGovFocus);
                                showNoticeFromActionJson(res);
                                syncUiStateNow();
                            }
                        }
                    });

            cityDockBar.setVisibility(View.VISIBLE);
        } else {
            cityDockBar.setVisibility(View.GONE);
        }
    }

    private void addUnitCardTile(int ew4ItemId, String label, boolean enabled, View.OnClickListener onClick) {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setGravity(Gravity.CENTER_HORIZONTAL);
        box.setMinimumWidth(theme.dp(32));
        box.setPadding(theme.dp(3), theme.dp(2), theme.dp(3), theme.dp(2));
        box.setBackground(theme.panelBg(
                enabled ? 0xFF1F354C : 0xFF2B181B,
                enabled ? 0xFF122132 : 0xFF1C0E10,
                enabled ? 0xFFD9B25F : 0xAAE05555, 5, 1.0f));
        box.setOnClickListener(onClick);

        Ew4ItemIconView iv = new Ew4ItemIconView(this, art, ew4ItemId, 0x00000000);
        box.addView(iv, new LinearLayout.LayoutParams(theme.dp(22), theme.dp(22)));

        TextView tv = new TextView(this);
        tv.setText(label);
        tv.setTextColor(enabled ? 0xFFF8E8C2 : 0xFFFFB2A8);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 7.5f);
        tv.setGravity(Gravity.CENTER);
        tv.setSingleLine(true);
        box.addView(tv);

        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.leftMargin = theme.dp(3);
        unitCardButtonsRow.addView(box, lp);
    }

    private void addUnitSpriteTile(String atlas, String sprite, String label, View.OnClickListener onClick) {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setGravity(Gravity.CENTER_HORIZONTAL);
        box.setMinimumWidth(theme.dp(32));
        box.setPadding(theme.dp(3), theme.dp(2), theme.dp(3), theme.dp(2));
        box.setBackground(theme.panelBg(0xFF1F354C, 0xFF122132, 0xFFD9B25F, 5, 1.0f));
        box.setOnClickListener(onClick);

        Ew4SpriteView iv = new Ew4SpriteView(this, art, atlas, sprite);
        box.addView(iv, new LinearLayout.LayoutParams(theme.dp(22), theme.dp(22)));

        TextView tv = new TextView(this);
        tv.setText(label);
        tv.setTextColor(0xFFF8E8C2);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 7.5f);
        tv.setGravity(Gravity.CENTER);
        tv.setSingleLine(true);
        box.addView(tv);

        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.leftMargin = theme.dp(3);
        unitCardButtonsRow.addView(box, lp);
    }

    private void addCityDockIcon(String atlas, String sprite, String subText, View.OnClickListener onClick) {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setGravity(Gravity.CENTER_HORIZONTAL);
        card.setPadding(theme.dp(4), theme.dp(2), theme.dp(4), theme.dp(2));
        card.setOnClickListener(onClick);

        Ew4SpriteView iv = new Ew4SpriteView(this, art, atlas, sprite);
        card.addView(iv, new LinearLayout.LayoutParams(theme.dp(34), theme.dp(34)));

        TextView tv = new TextView(this);
        tv.setText(subText);
        tv.setTextColor(0xFFF6E7C3);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 8.5f);
        tv.setTypeface(Typeface.SANS_SERIF, Typeface.BOLD);
        tv.setGravity(Gravity.CENTER);
        tv.setSingleLine(true);
        card.addView(tv);

        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.rightMargin = theme.dp(4);
        cityDockIconsRow.addView(card, lp);
    }

    private void showEw4RecruitCardsDialog(final int hubId, String hubZh, boolean isPort, int hubKind) {
        LinearLayout body = new LinearLayout(this);
        final Dialog dlg = theme.createEw4Dialog("招募部队 · " + hubZh, 380, body);

        List<Integer> indices = new ArrayList<Integer>();
        for (int i = 0; i < RECRUIT_TYPES.length; ++i) {
            int t = RECRUIT_TYPES[i];
            if (isPort && t < 14) {
                continue;
            }
            if (!isPort && t >= 14) {
                continue;
            }
            if (hubKind == 6 && (t < 6 || t > 9)) {
                continue;
            }
            if (hubKind == 1 && (t < 9 || t > 13)) {
                continue;
            }
            indices.add(i);
        }

        LinearLayout curRow = null;
        for (int k = 0; k < indices.size(); ++k) {
            if (k % 4 == 0) {
                curRow = new LinearLayout(this);
                curRow.setOrientation(LinearLayout.HORIZONTAL);
                curRow.setGravity(Gravity.CENTER_HORIZONTAL);
                LinearLayout.LayoutParams rLp = new LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
                rLp.bottomMargin = theme.dp(8);
                body.addView(curRow, rLp);
            }
            final int ri = indices.get(k);
            final int aType = RECRUIT_TYPES[ri];

            LinearLayout card = new LinearLayout(this);
            card.setOrientation(LinearLayout.VERTICAL);
            card.setGravity(Gravity.CENTER_HORIZONTAL);
            card.setPadding(theme.dp(5), theme.dp(5), theme.dp(5), theme.dp(5));
            card.setBackground(theme.panelBg(0xFF1A2D42, 0xFF101D2C, 0xFFD9B25F, 6, 1.2f));
            card.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    String res = GlesGlobalBridge.nativeGlobalAction("queue_recruit", hubId, aType, 0);
                    if (GlobalActionResult.succeeded(res)) {
                        playSoundSafe("sfx_lvup2.wav");
                    }
                    showNoticeFromActionJson(res);
                    syncUiStateNow();
                    dlg.dismiss();
                }
            });

            Ew4SpriteView portrait = new Ew4SpriteView(this, art, RECRUIT_ATLAS[ri], RECRUIT_SPRITES[ri]);
            card.addView(portrait, new LinearLayout.LayoutParams(theme.dp(58), theme.dp(58)));

            TextView nameTv = new TextView(this);
            nameTv.setText(RECRUIT_LABELS[ri]);
            nameTv.setTextColor(0xFFFFEAB0);
            nameTv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
            nameTv.setTypeface(Typeface.SERIF, Typeface.BOLD);
            nameTv.setGravity(Gravity.CENTER);
            card.addView(nameTv);

            TextView costTv = new TextView(this);
            costTv.setText(RECRUIT_COSTS[ri]);
            costTv.setTextColor(0xFFF6D66B);
            costTv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9.5f);
            costTv.setGravity(Gravity.CENTER);
            card.addView(costTv);

            LinearLayout.LayoutParams cLp = new LinearLayout.LayoutParams(theme.dp(74), ViewGroup.LayoutParams.WRAP_CONTENT);
            cLp.leftMargin = theme.dp(4);
            cLp.rightMargin = theme.dp(4);
            curRow.addView(card, cLp);
        }

        dlg.show();
    }

    private void showWorldAtlasModal() {
        LinearLayout body = new LinearLayout(this);
        final Dialog dlg = theme.createEw4Dialog("世界战略版图 · 视角导航", 360, body);

        final WorldMinimapView mv = new WorldMinimapView(this, this::syncUiStateNow);
        modalMinimapView = mv;
        mv.setOnTouchListener(new View.OnTouchListener() {
            @Override
            public boolean onTouch(View v, android.view.MotionEvent event) {
                if (event.getAction() == android.view.MotionEvent.ACTION_DOWN
                        || event.getAction() == android.view.MotionEvent.ACTION_MOVE) {
                    float nu = Math.max(0.0f, Math.min(1.0f, event.getX() / Math.max(1, v.getWidth())));
                    float nv = Math.max(0.02f, Math.min(0.98f, event.getY() / Math.max(1, v.getHeight())));
                    GlesGlobalBridge.nativeGlobalFocusUv(nu, nv, -1.0f);
                    syncUiStateNow();
                    return true;
                }
                return false;
            }
        });
        LinearLayout.LayoutParams mvLp = new LinearLayout.LayoutParams(theme.dp(300), theme.dp(150));
        mvLp.gravity = Gravity.CENTER_HORIZONTAL;
        mvLp.bottomMargin = theme.dp(8);
        body.addView(mv, mvLp);

        LinearLayout tierRow = new LinearLayout(this);
        tierRow.setOrientation(LinearLayout.HORIZONTAL);
        tierRow.setGravity(Gravity.CENTER_HORIZONTAL);
        String[] tNames = new String[]{"全局战略", "战区行省", "近景战术"};
        for (int i = 0; i < 3; ++i) {
            final int ti = i;
            TextView b = theme.styledPillButton(tNames[i], 0xFF1B334D, 0xFF122234, COL_GOLD, COL_CREAM, 10.5f);
            b.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    GlesGlobalBridge.nativeGlobalSetTier(ti);
                    syncUiStateNow();
                    dlg.dismiss();
                }
            });
            LinearLayout.LayoutParams bLp = new LinearLayout.LayoutParams(theme.dp(86), ViewGroup.LayoutParams.WRAP_CONTENT);
            bLp.leftMargin = theme.dp(4);
            bLp.rightMargin = theme.dp(4);
            tierRow.addView(b, bLp);
        }
        LinearLayout.LayoutParams trLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        trLp.bottomMargin = theme.dp(6);
        body.addView(tierRow, trLp);

        TextView switchBtn = theme.styledPillButton("切换 1805 统帅势力", 0xFF1E3F30, 0xFF132920, COL_GOLD, COL_CREAM, 11.0f);
        switchBtn.setPadding(theme.dp(12), theme.dp(7), theme.dp(12), theme.dp(7));
        switchBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                dlg.dismiss();
                diplomacy.showCountrySwitcherDialog(false);
            }
        });
        body.addView(switchBtn);

        dlg.setOnDismissListener(new android.content.DialogInterface.OnDismissListener() {
            @Override
            public void onDismiss(android.content.DialogInterface dialog) {
                if (modalMinimapView == mv) {
                    modalMinimapView = null;
                }
            }
        });
        if (lastState != null) {
            JSONObject cam = lastState.optJSONObject("cam");
            if (cam != null) {
                mv.updateViewport(
                        lastState.optLong("version", 0L),
                        (float) cam.optDouble("u", 0.5),
                        (float) cam.optDouble("v", 0.25),
                        (float) cam.optDouble("u_span", 0.2),
                        (float) cam.optDouble("v_span", 0.2),
                        lastState.optJSONArray("minimap_pins"));
            }
        }
        dlg.show();
    }

    // -------------------------------------------------------------------------
    // EW4-Styled Modals: Hub Manufacture, Depot Equip, Corridors, Reforms, Pause, Diplomacy, Peace
    // -------------------------------------------------------------------------
    private void showPauseMenuDialog() {
        LinearLayout body = new LinearLayout(this);
        final Dialog dlg = theme.createEw4Dialog("系统菜单 · 全球征服", 320, body);

        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = theme.dp(7);

        final File saveFile = new File(getFilesDir(), SAVE_FILENAME);

        TextView saveBtn = theme.styledPillButton("保存当前战局 (EW4G v4)", 0xFF1E3F30, 0xFF132920, COL_GOLD, COL_CREAM, 12.5f);
        saveBtn.setPadding(theme.dp(12), theme.dp(9), theme.dp(12), theme.dp(9));
        saveBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                String res = GlesGlobalBridge.nativeGlobalSave(saveFile.getAbsolutePath());
                showNoticeFromActionJson(res);
                dlg.dismiss();
            }
        });
        body.addView(saveBtn, lp);

        TextView loadBtn = theme.styledPillButton(saveFile.exists() ? "读取本地全球存档" : "暂无本地全球存档",
                0xFF1B334D, 0xFF122335, COL_GOLD, COL_CREAM, 12.5f);
        loadBtn.setPadding(theme.dp(12), theme.dp(9), theme.dp(12), theme.dp(9));
        loadBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                if (saveFile.exists()) {
                    String res = GlesGlobalBridge.nativeGlobalLoad(saveFile.getAbsolutePath());
                    showNoticeFromActionJson(res);
                    syncUiStateNow();
                } else {
                    showToast("尚未找到本地存档");
                }
                dlg.dismiss();
            }
        });
        body.addView(loadBtn, lp);

        TextView switchBtn = theme.styledPillButton("切换统帅国家", 0xFF213246, 0xFF152231, COL_GOLD, COL_CREAM, 12.5f);
        switchBtn.setPadding(theme.dp(12), theme.dp(9), theme.dp(12), theme.dp(9));
        switchBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                dlg.dismiss();
                diplomacy.showCountrySwitcherDialog(false);
            }
        });
        body.addView(switchBtn, lp);

        TextView restartBtn = theme.styledPillButton("重开 1805 全球剧本", 0xFF3E1C20, 0xFF281114, 0xAAFF7A70, 0xFFFFDEDB, 12.5f);
        restartBtn.setPadding(theme.dp(12), theme.dp(9), theme.dp(12), theme.dp(9));
        restartBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                String res = GlesGlobalBridge.nativeGlobalStart(getAssets(), WORLD_ASSET, 0);
                showNoticeFromActionJson(res);
                syncUiStateNow();
                dlg.dismiss();
            }
        });
        body.addView(restartBtn, lp);

        TextView exitBtn = theme.styledPillButton("返回《欧陆战争4》主菜单", 0xFF281920, 0xFF1A1015, 0xAA8EA1B4, 0xFFEAECE0, 12.5f);
        exitBtn.setPadding(theme.dp(12), theme.dp(9), theme.dp(12), theme.dp(9));
        exitBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                dlg.dismiss();
                finish();
            }
        });
        body.addView(exitBtn);
        dlg.show();
    }

    // -------------------------------------------------------------------------
    // Original EW4 Canvas Views: Sprite, Portrait, National Flag, Item Icon, World Minimap
    // -------------------------------------------------------------------------
}
