package org.ew4.rebuild;

import android.app.Activity;
import android.graphics.*;
import android.os.Bundle;
import android.os.SystemClock;
import android.util.Log;
import android.view.*;
import android.widget.*;
import java.util.*;
import org.json.*;

/** Exercises exactly the same validated assets/loader as BattlefieldArt, with no game state. */
public final class ArtPreviewActivity extends Activity {
    private OriginalArt art;
    private List<String> ids;
    private final List<String> clips = new ArrayList<>();
    private int assetIndex, clipIndex;
    private long elapsed, lastTick;
    private boolean playing = true, left, visible;
    private TextView status;
    private PreviewCanvas preview;

    @Override
    public void onCreate(Bundle saved) {
        super.onCreate(saved);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(16, 8, 16, 8);
        root.setBackgroundColor(0xffeef0f1);
        status = new TextView(this);
        status.setTextColor(0xff172a33);
        status.setTextSize(16);
        root.addView(status, new LinearLayout.LayoutParams(-1, -2));
        setContentView(root);
        try {
            art = OriginalArt.optional(getAssets());
            if (art == null)
                throw new IllegalStateException("No artwork manifest packaged");
            ids = art.identifiers();
            LinearLayout controls = new LinearLayout(this);
            root.addView(controls);
            button(controls, "上一资源", () -> select(assetIndex - 1));
            button(controls, "下一资源", () -> select(assetIndex + 1));
            button(controls, "切换动作", () -> { clipIndex = (clipIndex + 1) % clips.size(); elapsed = 0; update(); });
            button(controls, "切换朝向", () -> { left = !left; update(); });
            button(controls, "暂停或播放", () -> { playing = !playing; update(); });
            button(controls, "重新播放", () -> { elapsed = 0; update(); });
            button(controls, "缺图诊断", () -> {
                try {
                    art.definition("missing.test.asset");
                    throw new IllegalStateException("Missing artwork was incorrectly accepted");
                } catch (java.io.IOException expected) {
                    status.setText("已拒绝缺图：" + expected.getMessage());
                    Log.i("EW4ArtPreview", "expected rejection: " + expected.getMessage());
                }
            });
            preview = new PreviewCanvas();
            root.addView(preview, new LinearLayout.LayoutParams(-1, 0, 1));
            select(0);
            Log.i("EW4ArtPreview", "Ready: " + ids.size() + " assets; no game-state initialization");
        } catch (Exception failure) {
            status.setText("原创资源载入失败：" + failure.getMessage());
            Log.e("EW4ArtPreview", "load failed", failure);
        }
    }

    private void button(LinearLayout parent, String label, Runnable action) {
        Button button = new Button(this);
        button.setText(label);
        button.setTextSize(12);
        button.setOnClickListener(view -> action.run());
        parent.addView(button, new LinearLayout.LayoutParams(0, -2, 1));
    }

    private void select(int index) {
        assetIndex = (index + ids.size()) % ids.size();
        clips.clear();
        try {
            Iterator<String> names = art.definition(ids.get(assetIndex)).getJSONObject("clips").keys();
            while (names.hasNext())
                clips.add(names.next());
            clipIndex = 0;
            elapsed = 0;
            update();
        } catch (Exception failure) {
            status.setText("资源动作错误：" + failure.getMessage());
        }
    }

    private void update() {
        String detail = (assetIndex + 1) + "/" + ids.size() + " " + ids.get(assetIndex) +
                        " · " + clips.get(clipIndex) + " · " + (left ? "left" : "right") +
                        " · " + (playing ? "playing" : "paused");
        status.setText(detail);
        preview.setContentDescription(detail);
        Log.i("EW4ArtPreview", detail);
        preview.invalidate();
    }

    @Override
    public void onResume() {
        super.onResume();
        visible = true;
        lastTick = SystemClock.uptimeMillis();
        if (preview != null)
            preview.invalidate();
    }

    @Override
    public void onPause() {
        visible = false;
        super.onPause();
    }

    private final class PreviewCanvas extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        PreviewCanvas() { super(ArtPreviewActivity.this); }

        private void anchor(Canvas canvas, float x, float y) {
            paint.setColor(0xffd52c65);
            paint.setStrokeWidth(1);
            canvas.drawLine(x - 8, y, x + 8, y, paint);
            canvas.drawLine(x, y - 8, x, y + 8, paint);
        }

        @Override
        protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            if (!visible || ids == null || clips.isEmpty())
                return;
            long now = SystemClock.uptimeMillis();
            if (playing)
                elapsed += Math.min(100, now - lastTick);
            lastTick = now;
            canvas.drawColor(0xffdbe3e5);
            int saved = canvas.save();
            float scale = Math.min(getWidth() / 1050f, getHeight() / 380f);
            canvas.translate((getWidth() - 1050 * scale) / 2, (getHeight() - 380 * scale) / 2);
            canvas.scale(scale, scale);
            try {
                String id = ids.get(assetIndex);
                JSONObject definition = art.definition(id);
                JSONArray display = definition.getJSONArray("display_size");
                JSONArray point = definition.getJSONArray("anchor");
                float width = (float)display.getDouble(0), height = (float)display.getDouble(1);
                float itemScale = Math.min(380 / width, 310 / height);
                float x = 240 + ((float)point.getDouble(0) - .5f) * width * itemScale;
                float y = 180 + ((float)point.getDouble(1) - .5f) * height * itemScale;
                art.draw(canvas, id, clips.get(clipIndex), elapsed, x, y, itemScale, left);
                anchor(canvas, x, y);
                paint.setColor(0xff263b45);
                paint.setTextSize(16);
                canvas.drawText("Original submission / shared Android loader", 25, 355, paint);
                int columns = (int)Math.ceil(Math.sqrt(ids.size()));
                int rows = (ids.size() + columns - 1) / columns;
                float cellWidth = 500f / columns;
                float cellHeight = 340f / rows;
                for (int i = 0; i < ids.size(); i++) {
                    String thumbnailId = ids.get(i);
                    JSONObject thumbnail = art.definition(thumbnailId);
                    JSONArray thumbnailSize = thumbnail.getJSONArray("display_size");
                    JSONArray thumbnailAnchor = thumbnail.getJSONArray("anchor");
                    float tw = (float)thumbnailSize.getDouble(0);
                    float th = (float)thumbnailSize.getDouble(1);
                    float thumbnailScale = Math.min((cellWidth - 12) / tw, (cellHeight - 12) / th);
                    float mx = 530 + (i % columns + .5f) * cellWidth +
                               ((float)thumbnailAnchor.getDouble(0) - .5f) * tw * thumbnailScale;
                    float my = 15 + (i / columns + .5f) * cellHeight +
                               ((float)thumbnailAnchor.getDouble(1) - .5f) * th * thumbnailScale;
                    String motion = thumbnail.getJSONObject("clips").keys().next();
                    art.draw(canvas, thumbnailId, motion, elapsed, mx, my, thumbnailScale, left);
                    anchor(canvas, mx, my);
                }
            } catch (Exception failure) {
                paint.setColor(Color.MAGENTA);
                paint.setTextSize(20);
                canvas.drawText("Artwork error: " + failure.getMessage(), 20, 180, paint);
                Log.e("EW4ArtPreview", "draw failed", failure);
            } finally {
                canvas.restoreToCount(saved);
            }
            postInvalidateDelayed(33);
        }
    }
}
