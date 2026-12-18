#include <proc.h>
#include <kmalloc.h>
#include <string.h>
#include <sync.h>
#include <pmm.h>
#include <error.h>
#include <sched.h>
#include <elf.h>
#include <vmm.h>
#include <trap.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <unistd.h>
#include <fs.h>
#include <vfs.h>
#include <sysfile.h>
#include <stat.h>
#ifdef CHECK_MAPPINGS
#include <sbi.h>
#endif
/* ------------- process/thread mechanism design&implementation -------------
(an simplified Linux process/thread mechanism )
introduction:
  ucore implements a simple process/thread mechanism. process contains the independent memory sapce, at least one threads
for execution, the kernel data(for management), processor state (for context switch), files(in lab6), etc. ucore needs to
manage all these details efficiently. In ucore, a thread is just a special kind of process(share process's memory).
------------------------------
process state       :     meaning               -- reason
    PROC_UNINIT     :   uninitialized           -- alloc_proc
    PROC_SLEEPING   :   sleeping                -- try_free_pages, do_wait, do_sleep
    PROC_RUNNABLE   :   runnable(maybe running) -- proc_init, wakeup_proc,
    PROC_ZOMBIE     :   almost dead             -- do_exit

-----------------------------
process state changing:

  alloc_proc                                 RUNNING
      +                                   +--<----<--+
      +                                   + proc_run +
      V                                   +-->---->--+
PROC_UNINIT -- proc_init/wakeup_proc --> PROC_RUNNABLE -- try_free_pages/do_wait/do_sleep --> PROC_SLEEPING --
                                           A      +                                                           +
                                           |      +--- do_exit --> PROC_ZOMBIE                                +
                                           +                                                                  +
                                           -----------------------wakeup_proc----------------------------------
-----------------------------
process relations
parent:           proc->parent  (proc is children)
children:         proc->cptr    (proc is parent)
older sibling:    proc->optr    (proc is younger sibling)
younger sibling:  proc->yptr    (proc is older sibling)
-----------------------------
related syscall for process:
SYS_exit        : process exit,                           -->do_exit
SYS_fork        : create child process, dup mm            -->do_fork-->wakeup_proc
SYS_wait        : wait process                            -->do_wait
SYS_exec        : after fork, process execute a program   -->load a program and refresh the mm
SYS_clone       : create child thread                     -->do_fork-->wakeup_proc
SYS_yield       : process flag itself need resecheduling, -- proc->need_sched=1, then scheduler will rescheule this process
SYS_sleep       : process sleep                           -->do_sleep
SYS_kill        : kill process                            -->do_kill-->proc->flags |= PF_EXITING
                                                                 -->wakeup_proc-->do_wait-->do_exit
SYS_getpid      : get the process's pid

*/

// the process set's list
list_entry_t proc_list;

#define HASH_SHIFT 10
#define HASH_LIST_SIZE (1 << HASH_SHIFT)
#define pid_hashfn(x) (hash32(x, HASH_SHIFT))

// has list for process set based on pid
static list_entry_t hash_list[HASH_LIST_SIZE];

// idle proc
struct proc_struct *idleproc = NULL;
// init proc
struct proc_struct *initproc = NULL;
// current proc
struct proc_struct *current = NULL;

static int nr_process = 0;

void kernel_thread_entry(void);
void forkrets(struct trapframe *tf);
void switch_to(struct context *from, struct context *to);


//lab6 function1-1 2411353 update alloc_proc

// alloc_proc - alloc a proc_struct and init all fields of proc_struct
static struct proc_struct *
alloc_proc(void)
{
    struct proc_struct *proc = kmalloc(sizeof(struct proc_struct));
    if (proc != NULL)
    {
        proc->state = PROC_UNINIT;
        proc->pid = -1;
        proc->runs = 0;
        proc->kstack = 0;
        proc->need_resched = 0;
        proc->parent = NULL;
        proc->mm = NULL;
        memset(&(proc->context), 0, sizeof(struct context));
        proc->tf = NULL;
        // kernel threads share the kernel address space, whose page table
        // root is recorded by its physical address (used to program satp)
        proc->pgdir = boot_pgdir_pa;
        proc->flags = 0;
        memset(proc->name, 0, sizeof(proc->name));
        list_init(&(proc->list_link));
        list_init(&(proc->hash_link));
        //lab5 function2 2412195: process relationship / waiting state fields
        proc->exit_code = 0;
        proc->wait_state = 0;
        proc->cptr = NULL;
        proc->yptr = NULL;
        proc->optr = NULL;

        // wakeup_proc will enqueue the process once creation is complete.
        proc->rq = NULL;
        list_init(&proc->run_link);
        proc->time_slice = 0;
        skew_heap_init(&proc->lab6_run_pool);
        proc->lab6_stride = 0;
        proc->lab6_priority = 1;
        //lab8 function1-1 2411353 update alloc_proc
        proc->filesp = NULL;
    }
    return proc;
}

