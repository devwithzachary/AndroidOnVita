package org.androidonvita.bench;

import android.app.Activity;
import android.content.Intent;
import android.graphics.SurfaceTexture;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.TextureView;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.io.FileOutputStream;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.List;
import java.util.Locale;

/**
 * VitaBench reference app orchestrating interactive & automated runs across:
 *   2D HWUI/Canvas, 3D GLES2 GPU, H.264 Video (SurfaceView/TextureView), and System probes.
 */
public class BenchActivity extends Activity {
    private static final String TAG = "VitaBench";

    private FrameLayout mStage;
    private LinearLayout mOverlay;
    private TextView mTvStatus;
    private TextView mTvLog;
    private TextView mTvBadge;
    private final Handler mHandler = new Handler(Looper.getMainLooper());

    private boolean mRunning = false;
    private boolean mAutoRun = false;
    private long mPauseMs = 0L;
    private String mOutJsonPath = "";
    private String mCustomVideoPath = "";

    private final List<String> mQueue = new ArrayList<String>();
    private final List<BenchResult> mResults = new ArrayList<BenchResult>();
    private String mGlVendor = "";
    private String mGlRenderer = "";
    private String mGlVersion = "";

    private Hwui2dView mHwuiView;
    private Gles2BenchView mGlesView;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        setContentView(R.layout.activity_bench);

        mStage = (FrameLayout) findViewById(R.id.stage_container);
        mOverlay = (LinearLayout) findViewById(R.id.control_overlay);
        mTvStatus = (TextView) findViewById(R.id.tv_status);
        mTvLog = (TextView) findViewById(R.id.tv_log);
        mTvBadge = (TextView) findViewById(R.id.tv_scene_badge);

        bindButton(R.id.btn_run_all, "all");
        bindButton(R.id.btn_run_2d, "2d");
        bindButton(R.id.btn_run_3d, "3d");
        bindButton(R.id.btn_run_video, "video");
        bindButton(R.id.btn_run_sys, "sys");

