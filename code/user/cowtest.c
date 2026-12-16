#include <ulib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define COW_TEST_PGSIZE 4096

/* Page-aligned BSS buffer: its mapping is private after a COW fork. */
static char cow_buf[COW_TEST_PGSIZE] __attribute__((aligned(COW_TEST_PGSIZE)));

int
main(void)
{
    /* Kernel-side assertions: refcount, last mapping, invalid faults and
     * both Dirty COW modes in one kernel image. */
    assert(cowtest() == 0);

    memset(cow_buf, 'A', COW_TEST_PGSIZE);
    cow_buf[1000] = 'P';

    int pid = cowfork();
    assert(pid >= 0);
    if (pid == 0)
    {
        // The child first reads the shared, read-only page.
        if (cow_buf[0] != 'A' || cow_buf[1000] != 'P')
        {
            panic("child sees wrong shared data\n");
        }
        cprintf("[Test COW Child Read] PASS\n");
        // These stores trigger COW faults and must stay private.
        cow_buf[0] = 'C';
        cow_buf[1000] = 'C';
        if (cow_buf[0] != 'C' || cow_buf[1000] != 'C')
        {
            panic("child write did not succeed\n");
        }
        exit(0);
    }
    assert(wait() == 0);
    if (cow_buf[0] != 'A' || cow_buf[1000] != 'P')
    {
        panic("child write leaked into parent\n");
    }
    cprintf("[Test COW Parent Isolated] PASS\n");

    // The parent writes after its only mapping is gone: no copy is needed.
    cow_buf[0] = 'Q';
    pid = cowfork();
    assert(pid >= 0);
    if (pid == 0)
    {
        if (cow_buf[0] != 'Q')
        {
            panic("child sees stale parent data\n");
        }
        exit(0);
    }
    assert(wait() == 0);
    cprintf("[Test COW Bidirectional Isolation] PASS\n");

    cprintf("cowtest pass.\n");
    return 0;
}
