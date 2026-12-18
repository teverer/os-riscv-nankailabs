// Lab7 Challenge 2 2411353
#ifdef CHECK_RCU
#include <rcu.h>
#include <proc.h>
#include <kmalloc.h>
#include <stdio.h>
#include <sbi.h>
#include <sync.h>

static rcu_t versions;
static unsigned released[4];

static unsigned *version(unsigned value)
{
    unsigned *object = kmalloc(sizeof(*object));
    assert(object != NULL);
    *object = value;
    return object;
}

static int writer(void *arg)
{
    unsigned id = (uintptr_t)arg;
    unsigned *old = rcu_replace(&versions, version(id));
    assert(old != NULL && *old == id - 1 && !released[*old]);
    released[*old]++;
    kfree(old);
    return 0;
}

static rcu_read_t wait_version(unsigned value)
{
    for (;;) {
        rcu_read_t read = rcu_read_lock(&versions);
        if (*(const unsigned *)read.ptr == value) return read;
        rcu_read_unlock(&read);
        schedule();
    }
}

void check_rcu(void)
{
    rcu_init(&versions, version(1));
    rcu_read_t first = rcu_read_lock(&versions);
    rcu_read_t nested = rcu_read_lock(&versions);
    int a = kernel_thread(writer, (void *)2, 0);
    assert(a > 0);
    rcu_read_t second = wait_version(2);
    assert(*(const unsigned *)first.ptr == 1 && first.ptr == nested.ptr);
    rcu_read_unlock(&nested);
    assert(!released[1] && versions.readers[first.slot] == 1);
    cprintf("[rcu] old snapshot and nested readers: PASS\n");

    // The second writer must queue behind the first grace period.
    int b = kernel_thread(writer, (void *)3, 0);
    assert(b > 0);
    while (wait_queue_empty(&versions.writers.wait_queue)) schedule();
    assert(!released[1] && versions.object == second.ptr);
    rcu_read_unlock(&first);
    assert(do_wait(a, NULL) == 0 && released[1] == 1);
    assert(*(const unsigned *)second.ptr == 2 && !released[2]);
    cprintf("[rcu] grace period excludes new readers: PASS\n");

    rcu_read_t third = wait_version(3);
    rcu_read_unlock(&second);
    assert(do_wait(b, NULL) == 0 && released[2] == 1);
    assert(*(const unsigned *)third.ptr == 3);
    rcu_read_unlock(&third);
    cprintf("[rcu] concurrent writers and slot reuse: PASS\n");

    for (unsigned i = 4; i <= 103; i++) {
        unsigned *old = rcu_replace(&versions, version(i));
        assert(*old == i - 1);
        kfree(old);
    }
    unsigned *last = rcu_replace(&versions, NULL);
    assert(*last == 103 && !versions.readers[0] && !versions.readers[1]);
    kfree(last);
    assert(!try_down(&versions.drained));
    cprintf("[rcu] 100 updates and final reclamation: PASS\n");
    sbi_shutdown();
}
#endif
