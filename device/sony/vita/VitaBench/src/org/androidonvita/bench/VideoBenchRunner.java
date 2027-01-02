package org.androidonvita.bench;

import android.content.Context;
import android.content.res.AssetFileDescriptor;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaCodecList;
import android.media.MediaExtractor;
import android.media.MediaFormat;
import android.view.Surface;
import android.view.TextureView;

import org.json.JSONArray;

import java.nio.ByteBuffer;

/**
 * Video codec enumeration and H.264 playback runner for SurfaceView & TextureView.
 * Detects software vs hardware decoders and verifies RGBW quadrant colors on TextureView.
 */
public class VideoBenchRunner {
    private static final long DECODE_TIMEOUT_MS = 12000L;

    public static BenchResult probeCodecs() {
        long t0 = System.currentTimeMillis();
        BenchResult r = new BenchResult("video_codecs", "video");
        JSONArray avc = new JSONArray();
        JSONArray vp8 = new JSONArray();
        JSONArray vp9 = new JSONArray();
        JSONArray aac = new JSONArray();
        JSONArray vorbis = new JSONArray();
        boolean hasAvcHw = false;

        try {
            MediaCodecList list = new MediaCodecList(MediaCodecList.ALL_CODECS);
            for (MediaCodecInfo info : list.getCodecInfos()) {
                if (info.isEncoder()) {
                    continue;
                }
                String name = info.getName();
                boolean isSw = name.startsWith("OMX.google.");
                for (String mime : info.getSupportedTypes()) {
                    if ("video/avc".equalsIgnoreCase(mime)) {
                        avc.put(name);
                        if (!isSw) {
                            hasAvcHw = true;
                        }
                    } else if ("video/x-vnd.on2.vp8".equalsIgnoreCase(mime)) {
                        vp8.put(name);
                    } else if ("video/x-vnd.on2.vp9".equalsIgnoreCase(mime)) {
                        vp9.put(name);
                    } else if ("audio/mp4a-latm".equalsIgnoreCase(mime)) {
                        aac.put(name);
                    } else if ("audio/vorbis".equalsIgnoreCase(mime)) {
                        vorbis.put(name);
                    }
                }
            }
            r.putMetric("avc_decoders", avc);
            r.putMetric("avc_has_hw", hasAvcHw);
            r.putMetric("vp8_decoders", vp8);
            r.putMetric("vp9_decoders", vp9);
            r.putMetric("aac_decoders", aac);
            r.putMetric("vorbis_decoders", vorbis);
            r.status = (avc.length() > 0 && aac.length() > 0) ? BenchResult.PASS : BenchResult.FAIL;
            r.details = "avc=" + avc.length() + (hasAvcHw ? "(hw)" : "(sw)")
                    + " vp8=" + vp8.length() + " aac=" + aac.length() + " vorbis=" + vorbis.length();
        } catch (Exception e) {
            r.status = BenchResult.FAIL;
            r.details = "error=" + e.getMessage();
        }
        r.durationMs = System.currentTimeMillis() - t0;
        return r;
    }

