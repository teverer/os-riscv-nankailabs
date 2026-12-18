// Lab7 Challenge 2 2411353
#include <rcu.h>
#include <sync.h>

void rcu_init(rcu_t *rcu, void *initial)
{
    rcu->object = initial;
    rcu->active = rcu->readers[0] = rcu->readers[1] = 0;
    sem_init(&rcu->writers, 1);
    sem_init(&rcu->drained, 0);
}

rcu_read_t rcu_read_lock(rcu_t *rcu)
{
    bool flags;
    local_intr_save(flags);
    rcu_read_t read = { rcu, rcu->active, rcu->object };
    rcu->readers[read.slot]++;
    local_intr_restore(flags);
    return read;
}

void rcu_read_unlock(rcu_read_t *read)
{
    bool flags;
    local_intr_save(flags);
    rcu_t *rcu = read->domain;
    unsigned slot = read->slot;
    assert(rcu != NULL && rcu->readers[slot] > 0);
    read->domain = NULL;
    read->ptr = NULL;
    if (--rcu->readers[slot] == 0 && slot != rcu->active)
        up(&rcu->drained);
    local_intr_restore(flags);
}

void *rcu_replace(rcu_t *rcu, void *next)
{
    down(&rcu->writers);
    bool flags;
    local_intr_save(flags);
    unsigned old = rcu->active;
    void *previous = rcu->object;
    assert(rcu->readers[old ^ 1] == 0);
    assert(previous == NULL || previous != next);
    rcu->object = next;
    rcu->active ^= 1;
    bool pending = rcu->readers[old] != 0;
    local_intr_restore(flags);

    // Only the last reader of the retired slot signals. A signal arriving
    // before down() remains as a semaphore credit. Do not reuse the slot yet.
    if (pending) down(&rcu->drained);
    up(&rcu->writers);
    return previous;
}
