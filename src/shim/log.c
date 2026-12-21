/* log.c — initlog writer. Mirrors FUN_00408fa0/ff0 semantics: each "task"
 * writes its label then is closed with " - ok." or an error tail; nested
 * opens indent like the original. */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "log.h"

static FILE *g_log = 0;
static int   g_indent = 0;
static char  g_open[128] = "";
static char  g_err[128] = "";

void LogInit(const char *version) {
    g_log = fopen("initlog.txt", "w");
    if (!g_log) return;
    /* the original wrote initlog.txt incrementally — observe it live */
    setvbuf(g_log, 0, _IOLBF, 0);
    fprintf(g_log, "%s\n\n", version);
    fprintf(g_log, "****** ENGINE INITIALISATION PROTOCOL ********\n\n");
}

static void put(const char *spacer) {
    if (!g_log) return;
    for (int i = 0; i < g_indent; i++) fprintf(g_log, "\t");
    (void)spacer;
}

void LogHead(const char *banner) {
    if (!g_log) return;
    fprintf(g_log, "\n\n%s\n\n", banner);
}

void LogTaskOpen(const char *name) {
    if (!g_log) return;
    snprintf(g_open, sizeof(g_open), "%s", name);
    put("  ");
    fprintf(g_log, "%s ", name);
    g_indent++;
}

void LogTaskClose(void) {
    if (!g_log) return;
    g_indent--;
    if (g_indent < 0) g_indent = 0;
    if (g_err[0]) fprintf(g_log, " - FAIL (%s)\n", g_err);
    else          fprintf(g_log, " - ok.\n");
    g_err[0] = 0;
    fflush(g_log);    /* the original wrote initlog.txt as events happen */
}

void LogMsg(const char *fmt, int v) {
    if (!g_log) return;
    put("");
    fprintf(g_log, fmt, v);
    fprintf(g_log, "\n");
    fflush(g_log);
}

void LogMsgStr(const char *fmt, const char *s) {
    if (!g_log) return;
    fprintf(g_log, fmt, s);
    fprintf(g_log, "\n");
}

void LogLastErrorSet(const char *msg) { snprintf(g_err, sizeof(g_err), "%s", msg); }
const char *LogLastErrorGet(void) { return g_err; }

void LogRaw(const char *s) {
    if (!g_log) return;
    fprintf(g_log, "%s\n", s);
    fflush(g_log);
}

void LogF(const char *fmt, ...) {
    if (!g_log) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fflush(g_log);
}

void LogDone(void) {
    if (!g_log) return;
    int saveInd = g_indent;
    g_indent = 0;
    fprintf(g_log, "\n\n==== EXIT ====\n");
    fclose(g_log);
    g_log = 0;
    g_indent = saveInd;
}
