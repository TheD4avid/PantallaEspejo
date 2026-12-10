/*
 * PantallaEspejo-SFX.c
 *
 * Self-extracting stub para Pantalla Espejo 2.0 (motor propio).
 *
 * The single-file "Pantalla Espejo.exe" is built as:
 *   [this stub] + [Pantalla-Espejo-win64.zip] + [footer]
 * where the footer is: uint64 payload size (little endian) + "F6PROZIP".
 * (See launcher/build_sfx.py, which appends the ZIP and the footer.)
 *
 * On double-click the stub:
 *   1. Reads its own file, finds the appended ZIP by the footer.
 *   2. Writes it to a fresh folder per run under
 *      %TEMP%\Pantalla Espejo\<pid>\  (a fixed folder would clash
 *      with files still locked by the adb server of a previous run,
 *      which is what made Expand-Archive fail with PermissionDenied).
 *   3. Extracts it with PowerShell Expand-Archive (built into Windows).
 *   4. Runs "Pantalla Espejo\PantallaEspejo-config.exe" from there
 *      (el configurador, que arranca el cliente 2.0) y espera a que
 *      termine.
 *
 * This is a GUI-subsystem program: it shows NO console window, and
 * everything it starts (PowerShell, the launcher) runs with
 * CREATE_NO_WINDOW, so the only window you see is the mirror itself.
 * Errors are reported with a message box.
 *
 * Compile (MinGW-w64 / llvm-mingw):
 *   x86_64-w64-mingw32-windres launcher/app.rc -O coff -o launcher/app.res
 *   x86_64-w64-mingw32-gcc -O2 -s -mwindows -o PantallaEspejo-SFX.exe PantallaEspejo-SFX.c launcher/app.res
 *
 * El stub lleva el mismo recurso (app.res) que la app: sin el, el .exe
 * unico mostraria en el Explorador el icono generico de Windows en vez
 * del logo de Pantalla Espejo.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <windows.h>

#define MAGIC "F6PROZIP"
#define MAGIC_LEN 8
#define TITLE "Pantalla Espejo"

static void debug_log(const char *fmt, ...) {
    char path[MAX_PATH];
    char buf[1024];
    va_list ap;
    HANDLE h;
    DWORD written = 0;
    if (GetTempPathA(sizeof(path), path) == 0) return;
    if (strlen(path) + 64 >= sizeof(path)) return;
    strcat(path, "Pantalla Espejo-debug.log");
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    h = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    WriteFile(h, buf, (DWORD) strlen(buf), &written, NULL);
    WriteFile(h, "\r\n", 2, &written, NULL);
    CloseHandle(h);
}

static void fail(const char *msg) {
    debug_log("FALLO: %s", msg);
    MessageBoxA(NULL, msg, TITLE, MB_OK | MB_ICONERROR);
    exit(1);
}

/* Best-effort recursive delete of a folder tree. Failures are ignored:
   the adb server of a previous run may still hold adb.exe open. */
static void delete_tree(const char *dir) {
    char pattern[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE h;

    if (snprintf(pattern, sizeof(pattern), "%s\\*", dir) < 0) {
        return;
    }
    h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        RemoveDirectoryA(dir);
        return;
    }
    do {
        char path[MAX_PATH];
        if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) {
            continue;
        }
        if (snprintf(path, sizeof(path), "%s\\%s", dir, fd.cFileName) < 0) {
            continue;
        }
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            delete_tree(path);
        } else {
            DeleteFileA(path);
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    RemoveDirectoryA(dir);
}

/* Remove leftover run folders from earlier sessions (best effort). */
static void cleanup_old_runs(const char *base_dir, DWORD current_pid) {
    char pattern[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE h;

    if (snprintf(pattern, sizeof(pattern), "%s\\*", base_dir) < 0) {
        return;
    }
    h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        return;
    }
    do {
        char path[MAX_PATH];
        if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) {
            continue;
        }
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            continue;
        }
        if ((DWORD) atoi(fd.cFileName) == current_pid) {
            continue;
        }
        if (snprintf(path, sizeof(path), "%s\\%s", base_dir, fd.cFileName) < 0) {
            continue;
        }
        delete_tree(path);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

