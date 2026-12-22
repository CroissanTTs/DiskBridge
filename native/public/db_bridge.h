// SPDX-License-Identifier: MIT
#ifndef DB_BRIDGE_H
#define DB_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Operations on a mounted handle are serialized by its owner. Device reads
// and writes may run on worker threads. The context stays alive until drop.
// Callbacks return zero only after completing the entire requested range.
typedef struct DBVolume DBVolume;
typedef struct {
    void *context;
    uint64_t capacity;
    uint32_t sector;
    int (*read)(void *, uint64_t, uint8_t *, size_t);
    int (*write)(void *, uint64_t, const uint8_t *, size_t);
    int (*flush)(void *);
} DBDevice;

typedef struct {
    uint64_t root, blocks, freeBlocks, blockSize, serial;
    uint32_t flags;
    int writable, started, stopped, recovered, pending;
} DBState;
typedef struct {
    uint64_t ref, parent, length, allocated;
    uint64_t birth, modified, changed, accessed;
    uint32_t flags, links;
    int directory;
} DBEntry;
typedef struct {
    uint64_t directBytes, speculative, hits, misses, retries;
    uint64_t streamed, stored, writes, barriers, waitNanos;
    uint64_t readBytes, writeBytes, readRequests, writeRequests;
    uint64_t deviceReadBytes, deviceWriteBytes, deviceReads, deviceWrites;
} DBMetrics;
typedef struct {
    uint64_t size, birth, modified, changed, accessed; // UINT64_MAX means unchanged
    uint32_t hidden; // 0 unchanged, 1 set, 2 clear
} DBUpdates;
typedef int (*DBVisit)(void *,const char *,const DBEntry *,uint64_t);
typedef int (*DBProperty)(void *,const char *,const uint8_t *,size_t);

// identify may return a fallback label on a damaged MFT. It never mutates
// the media. The digest covers the boot sector and device length.
int db_identify(const DBDevice *,char *digest,size_t digestLength,char *label,size_t labelLength);
// A null journal path always means read only. A writer must also present the
// identifier of the live device authorized by the user.
int db_mount(const DBDevice *,const char *expected,const char *journal,unsigned workers,DBVolume **);
void db_drop(DBVolume *);
int db_finish(DBVolume *);
int db_sync(DBVolume *);
// The actual UTF-8 label, including the empty string. Never a Finder alias.
int db_label(DBVolume *,char *label,size_t capacity);
int db_check_label(const char *desired);
// One owner-only operation on the same writable handle AFTER db_finish.
// No path, file reference, or transport RPC can change volume metadata.
// Keep exclusive ownership until this returns and the handle is dropped.
int db_rename_closed(DBVolume *,const char *expected,const char *desired);
#ifdef DISKBRIDGE_QUEUE_TRIAL
// The private test worker alone uses this, after a durable, idle commit.
int db_trial_queue(DBVolume *,unsigned workers,size_t blockBytes);
int db_trial_queue_mode(DBVolume *,unsigned workers,size_t blockBytes,int alignStreams);
#endif
// Quick probes validate the read path to the root. Only the full preflight
// and writable mount may authorize any changes.
int db_readable(DBVolume *);
int db_review(const DBDevice *,const char *expected,const char *journal);
int db_preflight(DBVolume *);
int db_state(DBVolume *,DBState *);
int db_metrics(DBVolume *,DBMetrics *);
const char *db_detail(const DBVolume *);
int db_stat(DBVolume *,uint64_t ref,DBEntry *);
int db_lookup(DBVolume *,uint64_t parent,const char *name,DBEntry *,char *actual,size_t capacity);
int db_list(DBVolume *,uint64_t parent,uint64_t start,int includeDots,int details,void *ctx,DBVisit callback);
int db_read(DBVolume *,uint64_t ref,uint64_t offset,uint8_t *dest,size_t capacity,size_t *count);
int db_write(DBVolume *,uint64_t ref,uint64_t offset,const uint8_t *src,size_t length);
int db_create(DBVolume *,uint64_t parent,const char *name,int directory,const DBUpdates *,DBEntry *);
int db_update(DBVolume *,uint64_t ref,const DBUpdates *,DBEntry *);
int db_remove(DBVolume *,uint64_t parent,const char *name,uint64_t ref);
int db_rename(DBVolume *,uint64_t from,const char *oldName,uint64_t ref,
              uint64_t to,const char *newName,uint64_t replacement);
int db_properties(DBVolume *,uint64_t ref,const char *name,void *ctx,DBProperty callback);
int db_set_property(DBVolume *,uint64_t ref,const char *name,const uint8_t *src,size_t length,unsigned policy);
#ifdef __cplusplus
}
#endif
#endif
