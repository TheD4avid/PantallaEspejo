package com.pantallaespejo;

import android.hardware.display.VirtualDisplay;
import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaFormat;
import android.os.Build;
import android.os.IBinder;
import android.view.Surface;

import java.io.DataOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * Captura de vídeo (M3).
 *
 * La pantalla del teléfono se espeja en el Surface del encoder con una
 * pantalla virtual (DisplayHelper; plan B: SurfaceControlHelper). El
 * encoder (MediaCodec, H.264/H.265) escupe paquetes Annex B que se mandan
 * como VIDEO. No hace falta MediaProjection ni permiso del usuario: el
 * servidor corre como `shell` y tiene acceso a crear pantallas virtuales.
 *
 * Al rotar el teléfono, el listener de pantalla reinicia la captura con
 * el nuevo tamaño y manda un INFO nuevo.
 */
public final class VideoEncoder {

    private final Server.Config cfg;
    private final DataOutputStream out;
    private final ControlHandler control;

    private DisplayHelper displayHelper;
    private MediaCodec codec;
    private VirtualDisplay virtualDisplay;
    private IBinder scDisplay; // plan B (SurfaceControl)
    private Object displayListener;
    private final AtomicBoolean running = new AtomicBoolean(false);
    private final AtomicBoolean restartRequested = new AtomicBoolean(false);

    private int videoWidth;
    private int videoHeight;
    private byte[] codecConfig; // SPS/PPS, se antepone a cada keyframe

    public VideoEncoder(Server.Config cfg, DataOutputStream out, ControlHandler control) {
        this.cfg = cfg;
        this.out = out;
        this.control = control;
    }

    /** Manda INFO con marca/modelo/resolución real. */
    public void sendInfo() throws IOException {
        DisplayHelper.Info info = currentDisplayInfo();
        int w = info != null ? info.width : 0;
        int h = info != null ? info.height : 0;
        byte[] body = buildInfo(Build.BRAND, Build.MODEL, w, h, cfg.maxFps);
        Protocol.writeFrame(out, Protocol.TYPE_INFO, body);
    }

    public void start() throws Exception {
        displayHelper = DisplayHelper.create();
        displayListener = displayHelper.registerDisplayListener(() -> restartRequested.set(true));

        DisplayHelper.Info info = displayHelper.getDisplayInfo(0);
        System.out.println("Pantalla Espejo server: pantalla " + info);
        startCapture(info);

        // Hilo que reinicia la captura al rotar o cambiar el tamaño.
        Thread watcher = new Thread(() -> {
            while (running.get()) {
                try {
                    Thread.sleep(500);
                } catch (InterruptedException e) {
                    break;
                }
                if (restartRequested.getAndSet(false) && running.get()) {
                    try {
                        DisplayHelper.Info ni = displayHelper.getDisplayInfo(0);
                        if (ni.width != lastWidth || ni.height != lastHeight
                                || ni.rotation != lastRotation) {
                            System.out.println("Pantalla Espejo server: rotación/cambio (" + ni + "), reiniciando captura");
                            restartCapture(ni);
                        }
                    } catch (Exception e) {
                        e.printStackTrace();
                    }
                }
            }
        }, "rotation-watcher");
        watcher.setDaemon(true);
        watcher.start();
    }

    private int lastRotation = -1;
    private int lastWidth = -1;
    private int lastHeight = -1;

    private void startCapture(DisplayHelper.Info info) throws Exception {
        // Tamaño de vídeo: lado largo limitado a cfg.maxSize, mismo aspecto, par.
        int longSide = Math.max(info.width, info.height);
        int shortSide = Math.min(info.width, info.height);
        double scale = Math.min(1.0, (double) cfg.maxSize / longSide);
        int outLong = (int) (longSide * scale) & ~1;
        int outShort = (int) (shortSide * scale) & ~1;
        videoWidth = info.width >= info.height ? outLong : outShort;
        videoHeight = info.width >= info.height ? outShort : outLong;
        lastRotation = info.rotation;
        lastWidth = info.width;
        lastHeight = info.height;
        if (control != null) control.setDisplaySize(info.width, info.height);

        String mime = cfg.codec == Protocol.CODEC_H265
                ? MediaFormat.MIMETYPE_VIDEO_HEVC
                : MediaFormat.MIMETYPE_VIDEO_AVC;
        MediaFormat format = MediaFormat.createVideoFormat(mime, videoWidth, videoHeight);
        format.setInteger(MediaFormat.KEY_BIT_RATE, cfg.bitrate);
        format.setInteger(MediaFormat.KEY_FRAME_RATE, cfg.maxFps);
        format.setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 2); // keyframe cada 2 s
        format.setInteger(MediaFormat.KEY_COLOR_FORMAT,
                MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface);