// set_proc_name - set the name of proc
char *
set_proc_name(struct proc_struct *proc, const char *name)
{
    memset(proc->name, 0, sizeof(proc->name));
    return memcpy(proc->name, name, PROC_NAME_LEN);
}

// get_proc_name - get the name of proc
char *
get_proc_name(struct proc_struct *proc)
{
    static char name[PROC_NAME_LEN + 1];
    memset(name, 0, sizeof(name));
    return memcpy(name, proc->name, PROC_NAME_LEN);
}

// set_links - set the relation links of process
static void
set_links(struct proc_struct *proc)
{
    list_add(&proc_list, &(proc->list_link));
    proc->yptr = NULL;
    if ((proc->optr = proc->parent->cptr) != NULL)
    {
        proc->optr->yptr = proc;
    }
    proc->parent->cptr = proc;
    nr_process++;
}

// remove_links - clean the relation links of process
static void
remove_links(struct proc_struct *proc)
{
    list_del(&(proc->list_link));
    if (proc->optr != NULL)
    {
        proc->optr->yptr = proc->yptr;
    }
    if (proc->yptr != NULL)
    {
        proc->yptr->optr = proc->optr;
    }
    else
    {
        proc->parent->cptr = proc->optr;
    }
    nr_process--;
}

// get_pid - alloc a unique pid for process
static int
get_pid(void)
{
    static_assert(MAX_PID > MAX_PROCESS);
    struct proc_struct *proc;
    list_entry_t *list = &proc_list, *le;
    static int next_safe = MAX_PID, last_pid = MAX_PID;
    if (++last_pid >= MAX_PID)
    {
        last_pid = 1;
        goto inside;
    }
    if (last_pid >= next_safe)
    {
    inside:
        next_safe = MAX_PID;
    repeat:
        le = list;
        while ((le = list_next(le)) != list)
        {
            proc = le2proc(le, list_link);
            if (proc->pid == last_pid)
            {
                if (++last_pid >= next_safe)
                {
                    if (last_pid >= MAX_PID)
                    {
                        last_pid = 1;
                    }
                    next_safe = MAX_PID;
                    goto repeat;
                }
            }
            else if (proc->pid > last_pid && next_safe > proc->pid)
            {
                next_safe = proc->pid;
            }
        }
    }
    return last_pid;
}

//lab8 function1-2 2411353 update proc_run
//lab4 function3 2411353
// proc_run - make process "proc" running on cpu
//            save the current context, switch to the new page table and
//            restore the new process's context
void
proc_run(struct proc_struct *proc)
{
    if (proc != current)
    {
        bool intr_flag;
        struct proc_struct *prev = current, *next = proc;
        local_intr_save(intr_flag);
        {
            current = proc;
            lsatp(next->pgdir);
            flush_tlb();
            switch_to(&(prev->context), &(next->context));
        }
        local_intr_restore(intr_flag);
    }
}



// forkret -- the first kernel entry point of a new thread/process
// NOTE: the addr of forkret is setted in copy_thread function
//       after switch_to, the current proc will execute here.
static void
forkret(void)
{
    forkrets(current->tf);
}

// hash_proc - add proc into proc hash_list
static void
hash_proc(struct proc_struct *proc)
{
    list_add(hash_list + pid_hashfn(proc->pid), &(proc->hash_link));
}

// unhash_proc - delete proc from proc hash_list
static void
unhash_proc(struct proc_struct *proc)
{
    list_del(&(proc->hash_link));
}

// find_proc - find proc frome proc hash_list according to pid
struct proc_struct *
find_proc(int pid)
{
    if (0 < pid && pid < MAX_PID)
    {
        list_entry_t *list = hash_list + pid_hashfn(pid), *le = list;
        while ((le = list_next(le)) != list)
        {
            struct proc_struct *proc = le2proc(le, hash_link);
            if (proc->pid == pid)
            {
                return proc;
            }
        }
    }
    return NULL;
}


