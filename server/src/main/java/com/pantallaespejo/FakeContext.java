package com.pantallaespejo;

import android.content.AttributionSource;
import android.content.Context;
import android.content.ContextWrapper;
import android.os.Process;

import java.lang.reflect.Method;

/**
 * Contexto mínimo para el servidor.
 *
 * El servidor corre con app_process como usuario `shell`, sin una app
 * real, así que no tiene Context. Algunas APIs (AudioPolicy) piden uno:
 * se usa el contexto del sistema (ActivityThread) con el nombre de
 * paquete de shell ("com.android.shell") y el UID de shell.
 */
public final class FakeContext extends ContextWrapper {

    public static final String PACKAGE_NAME = "com.android.shell";

    private static final FakeContext INSTANCE = new FakeContext();

    public static FakeContext get() {
        return INSTANCE;
    }

    private FakeContext() {
        super(getSystemContext());
    }

    private static Context getSystemContext() {
        try {
            Class<?> atClass = Class.forName("android.app.ActivityThread");
            Object thread = atClass.getMethod("currentActivityThread").invoke(null);
            Method getSystemContext = atClass.getMethod("getSystemContext");
            return (Context) getSystemContext.invoke(thread);
        } catch (Exception e) {
            throw new AssertionError("No se pudo obtener el contexto del sistema", e);
        }
    }

    @Override
    public String getPackageName() {
        return PACKAGE_NAME;
    }

    @Override
    public String getOpPackageName() {
        return PACKAGE_NAME;
    }

    @Override
    public AttributionSource getAttributionSource() {
        AttributionSource.Builder builder = new AttributionSource.Builder(Process.SHELL_UID);
        builder.setPackageName(PACKAGE_NAME);
        return builder.build();
    }

    @Override
    public Context getApplicationContext() {
        return this;
    }
}
