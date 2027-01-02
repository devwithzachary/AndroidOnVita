package org.androidonvita.bench;

import android.content.Context;
import android.opengl.EGL14;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLSurface;
import android.opengl.GLES20;
import android.opengl.GLSurfaceView;
import android.opengl.Matrix;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;
import java.nio.ShortBuffer;
import java.util.concurrent.atomic.AtomicBoolean;

import javax.microedition.khronos.opengles.GL10;

/**
 * OpenGL ES 2.0 reference & stress suite covering SGX543MP4+ features:
 *  - gles_basic_color: vertex-colored triangle + glReadPixels check
 *  - gles_textures_formats: RGBA8888, RGB565, RGBA4444, RGBA5551, GL_ALPHA, LUMINANCE NPOT
 *  - gles_matrices_depth_cull: rotating textured 3D cube (proj + mv, depth, cull, IBO)
 *  - gles_blend_stencil_scissor: alpha/premult/additive blend, scissor, stencil checks
 *  - gles_fbo_rtt: 256x256 FBO offscreen render-to-texture + readback verification
 *  - gles_multithread_egl: concurrent background EGLContext + Pbuffer regression test
 *  - gles_fillrate_stress: 24 layered fullscreen quads + cube (150 frames FPS/percentiles)
 */
public class Gles2BenchView extends GLSurfaceView implements GLSurfaceView.Renderer {
    public interface Listener {
        void onGlInfo(String vendor, String renderer, String version);
        void onSceneReady(String id);
        void onSceneDone(BenchResult result);
    }

    public static final String TEST_BASIC_COLOR = "gles_basic_color";
    public static final String TEST_TEX_FORMATS = "gles_textures_formats";
    public static final String TEST_MATRICES_DEPTH = "gles_matrices_depth_cull";
    public static final String TEST_BLEND_STENCIL = "gles_blend_stencil_scissor";
    public static final String TEST_FBO_RTT = "gles_fbo_rtt";
    public static final String TEST_MULTITHREAD_EGL = "gles_multithread_egl";
    public static final String TEST_FILLRATE_STRESS = "gles_fillrate_stress";

    private static final String VS_COLOR =
            "attribute vec4 aPosition;\n" +
            "attribute vec4 aColor;\n" +
            "uniform mat4 uMVP;\n" +
            "varying vec4 vColor;\n" +
            "void main() {\n" +
            "  vColor = aColor;\n" +
            "  gl_Position = uMVP * aPosition;\n" +
            "}\n";

    private static final String FS_COLOR =
            "precision mediump float;\n" +
            "varying vec4 vColor;\n" +
            "void main() { gl_FragColor = vColor; }\n";

    private static final String VS_TEX =
            "attribute vec4 aPosition;\n" +
            "attribute vec2 aTexCoord;\n" +
            "uniform mat4 uProjection;\n" +
            "uniform mat4 uModelView;\n" +
            "varying vec2 vTexCoord;\n" +
            "void main() {\n" +
            "  vTexCoord = aTexCoord;\n" +
            "  gl_Position = uProjection * uModelView * aPosition;\n" +
            "}\n";

    private static final String FS_TEX =
            "precision mediump float;\n" +
            "uniform sampler2D uTex;\n" +
            "uniform vec4 uColor;\n" +
            "varying vec2 vTexCoord;\n" +
            "void main() { gl_FragColor = texture2D(uTex, vTexCoord) * uColor; }\n";

    private static final String FS_ALPHA =
            "precision mediump float;\n" +
            "uniform sampler2D uTex;\n" +
            "uniform vec4 uColor;\n" +
            "varying vec2 vTexCoord;\n" +
            "void main() { gl_FragColor = uColor * texture2D(uTex, vTexCoord).a; }\n";

    private int mWidth = 960;
    private int mHeight = 544;
    private int mProgColor = 0;
    private int mProgTex = 0;
    private int mProgAlpha = 0;
    private int mTexRgba = 0;
    private int mTex565 = 0;
    private int mTex4444 = 0;
    private int mTex5551 = 0;
    private int mTexAlpha = 0;
    private int mTexLumNpot = 0;
    private int mFbo = 0;
    private int mFboTex = 0;
    private int mCubeVbo = 0;
    private int mCubeIbo = 0;

    private FloatBuffer mQuadPos;
    private FloatBuffer mQuadUv;
    private FloatBuffer mFboQuadUv;
    private FloatBuffer mTriPos;
    private FloatBuffer mTriCol;
    private ByteBuffer mPixelBuf;

    private final float[] mProj = new float[16];
    private final float[] mMv = new float[16];
    private final float[] mMvp = new float[16];

    private final Object mLock = new Object();
    private String mActiveTest = null;
    private long mPauseMs = 0L;
    private Listener mListener = null;
    private boolean mGlInfoSent = false;

    private final FrameStats mStats = new FrameStats();
    private long mTestStartMs = 0L;
    private int mTestFrame = 0;
    private boolean mReadySent = false;
    private boolean mChecksDone = false;
    private String mCheckDetails = "";
    private String mCheckStatus = BenchResult.PASS;
    private float mAngle = 0f;