// kernel_thread - create a kernel thread using "fn" function
// NOTE: the contents of temp trapframe tf will be copied to
//       proc->tf in do_fork-->copy_thread function
int
kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags)
{
    struct trapframe tf;
    memset(&tf, 0, sizeof(struct trapframe));

    // kernel_thread_entry takes the entry from s0 and the argument from s1
    tf.gpr.s0 = (uintptr_t)fn;
    tf.gpr.s1 = (uintptr_t)arg;
    tf.epc = (uintptr_t)kernel_thread_entry;

    // return to supervisor mode with interrupts enabled after sret:
    // set SPP/SPIE and clear SIE, so sret restores SIE from SPIE.
    tf.status = (read_csr(sstatus) & ~(uintptr_t)SSTATUS_SIE) |
                SSTATUS_SPP | SSTATUS_SPIE;

    return do_fork(clone_flags | CLONE_VM, 0, &tf);
}

//lab5 function2 2412195: kernel_thread keeps the kernel-mode trapframe (S-mode entry
// through kernel_thread_entry).  Its child can later turn into a user process
// via user_main -> kernel_execve, which rewrites this trapframe for sret.


// setup_kstack - alloc pages with size KSTACKPAGE as process kernel stack
static int
setup_kstack(struct proc_struct *proc)
{
    struct Page *page = alloc_pages(KSTACKPAGE);
    if (page != NULL)
    {
        proc->kstack = (uintptr_t)page2kva(page);
        return 0;
    }
    return -E_NO_MEM;
}

// put_kstack - free the memory space of process kernel stack
static void
put_kstack(struct proc_struct *proc)
{
    free_pages(kva2page((void *)(proc->kstack)), KSTACKPAGE);
}

// setup_pgdir - alloc one page as PDT
static int
setup_pgdir(struct mm_struct *mm)
{
    struct Page *page;
    if ((page = alloc_page()) == NULL)
    {
        return -E_NO_MEM;
    }
    pde_t *pgdir = page2kva(page);
    memcpy(pgdir, boot_pgdir_va, PGSIZE);

    mm->pgdir = pgdir;
    return 0;
}

// put_pgdir - free the memory space of PDT
static void
put_pgdir(struct mm_struct *mm)
{
    free_page(kva2page(mm->pgdir));
}

// copy_files&put_files function used by do_fork in LAB8
// copy the files_struct from current to proc
static int
copy_files(uint32_t clone_flags, struct proc_struct *proc)
{
    struct files_struct *filesp, *old_filesp = current->filesp;
    assert(old_filesp != NULL);

    if (clone_flags & CLONE_FS)
    {
        filesp = old_filesp;
        goto good_files_struct;
    }

    int ret = -E_NO_MEM;
    if ((filesp = files_create()) == NULL)
    {
        goto bad_files_struct;
    }

    if ((ret = dup_files(filesp, old_filesp)) != 0)
    {
        goto bad_dup_cleanup_fs;
    }

good_files_struct:
    files_count_inc(filesp);
    proc->filesp = filesp;
    return 0;

bad_dup_cleanup_fs:
    files_destroy(filesp);
bad_files_struct:
    return ret;
}

// decrease the ref_count of files, and if ref_count==0, then destroy files_struct
static void
put_files(struct proc_struct *proc)
{
    struct files_struct *filesp = proc->filesp;
    if (filesp != NULL)
    {
        if (files_count_dec(filesp) == 0)
        {
            files_destroy(filesp);
        }
    }
}

// ------------------------------------------------------------------
// lab4 implementations merged from the lab4 branch
// ------------------------------------------------------------------
static int init_main(void *arg);                                    // defined below
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc); // defined below


// copy_thread - setup the trapframe on the process's kernel stack top and
//             - setup the kernel entry point and stack of process
static void
copy_thread(struct proc_struct *proc, uintptr_t esp, struct trapframe *tf)
{
    // place the trapframe just below the top of the new kernel stack
    proc->tf = (struct trapframe *)(proc->kstack + KSTACKSIZE) - 1;
    *(proc->tf) = *tf;

    // a child process returns 0 from fork
    proc->tf->gpr.a0 = 0;
    // for a kernel thread (esp == 0), run on top of its own kernel stack
    proc->tf->gpr.sp = (esp == 0) ? (uintptr_t)(proc->tf) : esp;

    // after switch_to, a new thread enters forkret, which restores the
    // trapframe through forkrets.
    proc->context.ra = (uintptr_t)forkret;
    proc->context.sp = (uintptr_t)(proc->tf);
}

