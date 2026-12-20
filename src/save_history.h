#ifndef IZ_SAVE_HISTORY_H
#define IZ_SAVE_HISTORY_H

#include "save_backup.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

enum { IZ_HISTORY_ROOTS = 9, IZ_HISTORY_PATH = 512, IZ_HISTORY_NAME = 53 };
typedef struct {
    char name[IZ_HISTORY_NAME]; /* Empty for the writable slot. */
    unsigned source;
    time_t created;
    char label[64];
    bool pinned, unconfirmed;
} IzSaveGeneration;
typedef struct {
    char slots[2 * IZ_HISTORY_ROOTS][IZ_HISTORY_PATH];
    size_t sources, count;
    IzSaveGeneration *items;
    bool retired_folder; /* Never offered as a playable or restorable generation. */
} IzSaveHistory;
typedef struct {
    char uid[33], nickname[33];
    uint64_t bytes, files;
    time_t modified;
} IzSaveProfile;
typedef struct {
    IzSaveProfile *items;
    size_t count;
} IzSaveProfiles;
typedef struct {
    uint64_t attempt, nonce, title;
    unsigned mode;
    char data[IZ_HISTORY_PATH];
} IzSaveHistoryRoute;
typedef struct {
    uint64_t title, host;
    bool switch1;
    IzSaveHistoryRoute route;
} IzSaveHistoryGame;
typedef enum {
    IZ_SAVE_SELECTION_FAILED, IZ_SAVE_SELECTION_DONOR, IZ_SAVE_SELECTION_PROFILE, IZ_SAVE_SELECTION_SELF
} IzSaveSelection;

bool iz_save_history_roots(const char *self, uint64_t title, bool switch1,
                           char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH], size_t *count);
typedef bool (*IzSaveContinue)(void *);
bool iz_save_history_list_checked(const char roots[][IZ_HISTORY_PATH], size_t count, unsigned slot, IzSaveHistory *out,
                                  IzSaveContinue run, void *context);
bool iz_save_history_list(const char roots[][IZ_HISTORY_PATH], size_t count, unsigned slot, IzSaveHistory *out);
bool iz_save_history_path(const IzSaveHistory *history, size_t index, char out[IZ_HISTORY_PATH]);
bool iz_save_history_set_pin(const char *path, bool pinned);
bool iz_save_history_is_pinned(const char *path);
bool iz_save_history_label(const char *path, const char *label);
void iz_save_history_read_label(const char *path, char out[64]);
/* Both successful and unconfirmed publication return the visible export path. */
IzSaveBackupResult iz_save_history_export(const char *source, uint64_t title, unsigned slot, char out[IZ_HISTORY_PATH]);
unsigned iz_save_history_active_slot(const char *self, const char *root, IzSaveHistoryGame game);
IzSaveSelection iz_save_history_activate(const char *self, const char *root, IzSaveHistoryGame game, unsigned slot);
bool iz_save_free_slots(const char roots[][IZ_HISTORY_PATH], size_t count, unsigned *available);
bool iz_save_history_profiles(const char *path, IzSaveProfiles *out);
bool iz_save_history_profiles_checked(const char *path, IzSaveProfiles *out, IzSaveContinue run, void *context);
bool iz_save_slot_modified(const char *path, time_t *latest, IzSaveContinue run, void *context);
bool iz_save_latest_snapshot(const char roots[][IZ_HISTORY_PATH], size_t count, unsigned slot, time_t *latest,
                             bool *unconfirmed, IzSaveContinue run, void *context);
/* The block count is a lower bound. Actual writes still detect allocation or I/O errors. */
bool iz_save_history_has_space(const char *source, const char *volume_directory, bool *enough);
void iz_save_history_free(IzSaveHistory *);
void iz_save_profiles_free(IzSaveProfiles *);

/* Serialize metadata changes before reading the active or previous file.
 * Only a writer holding this guard may recreate its reserved temporary. */
bool iz_save_metadata_begin(void);
void iz_save_metadata_end(void);
int iz_save_metadata_create_temp(const char *path);

#endif
