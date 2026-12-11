// No-op stubs for desktop-only platform modules on Emscripten WebAssembly
// (Discord Rich Presence, POSIX signal crash reports, X11/Vulkan diagnostics, selection dialog).
#include "../linux/platform/platform.h"

#include <stdarg.h>
#include <stdio.h>

// ---- Discord Rich Presence ----
typedef unsigned char bool8;
bool8 GetDiscordPresence() { return 0; }
void SetDiscordPresence(bool8) {}
void DiscordPresenceMissionTitle(const char *) {}
void DiscordPresenceProcess() {}
void DiscordPresenceShutdown() {}

// ---- Crash report & notice ----
void PortCrashReportInstall(void (*)(char *, unsigned)) {}
const char *PortBuildId() { return "web-poc"; }
void PortCrashReportSetWatchdogThread(int) {}
void PortCrashNotice() {}
int PortCrashReportsNewerThan(const char *, const char *, std::string *newest)
{
    if (newest)
        newest->clear();
    return 0;
}

// ---- Diagnostics ----
static char webDiagLine[256] = "wasm32 (WebGL2)";
void PortDiagnosticsSetGL(bool, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(webDiagLine, sizeof(webDiagLine), format, args);
    va_end(args);
}
const char *PortDiagnosticsSoftwareGL() { return NULL; }
void PortDiagnosticsPrintLine()
{
    fprintf(stderr, "diagnostics: gta_sa wasm32 (32-bit), WebGL2: %s\n", webDiagLine);
}
const char *PortDiagnosticsLine() { return webDiagLine; }
int PortDiagnose() { return 0; }

// ---- Start-up selection dialog (web has single WebGL2 renderer; always skipped) ----
bool PortWindowSelectionDialog(PortSelectionDialog *) { return true; }

// ---- Minimal single-threaded POSIX/C11 stubs required by openal-soft & rwmbr_os under wasm32 ----
#include <pthread.h>
#include <sched.h>
#include <threads.h>

extern "C" {

static void *webTssSlots[64];
static unsigned webTssNext = 1;

int tss_create(tss_t *key, tss_dtor_t)
{
    if (webTssNext >= 64)
        return thrd_error;
    *key = (tss_t)webTssNext++;
    webTssSlots[(unsigned)*key] = NULL;
    return thrd_success;
}

void tss_delete(tss_t key)
{
    unsigned idx = (unsigned)key;
    if (idx < 64)
        webTssSlots[idx] = NULL;
}

void *tss_get(tss_t key)
{
    unsigned idx = (unsigned)key;
    return idx < 64 ? webTssSlots[idx] : NULL;
}

int tss_set(tss_t key, void *val)
{
    unsigned idx = (unsigned)key;
    if (idx >= 64)
        return thrd_error;
    webTssSlots[idx] = val;
    return thrd_success;
}

int sched_get_priority_min(int) { return 0; }
int sched_get_priority_max(int) { return 0; }
int pthread_setschedparam(pthread_t, int, const struct sched_param *) { return 0; }
int pthread_setname_np(pthread_t, const char *) { return 0; }

}  // extern "C"
