package org.ew4.rebuild;

import org.ew4.rebuild.WorldMapIcons.*;

import android.app.Dialog;
import android.content.Context;
import android.graphics.Typeface;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONObject;

final class WorldLogisticsDialogs {
    private final Context context;
    private final WorldDialogTheme theme;
    private final WorldDialogActions actions;

    WorldLogisticsDialogs(WorldDialogTheme theme, WorldDialogActions actions) {
        this.context = theme.context;
        this.theme = theme;
        this.actions = actions;
    }

    void showHubManufacturePopover(final int hubId, boolean isPort) {
        LinearLayout body = new LinearLayout(context);
        final Dialog dlg = theme.createEw4Dialog("兵站军械与战术卡牌制造", 440, body);

        LinearLayout ordCard = theme.makeSubCard();
        TextView ot = new TextView(context);
        ot.setText("制造制式军械装备（入驻本据点实物库存）");
        ot.setTextColor(0xFFF5D88A);
        ot.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
        ot.setTypeface(Typeface.SANS_SERIF, Typeface.BOLD);
        ordCard.addView(ot);

        for (int oi = 1; oi < WorldEquipmentLabels.ORD_NAMES.length; ++oi) {
            if (oi == 6 && !isPort) {
                continue;
            }
            final int id = oi;
            LinearLayout r = new LinearLayout(context);
            r.setOrientation(LinearLayout.HORIZONTAL);
            r.setGravity(Gravity.CENTER_VERTICAL);
            r.setPadding(0, theme.dp(3), 0, theme.dp(3));

            Ew4ItemIconView iv = new Ew4ItemIconView(context, theme.art, WorldEquipmentLabels.ORD_EW4_IDS[id], WorldDialogTheme.COL_GOLD);
            LinearLayout.LayoutParams iLp = new LinearLayout.LayoutParams(theme.dp(26), theme.dp(26));
            iLp.rightMargin = theme.dp(8);
            r.addView(iv, iLp);

            TextView tv = new TextView(context);
            tv.setTextColor(WorldDialogTheme.COL_CREAM);
            tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
            tv.setText(WorldEquipmentLabels.ORD_NAMES[id] + "  (" + WorldEquipmentLabels.ORD_COSTS[id] + ")");
            r.addView(tv, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f));

            TextView btn = theme.styledPillButton("下达制造", 0xFF213C56, 0xFF14273A, WorldDialogTheme.COL_GOLD, WorldDialogTheme.COL_CREAM, 9.5f);
            btn.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    String res = GlesGlobalBridge.nativeGlobalAction("queue_ordnance", hubId, 0, id | (1 << 8));
                    actions.showNoticeFromActionJson(res);
                    actions.syncUiStateNow();
                    dlg.dismiss();
                }
            });
            r.addView(btn);
            ordCard.addView(r);
        }
        body.addView(ordCard);

        LinearLayout cCard = theme.makeSubCard();
        TextView ct = new TextView(context);
        ct.setText("配发战地战术物资卡牌（供补给线内单位装填）");
        ct.setTextColor(0xFF9CD8F2);
        ct.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
        ct.setTypeface(Typeface.SANS_SERIF, Typeface.BOLD);
        cCard.addView(ct);

        for (int ci = 1; ci < WorldEquipmentLabels.CONS_NAMES.length; ++ci) {
            final int id = ci;
            LinearLayout r = new LinearLayout(context);
            r.setOrientation(LinearLayout.HORIZONTAL);
            r.setGravity(Gravity.CENTER_VERTICAL);
            r.setPadding(0, theme.dp(3), 0, theme.dp(3));

            Ew4ItemIconView iv = new Ew4ItemIconView(context, theme.art, WorldEquipmentLabels.CONS_EW4_IDS[id], 0xFF69B8D8);
            LinearLayout.LayoutParams iLp = new LinearLayout.LayoutParams(theme.dp(26), theme.dp(26));
            iLp.rightMargin = theme.dp(8);
            r.addView(iv, iLp);

            TextView tv = new TextView(context);
            tv.setTextColor(WorldDialogTheme.COL_CREAM);
            tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
            tv.setText(WorldEquipmentLabels.CONS_NAMES[id] + "  (" + WorldEquipmentLabels.CONS_COSTS[id] + ")");
            r.addView(tv, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f));

            TextView btn = theme.styledPillButton("筹备物资", 0xFF1C3B2F, 0xFF12261E, 0xAA7ED29A, WorldDialogTheme.COL_CREAM, 9.5f);
            btn.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    String res = GlesGlobalBridge.nativeGlobalAction("queue_ordnance", hubId, 1, id | (1 << 8));
                    actions.showNoticeFromActionJson(res);
                    actions.syncUiStateNow();
                    dlg.dismiss();
                }
            });
            r.addView(btn);
            cCard.addView(r);
        }
        body.addView(cCard);
        dlg.show();
    }

    void showDepotMountDialog(final int corpsId, final boolean isNavy) {
        String raw = GlesGlobalBridge.nativeGlobalStateJson(true);
        if (raw == null) {
            return;
        }
        try {
            JSONObject st = new JSONObject(raw);
            JSONObject sel = st.optJSONObject("selected");
            if (sel == null) {
                return;
            }
            LinearLayout body = new LinearLayout(context);
            final Dialog dlg = theme.createEw4Dialog("兵站军械与战术卡牌配置", 440, body);

            JSONArray lOrd = sel.optJSONArray("local_ordnance");
            JSONArray lCons = sel.optJSONArray("local_consumables");
            int supSt = sel.optInt("corps_supply_state", 0);

            TextView warn = new TextView(context);
            warn.setText(supSt >= 2
                    ? "警告：当前单位已断供孤立！遵循物理闭环铁律，禁止隔空配发或换装。"
                    : "选择当前通畅兵站实物库存挂载至部队（无库存须先在城市造物/前运）");
            warn.setTextColor(supSt >= 2 ? 0xFFA21B18 : 0xFF3A2412);
            warn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
            warn.setPadding(0, 0, 0, theme.dp(6));
            body.addView(warn);

            LinearLayout oCard = theme.makeSubCard();
            TextView ot = new TextView(context);
            ot.setText("当地库存战备装备" + (isNavy ? "（海军适配）" : "（陆军适配）"));
            ot.setTextColor(0xFFF5D88A);
            ot.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
            oCard.addView(ot);
            if (lOrd != null && lOrd.length() > 0) {
                for (int i = 0; i < lOrd.length(); ++i) {
                    JSONObject o = lOrd.optJSONObject(i);
                    if (o == null) {
                        continue;
                    }
                    final int oid = o.optInt("id", 0);
                    int ew4Id = (oid >= 0 && oid < WorldEquipmentLabels.ORD_EW4_IDS.length) ? WorldEquipmentLabels.ORD_EW4_IDS[oid] : -1;
                    LinearLayout r = new LinearLayout(context);
                    r.setOrientation(LinearLayout.HORIZONTAL);
                    r.setGravity(Gravity.CENTER_VERTICAL);
                    r.setPadding(0, theme.dp(3), 0, theme.dp(3));

                    Ew4ItemIconView iv = new Ew4ItemIconView(context, theme.art, ew4Id, WorldDialogTheme.COL_GOLD);
                    LinearLayout.LayoutParams iLp = new LinearLayout.LayoutParams(theme.dp(24), theme.dp(24));
                    iLp.rightMargin = theme.dp(8);
                    r.addView(iv, iLp);

                    TextView tv = new TextView(context);
                    tv.setText(o.optString("name", WorldEquipmentLabels.ORD_NAMES[oid]));
                    tv.setTextColor(WorldDialogTheme.COL_CREAM);
                    tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
                    r.addView(tv, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f));

                    TextView btn = theme.styledPillButton("配发槽0", 0xFF1C3B2F, 0xFF12261E, 0xAA7ED29A, WorldDialogTheme.COL_CREAM, 9.5f);
                    btn.setOnClickListener(new View.OnClickListener() {
                        @Override
                        public void onClick(View v) {
                            String res = GlesGlobalBridge.nativeGlobalAction("equip_ordnance", corpsId, oid, 0);
                            actions.showNoticeFromActionJson(res);
                            actions.syncUiStateNow();
                            dlg.dismiss();
                        }
                    });
                    r.addView(btn);
                    oCard.addView(r);
                }
            } else {
                TextView empty = new TextView(context);
                empty.setText("当前脚下/邻格无可用兵站装备实物库存");
                empty.setTextColor(0xFF9EB0C4);
                empty.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.0f);
                oCard.addView(empty);
            }
            body.addView(oCard);

            LinearLayout cCard = theme.makeSubCard();
            TextView ct = new TextView(context);
            ct.setText("当地库存战术物资卡牌");
            ct.setTextColor(0xFF9CD8F2);
            ct.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
            cCard.addView(ct);
            if (lCons != null && lCons.length() > 0) {
                for (int i = 0; i < lCons.length(); ++i) {
                    JSONObject o = lCons.optJSONObject(i);
                    if (o == null) {
                        continue;
                    }
                    final int cid = o.optInt("id", 0);
                    int ew4Id = (cid >= 0 && cid < WorldEquipmentLabels.CONS_EW4_IDS.length) ? WorldEquipmentLabels.CONS_EW4_IDS[cid] : -1;
                    LinearLayout r = new LinearLayout(context);
                    r.setOrientation(LinearLayout.HORIZONTAL);
                    r.setGravity(Gravity.CENTER_VERTICAL);
                    r.setPadding(0, theme.dp(3), 0, theme.dp(3));

                    Ew4ItemIconView iv = new Ew4ItemIconView(context, theme.art, ew4Id, 0xFF69B8D8);
                    LinearLayout.LayoutParams iLp = new LinearLayout.LayoutParams(theme.dp(24), theme.dp(24));
                    iLp.rightMargin = theme.dp(8);
                    r.addView(iv, iLp);

                    TextView tv = new TextView(context);
                    tv.setText(o.optString("name", WorldEquipmentLabels.CONS_NAMES[cid]));
                    tv.setTextColor(WorldDialogTheme.COL_CREAM);
                    tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
                    r.addView(tv, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f));

                    TextView btn = theme.styledPillButton("装填随军", 0xFF1F384E, 0xFF132332, 0xFF69B8D8, WorldDialogTheme.COL_CREAM, 9.5f);
                    btn.setOnClickListener(new View.OnClickListener() {
                        @Override
                        public void onClick(View v) {
                            String res = GlesGlobalBridge.nativeGlobalAction("load_consumable", corpsId, cid, 0);
                            actions.showNoticeFromActionJson(res);
                            actions.syncUiStateNow();
                            dlg.dismiss();
                        }
                    });
                    r.addView(btn);
                    cCard.addView(r);
                }
            } else {
                TextView empty = new TextView(context);
                empty.setText("当前兵站无战术物资卡牌存货");
                empty.setTextColor(0xFF9EB0C4);
                empty.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.0f);
                cCard.addView(empty);
            }
            body.addView(cCard);
            dlg.show();
        } catch (Throwable ignored) {
        }
    }

    void showCorridorAllocatePopover(final int hubId) {
        String raw = GlesGlobalBridge.nativeGlobalStateJson(true);
        if (raw == null) {
            return;
        }
        try {
            JSONObject st = new JSONObject(raw);
            JSONArray corridors = st.optJSONArray("corridors");
            LinearLayout body = new LinearLayout(context);
            final Dialog dlg = theme.createEw4Dialog("兵站补给专线运力调配", 460, body);

            boolean found = false;
            if (corridors != null) {
                for (int i = 0; i < corridors.length(); ++i) {
                    JSONObject cor = corridors.optJSONObject(i);
                    if (cor == null) {
                        continue;
                    }
                    final int corId = cor.optInt("id", 0);
                    final int dstHub = hubId > 0 ? hubId : cor.optInt("to_hub_id", 0);
                    if (cor.optInt("to_hub_id", -1) != dstHub && cor.optInt("from_hub_id", -1) != dstHub && i >= 4) {
                        continue;
                    }
                    found = true;
                    LinearLayout card = theme.makeSubCard();
                    TextView tv = new TextView(context);
                    tv.setText(cor.optString("name", "补给干线")
                            + " · 槽位 " + cor.optInt("used_slots", 0) + "/" + cor.optInt("max_slots", 1)
                            + " · 破交 " + cor.optInt("interdiction_pct", 0) + "%");
                    tv.setTextColor(0xFFF5E6C0);
                    tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f);
                    card.addView(tv);

                    LinearLayout btnRow = new LinearLayout(context);
                    btnRow.setOrientation(LinearLayout.HORIZONTAL);
                    btnRow.setPadding(0, theme.dp(4), 0, 0);

                    TextView supBtn = theme.styledPillButton("运前线粮弹", 0xFF1C3B2F, 0xFF12261E, 0xAA7ED29A, WorldDialogTheme.COL_CREAM, 9.5f);
                    supBtn.setOnClickListener(new View.OnClickListener() {
                        @Override
                        public void onClick(View v) {
                            int packed = (1 << 8);
                            String res = GlesGlobalBridge.nativeGlobalAction("assign_slot", corId, packed, dstHub);
                            actions.showNoticeFromActionJson(res);
                            actions.syncUiStateNow();
                            dlg.dismiss();
                        }
                    });
                    LinearLayout.LayoutParams bLp = new LinearLayout.LayoutParams(
                            ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
                    bLp.rightMargin = theme.dp(6);
                    btnRow.addView(supBtn, bLp);

                    TextView ordBtn = theme.styledPillButton("调运重军械", 0xFF213C56, 0xFF14273A, WorldDialogTheme.COL_GOLD, WorldDialogTheme.COL_CREAM, 9.5f);
                    ordBtn.setOnClickListener(new View.OnClickListener() {
                        @Override
                        public void onClick(View v) {
                            int packed = 1 | (3 << 8) | (2 << 24);
                            String res = GlesGlobalBridge.nativeGlobalAction("assign_slot", corId, packed, dstHub);
                            actions.showNoticeFromActionJson(res);
                            actions.syncUiStateNow();
                            dlg.dismiss();
                        }
                    });
                    btnRow.addView(ordBtn, bLp);
                    card.addView(btnRow);
                    body.addView(card);
                }
            }
            if (!found) {
                final TextView empty = new TextView(context);
                empty.setText("当前尚无连接本节点的运力专线");
                empty.setTextColor(0xFF4A3118);
                body.addView(empty);
            }
            dlg.show();
        } catch (Throwable ignored) {
        }
    }

    void showReformsAndCommandersDialog() {
        final LinearLayout body = new LinearLayout(context);
        final Dialog dlg = theme.createEw4Dialog("国家军政改革 · 将领宝物名册", 540, body);
        final TextView fbTv = new TextView(context);
        fbTv.setTextColor(0xFFF6E7BE);
        fbTv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.0f);
        fbTv.setPadding(theme.dp(8), theme.dp(4), theme.dp(8), theme.dp(4));
        fbTv.setBackground(theme.panelBg(0xFF192E44, 0xFF112031, WorldDialogTheme.COL_GOLD, 5, 0.9f));

        final Runnable[] rebuild = new Runnable[1];
        rebuild[0] = new Runnable() {
            @Override
            public void run() {
                body.removeAllViews();
                if (fbTv.getText().length() == 0) {
                    fbTv.setText("同战区(≤4格)即时交接将领宝物；跨战区调拨由传令兵押送，耗时2回合抵达");
                }
                LinearLayout.LayoutParams fbLp = new LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
                fbLp.bottomMargin = theme.dp(6);
                body.addView(fbTv, fbLp);

                String raw = GlesGlobalBridge.nativeGlobalStateJson(true);
                if (raw == null) {
                    return;
                }
                try {
                    JSONObject st = new JSONObject(raw);
                    JSONObject pl = st.optJSONObject("player");
                    JSONArray cmds = st.optJSONArray("commanders");

                    if (pl != null) {
                        LinearLayout refCard = theme.makeSubCard();
                        JSONArray refs = pl.optJSONArray("reforms");
                        for (int ri = 0; ri < 4; ++ri) {
                            final int track = ri;
                            int lvl = refs != null ? refs.optInt(ri, 0) : 0;
                            LinearLayout r = new LinearLayout(context);
                            r.setOrientation(LinearLayout.HORIZONTAL);
                            r.setGravity(Gravity.CENTER_VERTICAL);
                            r.setPadding(0, theme.dp(3), 0, theme.dp(3));

                            TextView tv = new TextView(context);
                            tv.setTextColor(WorldDialogTheme.COL_CREAM);
                            tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.0f);
                            tv.setText(WorldEquipmentLabels.REFORM_NAMES[ri] + " [Lv." + lvl + "/3]  —  " + WorldEquipmentLabels.REFORM_DESCS[ri]);
                            r.addView(tv, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f));

                            if (lvl < 3) {
                                int nxt = lvl + 1;
                                TextView btn = theme.styledPillButton("推进(" + (nxt * 75) + "金/" + (nxt * 25) + "工)",
                                        0xFF213C56, 0xFF14273A, WorldDialogTheme.COL_GOLD, WorldDialogTheme.COL_CREAM, 9.5f);
                                btn.setOnClickListener(new View.OnClickListener() {
                                    @Override
                                    public void onClick(View v) {
                                        String res = GlesGlobalBridge.nativeGlobalAction("advance_reform", track, 0, 0);
                                        fbTv.setText(GlobalActionResult.message(res));
                                        actions.syncUiStateNow();
                                        rebuild[0].run();
                                    }
                                });
                                r.addView(btn);
                            } else {
                                r.addView(theme.styledPillButton("满级", 0xFF1B3A2C, 0xFF11261D, 0xAA6FD496, 0xFFDCF8E6, 9.5f));
                            }
                            refCard.addView(r);
                        }
                        body.addView(refCard);
                    }

                    if (cmds != null && cmds.length() > 0) {
                        LinearLayout cmCard = theme.makeSubCard();
                        for (int i = 0; i < cmds.length(); ++i) {
                            final JSONObject cm = cmds.optJSONObject(i);
                            if (cm == null) {
                                continue;
                            }
                            final int fromId = cm.optInt("id", 0);
                            LinearLayout row = new LinearLayout(context);
                            row.setOrientation(LinearLayout.HORIZONTAL);
                            row.setGravity(Gravity.CENTER_VERTICAL);
                            row.setPadding(0, theme.dp(4), 0, theme.dp(4));

                            Ew4PortraitView pv = new Ew4PortraitView(context, theme.art);
                            pv.setPortrait(fromId, 1);
                            LinearLayout.LayoutParams pvLp = new LinearLayout.LayoutParams(theme.dp(30), theme.dp(30));
                            pvLp.rightMargin = theme.dp(7);
                            row.addView(pv, pvLp);

                            TextView nameTv = new TextView(context);
                            nameTv.setTextColor(WorldDialogTheme.COL_CREAM);
                            nameTv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.0f);
                            String trNote = cm.optInt("transit_eta", 0) > 0
                                    ? (" [在途 " + cm.optInt("transit_eta", 0) + "轮]") : "";
                            nameTv.setText(cm.optString("name_zh", "") + " ("
                                    + cm.optString("corps_name", "待命") + ")" + trNote);
                            row.addView(nameTv, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f));

                            JSONArray reg = cm.optJSONArray("regalia");
                            for (int rsi = 0; rsi < 3; ++rsi) {
                                final int rid = reg != null ? reg.optInt(rsi, 0) : 0;
                                int ew4Id = (rid > 0 && rid < WorldEquipmentLabels.REG_EW4_IDS.length) ? WorldEquipmentLabels.REG_EW4_IDS[rid] : -1;
                                Ew4ItemIconView iv = new Ew4ItemIconView(context, theme.art, ew4Id,
                                        rid > 0 ? WorldDialogTheme.COL_GOLD : 0x558EA1B4);
                                if (rid > 0 && cmds.length() > 1) {
                                    final JSONArray allCmds = cmds;
                                    final int selfIdx = i;
                                    iv.setOnClickListener(new View.OnClickListener() {
                                        @Override
                                        public void onClick(View v) {
                                            JSONObject targetCmd = allCmds.optJSONObject((selfIdx + 1) % allCmds.length());
                                            int toId = targetCmd.optInt("id", 0);
                                            String rName = rid < WorldEquipmentLabels.REG_NAMES.length ? WorldEquipmentLabels.REG_NAMES[rid] : "宝物";
                                            String res = GlesGlobalBridge.nativeGlobalAction("transfer_regalia", fromId, toId, rid);
                                            fbTv.setText("调拨《" + rName + "》→ " + targetCmd.optString("name_zh", "")
                                                    + "：" + GlobalActionResult.message(res));
                                            actions.syncUiStateNow();
                                            rebuild[0].run();
                                        }
                                    });
                                }
                                LinearLayout.LayoutParams iLp = new LinearLayout.LayoutParams(theme.dp(24), theme.dp(24));
                                iLp.leftMargin = theme.dp(3);
                                row.addView(iv, iLp);
                            }
                            cmCard.addView(row);
                        }
                        body.addView(cmCard);
                    }
                } catch (Throwable ignored) {
                }
            }
        };
        rebuild[0].run();
        dlg.show();
    }

}