        Intent intent = getIntent();
        if (intent != null && intent.getBooleanExtra("auto_run", false)) {
            mAutoRun = true;
            String suite = intent.getStringExtra("suite");
            String single = intent.getStringExtra("test");
            mPauseMs = intent.getLongExtra("pause_ms", 0L);
            if (mPauseMs == 0L) {
                mPauseMs = intent.getIntExtra("pause_ms", 0);
            }
            mCustomVideoPath = intent.getStringExtra("video_path");
            if (mCustomVideoPath == null) {
                mCustomVideoPath = "";
            }
            mOutJsonPath = intent.getStringExtra("out_json");
            if (mOutJsonPath == null || mOutJsonPath.isEmpty()) {
                File dir = getExternalFilesDir(null);
                if (dir == null) {
                    dir = getFilesDir();
                }
                mOutJsonPath = new File(dir, "vitabench_result.json").getAbsolutePath();
            }
            final String fSuite = (suite != null && !suite.isEmpty()) ? suite : "all";
            final String fSingle = single;
            mHandler.postDelayed(new Runnable() {
                @Override
                public void run() {
                    startSuite(fSuite, fSingle);
                }
            }, 250L);
        }
    }

    private void bindButton(int id, final String suite) {
        Button b = (Button) findViewById(id);
        b.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                if (!mRunning) {
                    startSuite(suite, null);
                }
            }
        });
    }

    private void startSuite(String suite, String singleTest) {
        mRunning = true;
        mResults.clear();
        mQueue.clear();
        mTvLog.setText("");

        if (singleTest != null && !singleTest.isEmpty()) {
            mQueue.add(singleTest);
        } else {
            if ("all".equals(suite) || "2d".equals(suite)) {
                mQueue.add(Hwui2dView.TEST_UI_PRIMITIVES);
                mQueue.add(Hwui2dView.TEST_BITMAPS);
                mQueue.add(Hwui2dView.TEST_SCROLL_STRESS);
            }
            if ("all".equals(suite) || "3d".equals(suite)) {
                mQueue.add(Gles2BenchView.TEST_BASIC_COLOR);
                mQueue.add(Gles2BenchView.TEST_TEX_FORMATS);
                mQueue.add(Gles2BenchView.TEST_MATRICES_DEPTH);
                mQueue.add(Gles2BenchView.TEST_BLEND_STENCIL);
                mQueue.add(Gles2BenchView.TEST_FBO_RTT);
                mQueue.add(Gles2BenchView.TEST_MULTITHREAD_EGL);
                mQueue.add(Gles2BenchView.TEST_FILLRATE_STRESS);
            }
            if ("all".equals(suite) || "video".equals(suite)) {
                mQueue.add("video_codecs");
                mQueue.add("video_surfaceview");
                mQueue.add("video_textureview");
            }
            if ("all".equals(suite) || "sys".equals(suite)) {
                mQueue.add("sys_cpu");
                mQueue.add("sys_storage");
                mQueue.add("sys_audio");
                mQueue.add("sys_sensors");
            }
        }

        if (mOutJsonPath == null || mOutJsonPath.isEmpty()) {
            File dir = getExternalFilesDir(null);
            if (dir == null) {
                dir = getFilesDir();
            }
            mOutJsonPath = new File(dir, "vitabench_result.json").getAbsolutePath();
        }

        mOverlay.setVisibility(View.GONE);
        mTvBadge.setVisibility(View.VISIBLE);
        runNext();
    }

    private void runNext() {
        if (mQueue.isEmpty()) {
            finishAll();
            return;
        }
        String next = mQueue.remove(0);
        mTvBadge.setText(next);
        if (next.startsWith("2d_")) {
            run2dTest(next);
        } else if (next.startsWith("gles_")) {
            run3dTest(next);
        } else if ("video_codecs".equals(next)) {
            runBackgroundSimple(next, new Runnable() {
                @Override
                public void run() {
                    completeTest(VideoBenchRunner.probeCodecs());
                }
            });
        } else if ("video_surfaceview".equals(next)) {
            runVideoSurfaceView(next);
        } else if ("video_textureview".equals(next)) {
            runVideoTextureView(next);
        } else if ("sys_cpu".equals(next)) {
            runBackgroundSimple(next, new Runnable() {
                @Override
                public void run() {
                    completeTest(SystemBenchRunner.benchCpu());
                }
            });
        } else if ("sys_storage".equals(next)) {
            runBackgroundSimple(next, new Runnable() {
                @Override
                public void run() {
                    completeTest(SystemBenchRunner.benchStorage(BenchActivity.this));
                }
            });
        } else if ("sys_audio".equals(next)) {
            runBackgroundSimple(next, new Runnable() {
                @Override
                public void run() {
                    completeTest(SystemBenchRunner.probeAudioFastMixer());
                }
            });
        } else if ("sys_sensors".equals(next)) {
            runBackgroundSimple(next, new Runnable() {
                @Override
                public void run() {
                    completeTest(SystemBenchRunner.probeSensors(BenchActivity.this));
                }
            });
        } else {
            BenchResult skip = new BenchResult(next, "unknown");
            skip.status = BenchResult.SKIP;
            skip.details = "unknown test id";
            completeTest(skip);
        }
    }

    private void run2dTest(String testId) {
        clearGlesView();
        if (mHwuiView == null) {
            mHwuiView = new Hwui2dView(this);
            mStage.removeAllViews();
            mStage.addView(mHwuiView);
        }
        mHwuiView.runTest(testId, mPauseMs, new Hwui2dView.Listener() {
            @Override
            public void onSceneReady(String id) {
                Log.i(TAG, "VITABENCH_SCENE_READY " + id);
            }

            @Override
            public void onSceneDone(final BenchResult result) {
                mHandler.post(new Runnable() {
                    @Override
                    public void run() {
                        completeTest(result);
                    }
                });
            }
        });
    }

    private void run3dTest(String testId) {
        clearHwuiView();
        if (mGlesView == null) {
            mGlesView = new Gles2BenchView(this);
            mStage.removeAllViews();
            mStage.addView(mGlesView);
        }
        mGlesView.runTest(testId, mPauseMs, new Gles2BenchView.Listener() {
            @Override
            public void onGlInfo(String vendor, String renderer, String version) {
                mGlVendor = (vendor != null) ? vendor : "";
                mGlRenderer = (renderer != null) ? renderer : "";
                mGlVersion = (version != null) ? version : "";
            }

            @Override
            public void onSceneReady(String id) {
                Log.i(TAG, "VITABENCH_SCENE_READY " + id);
            }

            @Override
            public void onSceneDone(final BenchResult result) {
                mHandler.post(new Runnable() {
                    @Override
                    public void run() {
                        completeTest(result);
                    }
                });
            }
        });
    }

    private void runVideoSurfaceView(final String testId) {
        clearAllStageViews();
        SurfaceView sv = new SurfaceView(this);
        final boolean[] started = new boolean[] { false };
        sv.getHolder().addCallback(new SurfaceHolder.Callback() {
            @Override
            public void surfaceCreated(SurfaceHolder holder) {
                if (started[0]) {
                    return;
                }
                started[0] = true;
                final Surface surface = holder.getSurface();
                mHandler.postDelayed(new Runnable() {
                    @Override
                    public void run() {
                        Log.i(TAG, "VITABENCH_SCENE_READY " + testId);
                    }
                }, 400L);
                new Thread(new Runnable() {
                    @Override
                    public void run() {
                        final BenchResult r = VideoBenchRunner.decodeToSurface(
                                BenchActivity.this, testId, mCustomVideoPath, surface, null, false);
                        mHandler.post(new Runnable() {
                            @Override
                            public void run() {
                                completeTest(r);
                            }
                        });
                    }
                }).start();
            }

            @Override
            public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
            }

            @Override
            public void surfaceDestroyed(SurfaceHolder holder) {
            }
        });
        mStage.addView(sv);
    }

    private void runVideoTextureView(final String testId) {
        clearAllStageViews();
        final TextureView tv = new TextureView(this);
        final boolean[] started = new boolean[] { false };
        tv.setSurfaceTextureListener(new TextureView.SurfaceTextureListener() {
            @Override
            public void onSurfaceTextureAvailable(SurfaceTexture st, int width, int height) {
                if (started[0]) {
                    return;
                }
                started[0] = true;
                final Surface surface = new Surface(st);
                mHandler.postDelayed(new Runnable() {
                    @Override
                    public void run() {
                        Log.i(TAG, "VITABENCH_SCENE_READY " + testId);
                    }
                }, 400L);
                new Thread(new Runnable() {
                    @Override
                    public void run() {
                        final BenchResult r = VideoBenchRunner.decodeToSurface(
                                BenchActivity.this, testId, mCustomVideoPath, surface, tv, true);
                        surface.release();
                        mHandler.post(new Runnable() {
                            @Override
                            public void run() {
                                completeTest(r);
                            }
                        });
                    }
                }).start();
            }

            @Override
            public void onSurfaceTextureSizeChanged(SurfaceTexture st, int width, int height) {
            }

            @Override
            public boolean onSurfaceTextureDestroyed(SurfaceTexture st) {
                return true;
            }

            @Override
            public void onSurfaceTextureUpdated(SurfaceTexture st) {
            }
        });
        mStage.addView(tv);
    }

    private void runBackgroundSimple(final String testId, final Runnable task) {
        clearAllStageViews();
        mOverlay.setVisibility(View.VISIBLE);
        mTvStatus.setText("Running " + testId + "...");
        new Thread(task).start();
    }

    private void completeTest(final BenchResult result) {
        if (Looper.myLooper() != Looper.getMainLooper()) {
            mHandler.post(new Runnable() {
                @Override
                public void run() {
                    completeTest(result);
                }
            });
            return;
        }
        mResults.add(result);
        String line = result.formatShort();
        Log.i(TAG, "VITABENCH_SCENE_DONE " + result.id + " " + result.status + " " + line);
        mTvLog.append(line + "\n");
        runNext();
    }

    private void finishAll() {
        clearAllStageViews();
        mRunning = false;
        mTvBadge.setVisibility(View.GONE);
        mOverlay.setVisibility(View.VISIBLE);

        int pass = 0;
        int fail = 0;
        int warn = 0;
        int skip = 0;
        JSONArray testsJson = new JSONArray();
        for (BenchResult r : mResults) {
            if (BenchResult.PASS.equals(r.status)) {
                pass++;
            } else if (BenchResult.FAIL.equals(r.status)) {
                fail++;
            } else if (BenchResult.WARN.equals(r.status)) {
                warn++;
            } else {
                skip++;
            }
            testsJson.put(r.toJson());
        }

        String summary = String.format(Locale.US, "Done: PASS=%d FAIL=%d WARN=%d SKIP=%d",
                pass, fail, warn, skip);
        mTvStatus.setText(summary);

        try {
            JSONObject root = new JSONObject();
            root.put("schema_version", 1);
            root.put("timestamp", new SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ssZ", Locale.US).format(new Date()));
            JSONObject dev = new JSONObject();
            dev.put("brand", Build.BRAND);
            dev.put("model", Build.MODEL);
            dev.put("sdk", Build.VERSION.SDK_INT);
            dev.put("display", Build.DISPLAY);
            root.put("device", dev);
            root.put("telemetry", SystemBenchRunner.collectTelemetry());

            JSONObject glInfo = new JSONObject();
            glInfo.put("vendor", mGlVendor);
            glInfo.put("renderer", mGlRenderer);
            glInfo.put("version", mGlVersion);
            root.put("gl_info", glInfo);

            JSONObject sumObj = new JSONObject();
            sumObj.put("pass", pass);
            sumObj.put("fail", fail);
            sumObj.put("warn", warn);
            sumObj.put("skip", skip);
            root.put("summary", sumObj);
            root.put("tests", testsJson);

            File extDir = getExternalFilesDir(null);
            File outFile = new File(mOutJsonPath);
            try {
                if (outFile.getParentFile() != null) {
                    outFile.getParentFile().mkdirs();
                }
                FileOutputStream fos = new FileOutputStream(outFile);
                fos.write(root.toString(2).getBytes("UTF-8"));
                fos.close();
            } catch (Exception firstErr) {
                File fallbackDir = (extDir != null) ? extDir : getFilesDir();
                fallbackDir.mkdirs();
                outFile = new File(fallbackDir, "vitabench_result.json");
                mOutJsonPath = outFile.getAbsolutePath();
                FileOutputStream fos = new FileOutputStream(outFile);
                fos.write(root.toString(2).getBytes("UTF-8"));
                fos.close();
            }
        } catch (Exception e) {
            Log.e(TAG, "Failed writing JSON report: " + e.getMessage());
        }

        Log.i(TAG, "VITABENCH_ALL_DONE " + mOutJsonPath
                + " pass=" + pass + " fail=" + fail + " warn=" + warn);

        if (mAutoRun) {
            mHandler.postDelayed(new Runnable() {
                @Override
                public void run() {
                    finish();
                }
            }, 500L);
        }
    }

    private void clearHwuiView() {
        if (mHwuiView != null) {
            mHwuiView.stop();
            mHwuiView = null;
        }
    }

    private void clearGlesView() {
        if (mGlesView != null) {
            mGlesView.onPause();
            mGlesView = null;
        }
    }

    private void clearAllStageViews() {
        clearHwuiView();
        clearGlesView();
        mStage.removeAllViews();
    }

    @Override
    protected void onPause() {
        if (mHwuiView != null) {
            mHwuiView.stop();
        }
        if (mGlesView != null) {
            mGlesView.onPause();
        }
        super.onPause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (mGlesView != null) {
            mGlesView.onResume();
        }
    }
}