//lab8 function1-3 2411353 update do_fork
// do_fork - create a new child process/thread for current process/thread
//           return the child's pid on success, or a negative error code
int
do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)
{
    int ret = -E_NO_FREE_PROC;
    struct proc_struct *proc;

    if (nr_process >= MAX_PROCESS)
    {
        goto fork_out;
    }

    ret = -E_NO_MEM;
    if ((proc = alloc_proc()) == NULL)
    {
        goto fork_out;
    }
    proc->parent = current;

    if (setup_kstack(proc) != 0)
    {
        goto bad_fork_cleanup_proc;
    }
    if ((ret = copy_files(clone_flags, proc)) != 0)
        goto bad_fork_cleanup_kstack;
    if ((ret = copy_mm(clone_flags, proc)) != 0)
    {
        put_files(proc);
        goto bad_fork_cleanup_kstack;
    }
    copy_thread(proc, stack, tf);

    // link the new proc into the global list and the pid hash table
    // atomically with respect to the interrupt-based scheduler
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        proc->pid = get_pid();
        hash_proc(proc);
        // link into proc_list and set up the parent/child/sibling relations
        set_links(proc);
    }
    local_intr_restore(intr_flag);

    wakeup_proc(proc);

    ret = proc->pid;

fork_out:
    return ret;

bad_fork_cleanup_kstack:
    put_kstack(proc);
bad_fork_cleanup_proc:
    kfree(proc);
    goto fork_out;
}

// proc_init - set up the first kernel thread idleproc "idle" by itself and
//           - create the second kernel thread init_main
void
proc_init(void)
{
    int i;

    list_init(&proc_list);
    for (i = 0; i < HASH_LIST_SIZE; i++)
    {
        list_init(hash_list + i);
    }

    if ((idleproc = alloc_proc()) == NULL)
    {
        panic("cannot alloc idleproc.\n");
    }

    // idleproc is the current execution context, so it reuses bootstack
    // (and is not linked into proc_list; schedule() uses it as fallback)
    idleproc->pid = 0;
    idleproc->state = PROC_RUNNABLE;
    idleproc->kstack = (uintptr_t)bootstack;
    idleproc->need_resched = 1;
    set_proc_name(idleproc, "idle");
    nr_process++;

    idleproc->filesp = files_create();
    assert(idleproc->filesp != NULL);
    files_count_inc(idleproc->filesp);
    current = idleproc;

    int pid = kernel_thread(init_main, "Hello world!!", 0);
    if (pid <= 0)
    {
        panic("create init_main failed.\n");
    }

    initproc = find_proc(pid);
    if (initproc == NULL)
    {
        panic("find initproc failed.\n");
    }
    set_proc_name(initproc, "init");

    assert(idleproc != NULL && idleproc->pid == 0);
    assert(initproc != NULL && initproc->pid == 1);
}
//lab4 function3 2411353
// cpu_idle - the body of the idle thread: keep yielding the CPU whenever
//            some process asks for a reschedule
void
cpu_idle(void)
{
    while (1)
    {
        if (current->need_resched)
        {
            schedule();
        }
    }
}

//lab5 function2 2412195: user_main is defined after the KERNEL_EXECVE macros below.
static int user_main(void *);

// init_main - the second kernel thread used to create user_main kernel threads
static int
init_main(void *arg)
{
    char disk[] = "disk0:";
    assert(vfs_set_bootfs(disk) == 0);
    // Create the transitional kernel thread that execve()s the first user
    // program.  It is a child of initproc, so initproc can wait for it and
    // for any grandchildren reparented to initproc when they exit.
    int pid = kernel_thread(user_main, NULL, 0);
    if (pid <= 0)
    {
        panic("create user_main failed.\n");
    }

    // Reap every user-mode process.  do_wait() sleeps (and schedules) while
    // children are still alive, and returns 0 each time it reaps a zombie.
    while (do_wait(0, NULL) == 0)
    {
    }

    cprintf("all user-mode processes have quit.\n");
    assert(initproc->cptr == NULL && initproc->yptr == NULL && initproc->optr == NULL);
    assert(nr_process == 2);
    assert(list_next(&proc_list) == &(initproc->list_link));
    assert(list_prev(&proc_list) == &(initproc->list_link));
#ifdef CHECK_MAPPINGS
    extern void mapping_check(void);
    mapping_check();
#endif
    fs_cleanup();
#ifdef CHECK_MAPPINGS
    sbi_shutdown();
#endif
    return 0;
}