static int run_hidden(const char *cmdline) {
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    DWORD code = 0;

    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    /* No console window for anything this stub starts. */
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    memset(&pi, 0, sizeof(pi));

    if (!CreateProcessA(NULL, (char *) cmdline, NULL, NULL, TRUE, CREATE_NO_WINDOW,
                        NULL, NULL, &si, &pi)) {
        return -1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int) code;
}

/* Like run_hidden, but the child is a windowed app (the configurator) that
   must be VISIBLE. A hidden wShowWindow would reach the child's WinMain
   as nCmdShow=SW_HIDE, and ShowWindow(hwnd, nCmdShow) would hide its
   window even though the process is running. CREATE_NO_WINDOW still
   applies, so no console window appears. */
static int run_shown(const char *cmdline) {
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    DWORD code = 0;

    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWNORMAL;
    memset(&pi, 0, sizeof(pi));

    if (!CreateProcessA(NULL, (char *) cmdline, NULL, NULL, TRUE, CREATE_NO_WINDOW,
                        NULL, NULL, &si, &pi)) {
        return -1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int) code;
}

int main(void) {
    char exe_path[MAX_PATH];
    char temp_path[MAX_PATH];
    char base_dir[MAX_PATH];
    char work_dir[MAX_PATH];
    char zip_path[MAX_PATH];
    char extract_dir[MAX_PATH];
    char launcher_path[MAX_PATH];
    char cmdline[4096];
    char detail[1024];
    HANDLE h;
    LARGE_INTEGER file_size;
    unsigned char footer[16];
    unsigned long long payload_size = 0;
    DWORD read = 0;
    DWORD pid;
    int i;

    pid = GetCurrentProcessId();
    debug_log("SFX: inicio, pid=%lu", (unsigned long) pid);

    if (GetModuleFileNameA(NULL, exe_path, sizeof(exe_path)) == 0) {
        fail("No pude saber donde esta este .exe.");
    }

    h = CreateFileA(exe_path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        fail("No pude abrir este .exe para leer el paquete.");
    }
    if (!GetFileSizeEx(h, &file_size) || file_size.QuadPart < 16) {
        CloseHandle(h);
        fail("Este .exe no trae el paquete dentro (archivo danado o incompleto).");
    }

    /* Footer: last 16 bytes = uint64 payload size + "F6PROZIP". */
    {
        LARGE_INTEGER off;
        off.QuadPart = file_size.QuadPart - 16;
        if (!SetFilePointerEx(h, off, NULL, FILE_BEGIN) ||
            !ReadFile(h, footer, 16, &read, NULL) || read != 16) {
            CloseHandle(h);
            fail("No pude leer el final de este .exe.");
        }
    }
    if (memcmp(footer + 8, MAGIC, MAGIC_LEN) != 0) {
        CloseHandle(h);
        fail("Este .exe no trae el paquete dentro (falta la marca F6PROZIP).\n"
             "Descarga de nuevo el .exe completo.");
    }
    for (i = 0; i < 8; i++) {
        payload_size |= ((unsigned long long) footer[i]) << (8 * i);
    }
    if (payload_size == 0 || payload_size > (unsigned long long) (file_size.QuadPart - 16)) {
        CloseHandle(h);
        fail("El tamano del paquete dentro del .exe no es valido.");
    }
    debug_log("SFX: paquete localizado, %llu bytes", payload_size);

    if (GetTempPathA(sizeof(temp_path), temp_path) == 0) {
        CloseHandle(h);
        fail("No pude encontrar la carpeta temporal de Windows.");
    }
    if (snprintf(base_dir, sizeof(base_dir), "%sPantalla Espejo", temp_path) < 0 ||
        snprintf(work_dir, sizeof(work_dir), "%s\\%lu", base_dir, (unsigned long) pid) < 0 ||
        snprintf(zip_path, sizeof(zip_path), "%s\\paquete.zip", work_dir) < 0 ||
        snprintf(extract_dir, sizeof(extract_dir), "%s\\extraido", work_dir) < 0 ||
        snprintf(launcher_path, sizeof(launcher_path),
                 "%s\\Pantalla Espejo\\PantallaEspejo-config.exe", extract_dir) < 0) {
        CloseHandle(h);
        fail("Las rutas temporales son demasiado largas.");
    }

    CreateDirectoryA(base_dir, NULL);
    cleanup_old_runs(base_dir, pid);
    CreateDirectoryA(work_dir, NULL);
    CreateDirectoryA(extract_dir, NULL);

    /* Copy the appended ZIP payload out of this exe. */
    {
        HANDLE out = CreateFileA(zip_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        LARGE_INTEGER off;
        unsigned char buf[65536];
        unsigned long long remaining = payload_size;
        DWORD n;

        if (out == INVALID_HANDLE_VALUE) {
            CloseHandle(h);
            fail("No pude escribir el paquete en la carpeta temporal.");
        }
        off.QuadPart = file_size.QuadPart - 16 - (LONGLONG) payload_size;
        if (!SetFilePointerEx(h, off, NULL, FILE_BEGIN)) {
            CloseHandle(out);
            CloseHandle(h);
            fail("No pude localizar el paquete dentro del .exe.");
        }
        while (remaining > 0) {
            DWORD want = remaining > sizeof(buf) ? sizeof(buf) : (DWORD) remaining;
            DWORD written = 0;
            if (!ReadFile(h, buf, want, &n, NULL) || n == 0) {
                CloseHandle(out);
                CloseHandle(h);
                fail("No pude leer el paquete dentro del .exe.");
            }
            if (!WriteFile(out, buf, n, &written, NULL) || written != n) {
                CloseHandle(out);
                CloseHandle(h);
                fail("No pude escribir el paquete en la carpeta temporal.");
            }
            remaining -= n;
        }
        CloseHandle(out);
    }
    CloseHandle(h);
    debug_log("SFX: ZIP escrito en %s", zip_path);

    /* Extract with PowerShell (built into Windows, no extra tools). */
    if (snprintf(cmdline, sizeof(cmdline),
                 "powershell -NoProfile -ExecutionPolicy Bypass -Command "
                 "\"Expand-Archive -LiteralPath '%s' -DestinationPath '%s' -Force\"",
                 zip_path, extract_dir) < 0) {
        fail("La linea de comandos de extraccion es demasiado larga.");
    }
    if (run_hidden(cmdline) != 0) {
        fail("No pude descomprimir el paquete. Prueba a ejecutar este .exe "
             "como administrador o usa el ZIP.");
    }
    debug_log("SFX: extraccion correcta en %s", extract_dir);

    if (GetFileAttributesA(launcher_path) == INVALID_FILE_ATTRIBUTES) {
        snprintf(detail, sizeof(detail),
                 "Tras descomprimir no encontre:\n%s\n\nEl paquete esta incompleto. "
                 "Descarga de nuevo el .exe.", launcher_path);
        fail(detail);
    }

    if (snprintf(cmdline, sizeof(cmdline), "\"%s\"", launcher_path) < 0) {
        fail("La ruta del lanzador es demasiado larga.");
    }
    {
        int code = run_shown(cmdline);
        debug_log("SFX: lanzador termino con codigo %d", code);
        if (code != 0) {
            snprintf(detail, sizeof(detail),
                     "El espejo termino con codigo %d.\n\n"
                     "Revisa que el POCO F6 Pro este conectado por USB, con la\n"
                     "depuracion USB activada y la pantalla desbloqueada.", code);
            fail(detail);
        }
    }
    return 0;
}
