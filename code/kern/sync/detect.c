//lab7 challenge1 2412352
#ifdef CHECK_LOCKS
#include <proc.h>
#include <sync.h>
#include <stdio.h>
#include <kmonitor.h>
#include <detect.h>

// Single CPU. A blocked thread has at most one outgoing wait edge.
static checked_lock_t *waiting[MAX_PID];

static void violation(const char *kind, const char *name, int owner)
{
    cprintf("[detect] %s pid=%d resource=%s owner=%d\n",
            kind, current->pid, name, owner);
    kmonitor(NULL);
    panic("unsafe to continue after %s", kind);
}

void checked_init(checked_lock_t *lock, const char *name)
{
    lock->name = name;
    lock->owner = NULL;
    sem_init(&lock->gate, 1);
}

void checked_lock(checked_lock_t *lock)
{
    bool flag;
    local_intr_save(flag);
    if (lock->owner == current)
        violation("reentry", lock->name, current->pid);

    waiting[current->pid] = lock;
    struct proc_struct *p = current;
    while (waiting[p->pid] != NULL) {
        checked_lock_t *edge = waiting[p->pid];
        if (edge->owner == NULL)
            break;
        cprintf("[wait] pid=%d -> %s -> pid=%d\n", p->pid,
                edge->name, edge->owner->pid);
        p = edge->owner;
        if (p == current)
            violation("deadlock", lock->name, lock->owner->pid);
    }
    down(&lock->gate);
    waiting[current->pid] = NULL;
    lock->owner = current;
    local_intr_restore(flag);
}

void checked_unlock(checked_lock_t *lock)
{
    bool flag;
    local_intr_save(flag);
    assert(lock->owner == current);
    // up passes ownership to the first waiter, even before it resumes.
    wait_t *first = wait_queue_first(&lock->gate.wait_queue);
    lock->owner = first == NULL ? NULL : first->proc;
    if (first != NULL)
        waiting[first->proc->pid] = NULL;
    up(&lock->gate);
    local_intr_restore(flag);
}

void region_enter(checked_region_t *region)
{
    bool flag;
    local_intr_save(flag);
    if (region->inside != NULL)
        violation(region->inside == current ? "reentry" : "overlap",
                  region->name, region->inside->pid);
    region->inside = current;
    local_intr_restore(flag);
}

void region_leave(checked_region_t *region)
{
    bool flag;
    local_intr_save(flag);
    assert(region->inside == current);
    region->inside = NULL;
    local_intr_restore(flag);
}
#endif
