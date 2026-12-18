//lab7 challenge1 2412352
#ifndef UCORE_DETECT_H
#define UCORE_DETECT_H
#include <sem.h>

// Only use for exclusive resources. A signaling semaphore has no owner.
typedef struct {
    const char *name;
    semaphore_t gate;
    struct proc_struct *owner;
} checked_lock_t;

typedef struct {
    const char *name;
    struct proc_struct *inside;
} checked_region_t;

void checked_init(checked_lock_t *lock, const char *name);
void checked_lock(checked_lock_t *lock);
void checked_unlock(checked_lock_t *lock);
void region_enter(checked_region_t *region);
void region_leave(checked_region_t *region);
void check_detection(void);
#endif
