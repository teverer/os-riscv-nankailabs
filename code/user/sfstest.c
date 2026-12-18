//lab8 function2 2412195: run "sfstest" in sh.
#include <ulib.h>
#include <stdio.h>
#include <file.h>
#include <unistd.h>
#include <stat.h>

#define SIZE (2 * 4096 + 73)
static unsigned char data[SIZE], check[SIZE];

int main(void)
{
    int fd = open("sfs-check", O_CREAT | O_RDWR | O_TRUNC);
    assert(fd >= 0);
    for (int i = 0; i < SIZE; i++)
        data[i] = (i * 17 + 3) % 251;
    assert(write(fd, data, 17) == 17);
    assert(write(fd, data + 17, SIZE - 17) == SIZE - 17);
    assert(seek(fd, 17, LSEEK_SET) == 0);
    assert(read(fd, check, SIZE) == SIZE - 17);
    for (int i = 0; i < SIZE - 17; i++)
        assert(check[i] == data[i + 17]);
    assert(read(fd, check, 1) == 0);
    assert(write(fd, data, 0) == 0);
    struct stat st;
    assert(fstat(fd, &st) == 0 && st.st_size == SIZE);
    cprintf("SFS: unaligned, cross-block, EOF, size=%d pass.\n", SIZE);

    assert(seek(fd, 4090, LSEEK_SET) == 0);
    int pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        assert(read(fd, check, 32) == 32);
        for (int i = 0; i < 32; i++)
            assert(check[i] == data[i + 4090]);
        exit(0);
    }
    int status;
    assert(waitpid(pid, &status) == 0 && status == 0);
    assert(close(fd) == 0);
    cprintf("sfstest pass. inherited fd verified.\n");
    return 0;
}
