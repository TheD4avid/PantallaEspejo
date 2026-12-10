package com.pantallaespejo;

import android.hardware.display.VirtualDisplay;
import android.view.Surface;

import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;

/**
 * Acceso a la pantalla del teléfono sin UI.
 *
 * El servidor corre como usuario `shell` (vía app_process desde adb), que
 * tiene permiso para crear pantallas virtuales. Se usa la clase oculta
 * `android.hardware.display.DisplayManagerGlobal` (vía reflexión):
 *  - getDisplayInfo(displayId): tamaño real, rotación, layerStack, dpi.
 *  - createVirtualDisplay(...): espejo de la pantalla principal en un
 *    Surface (que alimenta el encoder de vídeo).
 *  - registerDisplayListener: avisa cuando cambia la rotación o el tamaño.
 *
 * Si createVirtualDisplay falla, se usa el plan B (SurfaceControlHelper).
 */
public final class DisplayHelper {

    public static final class Info {
        public int width;      // ancho lógico (ya tiene en cuenta la rotación)
        public int height;     // alto lógico
        public int rotation;   // 0..3 (0°, 90°, 180°, 270°)
        public int layerStack;
        public int densityDpi;

        @Override
        public String toString() {
            return width + "x" + height + " rot=" + rotation
                    + " layerStack=" + layerStack + " dpi=" + densityDpi;
        }
    }

    public interface Listener {
        void onDisplayChanged();
    }

    private final Object manager; // DisplayManagerGlobal
    private Method getDisplayInfoMethod;
    private Method createVirtualDisplayMethod;

    private DisplayHelper(Object manager) {
        this.manager = manager;
    }

    public static DisplayHelper create() throws Exception {
        Class<?> clazz = Class.forName("android.hardware.display.DisplayManagerGlobal");
        Method getInstance = clazz.getDeclaredMethod("getInstance");
        Object dmg = getInstance.invoke(null);
        return new DisplayHelper(dmg);
    }

    public Info getDisplayInfo(int displayId) throws Exception {
        if (getDisplayInfoMethod == null) {
            getDisplayInfoMethod = manager.getClass().getMethod("getDisplayInfo", int.class);
        }
        Object di = getDisplayInfoMethod.invoke(manager, displayId);
        if (di == null) throw new IllegalStateException("getDisplayInfo devolvió null");
        Class<?> cls = di.getClass();
        Info info = new Info();
        info.width = getIntField(cls, di, "logicalWidth");
        info.height = getIntField(cls, di, "logicalHeight");
        info.rotation = getIntField(cls, di, "rotation");
        info.layerStack = getIntField(cls, di, "layerStack");
        info.densityDpi = getIntField(cls, di, "logicalDensityDpi");
        return info;
    }

    /** Espejo de la pantalla `displayId` en `surface`, al tamaño dado. */
    public VirtualDisplay createVirtualDisplay(String name, int width, int height,
                                               int displayId, Surface surface) throws Exception {
        if (createVirtualDisplayMethod == null) {
            createVirtualDisplayMethod = android.hardware.display.DisplayManager.class
                    .getMethod("createVirtualDisplay", String.class, int.class, int.class,
                            int.class, Surface.class);
        }
        return (VirtualDisplay) createVirtualDisplayMethod.invoke(null, name, width, height,
                displayId, surface);
    }

    /** Registra un listener de cambios de pantalla (rotación/tamaño). */
    public Object registerDisplayListener(final Listener listener) {
        try {
            Class<?> listenerClass = Class.forName("android.hardware.display.DisplayManager$DisplayListener");
            Object proxy = Proxy.newProxyInstance(
                    ClassLoader.getSystemClassLoader(),
                    new Class<?>[] {listenerClass},
                    (proxy1, method, args) -> {
                        if ("onDisplayChanged".equals(method.getName())) {
                            listener.onDisplayChanged();
                        }
                        if ("toString".equals(method.getName())) return "PantallaEspejoListener";
                        return null;
                    });
            // Hay varias firmas según la versión de Android; se prueban en orden.
            try {
                manager.getClass().getMethod("registerDisplayListener", listenerClass,
                        android.os.Handler.class, long.class, String.class)
                        .invoke(manager, proxy, null, 1L << 2, "com.pantallaespejo");
            } catch (NoSuchMethodException e1) {
                try {
                    manager.getClass().getMethod("registerDisplayListener", listenerClass,
                            android.os.Handler.class, long.class)
                            .invoke(manager, proxy, null, 1L << 2);
                } catch (NoSuchMethodException e2) {
                    manager.getClass().getMethod("registerDisplayListener", listenerClass,
                            android.os.Handler.class)
                            .invoke(manager, proxy, null);
                }
            }
            return proxy;
        } catch (Exception e) {
            System.out.println("Pantalla Espejo: no se pudo registrar el listener de pantalla: " + e);
            return null;
        }
    }

    public void unregisterDisplayListener(Object proxy) {
        if (proxy == null) return;
        try {
            Class<?> listenerClass = Class.forName("android.hardware.display.DisplayManager$DisplayListener");
            manager.getClass().getMethod("unregisterDisplayListener", listenerClass)
                    .invoke(manager, proxy);
        } catch (Exception e) {
            // No es fatal
        }
    }

    private static int getIntField(Class<?> cls, Object obj, String name) throws Exception {
        Field f = cls.getDeclaredField(name);
        f.setAccessible(true);
        return f.getInt(obj);
    }
}
