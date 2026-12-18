//lab7 challenge1 2412352
#ifdef CHECK_LOCKS
#include <proc.h>
#include <sync.h>
#include <stdio.h>
#include <detect.h>
#include <sbi.h>

static checked_lock_t a, b;
static checked_region_t region = { .name = "table" };
static semaphore_t ready;
static int completed;

static int contender(void *arg)
{
    if (CHECK_CASE == 2)
        checked_lock(&b);
    up(&ready);
    if (CHECK_CASE != 4)
        checked_lock(&a);
    region_enter(&region);
    completed++;
    region_leave(&region);
    checked_unlock(&a);
    return 0;
}

void check_detection(void)
{
    checked_init(&a, "A");
    checked_init(&b, "B");
    sem_init(&ready, 0);
    checked_lock(&a);
    region_enter(&region);
    if (CHECK_CASE == 3)
        checked_lock(&a);
    int pid = kernel_thread(contender, NULL, 0);
    assert(pid > 0);
    down(&ready);
    if (CHECK_CASE == 2)
        checked_lock(&b);
    // Ensure the contender actually blocked before the positive handoff.
    assert(CHECK_CASE == 1 && !wait_queue_empty(&a.gate.wait_queue));
    region_leave(&region);
    checked_unlock(&a);
    assert(do_wait(pid, NULL) == 0 && completed == 1);
    assert(a.owner == NULL && region.inside == NULL);
    cprintf("[detect] handoff pass\n");
    sbi_shutdown();
}
#endif
