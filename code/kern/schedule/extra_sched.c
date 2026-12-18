//lab6 challenge1 2412195
#include <assert.h>
#include <default_sched.h>
#include <proc.h>

// Both policies keep arrival order. SJF breaks ties by retaining the first match.
static void queue_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->proc_num = 0;
    rq->lab6_run_pool = NULL;
}

static void queue_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc != idleproc && proc->rq == NULL && list_empty(&proc->run_link));
    list_add_before(&rq->run_list, &proc->run_link);
    proc->rq = rq;
    rq->proc_num++;
}

static void queue_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq && rq->proc_num > 0 && !list_empty(&proc->run_link));
    list_del_init(&proc->run_link);
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *fifo_pick_next(struct run_queue *rq)
{
    if (list_empty(&rq->run_list))
    {
        return NULL;
    }
    return le2proc(list_next(&rq->run_list), run_link);
}

static struct proc_struct *sjf_pick_next(struct run_queue *rq)
{
    struct proc_struct *best = NULL;
    list_entry_t *head = &rq->run_list;
    for (list_entry_t *le = list_next(head); le != head; le = list_next(le))
    {
        struct proc_struct *proc = le2proc(le, run_link);
        if (best == NULL || proc->lab6_priority < best->lab6_priority)
        {
            best = proc;
        }
    }
    return best;
}

static void nonpreempt_tick(struct run_queue *rq, struct proc_struct *proc)
{
    // Only voluntary yield, blocking and exit give up the CPU.
}

struct sched_class fifo_sched_class = {
    .name = "FIFO_scheduler",
    .init = queue_init,
    .enqueue = queue_enqueue,
    .dequeue = queue_dequeue,
    .pick_next = fifo_pick_next,
    .proc_tick = nonpreempt_tick,
};

struct sched_class sjf_sched_class = {
    .name = "SJF_scheduler",
    .init = queue_init,
    .enqueue = queue_enqueue,
    .dequeue = queue_dequeue,
    .pick_next = sjf_pick_next,
    .proc_tick = nonpreempt_tick,
};
