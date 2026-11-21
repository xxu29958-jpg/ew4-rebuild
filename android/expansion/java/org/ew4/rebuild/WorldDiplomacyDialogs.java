package org.ew4.rebuild;

import org.ew4.rebuild.WorldMapIcons.*;

import android.app.Dialog;
import android.content.Context;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

final class WorldDiplomacyDialogs {
    private final Context context;
    private final WorldDialogTheme theme;
    private final WorldDialogActions actions;

    WorldDiplomacyDialogs(WorldDialogTheme theme, WorldDialogActions actions) {
        this.context = theme.context;
        this.theme = theme;
        this.actions = actions;
    }

    void showCountrySwitcherDialog(final boolean initialEntry) {
        String raw = GlesGlobalBridge.nativeGlobalStateJson(true);
        if (raw == null) {
            return;
        }
        try {
            JSONObject st = new JSONObject(raw);
            JSONArray countries = st.optJSONArray("countries");
            if (countries == null) {
                return;
            }
            LinearLayout body = new LinearLayout(context);
            final Dialog dlg = theme.createEw4Dialog(
                    initialEntry ? "1805 全球征服 · 选择统帅势力" : "切换 1805 统帅势力", 560, body);

            List<JSONObject> sorted = new ArrayList<JSONObject>();
            for (int i = 0; i < countries.length(); ++i) {
                JSONObject c = countries.optJSONObject(i);
                if (c != null && !c.optBoolean("eliminated", false)) {
                    sorted.add(c);
                }
            }
            Collections.sort(sorted, new Comparator<JSONObject>() {
                @Override
                public int compare(JSONObject a, JSONObject b) {
                    int ma = a.optBoolean("is_major", false) ? 1 : 0;
                    int mb = b.optBoolean("is_major", false) ? 1 : 0;
                    if (ma != mb) {
                        return mb - ma;
                    }
                    return b.optInt("provinces", 0) - a.optInt("provinces", 0);
                }
            });

            int paneH = Math.min(theme.dp(208), Math.round(context.getResources().getDisplayMetrics().heightPixels * 0.60f));
            LinearLayout split = new LinearLayout(context);
            split.setOrientation(LinearLayout.HORIZONTAL);
            split.setGravity(Gravity.TOP);

            LinearLayout leftPane = new LinearLayout(context);
            leftPane.setOrientation(LinearLayout.VERTICAL);
            WorldMinimapView mapPreview = new WorldMinimapView(context, actions::syncUiStateNow);
            mapPreview.setShowViewportBox(false);
            JSONObject cam = st.optJSONObject("cam");
            mapPreview.updateViewport(
                    st.optLong("version", 0L),
                    cam != null ? (float) cam.optDouble("u", 0.5) : 0.48f,
                    cam != null ? (float) cam.optDouble("v", 0.25) : 0.24f,
                    0.99f,
                    0.99f,
                    st.optJSONArray("minimap_pins"));
            LinearLayout.LayoutParams mpLp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, Math.round(paneH * 0.66f));
            mpLp.bottomMargin = theme.dp(6);
            leftPane.addView(mapPreview, mpLp);

            TextView mapCaption = new TextView(context);
            mapCaption.setTextColor(0xFF422A12);
            mapCaption.setTextSize(TypedValue.COMPLEX_UNIT_SP, 9.5f);
            mapCaption.setText("1805 全球战区势力版图（" + sorted.size() + " 国可选）\n可点击大地图巡览各大洲，右侧选择统帅出征。");
            leftPane.addView(mapCaption);

            LinearLayout.LayoutParams lpLeft = new LinearLayout.LayoutParams(0, paneH, 0.92f);
            lpLeft.rightMargin = theme.dp(10);
            split.addView(leftPane, lpLeft);

            ScrollView listScroll = new ScrollView(context);
            LinearLayout listCol = new LinearLayout(context);
            listCol.setOrientation(LinearLayout.VERTICAL);
            listScroll.addView(listCol);

            for (final JSONObject c : sorted) {
                final int cid = c.optInt("id", 0);
                LinearLayout row = new LinearLayout(context);
                row.setOrientation(LinearLayout.HORIZONTAL);
                row.setGravity(Gravity.CENTER_VERTICAL);
                row.setPadding(theme.dp(7), theme.dp(5), theme.dp(7), theme.dp(5));
                row.setBackground(theme.panelBg(0xFF142437, 0xFF0E1B2B, 0x66C8A252, 6, 0.8f));

                Ew4FlagView fv = new Ew4FlagView(context, theme.art);
                fv.setTag(c.optString("tag", "fra"));
                LinearLayout.LayoutParams fLp = new LinearLayout.LayoutParams(theme.dp(22), theme.dp(15));
                fLp.rightMargin = theme.dp(7);
                row.addView(fv, fLp);

                TextView info = new TextView(context);
                info.setTextColor(WorldDialogTheme.COL_CREAM);
                info.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.0f);
                info.setSingleLine(true);
                info.setEllipsize(TextUtils.TruncateAt.END);
                info.setText(c.optString("name_zh", "")
                        + (c.optBoolean("is_major", false) ? " ★" : "")
                        + " · 省" + c.optInt("provinces", 0)
                        + " · 兵" + c.optInt("corps", 0));
                row.addView(info, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f));