//lab5 function3 2412352

// copy_mm - according to clone_flags, share or duplicate the memory space
//           of current process (the parent) for the new process 'proc'
//           - CLONE_VM       : share the parent's mm, only increase mm_count;
//                              proc->pgdir is identical to the parent's
//           - normal fork    : build a fresh mm with its own page table root,
//                              then copy the vma list and all mapped pages
//           - kernel thread  : current->mm == NULL, keep proc->mm == NULL and
//                              the kernel page table root set by alloc_proc
static int
copy_mm(uint32_t clone_flags, struct proc_struct *proc)
{
    struct mm_struct *mm, *oldmm = current->mm;

    // current is a kernel thread: no user address space to copy.
    // proc keeps mm == NULL and pgdir == boot_pgdir_pa (from alloc_proc)
    if (oldmm == NULL)
    {
        return 0;
    }

    // CLONE_VM: share the parent's address space
    if (clone_flags & CLONE_VM)
    {
        mm = oldmm;
        goto good_mm;
    }

    int ret = -E_NO_MEM;
    if ((mm = mm_create()) == NULL)
    {
        goto bad_mm;
    }
    if (setup_pgdir(mm) != 0)
    {
        goto bad_cleanup_mm;
    }
    // Hold the parent mm lock while copying mappings.
    lock_mm(oldmm);
    {
        ret = dup_mmap(mm, oldmm);
    }
    unlock_mm(oldmm);
    if (ret != 0)
    {
        goto bad_cleanup_mmap;
    }

good_mm:
    mm_count_inc(mm);
    proc->mm = mm;
    // pgdir records the physical address of the page table root (for satp)
    proc->pgdir = PADDR(mm->pgdir);
    return 0;

bad_cleanup_mmap:
    exit_mmap(mm);
    put_pgdir(mm);
bad_cleanup_mm:
    mm_destroy(mm);
bad_mm:
    // proc->mm stays NULL, nothing is left half-initialized
    return ret;
}


//lab5 function4 2412195
// do_exit - called by sys_exit
//   1. release the user address space (switch back to the kernel page table first)
//   2. become a zombie, store the exit code and wake the waiting parent
//   3. hand any children to initproc and yield the CPU for good
int do_exit(int error_code)
{
    if (current == idleproc)
    {
        panic("idleproc exit.\n");
    }
    if (current == initproc)
    {
        panic("initproc exit.\n");
    }

    struct mm_struct *mm = current->mm;
    if (mm != NULL)
    {
        // satp may still point at this mm's page table root; switch to the
        // kernel page table before unmapping/freeing it.
        lsatp(boot_pgdir_pa);
        flush_tlb();
        if (mm_count_dec(mm) == 0)
        {
            exit_mmap(mm);
            put_pgdir(mm);
            mm_destroy(mm);
        }
        current->mm = NULL;
    }
    put_files(current);
    current->filesp = NULL;
    current->state = PROC_ZOMBIE;
    current->exit_code = error_code;

    bool intr_flag;
    struct proc_struct *proc;
    local_intr_save(intr_flag);
    {
        // Ask the parent (if waiting for a child) to reclaim us.
        proc = current->parent;
        if (proc != NULL && proc->wait_state == WT_CHILD)
        {
            wakeup_proc(proc);
        }
        // Reparent our children to initproc so none is left unclaimed.
        while (current->cptr != NULL)
        {
            proc = current->cptr;
            current->cptr = proc->optr;
            proc->yptr = NULL;
            if ((proc->optr = initproc->cptr) != NULL)
            {
                initproc->cptr->yptr = proc;
            }
            proc->parent = initproc;
            initproc->cptr = proc;
            if (proc->state == PROC_ZOMBIE && initproc->wait_state == WT_CHILD)
            {
                wakeup_proc(initproc);
            }
        }
    }
    local_intr_restore(intr_flag);

    schedule();
    panic("do_exit will not return!! %d.\n", current->pid);
}

//lab5 function4 2412195
// do_yield - ask the scheduler to run somebody else at the next opportunity
int do_yield(void)
{
    current->need_resched = 1;
    return 0;
}

