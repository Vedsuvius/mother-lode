#ifndef UPDATE_H
#define UPDATE_H

#include "common.h"

/*
 * Updating the port from its releases' page: whether a newer version is
 * out, and downloading it and putting it in this one's place, for the
 * launcher (launcher.h) to offer. Everything is fetched by the system's
 * curl, run beside the port, so the port waits for none of it: Update_Poll
 * moves it on. The player's files, kept elsewhere (main.c), aren't touched.
 */

typedef enum UpdateState {
    UPDATE_NOT_CHECKED,  /* no check has been asked for */
    UPDATE_CHECKING,
    UPDATE_CHECK_FAILED, /* as with no network, or no curl */
    UPDATE_UP_TO_DATE,
    UPDATE_AVAILABLE,    /* Update_Version is newer than the port */
    UPDATE_DOWNLOADING,
    UPDATE_FAILED,       /* Update_Problem says why; it can be started again */
} UpdateState;

/* Deletes what the last update left behind. */
void Update_Init(void);

/* Starts asking the releases' page for its latest version. */
void Update_StartCheck(void);

/*
 * Moves a check or a download on, if the program fetching it has ended. A
 * download that is what its release says it is is put in the port's place,
 * and the port started again: then this doesn't return.
 */
void Update_Poll(void);

UpdateState Update_State(void);

/* The latest version, once a check has found one newer than the port. */
const char *Update_Version(void);

/* Starts downloading the latest version, from UPDATE_AVAILABLE or UPDATE_FAILED. */
void Update_StartDownload(void);

/* How much of the release has been downloaded so far, in bytes. */
u64 Update_DownloadedBytes(void);

/* Why the update failed, as a sentence for the player. */
const char *Update_Problem(void);

#endif /* UPDATE_H */