    public Gles2BenchView(Context context) {
        super(context);
        setEGLContextClientVersion(2);
        setEGLConfigChooser(8, 8, 8, 8, 16, 8);
        setRenderer(this);
        setRenderMode(GLSurfaceView.RENDERMODE_CONTINUOUSLY);
        initBuffers();
    }

    private void initBuffers() {
        float[] qPos = new float[] {
                -1f, -1f, 0f,
                 1f, -1f, 0f,
                -1f,  1f, 0f,
                 1f,  1f, 0f
        };
        float[] qUv = new float[] {
                0f, 1f,
                1f, 1f,
                0f, 0f,
                1f, 0f
        };
        float[] fboUv = new float[] {
                0f, 0f,
                1f, 0f,
                0f, 1f,
                1f, 1f
        };
        float[] tPos = new float[] {
                 0f,  0.7f, 0f,
                -0.7f, -0.6f, 0f,
                 0.7f, -0.6f, 0f
        };
        float[] tCol = new float[] {
                1f, 0f, 0f, 1f,
                0f, 1f, 0f, 1f,
                0f, 0f, 1f, 1f
        };
        mQuadPos = makeFloatBuffer(qPos);
        mQuadUv = makeFloatBuffer(qUv);
        mFboQuadUv = makeFloatBuffer(fboUv);
        mTriPos = makeFloatBuffer(tPos);
        mTriCol = makeFloatBuffer(tCol);
        mPixelBuf = ByteBuffer.allocateDirect(4).order(ByteOrder.nativeOrder());
    }

    public void runTest(String testId, long pauseMs, Listener listener) {
        synchronized (mLock) {
            mActiveTest = testId;
            mPauseMs = pauseMs;
            mListener = listener;
            mStats.reset();
            mTestStartMs = System.currentTimeMillis();
            mTestFrame = 0;
            mReadySent = false;
            mChecksDone = false;
            mCheckDetails = "";
            mCheckStatus = BenchResult.PASS;
            mAngle = 0f;
        }
    }

    @Override
    public void onSurfaceCreated(GL10 gl, javax.microedition.khronos.egl.EGLConfig config) {
        mProgColor = buildProgram(VS_COLOR, FS_COLOR);
        mProgTex = buildProgram(VS_TEX, FS_TEX);
        mProgAlpha = buildProgram(VS_TEX, FS_ALPHA);
        createTextures();
        createFbo();
        createCubeVbos();

        String vendor = GLES20.glGetString(GLES20.GL_VENDOR);
        String renderer = GLES20.glGetString(GLES20.GL_RENDERER);
        String version = GLES20.glGetString(GLES20.GL_VERSION);
        Listener l;
        synchronized (mLock) {
            l = mListener;
        }
        if (l != null && !mGlInfoSent) {
            mGlInfoSent = true;
            l.onGlInfo(vendor, renderer, version);
        }
    }

    @Override
    public void onSurfaceChanged(GL10 gl, int width, int height) {
        mWidth = width;
        mHeight = height;
        GLES20.glViewport(0, 0, width, height);
    }

    @Override
    public void onDrawFrame(GL10 gl) {
        String test;
        long pauseMs;
        Listener listener;
        synchronized (mLock) {
            test = mActiveTest;
            pauseMs = mPauseMs;
            listener = mListener;
        }

        if (test == null) {
            GLES20.glClearColor(0.06f, 0.08f, 0.1f, 1f);
            GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT);
            return;
        }

        if (listener != null && !mGlInfoSent) {
            mGlInfoSent = true;
            listener.onGlInfo(
                    GLES20.glGetString(GLES20.GL_VENDOR),
                    GLES20.glGetString(GLES20.GL_RENDERER),
                    GLES20.glGetString(GLES20.GL_VERSION));
        }

        mTestFrame++;
        mStats.recordFrameNs(System.nanoTime());