//lab5 function4 2412195
// do_kill - mark a process as exiting; a user-mode process will notice the
//           flag on its next trap and call do_exit(), a waiting process is
//           woken up so it can check the flag immediately.
int do_kill(int pid)
{
    struct proc_struct *proc;
    if ((proc = find_proc(pid)) != NULL)
    {
        if (!(proc->flags & PF_EXITING))
        {
            proc->flags |= PF_EXITING;
            if (proc->wait_state & WT_INTERRUPTED)
            {
                wakeup_proc(proc);
            }
            return 0;
        }
        return -E_KILLED;
    }
    return -E_INVAL;
}

//lab5 function4 2412195
// do_wait - wait for a child (pid == 0 means any child) to become a zombie,
//           then collect its exit code and release its remaining resources.
int do_wait(int pid, int *code_store)
{
    struct mm_struct *mm = current->mm;
    if (code_store != NULL &&
        !user_mem_check(mm, (uintptr_t)code_store, sizeof(int), 1))
    {
        return -E_INVAL;
    }

    struct proc_struct *proc;
    bool intr_flag, haskid;
repeat:
    haskid = 0;
    if (pid != 0)
    {
        proc = find_proc(pid);
        if (proc != NULL && proc->parent == current)
        {
            haskid = 1;
            if (proc->state == PROC_ZOMBIE)
            {
                goto found;
            }
        }
    }
    else
    {
        proc = current->cptr;
        for (; proc != NULL; proc = proc->optr)
        {
            haskid = 1;
            if (proc->state == PROC_ZOMBIE)
            {
                goto found;
            }
        }
    }
    if (haskid)
    {
        current->state = PROC_SLEEPING;
        current->wait_state = WT_CHILD;
        schedule();
        if (current->flags & PF_EXITING)
        {
            do_exit(-E_KILLED);
        }
        goto repeat;
    }
    return -E_BAD_PROC;

found:
    if (proc == idleproc || proc == initproc)
    {
        panic("wait idleproc or initproc.\n");
    }
    if (code_store != NULL)
    {
        *code_store = proc->exit_code;
    }
    local_intr_save(intr_flag);
    {
        unhash_proc(proc);
        remove_links(proc);
    }
    local_intr_restore(intr_flag);
    put_kstack(proc);
    kfree(proc);
    return 0;
}


// load_icode_read is used by load_icode in LAB8
static int
load_icode_read(int fd, void *buf, size_t len, off_t offset)
{
    int ret;
    if ((ret = sysfile_seek(fd, offset, LSEEK_SET)) != 0)
    {
        return ret;
    }
    if ((ret = sysfile_read(fd, buf, len)) != len)
    {
        return (ret < 0) ? ret : -1;
    }
    return 0;
}

