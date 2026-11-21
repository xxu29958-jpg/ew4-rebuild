package org.ew4.rebuild;

import android.content.Context;
import android.graphics.*;
import android.view.MotionEvent;
import android.view.View;
import java.util.List;
import java.util.ArrayList;
import org.json.*;

final class WorldMinimapView extends View {
    private static final int MAP_W = 256;
    private static final int MAP_H = 128;

    private Bitmap politicalBmp;
    private long cachedVersion = -1L;
    private final Paint borderPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint pinPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint viewBoxPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint viewFillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Rect srcRect = new Rect(0, 0, MAP_W, MAP_H);
    private final RectF dstRect = new RectF();
    private final List<float[]> pins = new ArrayList<float[]>();
    private final List<Integer> pinColors = new ArrayList<Integer>();

    private float camU = 0.512f;
    private float camV = 0.232f;
    private float uSpan = 0.15f;
    private float vSpan = 0.14f;
    private boolean showViewportBox = true;

    void setShowViewportBox(boolean show) {
        this.showViewportBox = show;
        invalidate();
    }

    private final Runnable onFocus;

    WorldMinimapView(Context context, Runnable onFocus) {
        super(context);
        this.onFocus = onFocus;
        borderPaint.setStyle(Paint.Style.STROKE);
        borderPaint.setStrokeWidth(2.0f);
        borderPaint.setColor(0xFFC8A252);
        pinPaint.setStyle(Paint.Style.FILL);
        viewBoxPaint.setStyle(Paint.Style.STROKE);
        viewBoxPaint.setStrokeWidth(2.0f);
        viewBoxPaint.setColor(0xFFF8DB7C);
        viewFillPaint.setStyle(Paint.Style.FILL);
        viewFillPaint.setColor(0x28F8DB7C);
    }

    private void refreshBitmapIfNeeded(long version) {
        if (politicalBmp != null && cachedVersion == version) {
            return;
        }
        int[] px = GlesGlobalBridge.nativeGlobalMinimapPixels(MAP_W, MAP_H);
        if (px != null && px.length == MAP_W * MAP_H) {
            if (politicalBmp == null || politicalBmp.isRecycled()) {
                politicalBmp = Bitmap.createBitmap(MAP_W, MAP_H, Bitmap.Config.ARGB_8888);
            }
            politicalBmp.setPixels(px, 0, MAP_W, 0, 0, MAP_W, MAP_H);
            cachedVersion = version;
        }
    }

    void updateViewport(long version, float u, float v, float us, float vs, JSONArray pinArr) {
        refreshBitmapIfNeeded(version);
        this.camU = u;
        this.camV = v;
        this.uSpan = Math.min(1.0f, Math.max(0.02f, us));
        this.vSpan = Math.min(1.0f, Math.max(0.02f, vs));
        pins.clear();
        pinColors.clear();
        if (pinArr != null) {
            for (int i = 0; i < pinArr.length(); ++i) {
                JSONObject o = pinArr.optJSONObject(i);
                if (o == null) {
                    continue;
                }
                pins.add(new float[]{
                        (float) o.optDouble("u", 0.5),
                        (float) o.optDouble("v", 0.5),
                        o.optBoolean("cap", false) ? 2.2f : 1.4f
                });
                JSONArray rgb = o.optJSONArray("rgb");
                pinColors.add(rgb != null
                        ? Color.rgb(rgb.optInt(0, 220), rgb.optInt(1, 188), rgb.optInt(2, 108))
                        : 0xFFE6C875);
            }
        }
        invalidate();
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        float w = getWidth();
        float h = getHeight();
        if (w <= 1.0f || h <= 1.0f) {
            return;
        }
        dstRect.set(1.0f, 1.0f, w - 1.0f, h - 1.0f);
        if (politicalBmp != null && !politicalBmp.isRecycled()) {
            canvas.drawBitmap(politicalBmp, srcRect, dstRect, null);
        } else {
            pinPaint.setColor(0xFF12283E);
            canvas.drawRect(dstRect, pinPaint);
        }
        for (int i = 0; i < pins.size(); ++i) {
            float[] p = pins.get(i);
            pinPaint.setColor(0xFF0A121C);
            canvas.drawCircle(p[0] * w, p[1] * h, p[2] + 0.8f, pinPaint);
            pinPaint.setColor(pinColors.get(i));
            canvas.drawCircle(p[0] * w, p[1] * h, p[2], pinPaint);
        }
        if (showViewportBox) {
            float top = Math.max(1.0f, (camV - vSpan * 0.5f) * h);
            float bot = Math.min(h - 1.0f, (camV + vSpan * 0.5f) * h);
            float leftU = camU - uSpan * 0.5f;
            float rightU = camU + uSpan * 0.5f;
            if (leftU < 0.0f) {
                drawBox(canvas, (leftU + 1.0f) * w, top, w - 1.0f, bot);
                drawBox(canvas, 1.0f, top, rightU * w, bot);
            } else if (rightU > 1.0f) {
                drawBox(canvas, leftU * w, top, w - 1.0f, bot);
                drawBox(canvas, 1.0f, top, (rightU - 1.0f) * w, bot);
            } else {
                drawBox(canvas, leftU * w, top, rightU * w, bot);
            }
        }
        canvas.drawRect(dstRect, borderPaint);
    }

    private void drawBox(Canvas canvas, float l, float t, float r, float b) {
        canvas.drawRect(l, t, r, b, viewFillPaint);
        canvas.drawRect(l, t, r, b, viewBoxPaint);
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        int act = event.getActionMasked();
        if (act == MotionEvent.ACTION_DOWN || act == MotionEvent.ACTION_MOVE) {
            float u = Math.max(0.0f, Math.min(1.0f, event.getX() / Math.max(1.0f, getWidth())));
            float v = Math.max(0.05f, Math.min(0.95f, event.getY() / Math.max(1.0f, getHeight())));
            GlesGlobalBridge.nativeGlobalFocusUv(u, v, -1.0f);
            onFocus.run();
            return true;
        }
        return super.onTouchEvent(event);
    }
}
