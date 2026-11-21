package org.ew4.rebuild;

import android.content.Context;
import android.content.res.AssetManager;
import android.opengl.GLSurfaceView;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.ScaleGestureDetector;
import android.view.ViewConfiguration;

import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.opengles.GL10;

/**
 * Hardware OpenGL ES 3.0 surface for the 1805 Global Conquest cartographic map and 2.5D miniatures.
 */
public final class Ew4GLSurfaceView extends GLSurfaceView implements GLSurfaceView.Renderer {
    public interface Listener {
        void onMapTap(float px, float py);

        void onFrameSynced();
    }

    private final AssetManager assets;
    private final Listener listener;
    private final Handler uiHandler = new Handler(Looper.getMainLooper());
    private final ScaleGestureDetector scaleDetector;
    private final float touchSlop;
    private final long startTimeMs = SystemClock.uptimeMillis();

    private float downX = 0.0f;
    private float downY = 0.0f;
    private float lastX = 0.0f;
    private float lastY = 0.0f;
    private float totalMove = 0.0f;
    private boolean dragging = false;
    private boolean scalingOccurred = false;
    private boolean glResumed = false;
    private long lastSyncPostMs = 0L;
    private long lastSyncedStamp = -1L;

    private final Runnable syncRunnable = new Runnable() {
        @Override
        public void run() {
            if (listener != null) {
                listener.onFrameSynced();
            }
        }
    };

    private final Runnable idleRenderTicker = new Runnable() {
        @Override
        public void run() {
            if (glResumed) {
                requestRender();
                uiHandler.postDelayed(this, 160L);
            }
        }
    };

    public Ew4GLSurfaceView(Context context, Listener listener) {
        super(context);
        this.assets = context.getAssets();
        this.listener = listener;
        this.touchSlop = ViewConfiguration.get(context).getScaledTouchSlop();

        setEGLContextClientVersion(3);
        setEGLConfigChooser(8, 8, 8, 8, 16, 0);
        setPreserveEGLContextOnPause(false);
        setRenderer(this);
        setRenderMode(GLSurfaceView.RENDERMODE_WHEN_DIRTY);

        this.scaleDetector = new ScaleGestureDetector(context, new ScaleGestureDetector.SimpleOnScaleGestureListener() {
            @Override
            public boolean onScaleBegin(ScaleGestureDetector detector) {
                scalingOccurred = true;
                return true;
            }

            @Override
            public boolean onScale(ScaleGestureDetector detector) {
                float f = detector.getScaleFactor();
                if (f > 0.05f && f < 20.0f && Float.isFinite(f)) {
                    GlesGlobalBridge.nativeGlobalZoom(f, detector.getFocusX(), detector.getFocusY());
                    requestRender();
                }
                return true;
            }
        });
    }

    @Override
    public void onResume() {
        super.onResume();
        glResumed = true;
        uiHandler.removeCallbacks(idleRenderTicker);
        uiHandler.postDelayed(idleRenderTicker, 160L);
        requestRender();
    }

    @Override
    public void onPause() {
        glResumed = false;
        uiHandler.removeCallbacks(idleRenderTicker);
        super.onPause();
    }

    @Override
    protected void onDetachedFromWindow() {
        glResumed = false;
        uiHandler.removeCallbacks(idleRenderTicker);
        super.onDetachedFromWindow();
    }

    @Override
    public void onSurfaceCreated(GL10 gl, EGLConfig config) {
        if (GlesGlobalBridge.nativeGlobalGlInit()) {
            GlesGlobalBridge.uploadPngAssetToGl(assets, "global/global_relief_768x384.png", GlesGlobalBridge.TEX_RELIEF);
            if (!GlesGlobalBridge.uploadPkmAssetToGl(assets, "visual/map_pt.pkm", GlesGlobalBridge.TEX_PAPER)) {
                GlesGlobalBridge.uploadPngAssetToGl(assets, "global/global_paper.png", GlesGlobalBridge.TEX_PAPER);
            }
            GlesGlobalBridge.uploadPngAssetToGl(assets, "global/global_sprites.png", GlesGlobalBridge.TEX_SPRITES);
        }
        requestRender();
        postUiSyncSoon(true);
    }

    @Override
    public void onSurfaceChanged(GL10 gl, int width, int height) {
        GlesGlobalBridge.nativeGlobalGlResize(width, height);
        requestRender();
        postUiSyncSoon(true);
    }

    @Override
    public void onDrawFrame(GL10 gl) {
        float t = (float) ((SystemClock.uptimeMillis() - startTimeMs) * 0.001);
        GlesGlobalBridge.nativeGlobalGlRender(t);
        postUiSyncSoon(false);
    }

    public void shutdownGl() {
        queueEvent(new Runnable() {
            @Override
            public void run() {
                GlesGlobalBridge.nativeGlobalGlDestroy();
            }
        });
    }

    private void postUiSyncSoon(boolean force) {
        long stamp = GlesGlobalBridge.nativeGlobalDirtyStamp();
        if (!force && stamp == lastSyncedStamp) {
            return;
        }
        long now = SystemClock.uptimeMillis();
        if (!force && (now - lastSyncPostMs) < 32L) {
            return;
        }
        lastSyncedStamp = stamp;
        lastSyncPostMs = now;
        if (listener != null) {
            uiHandler.removeCallbacks(syncRunnable);
            uiHandler.post(syncRunnable);
        }
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        scaleDetector.onTouchEvent(event);
        int action = event.getActionMasked();
        switch (action) {
        case MotionEvent.ACTION_DOWN:
            downX = event.getX();
            downY = event.getY();
            lastX = downX;
            lastY = downY;
            totalMove = 0.0f;
            dragging = true;
            scalingOccurred = false;
            return true;
        case MotionEvent.ACTION_POINTER_DOWN:
            scalingOccurred = true;
            dragging = false;
            return true;
        case MotionEvent.ACTION_MOVE:
            if (!scaleDetector.isInProgress() && event.getPointerCount() == 1 && dragging) {
                float x = event.getX();
                float y = event.getY();
                float dx = x - lastX;
                float dy = y - lastY;
                lastX = x;
                lastY = y;
                totalMove += (float) Math.hypot(dx, dy);
                if (Math.abs(dx) > 0.05f || Math.abs(dy) > 0.05f) {
                    GlesGlobalBridge.nativeGlobalPan(dx, dy);
                    requestRender();
                }
            } else if (event.getPointerCount() == 1) {
                lastX = event.getX();
                lastY = event.getY();
            }
            return true;
        case MotionEvent.ACTION_UP:
            if (!scalingOccurred && totalMove <= touchSlop * 1.4f && listener != null) {
                listener.onMapTap(event.getX(), event.getY());
                requestRender();
            }
            dragging = false;
            return true;
        case MotionEvent.ACTION_CANCEL:
            dragging = false;
            return true;
        default:
            return super.onTouchEvent(event);
        }
    }
}