                TextView goBtn = theme.styledPillButton("出征", 0xFF1D3B2F, 0xFF12261E, WorldDialogTheme.COL_GOLD, WorldDialogTheme.COL_CREAM, 9.5f);
                goBtn.setOnClickListener(new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        String res = GlesGlobalBridge.nativeGlobalAction("switch_country", cid, 0, 0);
                        actions.showNoticeFromActionJson(res);
                        actions.syncUiStateNow();
                        dlg.dismiss();
                    }
                });
                row.addView(goBtn);

                LinearLayout.LayoutParams rLp = new LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
                rLp.bottomMargin = theme.dp(4);
                listCol.addView(row, rLp);
            }
            split.addView(listScroll, new LinearLayout.LayoutParams(0, paneH, 1.08f));
            body.addView(split);
            dlg.show();
        } catch (Throwable ignored) {
        }
    }

    void showDiplomacyDialog() {
        String raw = GlesGlobalBridge.nativeGlobalStateJson(true);
        if (raw == null) {
            return;
        }
        try {
            final JSONObject st = new JSONObject(raw);
            final JSONObject pl = st.optJSONObject("player");
            final JSONArray countries = st.optJSONArray("countries");
            final JSONArray allProvs = st.optJSONArray("provinces");
            if (pl == null || countries == null) {
                return;
            }
            final int playerId = pl.optInt("id", 0);

            LinearLayout body = new LinearLayout(context);
            final Dialog dlg = theme.createEw4Dialog("外交总署 · 联盟、贸易与和平条约", 540, body);

            List<JSONObject> others = new ArrayList<JSONObject>();
            for (int i = 0; i < countries.length(); ++i) {
                JSONObject c = countries.optJSONObject(i);
                if (c != null && c.optInt("id", -1) != playerId && !c.optBoolean("eliminated", false)) {
                    others.add(c);
                }
            }
            Collections.sort(others, new Comparator<JSONObject>() {
                @Override
                public int compare(JSONObject a, JSONObject b) {
                    int wa = a.optBoolean("at_war", false) ? 2 : (a.optBoolean("allied", false) ? 1 : 0);
                    int wb = b.optBoolean("at_war", false) ? 2 : (b.optBoolean("allied", false) ? 1 : 0);
                    if (wa != wb) {
                        return wb - wa;
                    }
                    return b.optInt("provinces", 0) - a.optInt("provinces", 0);
                }
            });

            for (final JSONObject c : others) {
                final int cid = c.optInt("id", -1);
                final boolean atWar = c.optBoolean("at_war", false);
                final boolean allied = c.optBoolean("allied", false);
                final boolean truce = c.optBoolean("truce", false);
                final boolean trade = c.optBoolean("trade", false);

                LinearLayout row = new LinearLayout(context);
                row.setOrientation(LinearLayout.HORIZONTAL);
                row.setGravity(Gravity.CENTER_VERTICAL);
                row.setPadding(theme.dp(8), theme.dp(6), theme.dp(8), theme.dp(6));
                row.setBackground(theme.panelBg(
                        atWar ? 0xFF28161B : 0xFF142437,
                        atWar ? 0xFF1C1014 : 0xFF0E1B2B,
                        atWar ? 0xAAE06258 : 0x66C8A252, 6, 1.0f));

                Ew4FlagView fv = new Ew4FlagView(context, theme.art);
                fv.setTag(c.optString("tag", ""));
                LinearLayout.LayoutParams fLp = new LinearLayout.LayoutParams(theme.dp(22), theme.dp(16));
                fLp.rightMargin = theme.dp(7);
                row.addView(fv, fLp);

                String status = atWar ? ("交战 · 战分 " + c.optInt("warscore", 0))
                        : (allied ? "同盟" : (truce ? "停战期" : (trade ? "贸易" : "中立")));
                TextView info = new TextView(context);
                info.setTextColor(atWar ? 0xFFFFB2A8 : 0xFFF2E8D0);
                info.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
                info.setText(c.optString("name_zh", "") + "  [" + status + "] · 关系 " + c.optInt("affinity", 0));
                row.addView(info, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f));

                LinearLayout.LayoutParams bLp = new LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
                bLp.leftMargin = theme.dp(4);

                TextView lookBtn = theme.styledPillButton("首都", 0xFF182C40, 0xFF0F1D2B, 0x888EA1B4, 0xFFD9E6F2, 10.0f);
                lookBtn.setOnClickListener(new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        GlesGlobalBridge.nativeGlobalAction("focus_country", cid, 0, 0);
                        actions.syncUiStateNow();
                        dlg.dismiss();
                    }
                });
                row.addView(lookBtn, bLp);

                if (atWar) {
                    TextView peaceBtn = theme.styledPillButton("议和谈判", 0xFF8C2528, 0xFF5E1618, 0xFFEBC567, 0xFFFFF0CA, 10.5f);
                    peaceBtn.setOnClickListener(new View.OnClickListener() {
                        @Override
                        public void onClick(View v) {
                            dlg.dismiss();
                            showPeaceTreatyBuilder(c, allProvs, playerId);
                        }
                    });
                    row.addView(peaceBtn, bLp);
                } else {
                    if (!trade) {
                        TextView trBtn = theme.styledPillButton("签贸易", 0xFF1C3B2F, 0xFF12261E, 0xAA7ED29A, 0xFFDDF8E6, 10.0f);
                        trBtn.setOnClickListener(new View.OnClickListener() {
                            @Override
                            public void onClick(View v) {
                                String res = GlesGlobalBridge.nativeGlobalAction("sign_trade", cid, 16, 0);
                                actions.showNoticeFromActionJson(res);
                                actions.syncUiStateNow();
                                dlg.dismiss();
                            }
                        });
                        row.addView(trBtn, bLp);
                    }
                    if (!allied && !truce) {
                        TextView warBtn = theme.styledPillButton("宣战", 0xFF6B1E22, 0xFF471215, 0xFFE86A5E, 0xFFFFD8D4, 10.0f);
                        warBtn.setOnClickListener(new View.OnClickListener() {
                            @Override
                            public void onClick(View v) {
                                String res = GlesGlobalBridge.nativeGlobalAction("declare_war", cid, 0, 0);
                                actions.playSoundSafe("sfx_fire1.wav");
                                actions.showNoticeFromActionJson(res);
                                actions.syncUiStateNow();
                                dlg.dismiss();
                            }
                        });
                        row.addView(warBtn, bLp);
                    }
                }

                LinearLayout.LayoutParams rLp = new LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
                rLp.bottomMargin = theme.dp(5);
                body.addView(row, rLp);
            }
            dlg.show();
        } catch (Throwable ignored) {
        }
    }

    void showPeaceTreatyBuilder(final JSONObject enemy, final JSONArray allProvs, final int playerId) {
        final int enemyId = enemy.optInt("id", -1);
        final int warId = enemy.optInt("war_id", 0);
        final Set<Integer> selectedProvIds = new HashSet<Integer>();
        final int[] reparations = {0};
        final boolean[] forceAccess = {false};
        final boolean[] proposeProtectorate = {false};
        final int[] tributePct = {15};

        LinearLayout body = new LinearLayout(context);
        final Dialog dlg = theme.createEw4Dialog("逐条和约谈判 · " + enemy.optString("name_zh", ""), 540, body);

        final TextView summaryTv = new TextView(context);
        summaryTv.setTextColor(0xFFF6E7BE);
        summaryTv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.0f);
        summaryTv.setPadding(theme.dp(10), theme.dp(7), theme.dp(10), theme.dp(7));
        summaryTv.setBackground(theme.panelBg(0xFF192D42, 0xFF112031, WorldDialogTheme.COL_GOLD, 6, 1.0f));
        LinearLayout.LayoutParams sumLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        sumLp.bottomMargin = theme.dp(7);
        body.addView(summaryTv, sumLp);

        final Runnable refreshEval = new Runnable() {
            @Override
            public void run() {
                int[] ids = new int[selectedProvIds.size()];
                int k = 0;
                for (Integer pid : selectedProvIds) {
                    ids[k++] = pid;
                }
                String res = GlesGlobalBridge.nativeGlobalPeace(
                        warId, enemyId, reparations[0], 0, 12, forceAccess[0],
                        proposeProtectorate[0], tributePct[0], ids, false);
                try {
                    JSONObject obj = new JSONObject(res);
                    String reason = obj.optString("reason", "");
                    int avail = obj.optInt("warscore_available", 0);
                    int cost = obj.optInt("total_cost", 0);
                    int threat = obj.optInt("threat", 0);
                    boolean acc = obj.optBoolean("accepted", false);

                    StringBuilder pStr = new StringBuilder();
                    JSONObject pil = obj.optJSONObject("pillars");
                    if (pil != null) {
                        pStr.append("四大战争支柱: ")
                                .append("占领实控 ").append(pil.optInt("p1_occ", 0)).append("分(")
                                .append(pil.optInt("p1_rounds", 0)).append("轮)  ")
                                .append("主力消耗 ").append(pil.optInt("p2_pro", 0)).append(":")
                                .append(pil.optInt("p2_rec", 0)).append("  ")
                                .append("补给海权 ").append(pil.optInt("p3_pro", 0)).append(":")
                                .append(pil.optInt("p3_rec", 0)).append("  ")
                                .append("厌战承压 ").append(pil.optInt("p4_we", 0)).append("\n");
                    }
                    summaryTv.setText(pStr.toString() + "可用谈判点: " + avail + "  |  本条约代价: " + cost
                            + "  |  全球威胁 +" + threat + "\n" + reason + (acc ? "  [敌方准备接受]" : "  [敌方尚不接受]"));
                    summaryTv.setTextColor(acc ? 0xFF9DF0B8 : 0xFFFFB2A8);
                } catch (Throwable ignored) {
                }
            }
        };

        LinearLayout optRow = new LinearLayout(context);
        optRow.setOrientation(LinearLayout.HORIZONTAL);
        optRow.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams sLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        sLp.rightMargin = theme.dp(8);

        final TextView repBtn = theme.styledPillButton("赔款:0金", 0xFF22364A, 0xFF142230, WorldDialogTheme.COL_GOLD, WorldDialogTheme.COL_CREAM, 10.0f);
        repBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                reparations[0] = (reparations[0] + 100) % 400;
                repBtn.setText("赔款:" + reparations[0] + "金");
                refreshEval.run();
            }
        });
        optRow.addView(repBtn, sLp);

        final CheckBox accessCb = new CheckBox(context);
        accessCb.setText("军事通行权");
        accessCb.setTextColor(0xFF2D1B0C);
        accessCb.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
        accessCb.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                forceAccess[0] = accessCb.isChecked();
                refreshEval.run();
            }
        });
        optRow.addView(accessCb, sLp);

        final CheckBox protCb = new CheckBox(context);
        protCb.setText("设立保护国");
        protCb.setTextColor(0xFF7D2A0E);
        protCb.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
        protCb.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                proposeProtectorate[0] = protCb.isChecked();
                refreshEval.run();
            }
        });
        optRow.addView(protCb, sLp);
        body.addView(optRow, sumLp);

        if (allProvs != null) {
            for (int i = 0; i < allProvs.length(); ++i) {
                JSONObject pr = allProvs.optJSONObject(i);
                if (pr == null || pr.optInt("sovereign", -1) != enemyId) {
                    continue;
                }
                final int pid = pr.optInt("id", -1);
                boolean occupied = pr.optInt("controller", -1) == playerId;
                final CheckBox cb = new CheckBox(context);
                cb.setText(pr.optString("name_zh", "") + (occupied ? "  [已实控占领]" : "  [敌控]"));
                cb.setTextColor(occupied ? 0xFF146432 : 0xFF2D1B0C);
                cb.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
                cb.setOnClickListener(new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        if (cb.isChecked()) {
                            selectedProvIds.add(pid);
                        } else {
                            selectedProvIds.remove(pid);
                        }
                        refreshEval.run();
                    }
                });
                body.addView(cb);
            }
        }

        TextView signBtn = theme.styledPillButton("递交并签署该和约", 0xFF8E2427, 0xFF601619, 0xFFEBC567, 0xFFFFF1CE, 12.0f);
        signBtn.setPadding(theme.dp(14), theme.dp(8), theme.dp(14), theme.dp(8));
        signBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                int[] ids = new int[selectedProvIds.size()];
                int k = 0;
                for (Integer pid : selectedProvIds) {
                    ids[k++] = pid;
                }
                String res = GlesGlobalBridge.nativeGlobalPeace(
                        warId, enemyId, reparations[0], 0, 12, forceAccess[0],
                        proposeProtectorate[0], tributePct[0], ids, true);
                try {
                    JSONObject obj = new JSONObject(res);
                    actions.showToast(obj.optString("apply_message", "和约已递交"));
                    if (obj.optBoolean("applied", false)) {
                        actions.syncUiStateNow();
                        dlg.dismiss();
                    } else {
                        refreshEval.run();
                    }
                } catch (Throwable ignored) {
                }
            }
        });
        LinearLayout.LayoutParams sgLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        sgLp.topMargin = theme.dp(6);
        body.addView(signBtn, sgLp);

        refreshEval.run();
        dlg.show();
    }

}
