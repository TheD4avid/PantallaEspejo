package com.pantallaespejo;

import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.media.AudioTimestamp;
import android.media.MediaCodec;
import android.os.Build;

import java.io.DataOutputStream;
import java.io.IOException;
import java.lang.reflect.Method;
import java.nio.ByteBuffer;

/**
 * Captura de audio (M4).
 *
 * No usa MediaProjection: usa la API oculta de políticas de audio
 * (`android.media.audiopolicy.AudioPolicy` / `AudioMix`), que como
 * usuario `shell` permite capturar la mezcla de salida del teléfono
 * (música, vídeos, juegos...) sin pedir permiso al usuario.
 * Necesita Android 13+ (API 33).
 *
 *  - Modo espejo (AUDIO_MIRROR): el audio solo va a la PC
 *    (ROUTE_FLAG_LOOP_BACK).
 *  - Modo dup (AUDIO_DUP): el audio también suena en el teléfono
 *    (ROUTE_FLAG_LOOP_BACK_RENDER).
 *
 * El PCM (48 kHz, estéreo, 16 bits) se codifica a Opus con MediaCodec
 * y se manda como AUDIO (pts de 8 bytes + flags de 1 byte + datos).
 * El encoder Opus de Android reescribe los PTS, así que se regeneran
 * con el reloj de pared.
 */
public final class AudioCapture {

    public static final int SAMPLE_RATE = 48000;
    public static final int CHANNELS = 2;
    public static final int BITRATE = 128000; // 128 kbps
    private static final int MAX_READ_SIZE = 1024 * CHANNELS * 2; // 1024 muestras

    private final Server.Config cfg;
    private final DataOutputStream out;

    private AudioRecord recorder;
    private Object audioPolicy;
    private MediaCodec encoder;
    private volatile boolean running;
    private Thread encodeThread;

    // Para los PTS (el encoder Opus los reescribe).
    private long previousPts = 0;
    private long startTimeUs = 0;

    public AudioCapture(Server.Config cfg, DataOutputStream out) {
        this.cfg = cfg;
        this.out = out;
    }

    public void start() throws IOException {
        if (Build.VERSION.SDK_INT < 33) {
            sendError(Protocol.ERR_AUDIO_UNAVAILABLE,
                    "La captura de audio necesita Android 13 o superior");
            throw new IOException("Audio no disponible antes de Android 13");
        }
        boolean keepPlayingOnDevice = cfg.audioMode == Protocol.AUDIO_DUP;
        recorder = createAudioRecord(keepPlayingOnDevice);
        recorder.startRecording();

        encoder = MediaCodec.createEncoderByType("audio/opus");
        android.media.MediaFormat format = android.media.MediaFormat.createAudioFormat(
                "audio/opus", SAMPLE_RATE, CHANNELS);
        format.setInteger(android.media.MediaFormat.KEY_BIT_RATE, BITRATE);
        encoder.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE);
        encoder.setCallback(new MediaCodec.Callback() {
            @Override
            public void onInputBufferAvailable(MediaCodec c, int index) {}
            @Override
            public void onOutputFormatChanged(MediaCodec c, android.media.MediaFormat f) {}
            @Override
            public void onError(MediaCodec c, MediaCodec.CodecException e) {
                e.printStackTrace();
            }
            @Override
            public void onOutputBufferAvailable(MediaCodec c, int index, MediaCodec.BufferInfo info) {
                try {
                    ByteBuffer buf = c.getOutputBuffer(index);
                    sendAudioPacket(buf, info);
                } catch (IOException e) {
                    e.printStackTrace();
                } finally {
                    c.releaseOutputBuffer(index, false);
                }
            }
        });
        encoder.start();

