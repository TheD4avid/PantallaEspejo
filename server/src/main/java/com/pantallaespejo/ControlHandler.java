package com.pantallaespejo;

import android.os.SystemClock;
import android.view.InputDevice;
import android.view.InputEvent;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.MotionEvent;

import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;

/**
 * Control (M5): inyección de toques, teclas, texto y scroll.
 *
 * El servidor corre como `shell`, que tiene permiso para inyectar eventos
 * con `android.hardware.input.InputManager.injectInputEvent` (API oculta,
 * vía reflexión). Si el teléfono no tiene activada la "Depuración USB
 * (ajustes de seguridad)", la inyección falla con SecurityException.
 *
 * Coordenadas: el cliente manda x/y normalizados 0..65535 (relativos al
 * tamaño del vídeo, que tiene el mismo aspecto que la pantalla real);
 * aquí se escalan a píxeles reales con setDisplaySize().
 */
public final class ControlHandler {

    public static final int ACTION_TOUCH_DOWN = 1;
    public static final int ACTION_TOUCH_UP = 2;
    public static final int ACTION_TOUCH_MOVE = 3;
    public static final int ACTION_KEY = 4;
    public static final int ACTION_TEXT = 5;
    public static final int ACTION_SCROLL = 6;
    public static final int ACTION_BUTTON = 7;

    public static final int BUTTON_BACK = 1;
    public static final int BUTTON_HOME = 2;
    public static final int BUTTON_RECENTS = 3;

    private final Object inputManager; // android.hardware.input.InputManager
    private final Method injectMethod;

    private int displayWidth;
    private int displayHeight;

    private long touchDownTime;
    private boolean touching;

    public ControlHandler() throws Exception {
        Object manager = FakeContext.get().getSystemService(android.content.Context.INPUT_SERVICE);
        if (manager == null) throw new IllegalStateException("sin InputManager");
        this.inputManager = manager;
        this.injectMethod = manager.getClass().getMethod("injectInputEvent",
                InputEvent.class, int.class);
    }

    /** Tamaño real de la pantalla (lo fija VideoEncoder al arrancar). */
    public void setDisplaySize(int width, int height) {
        this.displayWidth = width;
        this.displayHeight = height;
    }

    public void handle(byte[] body) {
        if (body == null || body.length < 1) return;
        int action = body[0] & 0xFF;
        try {
            switch (action) {
                case ACTION_TOUCH_DOWN:
                case ACTION_TOUCH_UP:
                case ACTION_TOUCH_MOVE:
                    if (body.length < 5) return;
                    int nx = ((body[1] & 0xFF) << 8) | (body[2] & 0xFF);
                    int ny = ((body[3] & 0xFF) << 8) | (body[4] & 0xFF);
                    touch(nx, ny, action);
                    break;
                case ACTION_KEY:
                    if (body.length < 6) return;
                    key(body[5] & 0xFF);
                    break;
                case ACTION_TEXT:
                    if (body.length < 6) return;
                    String text = new String(body, 5, body.length - 5, StandardCharsets.UTF_8);
                    text(text);
                    break;
                case ACTION_SCROLL:
                    if (body.length < 9) return;
                    int dx = (short) (((body[5] & 0xFF) << 8) | (body[6] & 0xFF));
                    int dy = (short) (((body[7] & 0xFF) << 8) | (body[8] & 0xFF));
                    scroll(dx, dy);
                    break;
                case ACTION_BUTTON:
                    if (body.length < 6) return;
                    button(body[5] & 0xFF);
                    break;
                default:
                    break;
            }
        } catch (Exception e) {
            System.out.println("Pantalla Espejo server: error de control: " + e);
        }
    }

    private boolean inject(InputEvent event) {
        try {
            return (boolean) injectMethod.invoke(inputManager, event, 0); // ASYNC
        } catch (Exception e) {
            Throwable cause = e.getCause() != null ? e.getCause() : e;
            System.out.println("Pantalla Espejo server: no se pudo inyectar: " + cause);
            return false;
        }
    }

    /* setDisplayId es API oculta en android.jar: se llama por reflexión. */
    private static Method setDisplayIdMethod;