    public static BenchResult decodeToSurface(Context ctx, String testId, String customPath,
                                              Surface surface, TextureView textureView,
                                              boolean checkRgbw) {
        long startMs = System.currentTimeMillis();
        BenchResult r = new BenchResult(testId, "video");
        FrameStats stats = new FrameStats();

        MediaExtractor extractor = null;
        MediaCodec codec = null;
        AssetFileDescriptor afd = null;
        int rendered = 0;
        int dropped = 0;
        boolean sampledRgbw = false;
        boolean rgbwOk = false;
        String rgbwSummary = "";
        String codecName = "unknown";

        try {
            extractor = new MediaExtractor();
            if (customPath != null && !customPath.isEmpty()) {
                extractor.setDataSource(customPath);
            } else {
                afd = ctx.getResources().openRawResourceFd(R.raw.vitabench_sample);
                extractor.setDataSource(afd.getFileDescriptor(), afd.getStartOffset(), afd.getLength());
            }

            int videoTrack = -1;
            MediaFormat format = null;
            for (int i = 0; i < extractor.getTrackCount(); i++) {
                MediaFormat f = extractor.getTrackFormat(i);
                String mime = f.getString(MediaFormat.KEY_MIME);
                if (mime != null && mime.startsWith("video/")) {
                    videoTrack = i;
                    format = f;
                    break;
                }
            }
            if (videoTrack < 0 || format == null) {
                r.status = BenchResult.FAIL;
                r.details = "no video track";
                r.durationMs = System.currentTimeMillis() - startMs;
                return r;
            }

            extractor.selectTrack(videoTrack);
            String mime = format.getString(MediaFormat.KEY_MIME);
            codec = MediaCodec.createDecoderByType(mime);
            codecName = codec.getName();
            codec.configure(format, surface, null, 0);
            codec.start();

            MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
            boolean sawInputEos = false;
            boolean sawOutputEos = false;

            while (!sawOutputEos && (System.currentTimeMillis() - startMs) < DECODE_TIMEOUT_MS) {
                if (!sawInputEos) {
                    int inIdx = codec.dequeueInputBuffer(10000L);
                    if (inIdx >= 0) {
                        ByteBuffer inBuf = codec.getInputBuffer(inIdx);
                        if (inBuf != null) {
                            int sampleSize = extractor.readSampleData(inBuf, 0);
                            if (sampleSize < 0) {
                                codec.queueInputBuffer(inIdx, 0, 0, 0L, MediaCodec.BUFFER_FLAG_END_OF_STREAM);
                                sawInputEos = true;
                            } else {
                                long pts = extractor.getSampleTime();
                                codec.queueInputBuffer(inIdx, 0, sampleSize, pts, 0);
                                extractor.advance();
                            }
                        }
                    }
                }

                int outIdx = codec.dequeueOutputBuffer(info, 10000L);
                if (outIdx >= 0) {
                    boolean doRender = (info.size > 0);
                    codec.releaseOutputBuffer(outIdx, doRender);
                    if (doRender) {
                        rendered++;
                        stats.recordFrameNs(System.nanoTime());
                        if (checkRgbw && textureView != null && !sampledRgbw && rendered >= 15) {
                            try {
                                Thread.sleep(40);
                            } catch (InterruptedException ignored) {
                            }
                            Bitmap bmp = textureView.getBitmap();
                            if (bmp != null) {
                                sampledRgbw = true;
                                rgbwSummary = verifyRgbw(bmp, new boolean[] { false });
                                rgbwOk = rgbwSummary.startsWith("OK");
                                bmp.recycle();
                            }
                        }
                    } else {
                        dropped++;
                    }
                    if ((info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) {
                        sawOutputEos = true;
                    }
                }
            }

            r.applyStats(stats);
            r.putMetric("codec", codecName);
            r.putMetric("rendered_frames", rendered);
            r.putMetric("dropped_frames", dropped);

            if (rendered == 0) {
                r.status = BenchResult.FAIL;
                r.details = "codec=" + codecName + " rendered=0";
            } else if (checkRgbw && sampledRgbw) {
                r.status = rgbwOk ? BenchResult.PASS : BenchResult.FAIL;
                r.details = "codec=" + codecName + " frames=" + rendered + " rgbw=" + rgbwSummary;
            } else if (checkRgbw && !sampledRgbw) {
                r.status = BenchResult.WARN;
                r.details = "codec=" + codecName + " frames=" + rendered + " rgbw=no_bitmap";
            } else {
                r.status = BenchResult.PASS;
                r.details = "codec=" + codecName + " frames=" + rendered;
            }
        } catch (Exception e) {
            r.status = BenchResult.FAIL;
            r.details = "codec=" + codecName + " error=" + e.getMessage();
        } finally {
            try {
                if (codec != null) {
                    codec.stop();
                    codec.release();
                }
            } catch (Exception ignored) {
            }
            try {
                if (extractor != null) {
                    extractor.release();
                }
            } catch (Exception ignored) {
            }
            try {
                if (afd != null) {
                    afd.close();
                }
            } catch (Exception ignored) {
            }
        }

        r.durationMs = System.currentTimeMillis() - startMs;
        return r;
    }

    private static String verifyRgbw(Bitmap bmp, boolean[] unused) {
        int w = bmp.getWidth();
        int h = bmp.getHeight();
        if (w < 16 || h < 16) {
            return "BAD_SIZE";
        }
        int tl = bmp.getPixel(w / 4, h / 4);         // Expect Red
        int tr = bmp.getPixel((w * 3) / 4, h / 4);   // Expect Green
        int bl = bmp.getPixel(w / 4, (h * 3) / 4);   // Expect Blue
        int br = bmp.getPixel((w * 3) / 4, (h * 3) / 4); // Expect White

        boolean rOk = Color.red(tl) > 150 && Color.green(tl) < 100 && Color.blue(tl) < 100;
        boolean gOk = Color.green(tr) > 150 && Color.red(tr) < 100 && Color.blue(tr) < 100;
        boolean bOk = Color.blue(bl) > 150 && Color.red(bl) < 100 && Color.green(bl) < 100;
        boolean wOk = Color.red(br) > 150 && Color.green(br) > 150 && Color.blue(br) > 150;

        String tag = (rOk && gOk && bOk && wOk) ? "OK" : "BAD";
        return tag + "(R=" + rOk + ",G=" + gOk + ",B=" + bOk + ",W=" + wOk + ")"
                + String.format(" TL=%d,%d,%d BL=%d,%d,%d",
                Color.red(tl), Color.green(tl), Color.blue(tl),
                Color.red(bl), Color.green(bl), Color.blue(bl));
    }
}
