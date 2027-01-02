package org.androidonvita.bench;

import android.content.Context;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioTrack;

import org.json.JSONObject;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * System microbenchmarks: multi-core CPU, storage write/read, AudioTrack fast-mixer,
 * IMU/compass sensor verification, and hardware telemetry collection.
 */
public class SystemBenchRunner {
    public static JSONObject collectTelemetry() {
        JSONObject t = new JSONObject();
        try {
            t.put("model", readFirstLine("/proc/device-tree/model", android.os.Build.MODEL));
            t.put("cpu_cores", Runtime.getRuntime().availableProcessors());
            t.put("cpu_cur_khz", readFirstLine("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", ""));
            t.put("cpu_max_khz", readFirstLine("/sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq", ""));
            t.put("cpu_governor", readFirstLine("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor", ""));
            t.put("battery_pct", readFirstLine("/sys/class/power_supply/vita-battery/capacity", ""));
            t.put("battery_status", readFirstLine("/sys/class/power_supply/vita-battery/status", ""));
            t.put("mem_total_kb", readMeminfoField("MemTotal:"));
            t.put("mem_avail_kb", readMeminfoField("MemAvailable:"));
        } catch (Exception ignored) {
        }
        return t;
    }

    public static BenchResult benchCpu() {
        BenchResult r = new BenchResult("sys_cpu", "sys");
        final int threads = Math.max(1, Runtime.getRuntime().availableProcessors());
        final int itersPerThread = 1_500_000;
        final long[] checksums = new long[threads];
        Thread[] workers = new Thread[threads];

        long startMs = System.currentTimeMillis();
        for (int i = 0; i < threads; i++) {
            final int idx = i;
            workers[i] = new Thread(new Runnable() {
                @Override
                public void run() {
                    long x = 0x12345678L + idx;
                    for (int k = 0; k < itersPerThread; k++) {
                        x = x * 1664525L + 1013904223L;
                        x ^= (x >>> 13);
                    }
                    checksums[idx] = x;
                }
            });
            workers[i].start();
        }
        for (Thread w : workers) {
            try {
                w.join();
            } catch (InterruptedException ignored) {
            }
        }
        long elapsedMs = Math.max(1L, System.currentTimeMillis() - startMs);
        double totalMops = (threads * (double) itersPerThread) / (elapsedMs * 1000.0);
        r.durationMs = elapsedMs;
        r.status = BenchResult.PASS;
        r.putMetric("threads", threads);
        r.putMetric("mops", Math.round(totalMops * 100.0) / 100.0);
        r.details = String.format("threads=%d %.1f MOPS/s", threads, totalMops);
        return r;
    }

    public static BenchResult benchStorage(Context ctx) {
        BenchResult r = new BenchResult("sys_storage", "sys");
        File tmp = new File(ctx.getCacheDir(), "vitabench_io.bin");
        final int totalBytes = 16 * 1024 * 1024;
        final byte[] buf = new byte[256 * 1024];
        for (int i = 0; i < buf.length; i++) {
            buf[i] = (byte) (i & 0xFF);
        }

        long t0 = System.currentTimeMillis();
        try {
            FileOutputStream fos = new FileOutputStream(tmp);
            int written = 0;
            while (written < totalBytes) {
                fos.write(buf);
                written += buf.length;
            }
            fos.getFD().sync();
            fos.close();
            long writeMs = Math.max(1L, System.currentTimeMillis() - t0);
            double writeMbs = (totalBytes / (1024.0 * 1024.0)) / (writeMs / 1000.0);

            long t1 = System.currentTimeMillis();
            FileInputStream fis = new FileInputStream(tmp);
            while (fis.read(buf) > 0) {
                // drain
            }
            fis.close();
            long readMs = Math.max(1L, System.currentTimeMillis() - t1);
            double readMbs = (totalBytes / (1024.0 * 1024.0)) / (readMs / 1000.0);

            r.durationMs = writeMs + readMs;
            r.status = BenchResult.PASS;
            r.putMetric("write_mb_s", Math.round(writeMbs * 100.0) / 100.0);
            r.putMetric("read_mb_s", Math.round(readMbs * 100.0) / 100.0);
            r.details = String.format("write=%.1f MB/s read=%.1f MB/s", writeMbs, readMbs);
        } catch (Exception e) {
            r.status = BenchResult.FAIL;
            r.details = "error=" + e.getMessage();
            r.durationMs = System.currentTimeMillis() - t0;
        } finally {
            tmp.delete();
        }
        return r;
    }