    private static void setDisplayId(InputEvent event, int id) {
        try {
            if (setDisplayIdMethod == null) {
                setDisplayIdMethod = InputEvent.class.getMethod("setDisplayId", int.class);
            }
            setDisplayIdMethod.invoke(event, id);
        } catch (Exception e) {
            // Sin displayId el evento va a la pantalla por defecto (0) igual.
        }
    }

    private void touch(int nx, int ny, int action) {
        if (displayWidth <= 0 || displayHeight <= 0) return;
        float x = (float) nx * displayWidth / 65535f;
        float y = (float) ny * displayHeight / 65535f;
        long now = SystemClock.uptimeMillis();
        int motionAction;
        if (action == ACTION_TOUCH_DOWN) {
            touchDownTime = now;
            touching = true;
            motionAction = MotionEvent.ACTION_DOWN;
        } else if (action == ACTION_TOUCH_UP) {
            touching = false;
            motionAction = MotionEvent.ACTION_UP;
        } else {
            if (!touching) return;
            motionAction = MotionEvent.ACTION_MOVE;
        }
        MotionEvent.PointerProperties props = new MotionEvent.PointerProperties();
        props.id = 0;
        props.toolType = MotionEvent.TOOL_TYPE_FINGER;
        MotionEvent.PointerCoords coords = new MotionEvent.PointerCoords();
        coords.x = x;
        coords.y = y;
        coords.pressure = 1;
        coords.size = 1;
        MotionEvent event = MotionEvent.obtain(touchDownTime, now, motionAction, 1,
                new MotionEvent.PointerProperties[] {props},
                new MotionEvent.PointerCoords[] {coords},
                0, 0, 1, 1, 0, 0, InputDevice.SOURCE_TOUCHSCREEN, 0);
        setDisplayId(event, 0);
        inject(event);
        event.recycle();
    }

    private void key(int keyCode) {
        long now = SystemClock.uptimeMillis();
        KeyEvent down = new KeyEvent(now, now, KeyEvent.ACTION_DOWN, keyCode, 0,
                0, 0, 0, 0, InputDevice.SOURCE_KEYBOARD);
        setDisplayId(down, 0);
        inject(down);
        KeyEvent up = new KeyEvent(now, now, KeyEvent.ACTION_UP, keyCode, 0,
                0, 0, 0, 0, InputDevice.SOURCE_KEYBOARD);
        setDisplayId(up, 0);
        inject(up);
    }

    private void text(String text) {
        KeyCharacterMap map = KeyCharacterMap.load(KeyCharacterMap.VIRTUAL_KEYBOARD);
        KeyEvent[] events = map.getEvents(text.toCharArray());
        if (events == null) return;
        for (KeyEvent event : events) {
            setDisplayId(event, 0);
            inject(event);
        }
    }

    private void scroll(int dx, int dy) {
        if (displayWidth <= 0 || displayHeight <= 0) return;
        long now = SystemClock.uptimeMillis();
        if (!touching) {
            touchDownTime = now;
        }
        MotionEvent.PointerProperties props = new MotionEvent.PointerProperties();
        props.id = 0;
        props.toolType = MotionEvent.TOOL_TYPE_FINGER;
        MotionEvent.PointerCoords coords = new MotionEvent.PointerCoords();
        coords.x = displayWidth / 2f;
        coords.y = displayHeight / 2f;
        coords.setAxisValue(MotionEvent.AXIS_HSCROLL, dx);
        coords.setAxisValue(MotionEvent.AXIS_VSCROLL, dy);
        MotionEvent event = MotionEvent.obtain(touchDownTime, now, MotionEvent.ACTION_SCROLL, 1,
                new MotionEvent.PointerProperties[] {props},
                new MotionEvent.PointerCoords[] {coords},
                0, 0, 1, 1, 0, 0, InputDevice.SOURCE_TOUCHSCREEN, 0);
        setDisplayId(event, 0);
        inject(event);
        event.recycle();
    }

    private void button(int button) {
        int keyCode;
        if (button == BUTTON_BACK) {
            keyCode = KeyEvent.KEYCODE_BACK;
        } else if (button == BUTTON_HOME) {
            keyCode = KeyEvent.KEYCODE_HOME;
        } else if (button == BUTTON_RECENTS) {
            keyCode = KeyEvent.KEYCODE_APP_SWITCH;
        } else {
            return;
        }
        key(keyCode);
    }
}
