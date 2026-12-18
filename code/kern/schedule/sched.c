#include <list.h>
#include <sync.h>
#include <proc.h>
#include <sched.h>
#include <stdio.h>
#include <assert.h>
#include <default_sched.h>
#ifdef SCHED_BENCH
#include <clock.h>
#endif

// the list of timer
static list_entry_t timer_list;

static struct sched_class *sched_class;

static struct run_queue *rq;

static inline void
sched_class_enqueue(struct proc_struct *proc)
{
    if (proc != idleproc)
    {
        sched_class->enqueue(rq, proc);
    }
}

static inline void
sched_class_dequeue(struct proc_struct *proc)
{
    sched_class->dequeue(rq, proc);
}

static inline struct proc_struct *
sched_class_pick_next(void)
{
    return sched_class->pick_next(rq);
}

void sched_class_proc_tick(struct proc_struct *proc)
{
    if (proc != idleproc)
    {
        sched_class->proc_tick(rq, proc);
    }
    else
    {
        proc->need_resched = 1;
    }
}

static struct run_queue __rq;

void sched_init(void)
{
    list_init(&timer_list);

    //lab6 challenge1 2412195: select a policy at build time.
#if defined(SCHED_RR)
    sched_class = &default_sched_class;
#elif defined(SCHED_FIFO)
    sched_class = &fifo_sched_class;
#elif defined(SCHED_SJF)
    sched_class = &sjf_sched_class;
#else
    //lab6 function3 2412352
    sched_class = &stride_sched_class;
#endif

    rq = &__rq;
    rq->max_time_slice = MAX_TIME_SLICE;
    sched_class->init(rq);

    cprintf("sched class: %s\n", sched_class->name);
}

#ifdef SCHED_BENCH
//lab6 challenge1 2412195: only the benchmark's CPU-bound children have
// a user process as parent. The parent waits for every child before exiting.
struct job_stats
{
    unsigned int ready, first, runtime, switches;
};

static struct job_stats jobs[MAX_PID];
static unsigned int last_switch;

static bool is_job(struct proc_struct *proc)
{
    return proc->parent != NULL && proc->parent->mm != NULL;
}

static void record_switch(struct proc_struct *prev, struct proc_struct *next)
{
    unsigned int now = ticks;
    if (is_job(prev))
    {
        struct job_stats *job = &jobs[prev->pid];
        job->runtime += now - last_switch;
        if (prev->state == PROC_ZOMBIE)
        {
            cprintf("job pid=%d work=%u A=%u S=%u F=%u T=%u switches=%u\n",
                    prev->pid, prev->lab6_priority, job->ready, job->first,
                    now, job->runtime, job->switches);
        }
    }
    if (is_job(next))
    {
        struct job_stats *job = &jobs[next->pid];
        if (job->switches++ == 0)
        {
            job->first = now;
        }
    }
    last_switch = now;
}
#endif

void wakeup_proc(struct proc_struct *proc)
{
    assert(proc->state != PROC_ZOMBIE);
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if (proc->state != PROC_RUNNABLE)
        {
#ifdef SCHED_BENCH
            if (proc->state == PROC_UNINIT && is_job(proc))
            {
                jobs[proc->pid] = (struct job_stats){.ready = ticks};
            }
#endif
            proc->state = PROC_RUNNABLE;
            proc->wait_state = 0;
            if (proc != current)
            {
                sched_class_enqueue(proc);
            }
        }
        else
        {
            warn("wakeup runnable process.\n");
        }
    }
    local_intr_restore(intr_flag);
}

void schedule(void)
{
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        current->need_resched = 0;
        // Only runnable processes go back on the queue. The wrapper skips idle.
        if (current->state == PROC_RUNNABLE)
        {
            sched_class_enqueue(current);
        }
        struct proc_struct *next = sched_class_pick_next();
        if (next != NULL)
        {
            sched_class_dequeue(next);
        }
        else
        {
            next = idleproc;
        }
        next->runs++;
        if (next != current)
        {
#ifdef SCHED_BENCH
            record_switch(current, next);
#endif
            proc_run(next);
        }
    }
    local_intr_restore(intr_flag);
}
