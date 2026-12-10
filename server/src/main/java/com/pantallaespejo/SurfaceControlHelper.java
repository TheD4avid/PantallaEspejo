package com.pantallaespejo;

import android.graphics.Rect;
import android.os.IBinder;
import android.view.Surface;

import java.lang.reflect.Method;

/**
 * Plan B para la captura: SurfaceControl (API oculta, vía reflexión).
 *
 * Crea una pantalla nueva con `createDisplay`, le asigna el Surface del
 * encoder y proyecta en ella la pantalla real (con su tamaño y layerStack).
 * Se usa solo si DisplayHelper.createVirtualDisplay falla.
 */
public final class SurfaceControlHelper {

    private static final Class<?> CLASS;

    static {
        try {
            CLASS = Class.forName("android.view.SurfaceControl");
        } catch (ClassNotFoundException e) {
            throw new AssertionError(e);
        }
    }

    private SurfaceControlHelper() {}

    public static void openTransaction() throws Exception {
        CLASS.getMethod("openTransaction").invoke(null);
    }

    public static void closeTransaction() throws Exception {
        CLASS.getMethod("closeTransaction").invoke(null);
    }

    public static void setDisplayProjection(IBinder displayToken, int orientation,
                                            Rect layerStackRect, Rect displayRect) throws Exception {
        CLASS.getMethod("setDisplayProjection", IBinder.class, int.class, Rect.class, Rect.class)
                .invoke(null, displayToken, orientation, layerStackRect, displayRect);
    }

    public static void setDisplayLayerStack(IBinder displayToken, int layerStack) throws Exception {
        CLASS.getMethod("setDisplayLayerStack", IBinder.class, int.class)
                .invoke(null, displayToken, layerStack);
    }

    public static void setDisplaySurface(IBinder displayToken, Surface surface) throws Exception {
        CLASS.getMethod("setDisplaySurface", IBinder.class, Surface.class)
                .invoke(null, displayToken, surface);
    }

    /* Modos de energía de la pantalla (M6: apagar la pantalla del
     * teléfono mientras se espeja). */
    public static final int POWER_MODE_OFF = 0;
    public static final int POWER_MODE_NORMAL = 2;

    public static IBinder getBuiltInDisplay() throws Exception {
        return (IBinder) CLASS.getMethod("getBuiltInDisplay").invoke(null);
    }

    public static boolean setDisplayPowerMode(IBinder displayToken, int mode) {
        try {
            Method m = CLASS.getMethod("setDisplayPowerMode", IBinder.class, int.class);
            Object r = m.invoke(null, displayToken, mode);
            return r instanceof Boolean ? (Boolean) r : true;
        } catch (Exception e) {
            System.out.println("Pantalla Espejo server: no se pudo cambiar la energía de la pantalla: " + e);
            return false;
        }
    }

    public static IBinder createDisplay(String name, boolean secure) throws Exception {
        return (IBinder) CLASS.getMethod("createDisplay", String.class, boolean.class)
                .invoke(null, name, secure);
    }

    public static void destroyDisplay(IBinder displayToken) throws Exception {
        CLASS.getMethod("destroyDisplay", IBinder.class).invoke(null, displayToken);
    }

    /** Crea la pantalla espejo y le conecta el Surface, en una transacción. */
    public static IBinder createMirrorDisplay(String name, Surface surface,
                                              int deviceWidth, int deviceHeight,
                                              int videoWidth, int videoHeight,
                                              int layerStack) throws Exception {
        IBinder display = createDisplay(name, false);
        openTransaction();
        try {
            setDisplaySurface(display, surface);
            setDisplayProjection(display, 0,
                    new Rect(0, 0, deviceWidth, deviceHeight),
                    new Rect(0, 0, videoWidth, videoHeight));
            setDisplayLayerStack(display, layerStack);
        } finally {
            closeTransaction();
        }
        return display;
    }
}
