package com.pantallaespejo;

import android.os.Build;

import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.net.ServerSocket;
import java.net.Socket;

/**
 * Servidor Pantalla Espejo 2.0 (teléfono).
 *
 * Se arranca desde la PC con:
 *   CLASSPATH=/data/local/tmp/pantalla-espejo-server.jar app_process /
 *   com.pantallaespejo.Server
 *
 * Abre un socket local (localabstract:pantalla-espejo) y espera un cliente.
 * El cliente manda CONFIG, el servidor arranca la captura y empieza a
 * mandar VIDEO/AUDIO; el cliente manda CONTROL.
 *
 * Nota: el servidor corre como usuario `shell` (vía app_process desde adb),
 * así que crea la pantalla virtual con DisplayManager/SurfaceControl,
 * sin MediaProjection ni permiso del usuario. Ver VideoEncoder.
 */
public final class Server {

    private static final String SOCKET_NAME = "pantalla-espejo";

    public static void main(String[] args) {
        try {
            new Server().run();
        } catch (Exception e) {
            e.printStackTrace();
            System.exit(1);
        }
    }

    private void run() throws Exception {
        // Socket local abstracto: lo crea el servidor y la PC se conecta
        // vía `adb forward` (en la 2.0 lo hace el cliente ADB en proceso).
        android.net.LocalServerSocket serverSocket =
                new android.net.LocalServerSocket(SOCKET_NAME);
        System.out.println("Pantalla Espejo server: esperando cliente en " + SOCKET_NAME);

        android.net.LocalSocket socket = serverSocket.accept();
        System.out.println("Pantalla Espejo server: cliente conectado");
        handle(socket);
    }

    private void handle(android.net.LocalSocket socket) throws Exception {
        DataInputStream in = new DataInputStream(socket.getInputStream());
        DataOutputStream out = new DataOutputStream(socket.getOutputStream());

        // Primer mensaje: CONFIG
        Protocol.Frame first = Protocol.readFrame(in);
        if (first == null || first.type != Protocol.TYPE_CONFIG) {
            throw new IOException("se esperaba CONFIG como primer mensaje");
        }
        Config cfg = Config.parse(first.body);
        System.out.println("Pantalla Espejo server: config " + cfg);

        // M3: captura de vídeo. M4: audio. M5: control.
        ControlHandler control = new ControlHandler();
        VideoEncoder video = new VideoEncoder(cfg, out, control);
        AudioCapture audio = null;
        if (cfg.audioMode != Protocol.AUDIO_NONE) {
            audio = new AudioCapture(cfg, out);
        }

        // Hilo de lectura: CONTROL y PING del cliente
        Thread reader = new Thread(() -> {
            try {
                for (;;) {
                    Protocol.Frame f = Protocol.readFrame(in);
                    if (f == null) break;
                    if (f.type == Protocol.TYPE_CONTROL) {
                        control.handle(f.body);
                    } else if (f.type == Protocol.TYPE_PING) {
                        Protocol.writeFrame(out, Protocol.TYPE_PONG, new byte[0]);
                    }
                }
            } catch (IOException e) {
                System.out.println("Pantalla Espejo server: cliente desconectado");
            }
        }, "control-reader");
        reader.setDaemon(true);
        reader.start();

        // INFO inicial (marca/modelo/resolución) y arranque de la captura
        video.sendInfo();
        video.start();
        if (audio != null) audio.start();

        // M6: mantener despierto y apagar la pantalla (si se pidió)
        android.os.PowerManager.WakeLock wakeLock = null;
        boolean screenOff = false;
        try {
            if (cfg.stayAwake) {
                android.os.PowerManager pm = (android.os.PowerManager)
                        FakeContext.get().getSystemService(android.content.Context.POWER_SERVICE);
                wakeLock = pm.newWakeLock(
                        android.os.PowerManager.SCREEN_BRIGHT_WAKE_LOCK
                                | android.os.PowerManager.ACQUIRE_CAUSES_WAKEUP,
                        "PantallaEspejo:stay-awake");
                wakeLock.acquire();
            }
            if (cfg.screenOff) {
                android.os.IBinder token = SurfaceControlHelper.getBuiltInDisplay();
                screenOff = SurfaceControlHelper.setDisplayPowerMode(
                        token, SurfaceControlHelper.POWER_MODE_OFF);
            }
        } catch (Exception e) {
            System.out.println("Pantalla Espejo server: no se pudo aplicar pantalla/energía: " + e);
        }

        // El hilo principal espera a que se cierre la sesión
        reader.join();
        video.stop();
        if (audio != null) audio.stop();
        // Restaurar la pantalla y soltar el bloqueo al salir
        if (screenOff) {
            try {
                android.os.IBinder token = SurfaceControlHelper.getBuiltInDisplay();
                SurfaceControlHelper.setDisplayPowerMode(
                        token, SurfaceControlHelper.POWER_MODE_NORMAL);
            } catch (Exception e) {
                // La pantalla vuelve sola al salir el proceso
            }
        }
        if (wakeLock != null) wakeLock.release();
        socket.close();
    }

    /** Configuración que manda el cliente (mensaje CONFIG). */
    public static final class Config {
        public int maxSize;      // lado largo máximo (2400 = 1080p)
        public int maxFps;       // 60 o 30
        public int codec;        // 1 = H.264, 2 = H.265
        public int bitrate;      // bits/s
        public int audioMode;    // 0/1/2
        public int audioCodec;   // 1 = Opus, 2 = AAC
        public boolean screenOff;  // byte 10, bit 0
        public boolean stayAwake;  // byte 10, bit 1

        public static Config parse(byte[] b) {
            Config c = new Config();
            c.maxSize = ((b[0] & 0xFF) << 8) | (b[1] & 0xFF);
            c.maxFps = b[2] & 0xFF;
            c.codec = b[3] & 0xFF;
            c.bitrate = ((b[4] & 0xFF) << 24) | ((b[5] & 0xFF) << 16)
                    | ((b[6] & 0xFF) << 8) | (b[7] & 0xFF);
            c.audioMode = b[8] & 0xFF;
            c.audioCodec = b[9] & 0xFF;
            if (b.length >= 11) {
                int flags = b[10] & 0xFF;
                c.screenOff = (flags & 1) != 0;
                c.stayAwake = (flags & 2) != 0;
            }
            return c;
        }

        @Override
        public String toString() {
            return "maxSize=" + maxSize + " fps=" + maxFps + " codec=" + codec
                    + " bitrate=" + bitrate + " audio=" + audioMode + "/" + audioCodec;
        }
    }
}