        running = true;
        encodeThread = new Thread(() -> {
            ByteBuffer pcm = ByteBuffer.allocateDirect(MAX_READ_SIZE);
            AudioTimestamp ts = new AudioTimestamp();
            long nextPts = 0;
            while (running) {
                int r = recorder.read(pcm, MAX_READ_SIZE);
                if (r <= 0) continue;
                long pts;
                if (recorder.getTimestamp(ts, AudioTimestamp.TIMEBASE_MONOTONIC)
                        == AudioRecord.SUCCESS) {
                    pts = ts.nanoTime / 1000;
                } else {
                    if (nextPts == 0) nextPts = System.nanoTime() / 1000;
                    pts = nextPts;
                }
                long durationUs = (long) r * 1000000L / (CHANNELS * 2 * SAMPLE_RATE);
                nextPts = pts + durationUs;
                if (previousPts != 0 && pts < previousPts + 21) {
                    pts = previousPts + 21; // un frame Opus dura 20 ms
                }
                previousPts = pts;
                try {
                    int inIndex = encoder.dequeueInputBuffer(10000);
                    if (inIndex >= 0) {
                        ByteBuffer inBuf = encoder.getInputBuffer(inIndex);
                        inBuf.clear();
                        pcm.position(0);
                        pcm.limit(r);
                        inBuf.put(pcm);
                        encoder.queueInputBuffer(inIndex, 0, r, pts, 0);
                    }
                } catch (Exception e) {
                    e.printStackTrace();
                    break;
                }
                pcm.clear();
            }
        }, "audio-encode");
        encodeThread.setDaemon(true);
        encodeThread.start();
        System.out.println("Pantalla Espejo server: audio Opus 48kHz estéreo, "
                + (keepPlayingOnDevice ? "dup (también suena en el teléfono)" : "espejo (solo PC)"));
    }

    public void stop() {
        running = false;
        if (encodeThread != null) {
            try {
                encodeThread.join(1000);
            } catch (InterruptedException e) {
                // No es fatal
            }
        }
        if (encoder != null) {
            try {
                encoder.stop();
            } catch (Exception e) {
                // No es fatal
            }
            encoder.release();
            encoder = null;
        }
        if (recorder != null) {
            recorder.release();
            recorder = null;
        }
        if (audioPolicy != null) {
            try {
                Method unregister = AudioManager.class.getMethod(
                        "unregisterAudioPolicy", Class.forName("android.media.audiopolicy.AudioPolicy"));
                unregister.invoke(getAudioManager(), audioPolicy);
            } catch (Exception e) {
                // No es fatal (la política muere con el proceso)
            }
            audioPolicy = null;
        }
    }

    private void sendAudioPacket(ByteBuffer buf, MediaCodec.BufferInfo info) throws IOException {
        if (!running) return;
        if ((info.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0) {
            // Opus no tiene config que mandar (el header va en el stream).
            return;
        }
        byte[] data = new byte[info.size];
        buf.position(info.offset);
        buf.get(data);
        // El encoder reescribe los PTS: se regeneran con el reloj de pared.
        long nowUs = System.nanoTime() / 1000;
        if (startTimeUs == 0) startTimeUs = nowUs;
        long pts = nowUs - startTimeUs;
        byte[] body = new byte[8 + data.length];
        for (int i = 0; i < 8; i++) body[i] = (byte) (pts >>> (56 - 8 * i));
        System.arraycopy(data, 0, body, 8, data.length);
        Protocol.writeFrame(out, Protocol.TYPE_AUDIO, body);
    }

    private void sendError(int code, String msg) throws IOException {
        byte[] m = msg.getBytes("UTF-8");
        byte[] body = new byte[1 + m.length];
        body[0] = (byte) code;
        System.arraycopy(m, 0, body, 1, m.length);
        Protocol.writeFrame(out, Protocol.TYPE_ERROR, body);
    }

    private AudioManager getAudioManager() {
        return (AudioManager) FakeContext.get().getSystemService(android.content.Context.AUDIO_SERVICE);
    }

    /** Crea el AudioRecord que captura la mezcla de salida (vía AudioPolicy). */
    @SuppressWarnings({"unchecked", "rawtypes"})
    private AudioRecord createAudioRecord(boolean keepPlayingOnDevice) throws IOException {
        try {
            Class<?> ruleClass = Class.forName("android.media.audiopolicy.AudioMixingRule");
            Class<?> ruleBuilderClass = Class.forName("android.media.audiopolicy.AudioMixingRule$Builder");
            Object ruleBuilder = ruleBuilderClass.getConstructor().newInstance();
            int mixRolePlayers = ruleClass.getField("MIX_ROLE_PLAYERS").getInt(null);
            ruleBuilderClass.getMethod("setTargetMixRole", int.class)
                    .invoke(ruleBuilder, mixRolePlayers);
            int[] usages = {
                    AudioAttributes.USAGE_ALARM,
                    AudioAttributes.USAGE_ASSISTANCE_ACCESSIBILITY,
                    AudioAttributes.USAGE_ASSISTANCE_NAVIGATION_GUIDANCE,
                    AudioAttributes.USAGE_ASSISTANCE_SONIFICATION,
                    AudioAttributes.USAGE_ASSISTANT,
                    AudioAttributes.USAGE_GAME,
                    AudioAttributes.USAGE_MEDIA,
                    AudioAttributes.USAGE_NOTIFICATION,
                    AudioAttributes.USAGE_NOTIFICATION_EVENT,
                    AudioAttributes.USAGE_NOTIFICATION_RINGTONE,
                    AudioAttributes.USAGE_UNKNOWN,
                    AudioAttributes.USAGE_VOICE_COMMUNICATION,
                    AudioAttributes.USAGE_VOICE_COMMUNICATION_SIGNALLING,
            };
            int matchUsage = ruleClass.getField("RULE_MATCH_ATTRIBUTE_USAGE").getInt(null);
            Method addMixRule = ruleBuilderClass.getMethod("addMixRule", int.class, Object.class);
            for (int usage : usages) {
                AudioAttributes attrs = new AudioAttributes.Builder().setUsage(usage).build();
                addMixRule.invoke(ruleBuilder, matchUsage, attrs);
            }
            ruleBuilderClass.getMethod("voiceCommunicationCaptureAllowed", boolean.class)
                    .invoke(ruleBuilder, true);
            Object rule = ruleBuilderClass.getMethod("build").invoke(ruleBuilder);

            Class<?> mixClass = Class.forName("android.media.audiopolicy.AudioMix");
            Class<?> mixBuilderClass = Class.forName("android.media.audiopolicy.AudioMix$Builder");
            Object mixBuilder = mixBuilderClass.getConstructor(ruleClass).newInstance(rule);
            AudioFormat format = new AudioFormat.Builder()
                    .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                    .setSampleRate(SAMPLE_RATE)
                    .setChannelMask(AudioFormat.CHANNEL_IN_STEREO)
                    .build();
            mixBuilderClass.getMethod("setFormat", AudioFormat.class).invoke(mixBuilder, format);
            String routeFlagName = keepPlayingOnDevice
                    ? "ROUTE_FLAG_LOOP_BACK_RENDER" : "ROUTE_FLAG_LOOP_BACK";
            int routeFlags = mixClass.getField(routeFlagName).getInt(null);
            mixBuilderClass.getMethod("setRouteFlags", int.class).invoke(mixBuilder, routeFlags);
            Object mix = mixBuilderClass.getMethod("build").invoke(mixBuilder);

            Class<?> policyClass = Class.forName("android.media.audiopolicy.AudioPolicy");
            Class<?> policyBuilderClass = Class.forName("android.media.audiopolicy.AudioPolicy$Builder");
            Object policyBuilder = policyBuilderClass.getConstructor(android.content.Context.class)
                    .newInstance(FakeContext.get());
            policyBuilderClass.getMethod("addMix", mixClass).invoke(policyBuilder, mix);
            audioPolicy = policyBuilderClass.getMethod("build").invoke(policyBuilder);

            Method register = AudioManager.class.getDeclaredMethod(
                    "registerAudioPolicyStatic", policyClass);
            register.setAccessible(true);
            int result = (int) register.invoke(null, audioPolicy);
            if (result != 0) {
                throw new IOException("registerAudioPolicy devolvió " + result);
            }

            Method createSink = policyClass.getMethod("createAudioRecordSink", mixClass);
            return (AudioRecord) createSink.invoke(audioPolicy, mix);
        } catch (IOException e) {
            throw e;
        } catch (Exception e) {
            throw new IOException("No se pudo capturar el audio: " + e, e);
        }
    }
}