//lab8 function3 2412352
static int load_icode(int fd, int argc, char **kargv)
{
    assert(current->mm == NULL);
    struct stat st;
    struct elfhdr elf;
    int ret = sysfile_fstat(fd, &st);
    if (ret != 0)
        return ret;
    if ((ret = load_icode_read(fd, &elf, sizeof(elf), 0)) != 0)
        return ret;
    if (elf.e_magic != ELF_MAGIC || elf.e_elf[0] != 2 || elf.e_elf[1] != 1 ||
        elf.e_machine != 243 || elf.e_type != 2 || elf.e_phentsize != sizeof(struct proghdr) ||
        elf.e_phoff > st.st_size ||
        elf.e_phnum > (st.st_size - elf.e_phoff) / sizeof(struct proghdr))
        return -E_INVAL_ELF;

    struct mm_struct *mm = mm_create();
    if (mm == NULL)
        return -E_NO_MEM;
    if ((ret = setup_pgdir(mm)) != 0) {
        mm_destroy(mm);
        return ret;
    }
    bool executable = 0;
    uintptr_t last = USERBASE;
    for (unsigned i = 0; i < elf.e_phnum; i++) {
        struct proghdr ph;
        ret = load_icode_read(fd, &ph, sizeof(ph), elf.e_phoff + i * sizeof(ph));
        if (ret != 0)
            goto fail;
        if (ph.p_type != ELF_PT_LOAD)
            continue;
        ret = -E_INVAL_ELF;
        if (ph.p_filesz > ph.p_memsz || ph.p_offset > st.st_size ||
            ph.p_filesz > st.st_size - ph.p_offset)
            goto fail;
        if (ph.p_memsz == 0)
            continue;
        // PT_LOAD segments are sorted by virtual address in the user ELF.
        if (ph.p_va < last || ph.p_va >= USTACKTOP - USTACKSIZE ||
            ph.p_memsz > USTACKTOP - USTACKSIZE - ph.p_va)
            goto fail;
        uintptr_t end = ph.p_va + ph.p_memsz, file_end = ph.p_va + ph.p_filesz;
        last = ROUNDUP(end, PGSIZE);
        uint32_t flags = 0, perm = PTE_U;
        if (ph.p_flags & ELF_PF_R) {
            flags |= VM_READ;
            perm |= PTE_R;
        }
        if (ph.p_flags & ELF_PF_W) {
            flags |= VM_WRITE;
            perm |= PTE_W | PTE_R;
        }
        if (ph.p_flags & ELF_PF_X) {
            flags |= VM_EXEC;
            perm |= PTE_X;
            if (elf.e_entry >= ph.p_va && elf.e_entry < end)
                executable = 1;
        }
        if (!flags)
            goto fail;
        if ((ret = mm_map(mm, ph.p_va, ph.p_memsz, flags, NULL)) != 0)
            goto fail;
        for (uintptr_t va = ROUNDDOWN(ph.p_va, PGSIZE); va < end; va += PGSIZE) {
            struct Page *page = pgdir_alloc_page(mm->pgdir, va, perm);
            if (!page) {
                ret = -E_NO_MEM;
                goto fail;
            }
            char *dst = page2kva(page);
            memset(dst, 0, PGSIZE);
            uintptr_t lo = va < ph.p_va ? ph.p_va : va;
            uintptr_t hi = va + PGSIZE < file_end ? va + PGSIZE : file_end;
            if (hi > lo) {
                ret = load_icode_read(fd, dst + (lo - va), hi - lo, ph.p_offset + (lo - ph.p_va));
                if (ret != 0)
                    goto fail;
            }
        }
    }
    if (!executable) {
        ret = -E_INVAL_ELF;
        goto fail;
    }

    ret = mm_map(mm, USTACKTOP - USTACKSIZE, USTACKSIZE, VM_READ | VM_WRITE | VM_STACK, NULL);
    if (ret != 0)
        goto fail;
    uintptr_t strings = USTACKTOP;
    for (int i = 0; i < argc; i++)
        strings -= strlen(kargv[i]) + 1;
    uintptr_t sp = ROUNDDOWN(strings - (argc + 2) * sizeof(uintptr_t), 16);
    // EXEC_MAX_ARG_NUM * (EXEC_MAX_ARG_LEN + 1) fits comfortably in USTACKSIZE.
    uintptr_t bottom = ROUNDDOWN(sp, PGSIZE) - 4 * PGSIZE;
    if (bottom < USTACKTOP - USTACKSIZE + PGSIZE) {
        ret = -E_INVAL;
        goto fail;
    }
    for (uintptr_t va = bottom; va < USTACKTOP; va += PGSIZE) {
        struct Page *page = pgdir_alloc_page(mm->pgdir, va, PTE_U | PTE_R | PTE_W);
        if (!page) {
            ret = -E_NO_MEM;
            goto fail;
        }
        memset(page2kva(page), 0, PGSIZE);
    }

    mm_count_inc(mm);
    current->mm = mm;
    current->pgdir = PADDR(mm->pgdir);
    lsatp(current->pgdir);
    flush_tlb();
    asm volatile("fence.i" ::: "memory");
    *(uintptr_t *)sp = argc;
    char **argv = (char **)(sp + sizeof(uintptr_t));
    for (int i = 0; i < argc; i++) {
        size_t len = strlen(kargv[i]) + 1;
        argv[i] = (char *)strings;
        memcpy(argv[i], kargv[i], len);
        strings += len;
    }
    argv[argc] = NULL;
    struct trapframe *tf = current->tf;
    memset(tf, 0, sizeof(*tf));
    tf->epc = elf.e_entry;
    tf->gpr.sp = sp;
    tf->gpr.a0 = argc;
    tf->gpr.a1 = (uintptr_t)argv;
    tf->status = (read_csr(sstatus) & ~SSTATUS_SPP) | SSTATUS_SPIE | SSTATUS_SUM;
    return 0;

fail:
    exit_mmap(mm);
    put_pgdir(mm);
    mm_destroy(mm);
    return ret;
}

// this function isn't very correct in LAB8
static void
put_kargv(int argc, char **kargv)
{
    while (argc > 0)
    {
        kfree(kargv[--argc]);
    }
}

