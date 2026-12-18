// Lab9 function3 2411353: preserve adjacent mappings and live file references.
#include <ulib.h>
#include <stdio.h>
#include <error.h>
#include <unistd.h>
#include <file.h>

#define PAGE 4096

int main(void)
{
    int flags = MAP_PRIVATE | MAP_ANONYMOUS;
    int *a = mmap((void *)0x20000000, 2 * PAGE, PROT_READ | PROT_WRITE, flags, -1, 0);
    int *b = mmap((void *)0x20002000, PAGE, PROT_READ | PROT_WRITE, flags, -1, 0);
    int *c = mmap((void *)0x20400000, PAGE, PROT_READ | PROT_WRITE, flags, -1, 0);
    assert(a == (void *)0x20000000 && b == (void *)0x20002000 && c == (void *)0x20400000);
    assert(*a == 0 && *b == 0 && *c == 0);
    *a = 11;
    *b = 22;
    *c = 33;
    assert(munmap(a, PAGE) < 0 && munmap(a, 3 * PAGE) < 0 && *a == 11);
    assert(munmap(a, 2 * PAGE) == 0 && munmap(a, 2 * PAGE) < 0);
    assert(*b == 22 && munmap(b, PAGE) == 0);
    assert(*c == 33 && munmap(c, PAGE) == 0);
    cprintf("munmap neighbors and rejected ranges: PASS\n");

    int fd = open("/hello", O_RDONLY);
    assert(fd >= 0);
    unsigned char *elf = mmap(NULL, PAGE, PROT_READ, MAP_PRIVATE, fd, 0);
    assert(elf != MAP_FAILED && close(fd) == 0);
    int pid = fork(), status;
    assert(pid >= 0);
    if (pid == 0) {
        assert(elf[0] == 0x7f && elf[1] == 'E' && elf[2] == 'L' && elf[3] == 'F');
        exit(0);
    }
    assert(munmap(elf, PAGE) == 0);
    assert(waitpid(pid, &status) == 0 && status == 0);
    cprintf("mmap after close and fork: PASS\n");

    // A protection fault on a present, read-only page must not trigger swap-in.
    pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        volatile int *ro = mmap(NULL, PAGE, PROT_READ, flags, -1, 0);
        assert((void *)ro != MAP_FAILED && *ro == 0);
        *ro = 1;
        exit(1);
    }
    assert(waitpid(pid, &status) == 0 && status == -E_INVAL);
    cprintf("read-only write rejected: PASS\n");
    return 0;
}
