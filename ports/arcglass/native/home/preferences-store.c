#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#define _POSIX_C_SOURCE 200809L
#include "preferences-store.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#define ACTIVE "preferences.txt"
#define LOCK "preferences.lock"
#define PENDING "preferences.pending"
#define READ_FLAGS (O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)
#define WRITE_FLAGS (O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)

static int reject(char *error, size_t size, const char *message) {
    if (error && size) snprintf(error,size,"Home preferences: %s",message);
    return -1;
}

static bool private_directory(int directory) {
    struct stat st;
    return !fstat(directory,&st) && S_ISDIR(st.st_mode) &&
        st.st_uid == geteuid() && (st.st_mode & 0077) == 0;
}

static bool owned_regular(const struct stat *st, bool empty) {
    return S_ISREG(st->st_mode) && st->st_uid == geteuid() &&
        (st->st_mode & 07777) == 0600 && st->st_nlink == 1 && st->st_size >= 0 &&
        (empty ? st->st_size == 0 : (uint64_t)st->st_size <= AG_HOME_PREFERENCES_BYTES);
}

static bool identity(const struct stat *first, const struct stat *second) {
    return first->st_dev == second->st_dev && first->st_ino == second->st_ino;
}

static bool same_snapshot(const struct stat *a, const struct stat *b) {
    if (!identity(a,b) || a->st_mode != b->st_mode || a->st_uid != b->st_uid ||
        a->st_nlink != b->st_nlink || a->st_size != b->st_size) return false;
#ifdef __APPLE__
    return a->st_mtimespec.tv_sec == b->st_mtimespec.tv_sec &&
        a->st_mtimespec.tv_nsec == b->st_mtimespec.tv_nsec &&
        a->st_ctimespec.tv_sec == b->st_ctimespec.tv_sec &&
        a->st_ctimespec.tv_nsec == b->st_ctimespec.tv_nsec;
#else
    return a->st_mtim.tv_sec == b->st_mtim.tv_sec && a->st_mtim.tv_nsec == b->st_mtim.tv_nsec &&
        a->st_ctim.tv_sec == b->st_ctim.tv_sec && a->st_ctim.tv_nsec == b->st_ctim.tv_nsec;
#endif
}

static bool stable_name(int directory, const char *name, int fd,
                        const struct stat *snapshot, bool empty) {
    struct stat opened,named;
    return !fstat(fd,&opened) && !fstatat(directory,name,&named,AT_SYMLINK_NOFOLLOW) &&
        owned_regular(&opened,empty) && owned_regular(&named,empty) &&
        same_snapshot(snapshot,&opened) && same_snapshot(snapshot,&named);
}

static bool read_exact(int fd, char *data, size_t bytes) {
    size_t done = 0; unsigned interrupted = 0;
    while (done < bytes) {
        ssize_t count = read(fd,data+done,bytes-done);
        if (count < 0 && errno == EINTR && ++interrupted <= 64) continue;
        if (count <= 0) return false;
        done += (size_t)count;
    }
    char extra;
    for (;;) {
        ssize_t count = read(fd,&extra,1);
        if (count < 0 && errno == EINTR && ++interrupted <= 64) continue;
        return count == 0;
    }
}

static bool write_exact(int fd, const char *data, size_t bytes) {
    size_t done = 0; unsigned interrupted = 0;
    while (done < bytes) {
        ssize_t count = write(fd,data+done,bytes-done);
        if (count < 0 && errno == EINTR && ++interrupted <= 64) continue;
        if (count <= 0) return false;
        done += (size_t)count;
    }
    return true;
}

static bool sync_file(int fd) {
    unsigned interrupted = 0;
    for (;;) {
        if (!fsync(fd)) return true;
        if (errno != EINTR || ++interrupted > 64) return false;
    }
}

ag_home_preferences_load_status ag_home_preferences_load(int directory,
    ag_home_preferences *out, char *error, size_t error_size) {
    if (error && error_size) error[0] = 0;
    if (!out || !private_directory(directory))
        return reject(error,error_size,"own private directory and output required");
    int fd = openat(directory,ACTIVE,READ_FLAGS);
    if (fd < 0) {
        if (errno != ENOENT) return reject(error,error_size,"cannot open active preferences");
        ag_home_preferences candidate;
        if (!ag_home_preferences_defaults(&candidate))
            return reject(error,error_size,"cannot construct defaults");
        *out = candidate;
        return AG_HOME_PREFERENCES_DEFAULTED;
    }
    struct stat snapshot;
    if (fstat(fd,&snapshot) || !owned_regular(&snapshot,false) || !snapshot.st_size) {
        close(fd); return reject(error,error_size,"active preferences are not a bounded private file");
    }
    char data[AG_HOME_PREFERENCES_BYTES];
    bool complete = read_exact(fd,data,(size_t)snapshot.st_size) &&
        stable_name(directory,ACTIVE,fd,&snapshot,false);
    int closed = close(fd);
    if (!complete || closed) return reject(error,error_size,"active preferences changed or read failed");
    ag_home_preferences candidate;
    if (!ag_home_preferences_parse(data,(size_t)snapshot.st_size,&candidate,error,error_size))
        return AG_HOME_PREFERENCES_LOAD_ERROR;
    *out = candidate;
    return AG_HOME_PREFERENCES_LOADED;
}

