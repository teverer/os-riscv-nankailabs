// Lab9 Challenge 2 2412195. Run "mapshare" from sh or make challenge2.
#include <ulib.h>
#include <stdio.h>
#include <file.h>
#include <unistd.h>
#include <stat.h>

#define PAGE 4096
#define RW (PROT_READ | PROT_WRITE)
#define DATA "/map-data"
static unsigned char data[PAGE + 23];

static void reap(int pid)
{
    int code;
    assert(waitpid(pid, &code) == 0 && code == 0);
}

static void check_byte(int fd, off_t pos, unsigned char value)
{
    unsigned char got;
    assert(seek(fd, pos, LSEEK_SET) == 0);
    assert(read(fd, &got, 1) == 1 && got == value);
}

static void shared_file(int fd)
{
    volatile unsigned char *a = mmap(NULL, sizeof(data), RW, MAP_SHARED, fd, 0);
    assert((void *)a != MAP_FAILED && a[0] == 11 && a[PAGE] == 22);
    volatile int *phase = mmap(NULL, PAGE, RW, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    assert((void *)phase != MAP_FAILED && *phase == 0);
    a[0] = 41;
    int pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        // Force a new fault through a separately opened descriptor.
        assert(munmap((void *)a, sizeof(data)) == 0);
        int other = open(DATA, O_RDWR);
        assert(other >= 0);
        unsigned char *b = mmap(NULL, PAGE, RW, MAP_SHARED, other, PAGE);
        assert(b != MAP_FAILED && b[0] == 22);
        unsigned char *c = mmap(NULL, PAGE, RW, MAP_SHARED, other, 0);
        assert(c != MAP_FAILED && c[0] == 41);
        assert(close(other) == 0);
        b[0] = 52;
        c[0] = 51;
        *phase = 1;
        while (*phase != 2) yield();
        assert(c[3] == 53);
        assert(munmap(c, PAGE) == 0);
        exit(0); // second page must be written back by exit_mmap
    }
    while (*phase != 1) yield();
    assert(a[0] == 51 && a[PAGE] == 52); // child still holds both mappings
    a[3] = 53;
    *phase = 2;
    reap(pid);
    assert(munmap((void *)phase, PAGE) == 0);
    cprintf("[mmap] independent opens, fork and page offsets: PASS\n");

    check_byte(fd, PAGE, 52);
    a[1] = 61;
    check_byte(fd, 1, 61);
    unsigned char value = 62;
    assert(seek(fd, 2, LSEEK_SET) == 0 && write(fd, &value, 1) == 1);
    assert(a[2] == 62);
    assert(munmap((void *)a, sizeof(data)) == 0);
    // No mappings left: read from SFS after cache eviction.
    check_byte(fd, 0, 51);
    check_byte(fd, 1, 61);
    check_byte(fd, 2, 62);
    check_byte(fd, PAGE, 52);
    struct stat st;
    assert(fstat(fd, &st) == 0 && st.st_size == sizeof(data));
    cprintf("[mmap] read/write coherence, munmap/exit and EOF: PASS\n");
}

static void private_file(void)
{
    int fd = open(DATA, O_RDONLY);
    assert(fd >= 0);
    assert(mmap(NULL, PAGE, RW, MAP_SHARED, fd, 0) == MAP_FAILED);
    assert(mmap(NULL, PAGE, PROT_READ, MAP_PRIVATE | MAP_SHARED, fd, 0) == MAP_FAILED);
    assert(mmap(NULL, PAGE, PROT_READ, 0, fd, 0) == MAP_FAILED);
    unsigned char *p = mmap(NULL, PAGE, RW, MAP_PRIVATE, fd, 0);
    unsigned char *q = mmap(NULL, PAGE, PROT_READ, MAP_SHARED, fd, 0);
    assert(p != MAP_FAILED && q != MAP_FAILED && p[0] == 51 && q[0] == 51);
    p[0] = 71;
    assert(q[0] == 51);
    int pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        assert(p[0] == 71);
        p[0] = 72;
        assert(p[0] == 72 && q[0] == 51);
        exit(0);
    }
    reap(pid);
    assert(p[0] == 71);
    p[0] = 73;
    assert(p[0] == 73 && q[0] == 51);
    assert(munmap(p, PAGE) == 0 && munmap(q, PAGE) == 0);
    check_byte(fd, 0, 51);
    assert(close(fd) == 0);
    cprintf("[mmap] permissions, private file and fork COW: PASS\n");
}

static void anonymous(void)
{
    volatile int *shared = mmap(NULL, 2 * PAGE, RW, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    int *priv = mmap(NULL, PAGE, RW, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert((void *)shared != MAP_FAILED && priv != MAP_FAILED);
    shared[0] = 80;
    *priv = 90;
    int pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        assert(shared[0] == 80 && *priv == 90);
        shared[0] = 81;
        shared[PAGE / sizeof(int)] = 82; // first touched after fork
        *priv = 91;
        assert(*priv == 91);
        exit(0);
    }
    reap(pid);
    assert(shared[0] == 81 && shared[PAGE / sizeof(int)] == 82 && *priv == 90);
    assert(munmap((void *)shared, 2 * PAGE) == 0 && munmap(priv, PAGE) == 0);
    cprintf("[mmap] shared anonymous, late fault and private COW: PASS\n");
}

int main(void)
{
    int fd = open(DATA, O_RDWR | O_TRUNC);
    assert(fd >= 0);
    data[0] = 11;
    data[PAGE] = 22;
    assert(write(fd, data, sizeof(data)) == sizeof(data));
    shared_file(fd);
    assert(close(fd) == 0);
    private_file();
    anonymous();
    for (int i = 0; i < 64; i++) {
        int ro = open(DATA, O_RDONLY);
        assert(ro >= 0);
        unsigned char *p = mmap(NULL, PAGE, RW, MAP_PRIVATE, ro, 0);
        assert(p != MAP_FAILED && close(ro) == 0);
        p[0] = i;
        assert(p[0] == i && munmap(p, PAGE) == 0);
    }
    cprintf("[mmap] 64 close-before-fault cycles: PASS\n");
    return 0;
}