        if (TEST_BASIC_COLOR.equals(test)) {
            drawBasicColor();
            if (!mChecksDone) {
                int[] rgb = readPixel(mWidth / 2, mHeight / 2);
                mChecksDone = true;
                boolean ok = (rgb[0] + rgb[1] + rgb[2]) > 80;
                mCheckStatus = ok ? BenchResult.PASS : BenchResult.FAIL;
                mCheckDetails = String.format("center_rgb=(%d,%d,%d)", rgb[0], rgb[1], rgb[2]);
            }
            maybeFinishStatic(test, pauseMs, listener, false);
        } else if (TEST_TEX_FORMATS.equals(test)) {
            drawTextureFormats();
            if (!mChecksDone) {
                int okCount = 0;
                int[] namesCheck = new int[6];
                float cellW = mWidth / 3f;
                float cellH = mHeight / 2f;
                for (int i = 0; i < 6; i++) {
                    int cx = (int) ((i % 3 + 0.5f) * cellW);
                    int cy = (int) ((i < 3 ? 1.5f : 0.5f) * cellH);
                    int[] rgb = readPixel(cx, cy);
                    boolean nonBlack = (rgb[0] + rgb[1] + rgb[2]) > 40;
                    namesCheck[i] = nonBlack ? 1 : 0;
                    if (nonBlack) {
                        okCount++;
                    }
                }
                mChecksDone = true;
                mCheckStatus = (okCount == 6) ? BenchResult.PASS : BenchResult.FAIL;
                mCheckDetails = "quads_ok=" + okCount + "/6"
                        + " [rgba=" + namesCheck[0]
                        + ",565=" + namesCheck[1]
                        + ",4444=" + namesCheck[2]
                        + ",5551=" + namesCheck[3]
                        + ",a8=" + namesCheck[4]
                        + ",lum_npot=" + namesCheck[5] + "]";
            }
            maybeFinishStatic(test, pauseMs, listener, false);
        } else if (TEST_MATRICES_DEPTH.equals(test)) {
            mAngle += 2.2f;
            drawCube(false);
            if (!mChecksDone && mTestFrame >= 3) {
                int[] rgb = readPixel(mWidth / 2, mHeight / 2);
                mChecksDone = true;
                boolean ok = (rgb[0] + rgb[1] + rgb[2]) > 40;
                mCheckStatus = ok ? BenchResult.PASS : BenchResult.FAIL;
                mCheckDetails = String.format("cube_center=(%d,%d,%d)", rgb[0], rgb[1], rgb[2]);
            }
            maybeNotifyReady(test, listener, 2);
            if (mStats.getSampleCount() >= 120) {
                finishTest(test, listener, true);
            }
        } else if (TEST_BLEND_STENCIL.equals(test)) {
            drawBlendStencilScissor();
            if (!mChecksDone) {
                int[] stInside = readPixel(mWidth / 2, mHeight / 2);
                int[] stOutside = readPixel(mWidth / 2, (int) (mHeight * 0.15f));
                int[] scisIn = readPixel(20 + mWidth / 10, mHeight / 2);
                int[] scisOut = readPixel(mWidth / 4 + 20, mHeight / 2);
                mChecksDone = true;
                boolean insideOk = stInside[1] > 100 && stInside[0] < 120;
                boolean outsideOk = stOutside[0] < 100 && stOutside[1] < 100;
                boolean scisInOk = scisIn[0] > 120;
                boolean scisOutOk = scisOut[0] < 40;
                boolean ok = insideOk && outsideOk && scisInOk && scisOutOk;
                mCheckStatus = ok ? BenchResult.PASS : BenchResult.FAIL;
                mCheckDetails = String.format(
                        "stencil_in=(%d,%d,%d) out=(%d,%d,%d) scis_in=(%d,%d,%d) scis_out=(%d,%d,%d)",
                        stInside[0], stInside[1], stInside[2],
                        stOutside[0], stOutside[1], stOutside[2],
                        scisIn[0], scisIn[1], scisIn[2],
                        scisOut[0], scisOut[1], scisOut[2]);
            }
            maybeFinishStatic(test, pauseMs, listener, false);
        } else if (TEST_FBO_RTT.equals(test)) {
            drawFboRtt();
            if (!mChecksDone) {
                int[] top = readPixel(mWidth / 2, (mHeight * 3) / 4);
                int[] bot = readPixel(mWidth / 2, mHeight / 4);
                int[] mid = readPixel(mWidth / 2, mHeight / 2);
                mChecksDone = true;
                boolean topOk = top[0] > 180 && top[2] < 80;
                boolean botOk = bot[2] > 180 && bot[0] < 80;
                boolean midOk = mid[0] > 150 && mid[2] > 150;
                mCheckStatus = (topOk && botOk && midOk) ? BenchResult.PASS : BenchResult.FAIL;
                mCheckDetails = String.format("top=(%d,%d,%d) bot=(%d,%d,%d) mid=(%d,%d,%d)",
                        top[0], top[1], top[2], bot[0], bot[1], bot[2], mid[0], mid[1], mid[2]);
            }
            maybeFinishStatic(test, pauseMs, listener, false);
        } else if (TEST_MULTITHREAD_EGL.equals(test)) {
            drawBasicColor();
            if (!mChecksDone) {
                mChecksDone = true;
                boolean bgOk = runBackgroundEglPbufferTest();
                int[] rgb = readPixel(mWidth / 2, mHeight / 2);
                boolean mainOk = (rgb[0] + rgb[1] + rgb[2]) > 80;
                mCheckStatus = (bgOk && mainOk) ? BenchResult.PASS : BenchResult.FAIL;
                mCheckDetails = "bg_pbuffer=" + bgOk + " main_ok=" + mainOk;
            }
            maybeFinishStatic(test, pauseMs, listener, false);
        } else if (TEST_FILLRATE_STRESS.equals(test)) {
            mAngle += 3.0f;
            drawFillrateStress();
            maybeNotifyReady(test, listener, 2);
            if (mStats.getSampleCount() >= 150) {
                finishTest(test, listener, true);
            }
        }
    }

    private void maybeNotifyReady(String test, Listener listener, int targetFrame) {
        if (!mReadySent && mTestFrame >= targetFrame && listener != null) {
            mReadySent = true;
            listener.onSceneReady(test);
        }
    }

    private void maybeFinishStatic(String test, long pauseMs, Listener listener, boolean includeStats) {
        maybeNotifyReady(test, listener, 2);
        long elapsed = System.currentTimeMillis() - mTestStartMs;
        long waitMs = Math.max(400L, pauseMs);
        if (elapsed >= waitMs && mTestFrame >= 3) {
            finishTest(test, listener, includeStats);
        }
    }

    private void finishTest(String test, Listener listener, boolean includeStats) {
        BenchResult r = new BenchResult(test, "3d");
        r.status = mCheckStatus;
        r.durationMs = System.currentTimeMillis() - mTestStartMs;
        if (includeStats) {
            r.applyStats(mStats);
        }
        r.details = mCheckDetails;
        synchronized (mLock) {
            mActiveTest = null;
        }
        if (listener != null) {
            listener.onSceneDone(r);
        }
    }

    private void drawBasicColor() {
        GLES20.glViewport(0, 0, mWidth, mHeight);
        GLES20.glDisable(GLES20.GL_DEPTH_TEST);
        GLES20.glDisable(GLES20.GL_STENCIL_TEST);
        GLES20.glDisable(GLES20.GL_SCISSOR_TEST);
        GLES20.glDisable(GLES20.GL_CULL_FACE);
        GLES20.glDisable(GLES20.GL_BLEND);
        GLES20.glClearColor(0.08f, 0.1f, 0.14f, 1f);
        GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT);

        Matrix.setIdentityM(mMvp, 0);
        GLES20.glUseProgram(mProgColor);
        int aPos = GLES20.glGetAttribLocation(mProgColor, "aPosition");
        int aCol = GLES20.glGetAttribLocation(mProgColor, "aColor");
        int uMvp = GLES20.glGetUniformLocation(mProgColor, "uMVP");
        GLES20.glUniformMatrix4fv(uMvp, 1, false, mMvp, 0);
        GLES20.glEnableVertexAttribArray(aPos);
        GLES20.glEnableVertexAttribArray(aCol);
        GLES20.glVertexAttribPointer(aPos, 3, GLES20.GL_FLOAT, false, 0, mTriPos);
        GLES20.glVertexAttribPointer(aCol, 4, GLES20.GL_FLOAT, false, 0, mTriCol);
        GLES20.glDrawArrays(GLES20.GL_TRIANGLES, 0, 3);
        GLES20.glDisableVertexAttribArray(aPos);
        GLES20.glDisableVertexAttribArray(aCol);
    }

    private void drawTextureFormats() {
        GLES20.glViewport(0, 0, mWidth, mHeight);
        GLES20.glDisable(GLES20.GL_DEPTH_TEST);
        GLES20.glDisable(GLES20.GL_STENCIL_TEST);
        GLES20.glDisable(GLES20.GL_SCISSOR_TEST);
        GLES20.glDisable(GLES20.GL_BLEND);
        GLES20.glClearColor(0.05f, 0.05f, 0.08f, 1f);
        GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT);

        int[] texIds = new int[] { mTexRgba, mTex565, mTex4444, mTex5551, mTexAlpha, mTexLumNpot };
        int cw = mWidth / 3;
        int ch = mHeight / 2;
        for (int i = 0; i < 6; i++) {
            int col = i % 3;
            int row = (i < 3) ? 1 : 0;
            GLES20.glViewport(col * cw + 4, row * ch + 4, cw - 8, ch - 8);
            if (i == 4) {
                drawTexturedQuad(mProgAlpha, texIds[i], 0.2f, 0.9f, 1.0f, 1.0f);
            } else {
                drawTexturedQuad(mProgTex, texIds[i], 1f, 1f, 1f, 1f);
            }
        }
        GLES20.glViewport(0, 0, mWidth, mHeight);
    }

    private void drawCube(boolean skipClear) {
        GLES20.glViewport(0, 0, mWidth, mHeight);
        GLES20.glEnable(GLES20.GL_DEPTH_TEST);
        GLES20.glDepthFunc(GLES20.GL_LEQUAL);
        GLES20.glEnable(GLES20.GL_CULL_FACE);
        GLES20.glCullFace(GLES20.GL_BACK);
        GLES20.glDisable(GLES20.GL_STENCIL_TEST);
        GLES20.glDisable(GLES20.GL_SCISSOR_TEST);
        if (!skipClear) {
            GLES20.glDisable(GLES20.GL_BLEND);
            GLES20.glClearColor(0.07f, 0.09f, 0.14f, 1f);
            GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT | GLES20.GL_DEPTH_BUFFER_BIT);
        }

        float aspect = (float) mWidth / (float) Math.max(1, mHeight);
        Matrix.perspectiveM(mProj, 0, 50f, aspect, 0.5f, 20f);
        Matrix.setIdentityM(mMv, 0);
        Matrix.translateM(mMv, 0, 0f, 0f, -4.0f);
        Matrix.rotateM(mMv, 0, mAngle, 0.4f, 1.0f, 0.2f);

        GLES20.glUseProgram(mProgTex);
        int aPos = GLES20.glGetAttribLocation(mProgTex, "aPosition");
        int aUv = GLES20.glGetAttribLocation(mProgTex, "aTexCoord");
        int uProj = GLES20.glGetUniformLocation(mProgTex, "uProjection");
        int uMv = GLES20.glGetUniformLocation(mProgTex, "uModelView");
        int uTex = GLES20.glGetUniformLocation(mProgTex, "uTex");
        int uCol = GLES20.glGetUniformLocation(mProgTex, "uColor");

        GLES20.glUniformMatrix4fv(uProj, 1, false, mProj, 0);
        GLES20.glUniformMatrix4fv(uMv, 1, false, mMv, 0);
        GLES20.glUniform4f(uCol, 1f, 1f, 1f, 1f);
        GLES20.glActiveTexture(GLES20.GL_TEXTURE0);
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, mTexRgba);
        GLES20.glUniform1i(uTex, 0);

        GLES20.glBindBuffer(GLES20.GL_ARRAY_BUFFER, mCubeVbo);
        GLES20.glBindBuffer(GLES20.GL_ELEMENT_ARRAY_BUFFER, mCubeIbo);
        GLES20.glEnableVertexAttribArray(aPos);
        GLES20.glEnableVertexAttribArray(aUv);
        GLES20.glVertexAttribPointer(aPos, 3, GLES20.GL_FLOAT, false, 20, 0);
        GLES20.glVertexAttribPointer(aUv, 2, GLES20.GL_FLOAT, false, 20, 12);
        GLES20.glDrawElements(GLES20.GL_TRIANGLES, 36, GLES20.GL_UNSIGNED_SHORT, 0);
        GLES20.glDisableVertexAttribArray(aPos);
        GLES20.glDisableVertexAttribArray(aUv);
        GLES20.glBindBuffer(GLES20.GL_ARRAY_BUFFER, 0);
        GLES20.glBindBuffer(GLES20.GL_ELEMENT_ARRAY_BUFFER, 0);
    }

    private void drawBlendStencilScissor() {
        GLES20.glViewport(0, 0, mWidth, mHeight);
        GLES20.glDisable(GLES20.GL_DEPTH_TEST);
        GLES20.glDisable(GLES20.GL_CULL_FACE);
        GLES20.glClearColor(0.04f, 0.04f, 0.08f, 1f);
        GLES20.glClearStencil(0);
        GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT | GLES20.GL_STENCIL_BUFFER_BIT);

        // Stencil mask in center
        GLES20.glEnable(GLES20.GL_STENCIL_TEST);
        GLES20.glStencilFunc(GLES20.GL_ALWAYS, 1, 0xFF);
        GLES20.glStencilOp(GLES20.GL_KEEP, GLES20.GL_KEEP, GLES20.GL_REPLACE);
        GLES20.glColorMask(false, false, false, false);
        drawSolidQuad(-0.4f, -0.4f, 0.4f, 0.4f, 1f, 1f, 1f, 1f);

        GLES20.glColorMask(true, true, true, true);
        GLES20.glStencilFunc(GLES20.GL_EQUAL, 1, 0xFF);
        GLES20.glStencilOp(GLES20.GL_KEEP, GLES20.GL_KEEP, GLES20.GL_KEEP);
        drawSolidQuad(-1f, -1f, 1f, 1f, 0.1f, 0.9f, 0.3f, 1f);
        GLES20.glDisable(GLES20.GL_STENCIL_TEST);

        // Scissor + alpha blend test strips on left and right
        GLES20.glEnable(GLES20.GL_BLEND);
        GLES20.glBlendFunc(GLES20.GL_SRC_ALPHA, GLES20.GL_ONE_MINUS_SRC_ALPHA);
        GLES20.glEnable(GLES20.GL_SCISSOR_TEST);
        GLES20.glScissor(20, 20, mWidth / 5, mHeight - 40);
        drawSolidQuad(-1f, -1f, 1f, 1f, 1f, 0.3f, 0.2f, 0.7f);
        GLES20.glDisable(GLES20.GL_SCISSOR_TEST);

        // Additive blend swatch on right
        GLES20.glBlendFunc(GLES20.GL_ONE, GLES20.GL_ONE);
        drawSolidQuad(0.55f, -0.6f, 0.9f, 0.6f, 0.2f, 0.4f, 0.9f, 1f);
        GLES20.glDisable(GLES20.GL_BLEND);
    }

    private void drawFboRtt() {
        // Render asymmetric orientation pattern into 256x256 FBO:
        // top half RED, bottom half BLUE, center MAGENTA.
        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, mFbo);
        GLES20.glViewport(0, 0, 256, 256);
        GLES20.glDisable(GLES20.GL_DEPTH_TEST);
        GLES20.glDisable(GLES20.GL_BLEND);
        GLES20.glClearColor(0.05f, 0.05f, 0.05f, 1f);
        GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT);
        drawSolidQuad(-1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f);
        drawSolidQuad(-1.0f, -1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f);
        drawSolidQuad(-0.35f, -0.35f, 0.35f, 0.35f, 1.0f, 0.0f, 1.0f, 1.0f);

        // Present FBO texture fullscreen using OpenGL ES 2.0 FBO UV convention
        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, 0);
        GLES20.glViewport(0, 0, mWidth, mHeight);
        GLES20.glClearColor(0f, 0f, 0f, 1f);
        GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT);
        drawTexturedQuad(mProgTex, mFboTex, 1f, 1f, 1f, 1f, mFboQuadUv);
    }

    private void drawFillrateStress() {
        GLES20.glViewport(0, 0, mWidth, mHeight);
        GLES20.glDisable(GLES20.GL_DEPTH_TEST);
        GLES20.glDisable(GLES20.GL_CULL_FACE);
        GLES20.glClearColor(0.05f, 0.06f, 0.09f, 1f);
        GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT | GLES20.GL_DEPTH_BUFFER_BIT);

        GLES20.glEnable(GLES20.GL_BLEND);
        GLES20.glBlendFunc(GLES20.GL_SRC_ALPHA, GLES20.GL_ONE_MINUS_SRC_ALPHA);
        for (int i = 0; i < 24; i++) {
            float alpha = 0.14f;
            drawTexturedQuad(mProgTex, mTexRgba, 1f, 1f, 1f, alpha);
        }
        GLES20.glDisable(GLES20.GL_BLEND);
        drawCube(true);
    }

    private void drawTexturedQuad(int prog, int texId, float r, float g, float b, float a) {
        drawTexturedQuad(prog, texId, r, g, b, a, mQuadUv);
    }

    private void drawTexturedQuad(int prog, int texId, float r, float g, float b, float a,
                                  FloatBuffer uvBuf) {
        Matrix.setIdentityM(mProj, 0);
        Matrix.setIdentityM(mMv, 0);
        GLES20.glUseProgram(prog);
        int aPos = GLES20.glGetAttribLocation(prog, "aPosition");
        int aUv = GLES20.glGetAttribLocation(prog, "aTexCoord");
        int uProj = GLES20.glGetUniformLocation(prog, "uProjection");
        int uMv = GLES20.glGetUniformLocation(prog, "uModelView");
        int uTex = GLES20.glGetUniformLocation(prog, "uTex");
        int uCol = GLES20.glGetUniformLocation(prog, "uColor");
        GLES20.glUniformMatrix4fv(uProj, 1, false, mProj, 0);
        GLES20.glUniformMatrix4fv(uMv, 1, false, mMv, 0);
        GLES20.glUniform4f(uCol, r, g, b, a);
        GLES20.glActiveTexture(GLES20.GL_TEXTURE0);
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, texId);
        GLES20.glUniform1i(uTex, 0);
        GLES20.glEnableVertexAttribArray(aPos);
        GLES20.glEnableVertexAttribArray(aUv);
        GLES20.glVertexAttribPointer(aPos, 3, GLES20.GL_FLOAT, false, 0, mQuadPos);
        GLES20.glVertexAttribPointer(aUv, 2, GLES20.GL_FLOAT, false, 0, uvBuf);
        GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4);
        GLES20.glDisableVertexAttribArray(aPos);
        GLES20.glDisableVertexAttribArray(aUv);
    }

    private void drawSolidQuad(float x0, float y0, float x1, float y1,
                               float r, float g, float b, float a) {
        float[] pos = new float[] { x0, y0, 0f, x1, y0, 0f, x0, y1, 0f, x1, y1, 0f };
        float[] col = new float[] {
                r, g, b, a,
                r, g, b, a,
                r, g, b, a,
                r, g, b, a
        };
        Matrix.setIdentityM(mMvp, 0);
        GLES20.glUseProgram(mProgColor);
        int aPos = GLES20.glGetAttribLocation(mProgColor, "aPosition");
        int aCol = GLES20.glGetAttribLocation(mProgColor, "aColor");
        int uMvp = GLES20.glGetUniformLocation(mProgColor, "uMVP");
        GLES20.glUniformMatrix4fv(uMvp, 1, false, mMvp, 0);
        GLES20.glEnableVertexAttribArray(aPos);
        GLES20.glEnableVertexAttribArray(aCol);
        GLES20.glVertexAttribPointer(aPos, 3, GLES20.GL_FLOAT, false, 0, makeFloatBuffer(pos));
        GLES20.glVertexAttribPointer(aCol, 4, GLES20.GL_FLOAT, false, 0, makeFloatBuffer(col));
        GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4);
        GLES20.glDisableVertexAttribArray(aPos);
        GLES20.glDisableVertexAttribArray(aCol);
    }

    private int[] readPixel(int x, int y) {
        mPixelBuf.position(0);
        GLES20.glFinish();
        GLES20.glReadPixels(x, y, 1, 1, GLES20.GL_RGBA, GLES20.GL_UNSIGNED_BYTE, mPixelBuf);
        int r = mPixelBuf.get(0) & 0xFF;
        int g = mPixelBuf.get(1) & 0xFF;
        int b = mPixelBuf.get(2) & 0xFF;
        return new int[] { r, g, b };
    }

    private boolean runBackgroundEglPbufferTest() {
        final AtomicBoolean ok = new AtomicBoolean(false);
        Thread t = new Thread(new Runnable() {
            @Override
            public void run() {
                EGLDisplay dpy = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY);
                if (dpy == EGL14.EGL_NO_DISPLAY) {
                    return;
                }
                int[] ver = new int[2];
                if (!EGL14.eglInitialize(dpy, ver, 0, ver, 1)) {
                    return;
                }
                int[] cfgAttr = new int[] {
                        EGL14.EGL_RED_SIZE, 8,
                        EGL14.EGL_GREEN_SIZE, 8,
                        EGL14.EGL_BLUE_SIZE, 8,
                        EGL14.EGL_ALPHA_SIZE, 8,
                        EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
                        EGL14.EGL_SURFACE_TYPE, EGL14.EGL_PBUFFER_BIT,
                        EGL14.EGL_NONE
                };
                EGLConfig[] cfgs = new EGLConfig[1];
                int[] num = new int[1];
                if (!EGL14.eglChooseConfig(dpy, cfgAttr, 0, cfgs, 0, 1, num, 0) || num[0] == 0) {
                    return;
                }
                int[] ctxAttr = new int[] { EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE };
                EGLContext ctx = EGL14.eglCreateContext(dpy, cfgs[0], EGL14.EGL_NO_CONTEXT, ctxAttr, 0);
                int[] pbAttr = new int[] { EGL14.EGL_WIDTH, 64, EGL14.EGL_HEIGHT, 64, EGL14.EGL_NONE };
                EGLSurface surf = EGL14.eglCreatePbufferSurface(dpy, cfgs[0], pbAttr, 0);
                if (ctx == EGL14.EGL_NO_CONTEXT || surf == EGL14.EGL_NO_SURFACE) {
                    return;
                }
                if (EGL14.eglMakeCurrent(dpy, surf, surf, ctx)) {
                    for (int i = 0; i < 30; i++) {
                        GLES20.glClearColor(0.2f, 0.8f, 0.4f, 1f);
                        GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT);
                    }
                    GLES20.glFinish();
                    ok.set(true);
                }
                EGL14.eglMakeCurrent(dpy, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT);
                EGL14.eglDestroySurface(dpy, surf);
                EGL14.eglDestroyContext(dpy, ctx);
            }
        });
        t.start();
        try {
            t.join(5000);
        } catch (InterruptedException ignored) {
        }
        return ok.get();
    }

    private void createTextures() {
        int[] ids = new int[6];
        GLES20.glGenTextures(6, ids, 0);
        mTexRgba = ids[0];
        mTex565 = ids[1];
        mTex4444 = ids[2];
        mTex5551 = ids[3];
        mTexAlpha = ids[4];
        mTexLumNpot = ids[5];

        // 1. RGBA8888 (64x64)
        ByteBuffer rgba = ByteBuffer.allocateDirect(64 * 64 * 4);
        for (int y = 0; y < 64; y++) {
            for (int x = 0; x < 64; x++) {
                boolean checker = ((x / 8) + (y / 8)) % 2 == 0;
                rgba.put((byte) (checker ? 255 : 40));
                rgba.put((byte) (checker ? 120 : 200));
                rgba.put((byte) (checker ? 60 : 255));
                rgba.put((byte) 255);
            }
        }
        rgba.position(0);
        uploadTex(mTexRgba, 64, 64, GLES20.GL_RGBA, GLES20.GL_UNSIGNED_BYTE, rgba, GLES20.GL_CLAMP_TO_EDGE);

        // 2. RGB565 (64x64)
        ShortBuffer b565 = ByteBuffer.allocateDirect(64 * 64 * 2).order(ByteOrder.nativeOrder()).asShortBuffer();
        for (int y = 0; y < 64; y++) {
            for (int x = 0; x < 64; x++) {
                b565.put((short) ((((x / 8) % 2) == 0) ? 0xF800 : 0x07E0));
            }
        }
        b565.position(0);
        uploadTex(mTex565, 64, 64, GLES20.GL_RGB, GLES20.GL_UNSIGNED_SHORT_5_6_5, b565, GLES20.GL_CLAMP_TO_EDGE);

        // 3. RGBA4444 (32x32)
        ShortBuffer b4444 = ByteBuffer.allocateDirect(32 * 32 * 2).order(ByteOrder.nativeOrder()).asShortBuffer();
        for (int i = 0; i < 32 * 32; i++) {
            b4444.put((short) 0xF82F);
        }
        b4444.position(0);
        uploadTex(mTex4444, 32, 32, GLES20.GL_RGBA, GLES20.GL_UNSIGNED_SHORT_4_4_4_4, b4444, GLES20.GL_CLAMP_TO_EDGE);

        // 4. RGBA5551 (32x32)
        ShortBuffer b5551 = ByteBuffer.allocateDirect(32 * 32 * 2).order(ByteOrder.nativeOrder()).asShortBuffer();
        for (int i = 0; i < 32 * 32; i++) {
            b5551.put((short) 0x07FF);
        }
        b5551.position(0);
        uploadTex(mTex5551, 32, 32, GLES20.GL_RGBA, GLES20.GL_UNSIGNED_SHORT_5_5_5_1, b5551, GLES20.GL_CLAMP_TO_EDGE);

        // 5. GL_ALPHA (32x32)
        ByteBuffer ba = ByteBuffer.allocateDirect(32 * 32);
        for (int i = 0; i < 32 * 32; i++) {
            ba.put((byte) 220);
        }
        ba.position(0);
        uploadTex(mTexAlpha, 32, 32, GLES20.GL_ALPHA, GLES20.GL_UNSIGNED_BYTE, ba, GLES20.GL_CLAMP_TO_EDGE);

        // 6. GL_LUMINANCE NPOT (48x36) with GL_REPEAT
        ByteBuffer bl = ByteBuffer.allocateDirect(48 * 36);
        for (int y = 0; y < 36; y++) {
            for (int x = 0; x < 48; x++) {
                bl.put((byte) (((x / 6) + (y / 6)) % 2 == 0 ? 230 : 90));
            }
        }
        bl.position(0);
        uploadTex(mTexLumNpot, 48, 36, GLES20.GL_LUMINANCE, GLES20.GL_UNSIGNED_BYTE, bl, GLES20.GL_REPEAT);
    }

    private static void uploadTex(int id, int w, int h, int fmt, int type, java.nio.Buffer buf, int wrap) {
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, id);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_S, wrap);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_T, wrap);
        GLES20.glTexImage2D(GLES20.GL_TEXTURE_2D, 0, fmt, w, h, 0, fmt, type, buf);
    }

    private void createFbo() {
        int[] tex = new int[1];
        GLES20.glGenTextures(1, tex, 0);
        mFboTex = tex[0];
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, mFboTex);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE);
        GLES20.glTexImage2D(GLES20.GL_TEXTURE_2D, 0, GLES20.GL_RGBA, 256, 256, 0,
                GLES20.GL_RGBA, GLES20.GL_UNSIGNED_BYTE, null);

        int[] fbo = new int[1];
        GLES20.glGenFramebuffers(1, fbo, 0);
        mFbo = fbo[0];
        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, mFbo);
        GLES20.glFramebufferTexture2D(GLES20.GL_FRAMEBUFFER, GLES20.GL_COLOR_ATTACHMENT0,
                GLES20.GL_TEXTURE_2D, mFboTex, 0);
        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, 0);
    }

    private void createCubeVbos() {
        float[] verts = new float[] {
                // Front
                -1,-1, 1, 0,1,   1,-1, 1, 1,1,   1, 1, 1, 1,0,  -1, 1, 1, 0,0,
                // Back
                 1,-1,-1, 0,1,  -1,-1,-1, 1,1,  -1, 1,-1, 1,0,   1, 1,-1, 0,0,
                // Left
                -1,-1,-1, 0,1,  -1,-1, 1, 1,1,  -1, 1, 1, 1,0,  -1, 1,-1, 0,0,
                // Right
                 1,-1, 1, 0,1,   1,-1,-1, 1,1,   1, 1,-1, 1,0,   1, 1, 1, 0,0,
                // Top
                -1, 1, 1, 0,1,   1, 1, 1, 1,1,   1, 1,-1, 1,0,  -1, 1,-1, 0,0,
                // Bottom
                -1,-1,-1, 0,1,   1,-1,-1, 1,1,   1,-1, 1, 1,0,  -1,-1, 1, 0,0
        };
        short[] idx = new short[] {
                0,1,2, 0,2,3,
                4,5,6, 4,6,7,
                8,9,10, 8,10,11,
                12,13,14, 12,14,15,
                16,17,18, 16,18,19,
                20,21,22, 20,22,23
        };
        int[] bufs = new int[2];
        GLES20.glGenBuffers(2, bufs, 0);
        mCubeVbo = bufs[0];
        mCubeIbo = bufs[1];

        FloatBuffer vb = makeFloatBuffer(verts);
        GLES20.glBindBuffer(GLES20.GL_ARRAY_BUFFER, mCubeVbo);
        GLES20.glBufferData(GLES20.GL_ARRAY_BUFFER, verts.length * 4, vb, GLES20.GL_STATIC_DRAW);
        GLES20.glBindBuffer(GLES20.GL_ARRAY_BUFFER, 0);

        ShortBuffer ib = ByteBuffer.allocateDirect(idx.length * 2).order(ByteOrder.nativeOrder()).asShortBuffer();
        ib.put(idx).position(0);
        GLES20.glBindBuffer(GLES20.GL_ELEMENT_ARRAY_BUFFER, mCubeIbo);
        GLES20.glBufferData(GLES20.GL_ELEMENT_ARRAY_BUFFER, idx.length * 2, ib, GLES20.GL_STATIC_DRAW);
        GLES20.glBindBuffer(GLES20.GL_ELEMENT_ARRAY_BUFFER, 0);
    }

    private static int buildProgram(String vsSrc, String fsSrc) {
        int vs = compileShader(GLES20.GL_VERTEX_SHADER, vsSrc);
        int fs = compileShader(GLES20.GL_FRAGMENT_SHADER, fsSrc);
        int prog = GLES20.glCreateProgram();
        GLES20.glAttachShader(prog, vs);
        GLES20.glAttachShader(prog, fs);
        GLES20.glLinkProgram(prog);
        return prog;
    }

    private static int compileShader(int type, String src) {
        int sh = GLES20.glCreateShader(type);
        GLES20.glShaderSource(sh, src);
        GLES20.glCompileShader(sh);
        return sh;
    }

    private static FloatBuffer makeFloatBuffer(float[] data) {
        FloatBuffer fb = ByteBuffer.allocateDirect(data.length * 4)
                .order(ByteOrder.nativeOrder()).asFloatBuffer();
        fb.put(data).position(0);
        return fb;
    }
}
