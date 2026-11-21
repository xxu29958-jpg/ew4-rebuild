package org.ew4.rebuild;

import android.content.res.AssetManager;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.opengl.ETC1;
import android.opengl.ETC1Util;

import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;

/**
 * JNI bridge between Android GLES 3.0 Global Conquest frontend and authoritative C++20 GlobalWorld.
 */
public final class GlesGlobalBridge {
    static {
        System.loadLibrary("ew4_android");
    }

    public static final int TEX_RELIEF = 0;
    public static final int TEX_PAPER = 1;
    public static final int TEX_SPRITES = 2;

    private GlesGlobalBridge() {}

    public static native String nativeGlobalStart(AssetManager assetManager, String worldAssetPath, int playerCountry);

    public static native String nativeGlobalSave(String savePath);

    public static native String nativeGlobalLoad(String savePath);

    public static native boolean nativeGlobalGlInit();

    public static native void nativeGlobalGlDestroy();

    public static native void nativeGlobalGlResize(int width, int height);

    public static native void nativeGlobalGlUploadTexture(int kind, int width, int height, ByteBuffer directRgba);

    public static native void nativeGlobalGlRender(float timeSeconds);

    public static native void nativeGlobalPan(float dxPx, float dyPx);

    public static native void nativeGlobalZoom(float factor, float px, float py);

    public static native void nativeGlobalSetTier(int tierIndex);

    public static native void nativeGlobalFocusUv(float u, float v, float targetZoom);

    public static native String nativeGlobalTap(float px, float py, boolean marchOrderMode);

    public static native String nativeGlobalAction(String op, int a, int b, int c);

    public static native String nativeGlobalPeace(int warId, int recipientCountry, int reparationsGold,
                                                  int goldPerTurn, int durationRounds, boolean forceAccess,
                                                  boolean proposeProtectorate, int protectorateTributePct,
                                                  int[] cededProvinces, boolean apply);

    public static native int[] nativeGlobalMinimapPixels(int width, int height);

    public static native long nativeGlobalDirtyStamp();

    public static native long nativeGlobalWorldStamp();

    public static native String nativeGlobalLabelsJson();

    public static native String nativeGlobalStateJson(boolean includeDetails);

    /**
     * Decodes a PNG without alpha premultiplication so packed data channels (such as relief alpha)
     * and straight-alpha sprites reach GL_RGBA8 bit-exact. Must be called on the GL thread.
     */
    public static boolean uploadPngAssetToGl(AssetManager mgr, String assetPath, int texKind) {
        if (mgr == null || assetPath == null) {
            return false;
        }
        BitmapFactory.Options opts = new BitmapFactory.Options();
        opts.inPremultiplied = false;
        opts.inScaled = false;
        opts.inPreferredConfig = Bitmap.Config.ARGB_8888;
        Bitmap bmp = null;
        try (InputStream is = mgr.open(assetPath)) {
            bmp = BitmapFactory.decodeStream(is, null, opts);
        } catch (Throwable ignored) {
            return false;
        }
        if (bmp == null) {
            return false;
        }
        try {
            int w = bmp.getWidth();
            int h = bmp.getHeight();
            ByteBuffer buf = ByteBuffer.allocateDirect(w * h * 4);
            buf.order(ByteOrder.nativeOrder());
            bmp.copyPixelsToBuffer(buf);
            buf.rewind();
            nativeGlobalGlUploadTexture(texKind, w, h, buf);
            return true;
        } finally {
            bmp.recycle();
        }
    }

    /**
     * Decodes an original EW4 ETC1 .pkm texture (such as visual/map_pt.pkm) into RGBA8888 and uploads
     * it to the specified OpenGL texture slot on the GL thread.
     */
    public static boolean uploadPkmAssetToGl(AssetManager mgr, String assetPath, int texKind) {
        if (mgr == null || assetPath == null) {
            return false;
        }
        Bitmap rgb565 = null;
        Bitmap argb = null;
        try (InputStream is = mgr.open(assetPath)) {
            ETC1Util.ETC1Texture tex = ETC1Util.createTexture(is);
            int w = tex.getWidth();
            int h = tex.getHeight();
            ByteBuffer pixels565 = ByteBuffer.allocateDirect(w * h * 2).order(ByteOrder.nativeOrder());
            ETC1.decodeImage(tex.getData(), pixels565, w, h, 2, w * 2);
            pixels565.position(0);
            rgb565 = Bitmap.createBitmap(w, h, Bitmap.Config.RGB_565);
            rgb565.copyPixelsFromBuffer(pixels565);
            argb = rgb565.copy(Bitmap.Config.ARGB_8888, false);
            if (argb == null) {
                return false;
            }
            ByteBuffer buf = ByteBuffer.allocateDirect(w * h * 4).order(ByteOrder.nativeOrder());
            argb.copyPixelsToBuffer(buf);
            buf.rewind();
            nativeGlobalGlUploadTexture(texKind, w, h, buf);
            return true;
        } catch (Throwable ignored) {
            return false;
        } finally {
            if (rgb565 != null) {
                rgb565.recycle();
            }
            if (argb != null) {
                argb.recycle();
            }
        }
    }

    /** Load crisp unscaled V0.5 UI icon atlas (768x384, 6x3 cells @ 128px) for Java Canvas/ImageView badges. */
    public static Bitmap loadItemAtlasBitmap(AssetManager mgr) {
        if (mgr == null) {
            return null;
        }
        BitmapFactory.Options opts = new BitmapFactory.Options();
        opts.inScaled = false;
        opts.inPreferredConfig = Bitmap.Config.ARGB_8888;
        try (InputStream is = mgr.open("global/global_items.png")) {
            return BitmapFactory.decodeStream(is, null, opts);
        } catch (Throwable ignored) {
            return null;
        }
    }
}
