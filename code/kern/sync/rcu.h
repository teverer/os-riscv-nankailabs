#ifndef __KERN_SYNC_RCU_H__
#define __KERN_SYNC_RCU_H__

#include <sem.h>

// Lab7 Challenge 2 2411353. Single CPU, immutable published objects.
typedef struct {
    void *object;
    unsigned active, readers[2];
    semaphore_t writers, drained;
} rcu_t;

// Use one token per nesting level. The pointer expires on unlock.
typedef struct {
    rcu_t *domain;
    unsigned slot;
    const void *ptr;
} rcu_read_t;

void rcu_init(rcu_t *rcu, void *initial);
rcu_read_t rcu_read_lock(rcu_t *rcu);
void rcu_read_unlock(rcu_read_t *read);
// Publish a fresh object (or NULL). Caller may free the returned object.
// A writer must not hold a read token for this domain.
void *rcu_replace(rcu_t *rcu, void *next);

#endif
