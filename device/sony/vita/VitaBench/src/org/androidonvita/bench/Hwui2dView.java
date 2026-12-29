package org.androidonvita.bench;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapShader;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ColorMatrix;
import android.graphics.ColorMatrixColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffXfermode;
import android.graphics.RadialGradient;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;
import android.view.Choreographer;
import android.view.View;

/**
 * Hardware-accelerated 2D HWUI/Canvas reference view covering:
 *  - 2d_ui_primitives: toolbar, A8 text, rounded cards, gradients, PorterDuff blends
 *  - 2d_bitmaps_formats: ARGB_8888, RGB_565 stripes, BitmapShader thumbnails, alpha, ColorMatrix
 *  - 2d_scroll_stress: 180-frame Choreographer-driven scrolling card feed
 */
public class Hwui2dView extends View implements Choreographer.FrameCallback {
    public interface Listener {
        void onSceneReady(String id);
        void onSceneDone(BenchResult result);
    }

    public static final String TEST_UI_PRIMITIVES = "2d_ui_primitives";
    public static final String TEST_BITMAPS = "2d_bitmaps_formats";
    public static final String TEST_SCROLL_STRESS = "2d_scroll_stress";

    private static final int STRESS_TARGET_FRAMES = 180;

    private final Paint mPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint mTextPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF mRectF = new RectF();
    private final Rect mSrcRect = new Rect();

    private Bitmap mArgbBmp;
    private Bitmap mRgb565Bmp;
    private Bitmap mThumbBmp;
    private BitmapShader mThumbShader;
    private ColorMatrixColorFilter mColorMatrixFilter;

    private String mMode = TEST_UI_PRIMITIVES;
    private Listener mListener;
    private final FrameStats mStats = new FrameStats();
    private long mStartMs = 0L;
    private float mScrollOffset = 0.0f;
    private boolean mRunning = false;
    private boolean mReadyNotified = false;

    public Hwui2dView(Context context) {
        super(context);
        setLayerType(View.LAYER_TYPE_NONE, null);
        initBitmaps();
    }

    private void initBitmaps() {
        // ARGB_8888 quadrant reference bitmap (128x128)
        mArgbBmp = Bitmap.createBitmap(128, 128, Bitmap.Config.ARGB_8888);
        Canvas ca = new Canvas(mArgbBmp);
        Paint p = new Paint();
        p.setColor(Color.RED);
        ca.drawRect(0, 0, 64, 64, p);
        p.setColor(Color.GREEN);
        ca.drawRect(64, 0, 128, 64, p);
        p.setColor(Color.BLUE);
        ca.drawRect(0, 64, 64, 128, p);
        p.setColor(Color.YELLOW);
        ca.drawRect(64, 64, 128, 128, p);

        // RGB_565 distinct horizontal/vertical stripes to expose 16-bit stride bugs
        mRgb565Bmp = Bitmap.createBitmap(128, 128, Bitmap.Config.RGB_565);
        Canvas c5 = new Canvas(mRgb565Bmp);
        int[] cols = new int[] { Color.RED, Color.GREEN, Color.BLUE, Color.CYAN,
                Color.MAGENTA, Color.YELLOW, Color.WHITE, Color.GRAY };
        for (int i = 0; i < cols.length; i++) {
            p.setColor(cols[i]);
            c5.drawRect(i * 16, 0, (i + 1) * 16, 128, p);
        }
        p.setColor(Color.BLACK);
        c5.drawRect(0, 56, 128, 72, p);

        // Thumbnail bitmap for BitmapShader rounded-corner card rendering (NewPipe path)
        mThumbBmp = Bitmap.createBitmap(160, 96, Bitmap.Config.ARGB_8888);
        Canvas ct = new Canvas(mThumbBmp);
        p.setShader(new LinearGradient(0, 0, 160, 96,
                new int[] { 0xFF1E88E5, 0xFF43A047, 0xFFFDD835 },
                null, Shader.TileMode.CLAMP));
        ct.drawRect(0, 0, 160, 96, p);
        p.setShader(null);
        p.setColor(Color.WHITE);
        p.setAlpha(220);
        ct.drawCircle(80, 48, 22, p);
        p.setColor(0xFF1565C0);
        ct.drawRect(72, 36, 92, 60, p);

        mThumbShader = new BitmapShader(mThumbBmp, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP);

        ColorMatrix cm = new ColorMatrix();
        cm.setSaturation(0.0f);
        mColorMatrixFilter = new ColorMatrixColorFilter(cm);
    }

