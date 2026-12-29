package org.androidonvita.bench;

import java.util.ArrayList;
import java.util.Arrays;

/**
 * Lightweight per-frame interval tracker computing FPS, percentiles, and jank (> 16.67 ms).
 */
public class FrameStats {
    private static final double JANK_THRESHOLD_MS = 16.67;

    private final ArrayList<Long> mIntervalsNs = new ArrayList<Long>();
    private long mLastFrameNs = 0L;
    private long mStartNs = 0L;
    private long mEndNs = 0L;

    public int frames;
    public double avgFps;
    public double p50Ms;
    public double p90Ms;
    public double p95Ms;
    public double p99Ms;
    public double jankPct;

    public void reset() {
        mIntervalsNs.clear();
        mLastFrameNs = 0L;
        mStartNs = 0L;
        mEndNs = 0L;
        frames = 0;
        avgFps = 0.0;
        p50Ms = 0.0;
        p90Ms = 0.0;
        p95Ms = 0.0;
        p99Ms = 0.0;
        jankPct = 0.0;
    }

    public void recordFrameNs(long nowNs) {
        if (mLastFrameNs == 0L) {
            mLastFrameNs = nowNs;
            mStartNs = nowNs;
            return;
        }
        long dt = nowNs - mLastFrameNs;
        mLastFrameNs = nowNs;
        mEndNs = nowNs;
        if (dt > 0L) {
            mIntervalsNs.add(dt);
        }
    }

    public int getSampleCount() {
        return mIntervalsNs.size();
    }

    public void finalizeStats() {
        int n = mIntervalsNs.size();
        frames = n;
        if (n == 0) {
            return;
        }
        long[] arr = new long[n];
        int jankCount = 0;
        for (int i = 0; i < n; i++) {
            long ns = mIntervalsNs.get(i);
            arr[i] = ns;
            if ((ns / 1_000_000.0) > JANK_THRESHOLD_MS) {
                jankCount++;
            }
        }
        Arrays.sort(arr);

        long totalNs = mEndNs - mStartNs;
        if (totalNs > 0L) {
            avgFps = (n * 1_000_000_000.0) / totalNs;
        }
        p50Ms = percentileMs(arr, 50.0);
        p90Ms = percentileMs(arr, 90.0);
        p95Ms = percentileMs(arr, 95.0);
        p99Ms = percentileMs(arr, 99.0);
        jankPct = (jankCount * 100.0) / n;
    }

    private static double percentileMs(long[] sortedNs, double pct) {
        int n = sortedNs.length;
        int idx = (int) Math.ceil((pct / 100.0) * n) - 1;
        if (idx < 0) {
            idx = 0;
        }
        if (idx >= n) {
            idx = n - 1;
        }
        return sortedNs[idx] / 1_000_000.0;
    }
}
