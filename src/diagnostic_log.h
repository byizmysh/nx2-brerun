#ifndef IZ_DIAGNOSTIC_LOG_H
#define IZ_DIAGNOSTIC_LOG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define IZ_LOG_EXPORT_DIRECTORY "nx2-brerun-logs"
enum { IZ_LOG_EXPORT_NAME_CAP = 128 };

typedef struct {
    char *text;
    size_t lines, longest_line;
    bool cropped, tail_unavailable;
} IzDiagnosticLog;

bool iz_read_diagnostic_log(const char *path, IzDiagnosticLog *, const char **error);
bool iz_read_last_launch_log(const char *path, IzDiagnosticLog *, const char **error);
bool iz_diagnostic_profile_failure(const IzDiagnosticLog *log);
const char *iz_wireless_note(const IzDiagnosticLog *log);
bool iz_wireless_report(IzDiagnosticLog *log,uint64_t title,uint64_t host,const char *version);
const char *iz_direct_media_note(const IzDiagnosticLog *log);
bool iz_diagnostic_previous_log_path(char *folder, size_t capacity);
bool iz_diagnostic_crash_path(char *folder, size_t capacity, bool previous);
bool iz_append_diagnostic_note(IzDiagnosticLog *log, const char *note);
bool iz_export_diagnostic_view(const IzDiagnosticLog *log, const char *directory, const char *title,
                               const char *kind, char name[IZ_LOG_EXPORT_NAME_CAP]);
bool iz_export_diagnostic_log(const char *source, const char *directory, const char *title,
                              const char *kind, char name[IZ_LOG_EXPORT_NAME_CAP]);

#endif