static int open_lock(int directory) {
    bool created = true;
    int fd = openat(directory,LOCK,WRITE_FLAGS|O_CREAT|O_EXCL,0600);
    if (fd < 0 && errno == EEXIST) {
        created = false; fd = openat(directory,LOCK,WRITE_FLAGS);
    }
    if (fd < 0) return -1;
    struct stat snapshot;
    if ((created && fchmod(fd,0600)) || fstat(fd,&snapshot) || !owned_regular(&snapshot,true) ||
        !stable_name(directory,LOCK,fd,&snapshot,true) || flock(fd,LOCK_EX|LOCK_NB) ||
        !stable_name(directory,LOCK,fd,&snapshot,true)) {
        close(fd); return -1;
    }
    return fd;
}

static bool active_snapshot(int directory, struct stat *snapshot, bool *exists) {
    if (!fstatat(directory,ACTIVE,snapshot,AT_SYMLINK_NOFOLLOW)) {
        *exists = true;
        return owned_regular(snapshot,false);
    }
    *exists = false;
    return errno == ENOENT;
}

static bool same_active(int directory, const struct stat *before, bool existed) {
    struct stat current; bool exists;
    return active_snapshot(directory,&current,&exists) && exists == existed &&
        (!exists || same_snapshot(before,&current));
}

static bool clear_stale_pending(int directory) {
    int fd = openat(directory,PENDING,READ_FLAGS);
    if (fd < 0) return errno == ENOENT;
    struct stat snapshot;
    bool checked = !fstat(fd,&snapshot) && owned_regular(&snapshot,false) &&
        stable_name(directory,PENDING,fd,&snapshot,false);
    bool removed = checked && !unlinkat(directory,PENDING,0);
    int closed = close(fd);
    return removed && !closed;
}

static void cleanup_own_pending(int directory, int fd) {
    struct stat opened,named;
    if (!fstat(fd,&opened) && !fstatat(directory,PENDING,&named,AT_SYMLINK_NOFOLLOW) &&
        owned_regular(&opened,false) && owned_regular(&named,false) && identity(&opened,&named))
        (void)unlinkat(directory,PENDING,0);
}

ag_home_preferences_save_status ag_home_preferences_save(int directory,
    const ag_home_preferences *preferences, char *error, size_t error_size) {
    if (error && error_size) error[0] = 0;
    char data[AG_HOME_PREFERENCES_BYTES+1]; size_t bytes = 0;
    if (!ag_home_preferences_format(preferences,data,sizeof(data),&bytes,error,error_size))
        return AG_HOME_PREFERENCES_SAVE_ERROR;
    if (!private_directory(directory))
        return reject(error,error_size,"own private directory required");
    int lock = open_lock(directory);
    if (lock < 0) return reject(error,error_size,"preferences lock unavailable or invalid");
    struct stat active; bool existed;
    if (!active_snapshot(directory,&active,&existed) || !clear_stale_pending(directory)) {
        close(lock); return reject(error,error_size,"active or pending entry is invalid");
    }
    int stage = openat(directory,PENDING,WRITE_FLAGS|O_CREAT|O_EXCL,0600);
    if (stage < 0) {close(lock); return reject(error,error_size,"cannot create exclusive pending file");}
    struct stat snapshot;
    bool prepared = !fchmod(stage,0600) && !fstat(stage,&snapshot) &&
        owned_regular(&snapshot,false) && !snapshot.st_size &&
        stable_name(directory,PENDING,stage,&snapshot,false);
    if (!prepared || !write_exact(stage,data,bytes) || !sync_file(stage) ||
        fstat(stage,&snapshot) || !owned_regular(&snapshot,false) ||
        (uint64_t)snapshot.st_size != bytes || !stable_name(directory,PENDING,stage,&snapshot,false) ||
        !private_directory(directory) || !same_active(directory,&active,existed) ||
        renameat(directory,PENDING,directory,ACTIVE)) {
        cleanup_own_pending(directory,stage); close(stage); close(lock);
        return reject(error,error_size,"save failed before publication");
    }
    /* From here onward the new file is visible. Report ambiguity separately. */
    bool durable = sync_file(directory);
    int closed_stage = close(stage), closed_lock = close(lock);
    if (!durable || closed_stage || closed_lock) {
        reject(error,error_size,"published preferences; durability or close unverified");
        return AG_HOME_PREFERENCES_PUBLISHED_UNSYNCED;
    }
    return AG_HOME_PREFERENCES_SAVED;
}