    public void runTest(String testId, long pauseMs, Listener listener) {
        mMode = testId;
        mListener = listener;
        mStats.reset();
        mStartMs = System.currentTimeMillis();
        mScrollOffset = 0.0f;
        mReadyNotified = false;
        mRunning = true;
        invalidate();

        if (TEST_SCROLL_STRESS.equals(testId)) {
            Choreographer.getInstance().postFrameCallback(this);
        } else {
            long delay = Math.max(350L, pauseMs);
            postDelayed(new Runnable() {
                @Override
                public void run() {
                    if (!mRunning) {
                        return;
                    }
                    mRunning = false;
                    BenchResult r = new BenchResult(mMode, "2d");
                    r.status = BenchResult.PASS;
                    r.durationMs = System.currentTimeMillis() - mStartMs;
                    r.details = "hw_accelerated=" + isHardwareAccelerated();
                    r.putMetric("hw_accelerated", isHardwareAccelerated());
                    if (mListener != null) {
                        mListener.onSceneDone(r);
                    }
                }
            }, delay);
        }
    }

    public void stop() {
        mRunning = false;
        Choreographer.getInstance().removeFrameCallback(this);
    }

    @Override
    public void doFrame(long frameTimeNanos) {
        if (!mRunning || !TEST_SCROLL_STRESS.equals(mMode)) {
            return;
        }
        mStats.recordFrameNs(frameTimeNanos);
        mScrollOffset += 6.0f;
        if (mScrollOffset > 600.0f) {
            mScrollOffset = 0.0f;
        }
        invalidate();

        if (mStats.getSampleCount() >= STRESS_TARGET_FRAMES) {
            mRunning = false;
            BenchResult r = new BenchResult(mMode, "2d");
            r.status = BenchResult.PASS;
            r.durationMs = System.currentTimeMillis() - mStartMs;
            r.applyStats(mStats);
            r.details = "hw_accelerated=" + isHardwareAccelerated();
            r.putMetric("hw_accelerated", isHardwareAccelerated());
            if (mListener != null) {
                mListener.onSceneDone(r);
            }
            return;
        }
        Choreographer.getInstance().postFrameCallback(this);
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        int w = getWidth();
        int h = getHeight();
        if (w <= 0 || h <= 0) {
            return;
        }

        if (TEST_UI_PRIMITIVES.equals(mMode)) {
            drawUiPrimitives(canvas, w, h);
        } else if (TEST_BITMAPS.equals(mMode)) {
            drawBitmapsFormats(canvas, w, h);
        } else {
            drawScrollStress(canvas, w, h);
        }

        if (mRunning && !mReadyNotified) {
            mReadyNotified = true;
            if (mListener != null) {
                final String id = mMode;
                postDelayed(new Runnable() {
                    @Override
                    public void run() {
                        if (mRunning && mListener != null) {
                            mListener.onSceneReady(id);
                        }
                    }
                }, 150L);
            }
        }
    }

