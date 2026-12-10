package com.pantallaespejo;

import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.IOException;

/**
 * Protocolo v1 (ver docs/PROTOCOLO.md).
 * Trama: tipo (1 byte) + longitud (4 bytes big-endian) + cuerpo.
 */
public final class Protocol {
    public static final byte TYPE_CONFIG = 0x01;
    public static final byte TYPE_VIDEO = 0x02;
    public static final byte TYPE_AUDIO = 0x03;
    public static final byte TYPE_CONTROL = 0x04;
    public static final byte TYPE_INFO = 0x05;
    public static final byte TYPE_PING = 0x06;
    public static final byte TYPE_PONG = 0x06; // mismo tipo, se distingue por dirección
    public static final byte TYPE_ERROR = 0x07;

    public static final int CODEC_H264 = 1;
    public static final int CODEC_H265 = 2;

    public static final int AUDIO_NONE = 0;
    public static final int AUDIO_MIRROR = 1;
    public static final int AUDIO_DUP = 2;

    public static final int AUDIO_OPUS = 1;
    public static final int AUDIO_AAC = 2;

    public static final int ERR_NO_PROJECTION = 1;
    public static final int ERR_CODEC_UNSUPPORTED = 2;
    public static final int ERR_AUDIO_UNAVAILABLE = 3;
    public static final int ERR_INTERNAL = 4;

    public static final int MAX_FRAME = 16 * 1024 * 1024;

    private Protocol() {}

    /** Lee una trama completa. Devuelve null si el socket se cerró. */
    public static Frame readFrame(DataInputStream in) throws IOException {
        int type = in.read();
        if (type < 0) return null;
        int len = in.readInt();
        if (len < 0 || len > MAX_FRAME) throw new IOException("longitud de trama inválida: " + len);
        byte[] body = new byte[len];
        in.readFully(body);
        return new Frame((byte) type, body);
    }

    public static void writeFrame(DataOutputStream out, byte type, byte[] body) throws IOException {
        synchronized (out) {
            out.writeByte(type);
            out.writeInt(body.length);
            out.write(body);
            out.flush();
        }
    }

    public static final class Frame {
        public final byte type;
        public final byte[] body;
        public Frame(byte type, byte[] body) {
            this.type = type;
            this.body = body;
        }
    }
}
