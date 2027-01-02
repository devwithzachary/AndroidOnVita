package org.androidonvita.bench;

import org.json.JSONException;
import org.json.JSONObject;

/**
 * Structured result for a single VitaBench test or microbenchmark.
 */
public class BenchResult {
    public static final String PASS = "PASS";
    public static final String FAIL = "FAIL";
    public static final String WARN = "WARN";
    public static final String SKIP = "SKIP";

    public final String id;
    public final String suite;
    public String status = PASS;
    public long durationMs;
    public int frames;
    public double fps;
    public double p50Ms;
    public double p90Ms;
    public double p95Ms;
    public double p99Ms;
    public double jankPct;
    public String details = "";
    public final JSONObject metrics = new JSONObject();

    public BenchResult(String id, String suite) {
        this.id = id;
        this.suite = suite;
    }

    public void applyStats(FrameStats st) {
        st.finalizeStats();
        frames = st.frames;
        fps = round2(st.avgFps);
        p50Ms = round2(st.p50Ms);
        p90Ms = round2(st.p90Ms);
        p95Ms = round2(st.p95Ms);
        p99Ms = round2(st.p99Ms);
        jankPct = round2(st.jankPct);
    }

    public void putMetric(String key, Object value) {
        try {
            metrics.put(key, value);
        } catch (JSONException ignored) {
        }
    }

    public JSONObject toJson() {
        JSONObject obj = new JSONObject();
        try {
            obj.put("id", id);
            obj.put("suite", suite);
            obj.put("status", status);
            obj.put("duration_ms", durationMs);
            obj.put("frames", frames);
            obj.put("fps", fps);
            obj.put("p50_ms", p50Ms);
            obj.put("p90_ms", p90Ms);
            obj.put("p95_ms", p95Ms);
            obj.put("p99_ms", p99Ms);
            obj.put("jank_pct", jankPct);
            obj.put("details", details);
            obj.put("metrics", metrics);
        } catch (JSONException ignored) {
        }
        return obj;
    }

    public String formatShort() {
        StringBuilder sb = new StringBuilder();
        sb.append("[").append(status).append("] ").append(id);
        if (frames > 0) {
            sb.append(String.format(" %.1f fps p50=%.1fms p95=%.1fms", fps, p50Ms, p95Ms));
        } else {
            sb.append(" ").append(durationMs).append("ms");
        }
        if (details != null && !details.isEmpty()) {
            sb.append(" | ").append(details);
        }
        return sb.toString();
    }

    private static double round2(double v) {
        return Math.round(v * 100.0) / 100.0;
    }
}