    private void drawUiPrimitives(Canvas canvas, int w, int h) {
        canvas.drawColor(0xFF181C20);

        // Top ActionBar / toolbar strip (commonly reveals top-bar HWUI issues)
        mPaint.reset();
        mPaint.setAntiAlias(true);
        mPaint.setColor(0xFF1565C0);
        canvas.drawRect(0, 0, w, 56, mPaint);
        mTextPaint.setColor(Color.WHITE);
        mTextPaint.setTextSize(22f);
        canvas.drawText("2D UI Primitives - Toolbar & Text", 20, 36, mTextPaint);

        // Rounded card with LinearGradient fill
        mRectF.set(20, 76, w * 0.48f, h * 0.56f);
        mPaint.setShader(new LinearGradient(mRectF.left, mRectF.top, mRectF.right, mRectF.bottom,
                0xFF263238, 0xFF00897B, Shader.TileMode.CLAMP));
        canvas.drawRoundRect(mRectF, 18f, 18f, mPaint);
        mPaint.setShader(null);
        mTextPaint.setTextSize(16f);
        mTextPaint.setColor(Color.WHITE);
        canvas.drawText("LinearGradient Card", 36, 108, mTextPaint);
        mTextPaint.setTextSize(24f);
        canvas.drawText("AaBbCc 012345", 36, 146, mTextPaint);
        mTextPaint.setTextSize(12f);
        mTextPaint.setColor(0xFFE0F2F1);
        canvas.drawText("Small A8 glyph clarity test: Wi-Fi 100% 12:34", 36, 174, mTextPaint);

        // RadialGradient card
        mRectF.set(w * 0.52f, 76, w - 20, h * 0.56f);
        mPaint.setShader(new RadialGradient(mRectF.centerX(), mRectF.centerY(),
                Math.min(mRectF.width(), mRectF.height()) * 0.55f,
                0xFFFFB300, 0xFFBF360C, Shader.TileMode.CLAMP));
        canvas.drawRoundRect(mRectF, 18f, 18f, mPaint);
        mPaint.setShader(null);
        mTextPaint.setTextSize(16f);
        mTextPaint.setColor(Color.WHITE);
        canvas.drawText("RadialGradient Card", mRectF.left + 16, 108, mTextPaint);

        // PorterDuff blend mode swatches
        float swTop = h * 0.62f;
        float swH = h - swTop - 24;
        float cellW = (w - 40f - 30f) / 4f;
        PorterDuff.Mode[] modes = new PorterDuff.Mode[] {
                PorterDuff.Mode.SRC_OVER,
                PorterDuff.Mode.SRC_IN,
                PorterDuff.Mode.SRC_ATOP,
                PorterDuff.Mode.MULTIPLY
        };
        String[] labels = new String[] { "SRC_OVER", "SRC_IN", "SRC_ATOP", "MULTIPLY" };

        for (int i = 0; i < modes.length; i++) {
            float x = 20f + i * (cellW + 10f);
            mRectF.set(x, swTop, x + cellW, swTop + swH);
            mPaint.setColor(0xFF263238);
            canvas.drawRoundRect(mRectF, 10f, 10f, mPaint);

            int save = canvas.saveLayer(mRectF, null);
            mPaint.setColor(0xFF29B6F6);
            canvas.drawCircle(x + cellW * 0.38f, swTop + swH * 0.45f, Math.min(cellW, swH) * 0.25f, mPaint);
            mPaint.setXfermode(new PorterDuffXfermode(modes[i]));
            mPaint.setColor(0xFFFF7043);
            canvas.drawRect(x + cellW * 0.35f, swTop + swH * 0.32f,
                    x + cellW * 0.78f, swTop + swH * 0.72f, mPaint);
            mPaint.setXfermode(null);
            canvas.restoreToCount(save);

            mTextPaint.setTextSize(12f);
            mTextPaint.setColor(Color.WHITE);
            canvas.drawText(labels[i], x + 10, swTop + swH - 10, mTextPaint);
        }
    }