static int
copy_kargv(struct mm_struct *mm, int argc, char **kargv, const char **argv)
{
    int i, ret = -E_INVAL;
    if (!user_mem_check(mm, (uintptr_t)argv, sizeof(const char *) * argc, 0))
    {
        return ret;
    }
    for (i = 0; i < argc; i++)
    {
        char *buffer;
        if ((buffer = kmalloc(EXEC_MAX_ARG_LEN + 1)) == NULL)
        {
            goto failed_nomem;
        }
        if (!copy_string(mm, buffer, argv[i], EXEC_MAX_ARG_LEN + 1))
        {
            kfree(buffer);
            goto failed_cleanup;
        }
        kargv[i] = buffer;
    }
    return 0;

failed_nomem:
    ret = -E_NO_MEM;
failed_cleanup:
    put_kargv(i, kargv);
    return ret;
}



// Lab5 exec uses the path and argv supplied by the Lab8 user library.

int do_execve(const char *name, int argc, const char **argv)
{
    if (argc < 1 || argc > EXEC_MAX_ARG_NUM)
        return -E_INVAL;
    struct mm_struct *mm = current->mm;
    char local_name[PROC_NAME_LEN + 1] = {0};
    char *kargv[EXEC_MAX_ARG_NUM];
    lock_mm(mm);
    if (name && !copy_string(mm, local_name, name, sizeof(local_name))) {
        unlock_mm(mm);
        return -E_INVAL;
    }
    int ret = copy_kargv(mm, argc, kargv, argv);
    unlock_mm(mm);
    if (ret != 0)
        return ret;

    files_closeall(current->filesp);
    int fd = sysfile_open(argv[0], O_RDONLY);
    if (fd < 0) {
        put_kargv(argc, kargv);
        return fd;
    }
    if (mm != NULL) {
        current->pgdir = boot_pgdir_pa;
        lsatp(boot_pgdir_pa);
        flush_tlb();
        current->mm = NULL;
        if (mm_count_dec(mm) == 0) {
            exit_mmap(mm);
            put_pgdir(mm);
            mm_destroy(mm);
        }
    }
    ret = load_icode(fd, argc, kargv);
    sysfile_close(fd);
    put_kargv(argc, kargv);
    if (ret != 0)
        do_exit(ret);
    set_proc_name(current, local_name);
    return 0;
}

static int kernel_execve(const char *name, const char **argv)
{
    int argc = 0;
    while (argv[argc] != NULL)
        argc++;
    int ret = do_execve(name, argc, argv);
    if (ret == 0)
        forkrets(current->tf);
    return ret;
}

#define __KERNEL_EXECVE(name, path, ...) ({              \
    const char *argv[] = {path, ##__VA_ARGS__, NULL};    \
    cprintf("kernel_execve: pid = %d, name = \"%s\".\n", \
            current->pid, name);                         \
    kernel_execve(name, argv);                           \
})

#define KERNEL_EXECVE(x, ...) __KERNEL_EXECVE(#x, #x, ##__VA_ARGS__)

#define KERNEL_EXECVE2(x, ...) KERNEL_EXECVE(x, ##__VA_ARGS__)

#define __KERNEL_EXECVE3(x, s, ...) KERNEL_EXECVE(x, #s, ##__VA_ARGS__)

#define KERNEL_EXECVE3(x, s, ...) __KERNEL_EXECVE3(x, s, ##__VA_ARGS__)


static int user_main(void *arg)
{
#ifdef TEST
    KERNEL_EXECVE2(TEST);
#else
    KERNEL_EXECVE(sh);
#endif
    panic("user_main execve failed");
}

// FOR LAB6, set the process's priority (bigger value will get more CPU time)
void lab6_set_priority(uint32_t priority)
{
    cprintf("set priority to %d\n", priority);
    if (priority == 0)
        current->lab6_priority = 1;
    else
        current->lab6_priority = priority;
}
// do_sleep - set current process state to sleep and add timer with "time"
//          - then call scheduler. if process run again, delete timer first.
int do_sleep(unsigned int time)
{
    if (time == 0)
    {
        return 0;
    }
    bool intr_flag;
    local_intr_save(intr_flag);
    timer_t __timer, *timer = timer_init(&__timer, current, time);
    current->state = PROC_SLEEPING;
    current->wait_state = WT_TIMER;
    add_timer(timer);
    local_intr_restore(intr_flag);

    schedule();

    del_timer(timer);
    return 0;
}
