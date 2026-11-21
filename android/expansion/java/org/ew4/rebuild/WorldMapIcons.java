package org.ew4.rebuild;

import android.content.Context;
import android.graphics.*;
import android.util.TypedValue;
import android.view.View;
import org.json.JSONObject;

final class WorldMapIcons {
    private WorldMapIcons() {}

    private static class ArtView extends View {
        final BattlefieldArt art;
        ArtView(Context context, BattlefieldArt art) {
            super(context);
            this.art = art;
        }
        final int dp(float value) {
            return Math.round(TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, value,
                                                       getResources().getDisplayMetrics()));
        }
    }
    static final class Ew4SpriteView extends ArtView {
        private final String atlas;
        private final String sprite;
        private final RectF rf = new RectF();

        Ew4SpriteView(Context ctx, BattlefieldArt art, String atlas, String sprite) {
            super(ctx, art);
            this.atlas = atlas;
            this.sprite = sprite;
        }

        @Override
        protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            if (art == null) {
                return;
            }
            int l = getPaddingLeft();
            int t = getPaddingTop();
            int r = getWidth() - getPaddingRight();
            int b = getHeight() - getPaddingBottom();
            if (r - l <= 2 || b - t <= 2) {
                return;
            }
            rf.set(l, t, r, b);
            try {
                if (atlas != null && !atlas.isEmpty() && art.spriteCentered(canvas, atlas, sprite, rf)) {
                    return;
                }
            } catch (Throwable ignored) {
            }
            try {
                art.uiImage(canvas, sprite, rf);
            } catch (Throwable ignored2) {
            }
        }
    }

    static final class Ew4PortraitView extends ArtView {
        private int commanderId = -1;
        private int armyType = 1;
        private final RectF rf = new RectF();

        Ew4PortraitView(Context ctx, BattlefieldArt art) {
            super(ctx, art);
        }

        void setPortrait(int cmdId, int armyType) {
            if (this.commanderId != cmdId || this.armyType != armyType) {
                this.commanderId = cmdId;
                this.armyType = armyType;
                invalidate();
            }
        }

        @Override
        protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            if (art == null) {
                return;
            }
            rf.set(dp(2), dp(2), getWidth() - dp(2), getHeight() - dp(2));
            try {
                if (commanderId > 0) {
                    art.portrait(canvas, commanderId, rf);
                } else {
                    canvas.save();
                    canvas.translate(getWidth() * 0.5f, getHeight() * 0.5f);
                    float fit = Math.min(getWidth(), getHeight()) / 64.0f;
                    canvas.scale(fit, fit);
                    art.sprite(canvas, "buildings", "mark_unit_" + Math.max(0, Math.min(17, armyType)) + ".png", 0, 0);
                    canvas.restore();
                }
            } catch (Throwable ignored) {
            }
        }
    }

    static final class Ew4FlagView extends ArtView {
        private String tag = "fra";
        private final RectF rf = new RectF();

        Ew4FlagView(Context ctx, BattlefieldArt art) {
            super(ctx, art);
        }

        void setTag(String t) {
            String nt = (t != null && !t.isEmpty()) ? t : "fra";
            if (!nt.equals(this.tag)) {
                this.tag = nt;
                invalidate();
            }
        }

        @Override
        protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            String mapped = tag;
            if ("uk".equals(tag)) mapped = "gbr";
            else if ("hol".equals(tag)) mapped = "ned";
            else if ("ita".equals(tag)) mapped = "koi";
            else if ("swi".equals(tag)) mapped = "che";
            else if ("sik".equals(tag)) mapped = "ind";
            else if ("mex".equals(tag)) mapped = "spa";
            else if ("mor".equals(tag)) mapped = "tun";
            rf.set(1.0f, 1.0f, getWidth() - 1.0f, getHeight() - 1.0f);
            if (art != null && !"chi".equals(tag) && !"jap".equals(tag) && !"kor".equals(tag)
                    && !"sia".equals(tag) && !"vnm".equals(tag)) {
                try {
                    art.flag(canvas, mapped, rf);
                    return;
                } catch (Throwable ignored) {
                }
            }
            Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
            float cx = rf.centerX();
            float cy = rf.centerY();
            float r = Math.min(rf.width(), rf.height()) * 0.28f;
            if ("chi".equals(tag)) {
                p.setColor(0xFFF2BE24);
                canvas.drawRect(rf, p);
                p.setColor(0xFFD62828);
                canvas.drawCircle(cx - r * 0.8f, cy, r * 0.7f, p);
                p.setColor(0xFF1D4E89);
                canvas.drawCircle(cx + r * 0.7f, cy, r * 0.9f, p);
            } else if ("jap".equals(tag)) {
                p.setColor(0xFFF7F4EA);
                canvas.drawRect(rf, p);
                p.setColor(0xFFC81D25);
                canvas.drawCircle(cx, cy, r, p);
            } else if ("kor".equals(tag)) {
                p.setColor(0xFFF4EFE6);
                canvas.drawRect(rf, p);
                p.setColor(0xFFC81D25);
                canvas.drawCircle(cx, cy - r * 0.25f, r * 0.85f, p);
                p.setColor(0xFF1D4E89);
                canvas.drawCircle(cx, cy + r * 0.25f, r * 0.65f, p);
            } else if ("sia".equals(tag)) {
                p.setColor(0xFFC82828);
                canvas.drawRect(rf, p);
                p.setColor(0xFFF7F4EA);
                canvas.drawCircle(cx, cy, r * 0.9f, p);
            } else {
                p.setColor(0xFFE5AC24);
                canvas.drawRect(rf, p);
                p.setColor(0xFFC82828);
                canvas.drawCircle(cx, cy, r * 0.85f, p);
            }
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(1.2f);
            p.setColor(0xFFE6C872);
            canvas.drawRect(rf, p);
        }
    }

    static final class Ew4ItemIconView extends ArtView {
        private final int ew4ItemId;
        private final int borderCol;
        private final Paint borderPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint bgPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF rf = new RectF();

        Ew4ItemIconView(Context ctx, BattlefieldArt art, int ew4ItemId, int borderCol) {
            super(ctx, art);
            this.ew4ItemId = ew4ItemId;
            this.borderCol = borderCol;
            borderPaint.setStyle(Paint.Style.STROKE);
            borderPaint.setStrokeWidth(dp(1.0f));
            bgPaint.setStyle(Paint.Style.FILL);
            bgPaint.setColor(0xCC0D1825);
        }

        @Override
        protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            rf.set(1.0f, 1.0f, getWidth() - 1.0f, getHeight() - 1.0f);
            canvas.drawRoundRect(rf, dp(4), dp(4), bgPaint);
            if (borderCol != 0) {
                borderPaint.setColor(borderCol);
                canvas.drawRoundRect(rf, dp(4), dp(4), borderPaint);
            }
            if (art != null && ew4ItemId >= 0) {
                try {
                    JSONObject item = art.itemInfo(ew4ItemId);
                    if (item != null && item.has("image")) {
                        String img = item.getString("image");
                        rf.inset(dp(2), dp(2));
                        art.uiImage(canvas, img, rf);
                    }
                } catch (Throwable ignored) {
                }
            }
        }
    }

}
