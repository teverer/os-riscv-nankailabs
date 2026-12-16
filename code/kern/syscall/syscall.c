#include <unistd.h>
#include <proc.h>
#include <syscall.h>
#include <trap.h>
#include <stdio.h>
#include <pmm.h>
#include <assert.h>
#include <clock.h>
#include <vmm.h>
#include <error.h>

//lab5 function1 2411353
// Each sys_* handler receives the five arguments a1..a5 of the current
// system call and returns the value to be put back into the user's a0.
static int sys_exit(uint64_t arg[])
{
    return do_exit((int)arg[0]);
}

static int sys_fork(uint64_t arg[])
{
    // The child inherits the caller's trapframe and returns 0 from fork.
    struct trapframe *tf = current->tf;
    return do_fork(0, tf->gpr.sp, tf);
}

// COW fork is requested explicitly through SYS_clone(CLONE_COW); sys_fork
// keeps the original full-copy behaviour.
static int sys_clone(uint64_t arg[])
{
    struct trapframe *tf = current->tf;
    return do_fork((uint32_t)arg[0], tf->gpr.sp, tf);
}

static int sys_cowtest(uint64_t arg[])
{
    cow_selftest();
    return 0;
}

static int sys_wait(uint64_t arg[])
{
    int pid = (int)arg[0];
    int *store = (int *)arg[1];
    // code_store is an optional out-parameter, so it only needs checking
    // when the user actually passes one.
    if (store != NULL &&
        !user_mem_check(current->mm, (uintptr_t)store, sizeof(int), 1))
    {
        return -E_INVAL;
    }
    return do_wait(pid, store);
}

static int sys_exec(uint64_t arg[])
{
    uintptr_t name = arg[0], len = arg[1];
    uintptr_t binary = arg[2], size = arg[3];

    // name and binary are user pointers: validate them before dereferencing.
    if (!user_mem_check(current->mm, name, len, 0) ||
        !user_mem_check(current->mm, binary, size, 0))
    {
        return -E_INVAL;
    }
    return do_execve((const char *)name, len,
                     (unsigned char *)binary, size);
}

static int sys_yield(uint64_t arg[])
{
    return do_yield();
}

static int sys_kill(uint64_t arg[])
{
    return do_kill((int)arg[0]);
}

static int sys_getpid(uint64_t arg[])
{
    return current->pid;
}

static int sys_putc(uint64_t arg[])
{
    cputchar((int)arg[0]);
    return 0;
}

static int sys_pgdir(uint64_t arg[])
{
    // This port has no kernel-side print_pgdir(); the user wrapper only
    // expects the call to succeed.  The page table is already printed by
    // the user-program side if needed.
    return 0;
}

static int sys_gettime(uint64_t arg[]){
    return (int)ticks*10;
}
static int sys_lab6_set_priority(uint64_t arg[]){
    uint64_t priority = (uint64_t)arg[0];
    lab6_set_priority(priority);
    return 0;
}
static int (*syscalls[])(uint64_t arg[]) = {
    [SYS_exit]              sys_exit,
    [SYS_fork]              sys_fork,
    [SYS_clone]             sys_clone,
    [SYS_cowtest]           sys_cowtest,
    [SYS_wait]              sys_wait,
    [SYS_exec]              sys_exec,
    [SYS_yield]             sys_yield,
    [SYS_kill]              sys_kill,
    [SYS_getpid]            sys_getpid,
    [SYS_putc]              sys_putc,
    [SYS_pgdir]             sys_pgdir,
    [SYS_gettime]           sys_gettime,
    [SYS_lab6_set_priority]  sys_lab6_set_priority,
};

#define NUM_SYSCALLS        ((sizeof(syscalls)) / (sizeof(syscalls[0])))

//lab5 function1 2411353
// syscall - dispatch the system call recorded in the current trapframe.
// a0 holds the call number, a1..a5 the arguments; the result goes back
// into a0, so it is visible to the user program after sret.
void syscall(void)
{
    struct trapframe *tf = current->tf;
    uint64_t arg[5] = {
        tf->gpr.a1, tf->gpr.a2, tf->gpr.a3, tf->gpr.a4, tf->gpr.a5,
    };
    uint64_t num = tf->gpr.a0;

    // Compare as unsigned: this rejects both negative and out-of-range
    // numbers without truncating a0 to 32 bits.  The table is sparse, so
    // an in-range entry may still be NULL.
    if (num < NUM_SYSCALLS && syscalls[num] != NULL)
    {
        tf->gpr.a0 = syscalls[num](arg);
    }
    else
    {
        tf->gpr.a0 = -E_INVAL;
    }
}
