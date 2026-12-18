//lab6 challenge1 2412195
#include <stdio.h>
#include <ulib.h>

// Each batch contains the same total amount of work. Never use elapsed
// wall time as a stopping condition: time spent waiting is not CPU work.
static const unsigned int batches[][3] = {
    {5, 3, 1},
    {1, 3, 5},
    {3, 3, 3},
};

static void compute(unsigned int units)
{
    volatile unsigned int value = 1;
    for (unsigned int i = 0; i < units * 20000000U; i++)
    {
        value = value * 1664525U + 1013904223U;
    }
}

int main(void)
{
    for (int round = 1; round <= 3; round++)
    {
        for (int batch = 0; batch < sizeof(batches) / sizeof(batches[0]); batch++)
        {
            int pids[3];
            cprintf("batch=%d round=%d\n", batch, round);
            for (int i = 0; i < 3; i++)
            {
                unsigned int work = batches[batch][i];
                lab6_setpriority(work);
                pids[i] = fork();
                assert(pids[i] >= 0);
                if (pids[i] == 0)
                {
                    compute(work);
                    exit(work);
                }
            }
            for (int i = 0; i < 3; i++)
            {
                int status;
                assert(waitpid(pids[i], &status) == 0);
                assert(status == batches[batch][i]);
            }
        }
    }
    cprintf("schedbench pass.\n");
    return 0;
}
