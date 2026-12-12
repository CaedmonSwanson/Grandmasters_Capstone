/*
 * rf_shared.c - the RF data file, loaded once for the whole program (rf_data.h).
 *
 * The Smith page, the Bode page and (on the second display) their two companions all read the
 * same file; the first of them to ask loads it, and every later call gets the same copy, or NULL
 * with the same reason when the file is missing or bad. The data lives in one static block (about
 * 160 KB), so nothing is allocated and nothing is read while a frame is drawn. LAB_RF_DATA names
 * another file (a test's: a file made with --team none, or one that does not exist). Pure C.
 */
#include "rf_data.h"

#include <stdlib.h>

static RfData data;
static char error[120];
static bool tried, loaded;

const RfData *rf_shared_data(void)
{
    if (!tried) {
        tried = true;
        const char *path = getenv("LAB_RF_DATA");
        loaded = rf_data_load(&data, path && path[0] ? path : RF_DATA_PATH, error, sizeof error);
    }
    return loaded ? &data : NULL;
}

const char *rf_shared_error(void)
{
    return loaded ? "" : error[0] ? error : "not loaded yet";
}