        codec = MediaCodec.createEncoderByType(mime);
        codec.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE);
        Surface surface = codec.createInputSurface();
        codec.setCallback(new MediaCodec.Callback() {
            @Override
            public void onInputBufferAvailable(MediaCodec c, int i) {}
            @Override
            public void onOutputFormatChanged(MediaCodec c, MediaFormat f) {}
            @Override
            public void onError(MediaCodec c, MediaCodec.CodecException e) {
                e.printStackTrace();
            }
            @Override
            public void onOutputBufferAvailable(MediaCodec c, int index, MediaCodec.BufferInfo info) {
                try {
                    ByteBuffer buf = c.getOutputBuffer(index);
                    sendVideoPacket(buf, info);
                } catch (IOException e) {
                    e.printStackTrace();
                } finally {
                    c.releaseOutputBuffer(index, false);
                }
            }
        });
        codec.start();

        // Pantalla virtual espejo (plan A; si falla, plan B con SurfaceControl).
        try {
            virtualDisplay = displayHelper.createVirtualDisplay(
                    "Pantalla Espejo", videoWidth, videoHeight, 0, surface);
            System.out.println("Pantalla Espejo server: pantalla virtual por DisplayManager");
        } catch (Exception e) {
            System.out.println("Pantalla Espejo server: DisplayManager falló (" + e + "), probando SurfaceControl");
            scDisplay = SurfaceControlHelper.createMirrorDisplay("Pantalla Espejo", surface,
                    info.width, info.height, videoWidth, videoHeight, info.layerStack);
            System.out.println("Pantalla Espejo server: pantalla virtual por SurfaceControl");
        }

        running.set(true);
        System.out.println("Pantalla Espejo server: vídeo " + videoWidth + "x" + videoHeight
                + " @" + cfg.maxFps + "fps, códec " + mime);
    }

    private void restartCapture(DisplayHelper.Info info) throws Exception {
        stopCapture();
        codecConfig = null;
        startCapture(info);
        sendInfo();
    }

    private void stopCapture() {
        if (virtualDisplay != null) {
            virtualDisplay.release();
            virtualDisplay = null;
        }
        if (scDisplay != null) {
            try {
                SurfaceControlHelper.destroyDisplay(scDisplay);
            } catch (Exception e) {
                // No es fatal
            }
            scDisplay = null;
        }
        if (codec != null) {
            try {
                codec.stop();
            } catch (Exception e) {
                // No es fatal
            }
            codec.release();
            codec = null;
        }
    }

    public void stop() {
        running.set(false);
        if (displayListener != null && displayHelper != null) {
            displayHelper.unregisterDisplayListener(displayListener);
        }
        stopCapture();
    }

    private DisplayHelper.Info currentDisplayInfo() {
        try {
            if (displayHelper == null) displayHelper = DisplayHelper.create();
            return displayHelper.getDisplayInfo(0);
        } catch (Exception e) {
            return null;
        }
    }

    private void sendVideoPacket(ByteBuffer buf, MediaCodec.BufferInfo info) throws IOException {
        if (!running.get()) return;
        if ((info.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0) {
            // SPS/PPS: se guardan y se anteponen a cada keyframe.
            codecConfig = new byte[info.size];
            buf.position(info.offset);
            buf.get(codecConfig);
            return;
        }
        byte[] data = new byte[info.size];
        buf.position(info.offset);
        buf.get(data);
        boolean keyframe = (info.flags & MediaCodec.BUFFER_FLAG_KEY_FRAME) != 0;
        byte[] payload = data;
        if (keyframe && codecConfig != null) {
            payload = new byte[codecConfig.length + data.length];
            System.arraycopy(codecConfig, 0, payload, 0, codecConfig.length);
            System.arraycopy(data, 0, payload, codecConfig.length, data.length);
        }
        byte[] body = new byte[9 + payload.length];
        long pts = info.presentationTimeUs;
        for (int i = 0; i < 8; i++) body[i] = (byte) (pts >>> (56 - 8 * i));
        body[8] = (byte) (keyframe ? 1 : 0);
        System.arraycopy(payload, 0, body, 9, payload.length);
        Protocol.writeFrame(out, Protocol.TYPE_VIDEO, body);
    }

    private void sendError(int code, String msg) throws IOException {
        byte[] m = msg.getBytes("UTF-8");
        byte[] body = new byte[1 + m.length];
        body[0] = (byte) code;
        System.arraycopy(m, 0, body, 1, m.length);
        Protocol.writeFrame(out, Protocol.TYPE_ERROR, body);
    }

    private static byte[] buildInfo(String brand, String model, int w, int h, int fps) throws IOException {
        byte[] b = brand.getBytes("UTF-8");
        byte[] m = model.getBytes("UTF-8");
        byte[] body = new byte[1 + b.length + 1 + m.length + 5];
        int p = 0;
        body[p++] = (byte) b.length;
        System.arraycopy(b, 0, body, p, b.length);
        p += b.length;
        body[p++] = (byte) m.length;
        System.arraycopy(m, 0, body, p, m.length);
        p += m.length;
        body[p++] = (byte) (w >> 8);
        body[p++] = (byte) w;
        body[p++] = (byte) (h >> 8);
        body[p++] = (byte) h;
        body[p++] = (byte) fps;
        return body;
    }
}