    private void drawBitmapsFormats(Canvas canvas, int w, int h) {
        canvas.drawColor(0xFF14181D);

        mPaint.reset();
        mPaint.setAntiAlias(true);
        mPaint.setColor(0xFF00695C);
        canvas.drawRect(0, 0, w, 50, mPaint);
        mTextPaint.setColor(Color.WHITE);
        mTextPaint.setTextSize(20f);
        canvas.drawText("2D Bitmap Formats & BitmapShader", 20, 33, mTextPaint);

        float colW = (w - 80f) / 4f;
        float topY = 78f;
        float boxH = Math.min(180f, h - 140f);

        // 1. ARGB_8888
        float x0 = 20f;
        mRectF.set(x0, topY, x0 + colW, topY + boxH);
        mSrcRect.set(0, 0, mArgbBmp.getWidth(), mArgbBmp.getHeight());
        canvas.drawBitmap(mArgbBmp, mSrcRect, mRectF, mPaint);
        canvas.drawText("ARGB_8888", x0, topY + boxH + 22, mTextPaint);

        // 2. RGB_565 (tests 16-bit stride handling)
        float x1 = x0 + colW + 13f;
        mRectF.set(x1, topY, x1 + colW, topY + boxH);
        mSrcRect.set(0, 0, mRgb565Bmp.getWidth(), mRgb565Bmp.getHeight());
        canvas.drawBitmap(mRgb565Bmp, mSrcRect, mRectF, mPaint);
        canvas.drawText("RGB_565", x1, topY + boxH + 22, mTextPaint);

        // 3. BitmapShader rounded thumbnail (NewPipe path)
        float x2 = x1 + colW + 13f;
        canvas.save();
        canvas.translate(x2, topY);
        mPaint.setShader(mThumbShader);
        mRectF.set(0, 0, Math.min(colW, 160f), Math.min(boxH, 96f));
        canvas.drawRoundRect(mRectF, 16f, 16f, mPaint);
        mPaint.setShader(null);
        canvas.restore();
        canvas.drawText("BitmapShader", x2, topY + boxH + 22, mTextPaint);

        // 4. Alpha modulated + ColorMatrix grayscale
        float x3 = x2 + colW + 13f;
        mPaint.setAlpha(180);
        mPaint.setColorFilter(mColorMatrixFilter);
        mRectF.set(x3, topY, x3 + colW, topY + boxH);
        mSrcRect.set(0, 0, mArgbBmp.getWidth(), mArgbBmp.getHeight());
        canvas.drawBitmap(mArgbBmp, mSrcRect, mRectF, mPaint);
        mPaint.setColorFilter(null);
        mPaint.setAlpha(255);
        canvas.drawText("Alpha+ColorMat", x3, topY + boxH + 22, mTextPaint);
    }

    private void drawScrollStress(Canvas canvas, int w, int h) {
        canvas.drawColor(0xFF101418);

        int cardH = 92;
        int gap = 12;
        int stride = cardH + gap;
        int firstIdx = (int) (mScrollOffset / stride);
        float offsetY = -(mScrollOffset % stride);

        for (int i = 0; i < 8; i++) {
            int item = firstIdx + i;
            float y = offsetY + i * stride + 10f;
            if (y > h) {
                break;
            }
            mRectF.set(16f, y, w - 16f, y + cardH);
            mPaint.setShader(new LinearGradient(16f, y, w - 16f, y + cardH,
                    (item % 2 == 0) ? 0xFF1E293B : 0xFF1F2A38, 0xFF0F172A,
                    Shader.TileMode.CLAMP));
            canvas.drawRoundRect(mRectF, 12f, 12f, mPaint);
            mPaint.setShader(null);

            // Thumbnail via BitmapShader
            canvas.save();
            canvas.translate(28f, y + 10f);
            mPaint.setShader(mThumbShader);
            mRectF.set(0, 0, 128, 72);
            canvas.drawRoundRect(mRectF, 10f, 10f, mPaint);
            mPaint.setShader(null);
            canvas.restore();

            // RGB_565 icon swatch
            mSrcRect.set(0, 0, mRgb565Bmp.getWidth(), mRgb565Bmp.getHeight());
            mRectF.set(w - 84f, y + 20f, w - 32f, y + 72f);
            canvas.drawBitmap(mRgb565Bmp, mSrcRect, mRectF, mPaint);

            mTextPaint.setColor(Color.WHITE);
            mTextPaint.setTextSize(17f);
            canvas.drawText("Scroll Card #" + item + " (HWUI + BitmapShader)", 172f, y + 36f, mTextPaint);
            mTextPaint.setColor(0xFFB0BEC5);
            mTextPaint.setTextSize(13f);
            canvas.drawText("Frame " + mStats.getSampleCount() + " / " + STRESS_TARGET_FRAMES, 172f, y + 60f, mTextPaint);
        }
    }

    @Override
    protected void onDetachedFromWindow() {
        stop();
        super.onDetachedFromWindow();
    }
}