    public static BenchResult probeAudioFastMixer() {
        long t0 = System.currentTimeMillis();
        BenchResult r = new BenchResult("sys_audio", "sys");
        AudioTrack track = null;
        try {
            int rate = 48000;
            int minBytes = AudioTrack.getMinBufferSize(
                    rate, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT);
            track = new AudioTrack.Builder()
                    .setAudioAttributes(new AudioAttributes.Builder()
                            .setUsage(AudioAttributes.USAGE_GAME)
                            .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION)
                            .build())
                    .setAudioFormat(new AudioFormat.Builder()
                            .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                            .setSampleRate(rate)
                            .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO)
                            .build())
                    .setBufferSizeInBytes(minBytes)
                    .setPerformanceMode(AudioTrack.PERFORMANCE_MODE_LOW_LATENCY)
                    .build();

            int bufFrames = track.getBufferSizeInFrames();
            int perfMode = track.getPerformanceMode();
            boolean isLowLatency = (perfMode == AudioTrack.PERFORMANCE_MODE_LOW_LATENCY);

            r.putMetric("min_buffer_bytes", minBytes);
            r.putMetric("buffer_frames", bufFrames);
            r.putMetric("perf_mode", perfMode);
            r.putMetric("low_latency", isLowLatency);
            r.status = isLowLatency ? BenchResult.PASS : BenchResult.WARN;
            r.details = "buf_frames=" + bufFrames + " min_bytes=" + minBytes + " low_latency=" + isLowLatency;
        } catch (Exception e) {
            r.status = BenchResult.FAIL;
            r.details = "error=" + e.getMessage();
        } finally {
            if (track != null) {
                try {
                    track.release();
                } catch (Exception ignored) {
                }
            }
        }
        r.durationMs = System.currentTimeMillis() - t0;
        return r;
    }

    public static BenchResult probeSensors(Context ctx) {
        long t0 = System.currentTimeMillis();
        BenchResult r = new BenchResult("sys_sensors", "sys");
        try {
            SensorManager sm = (SensorManager) ctx.getSystemService(Context.SENSOR_SERVICE);
            if (sm == null) {
                r.status = BenchResult.SKIP;
                r.details = "no SensorManager";
                return r;
            }
            Sensor accel = sm.getDefaultSensor(Sensor.TYPE_ACCELEROMETER);
            Sensor gyro = sm.getDefaultSensor(Sensor.TYPE_GYROSCOPE);
            Sensor magn = sm.getDefaultSensor(Sensor.TYPE_MAGNETIC_FIELD);

            r.putMetric("has_accel", accel != null);
            r.putMetric("has_gyro", gyro != null);
            r.putMetric("has_magn", magn != null);

            if (accel == null && gyro == null && magn == null) {
                r.status = BenchResult.SKIP;
                r.details = "no IMU sensors (normal on PSTV)";
                r.durationMs = System.currentTimeMillis() - t0;
                return r;
            }

            final AtomicInteger events = new AtomicInteger(0);
            SensorEventListener listener = new SensorEventListener() {
                @Override
                public void onSensorChanged(SensorEvent event) {
                    events.incrementAndGet();
                }

                @Override
                public void onAccuracyChanged(Sensor sensor, int accuracy) {
                }
            };
            if (accel != null) {
                sm.registerListener(listener, accel, SensorManager.SENSOR_DELAY_GAME);
            }
            if (gyro != null) {
                sm.registerListener(listener, gyro, SensorManager.SENSOR_DELAY_GAME);
            }
            try {
                Thread.sleep(400);
            } catch (InterruptedException ignored) {
            }
            sm.unregisterListener(listener);

            int cnt = events.get();
            r.putMetric("event_count_400ms", cnt);
            r.status = (cnt > 0) ? BenchResult.PASS : BenchResult.WARN;
            r.details = "accel=" + (accel != null) + " gyro=" + (gyro != null)
                    + " magn=" + (magn != null) + " events=" + cnt;
        } catch (Exception e) {
            r.status = BenchResult.FAIL;
            r.details = "error=" + e.getMessage();
        }
        r.durationMs = System.currentTimeMillis() - t0;
        return r;
    }

    private static String readFirstLine(String path, String fallback) {
        BufferedReader br = null;
        try {
            br = new BufferedReader(new FileReader(path));
            String line = br.readLine();
            if (line != null) {
                return line.replace("\0", "").trim();
            }
        } catch (Exception ignored) {
        } finally {
            if (br != null) {
                try {
                    br.close();
                } catch (Exception ignored) {
                }
            }
        }
        return fallback;
    }

    private static String readMeminfoField(String prefix) {
        BufferedReader br = null;
        try {
            br = new BufferedReader(new FileReader("/proc/meminfo"));
            String line;
            while ((line = br.readLine()) != null) {
                if (line.startsWith(prefix)) {
                    String rest = line.substring(prefix.length()).trim();
                    int sp = rest.indexOf(' ');
                    return (sp > 0) ? rest.substring(0, sp) : rest;
                }
            }
        } catch (Exception ignored) {
        } finally {
            if (br != null) {
                try {
                    br.close();
                } catch (Exception ignored) {
                }
            }
        }
        return "";
    }
}
