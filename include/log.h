/* log.h — the initlog task push/pop logger.
 * src: FUN_00408fa0 LogTaskOpen / FUN_00408ff0 LogTaskClose / FUN_00409050 LogMsg
 * Produces initlog.txt in the same interactive style as the original engine.
 */
#ifndef AIRX_LOG_H
#define AIRX_LOG_H
void LogInit(const char *version);
void LogDone(void);
void LogTaskOpen(const char *name);   /* FUN_00408fa0 */
void LogTaskClose(void);              /* FUN_00408ff0 */
void LogMsg(const char *fmt, int v);  /* FUN_00409050 (single-int form) */
void LogMsgStr(const char *fmt, const char *s);
void LogHead(const char *banner);     /* ==== ===== separators */
void LogRaw(const char *s);           /* plain line, no task framing (m1..m15 style) */
void LogF(const char *fmt, ...);      /* printf-styled fragment, no added newline */
void LogLastErrorSet(const char *msg);
const char *LogLastErrorGet(void);
#endif
