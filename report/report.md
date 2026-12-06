# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|---|---|
| **实验名称** | Lab 5：用户进程与系统调用 |
| **小组成员** | 2411353-李行阳、2412195-邵毅、2412352-王治中 |
| **完成日期** | 2026-12-06 |

### 小组分工

| 成员 | 负责的练习/模块 |
|---|---|
| 2411353-李行阳 | 模块一、S/U 双向 `RESTORE_ALL`、分支任务、Challenge 2 |
| 2412195-邵毅 | 模块二、模块四 |
| 2412352-王治中 | 模块三、Challenge 1 |

各成员完成对应部分及报告内容，李行阳负责统一整合。

---

## 一、实验目的

Lab 4 建立的内核线程全部运行在 S 态，执行流之间共用一个内核地址空间。本实验在此基础上引入 U 态用户进程：用户程序在受限特权级运行，需要内核服务时通过 `ecall` 进入内核，由内核完成进程管理与虚拟内存管理，结果写回 `trapframe`，再由 `sret` 返回用户态。

本实验的主要目的是：

1. 理解 RISC-V 的 U/S 特权级隔离与陷入返回机制：`ecall`、`sret` 如何完成特权级切换，`sepc`、`scause`、`sstatus`、`sscratch` 在切换过程中的作用。
2. 掌握系统调用的完整链路：用户库把调用号和参数放入约定寄存器，异常入口识别用户 `ecall`，内核按 `a0` 分发到具体 `sys_*`，结果写回 `trapframe` 后由 `sret` 带回用户态。
3. 理解第一个用户进程的建立过程：`kernel_execve` 为什么必须借助 `forkrets` 进入异常返回路径，`load_icode` 如何解析 ELF、建立用户地址空间并设置 `trapframe`。
4. 理解用户进程的复制与退出：`fork` 如何复制地址空间和运行上下文，`exit` 如何完成资源回收、僵尸态转换与父进程回收。
5. 理解写时复制，即 Copy-on-Write 机制：`fork` 如何共享只读页、写缺页时如何复制私有页，以及 Dirty COW 竞争条件的成因与修复。

具体地，本实验需要完成：

- `kern/trap/trap.c` 的 `exception_handler` 与 `kern/syscall/syscall.c` 的系统调用分发和 `sys_*`，对应功能模块一；
- `kern/process/proc.c` 中第一个用户进程的创建与加载链，对应功能模块二；
- `kern/process/proc.c`、`kern/mm/vmm.c`、`kern/mm/pmm.c` 中的进程复制链，对应功能模块三；
- `kern/process/proc.c` 中的 `do_exit`/`do_yield`/`do_kill`，对应功能模块四；
- 把 lab3 的纯内核 `RESTORE_ALL` 扩展为 S/U 双向恢复；
- Challenge 1：实现 COW 机制、写保护缺页处理与 Dirty COW 模拟测试；
- 分支任务：用双重 gdb 调试 `ecall`/`sret`；Challenge 2：说明用户程序的预加载时机。

---

## 二、实验环境

本实验使用的 AI 工具：

| 成员 | AI 编程工具 | 底层模型 | 备注 |
|---|---|---|---|
| 2411353-李行阳 | Claude Code 终端 | DeepSeek-V4.1-flash | |
| 2412195-邵毅 | DeepSeek Harness Web UI | DeepSeek-flash | |
| 2412352-王治中 | ZCode 终端 Agent | GLM-5.3-Flash | |

---

## 三、实验整体逻辑分析

### 3.1 本章节的逻辑主线

Lab 4 的内核只有一张内核页表和若干内核线程，所有执行流都处于 S 态。Lab 5 要在这套进程框架上增加一条从 U 态进入内核、再回到 U 态的完整通路，因此本章围绕四条主线展开：

- **系统调用是用户程序请求内核服务的唯一入口**：用户程序不能直接调用内核函数，只能把调用号和参数放进约定寄存器并执行 `ecall`；内核识别后按调用号分发、完成语义处理，再把结果放回用户可见的返回寄存器，由 `sret` 回到用户态。
- **第一个用户进程的陷入现场由内核直接构造**：内核启动时始终在 S 态，第一次进入 U 态不能依靠用户 `ecall`；内核先用一条过渡线程把新程序装好，并构造一份 `SPP=0` 的 `trapframe`，再通过异常返回路径完成第一次特权级下降。
- **用户进程的复制包含地址空间复制**：`fork` 除复制进程控制块、内核栈和现场外，还要复制虚拟内存区间与页表映射，使子进程拥有独立的用户地址空间。
- **用户进程的退出与回收分属子、父两个进程**：退出方释放用户地址空间、把进程置为僵尸并唤醒父进程；PCB 与内核栈由父进程在等待时完成最后回收。
- **写时复制把物理页复制推迟到写操作**：父子进程先共享只读页并置 `PTE_COW` 标记，写缺页时才复制私有页；同时要处理映射并发变化带来的 Dirty COW 风险。

四条主线与 COW 扩展合起来是一条完整链路：用户程序 `ecall` 进入内核 → 内核完成进程与虚拟内存管理 → 结果写回 `trapframe`，由 `sret` 返回用户态。

### 3.2 功能的逐步实现

1. **模块一，系统调用**：补齐用户 `ecall` 的异常分支、系统调用分发表与九个具体调用，并扩展返回路径，保证 U→S→U 往返时关键 CSR 和两个栈都能正确恢复。
2. **模块二，第一个用户进程**：从空闲进程出发建立初始化线程，再由过渡线程以 `kernel_execve` 装载镜像内嵌的用户 ELF，写好用户现场并切换页表，最后由 `sret` 进入 U 态。
3. **模块三，进程复制**：创建子进程时一并复制进程控制块、内核栈、地址空间和运行上下文；地址空间复制按虚拟内存区间进行，再逐页复制内容并建立新映射。
4. **模块四，退出与调度**：退出路径释放用户地址空间、转入僵尸态并唤醒父进程，让出与终止分别处理主动放弃 CPU 和外部终止请求；时钟中断在返回用户态前设置重调度标志，使不让出的用户进程也能被抢占。
5. **Challenge 1，COW**：在普通 `fork` 之外增加写时复制路径，父子进程共享只读页并置 `PTE_COW` 标记；写缺页时复制私有页，并用 Dirty COW 注入验证竞态与修复。

与用户态往返直接相关的调用链如下：

```text
用户程序
  → user/libs/syscall.c: syscall(num, ...)   // a0=num, a1~a5=参数
  → ecall
  → __alltraps → SAVE_ALL               // 切到内核栈，保存 36 槽 trapframe
  → trap() → exception_handler()
  → CAUSE_USER_ECALL: tf->epc += 4; syscall()
  → syscalls[num](arg) → sys_* → do_*
  → __trapret → RESTORE_ALL             // 恢复 CSR/GPR；SPP=0 时重设 sscratch
  → sret                                // 回到用户态 ecall+4
```

第一个用户进程的启动链如下：

```text
kern_init()
  → proc_init()
      → alloc_proc()                    // idleproc（pid=0）
      → kernel_thread(init_main, ...)   // initproc（pid=1）
  → cpu_idle() → schedule() → proc_run() → switch_to()
  → forkret → forkrets → __trapret → sret → kernel_thread_entry
  → init_main()
      → kernel_thread(user_main, ...)   // pid=2 的内核线程
      → do_wait(0, NULL)                // 等待用户进程退出
  → user_main()
      → kernel_execve("exit", ...)
          → do_execve() → load_icode()  // 建 mm、装 ELF、设 trapframe、切 satp
          → forkrets(current->tf)       // 复用异常返回路径
              → __trapret → sret        // 第一次进入 U 态
```

---

## 四、实验内容与实现

本章按练习顺序说明四个功能模块、分支任务、Challenge 1 与 Challenge 2。每个模块包含负责人、功能描述、最终提示词、核心函数与实现理解，以及提示词的迭代过程。

### 功能模块一：用户态系统调用

**负责人：** 2411353-李行阳

#### 模块功能描述

**需要实现/修改的函数：**

```c
void exception_handler(struct trapframe *tf);
void syscall(void);
static int sys_exit(uint64_t arg[]);
static int sys_fork(uint64_t arg[]);
static int sys_wait(uint64_t arg[]);
static int sys_exec(uint64_t arg[]);
static int sys_yield(uint64_t arg[]);
static int sys_kill(uint64_t arg[]);
static int sys_getpid(uint64_t arg[]);
static int sys_putc(uint64_t arg[]);
static int sys_pgdir(uint64_t arg[]);
```

**功能说明：**

本模块负责把用户态通过 `ecall` 发起的请求接入内核，并把处理结果写回用户可见寄存器。涉及两个文件：

| 文件 | 函数 | 职责 |
|---|---|---|
| `kern/trap/trap.c` | `exception_handler` | 识别 `CAUSE_USER_ECALL`，前移 `epc` 并进入分发 |
| `kern/syscall/syscall.c` | `syscall` | 从当前 `trapframe` 取调用号和参数，查表分发 |
| `kern/syscall/syscall.c` | `sys_exit`～`sys_pgdir` | 把统一编号翻译成具体内核语义 |
| `kern/trap/trapentry.S` | `RESTORE_ALL` | 返回用户态时恢复 CSR/GPR，并重设 `sscratch` |

系统调用的寄存器约定与用户库一致：`a0` 保存调用号，`a1`～`a5` 保存参数，返回值写回 `a0`。分发表是稀疏数组，未实现或非法的编号必须返回 `-E_INVAL`，不能把空表项当作有效函数指针调用。涉及用户指针的参数必须先经 `user_mem_check` 校验，不能直接信任。

#### 最终提示词

以下是经过迭代优化后，最终成功实现该功能的提示词：

````text
[PROMPT]
在 ucore lab5 中实现功能模块一：用户态系统调用与 S/U 双向上下文恢复。
修改范围仅限 kern/trap/trap.c 的 exception_handler、kern/syscall/syscall.c 的
分发表与 sys_*、kern/trap/trapentry.S 的 RESTORE_ALL；保留 lab5 注释，
将 YOUR CODE 替换为学号，不修改测试、评分脚本、数据结构和其它模块。

[RELY]
current 与 current->tf；trapframe 的 gpr.a0~a5；libs/unistd.h 的 SYS_* 编号；
do_exit/do_fork/do_wait/do_execve/do_yield/do_kill；user_mem_check(mm,addr,len,write)；
cputchar；sscratch 约定（U 态运行时保存内核栈顶，S 态为 0）；
sstatus.SPP/SPIE；REGBYTES=8，trapframe 共 36 槽、288 字节。

[GUARANTEE]
void syscall(void)；static int sys_xxx(uint64_t arg[])；函数签名不变。
syscall 从 a0 取编号、a1~a5 取参数，结果写回 a0；非法或未实现编号返回 -E_INVAL。
exception_handler 对 CAUSE_USER_ECALL 先执行 epc += 4，再调用 syscall()。
RESTORE_ALL 在 SPP=0 时把 sp + 36*REGBYTES 写入 sscratch；SPP=1 时保持 0；
最后恢复 x2，再执行 sret。

[SPECIFICATION]
- sys_exit → do_exit(arg[0])；sys_fork → do_fork(0, current->tf->gpr.sp, current->tf)；
  sys_wait → store 非空时按写权限检查 sizeof(int)，再调用 do_wait；
  sys_exec → 对 name(len) 与 binary(size) 按读权限检查后调用 do_execve；
  sys_yield/sys_kill/sys_getpid/sys_putc 直接映射；sys_pgdir 在本移植没有内核
  print_pgdir 定义，返回 0。
- 边界：a0 为负数、越界或命中稀疏表空槽时返回 -E_INVAL；epc 只前移 4 字节；
  用户指针非法时返回 -E_INVAL，不进入对应 do_*。
- 验收：make 编译通过；test_lab5 的 [Test Syscall] PASS；用户程序经 ecall/sret 正常运行。
````

#### 核心函数与实现理解

**`exception_handler` 的用户 `ecall` 分支**，位置见 `kern/trap/trap.c`：

```c
//lab5 function1 2411353
case CAUSE_USER_ECALL:
    tf->epc += 4;   // ecall 是 4 字节标准指令，没有压缩形式
    syscall();      // 从 current->tf 取号、取参，结果写回 a0
    break;
```

`sepc` 在陷入时被硬件设置为 `ecall` 指令的地址。如果直接返回，`sret` 会再次执行同一条 `ecall`，形成死循环，因此必须先把 `epc` 前移一条指令。`ecall` 在 RISC-V 中没有压缩形式，固定 4 字节，所以这里不需要像 `ebreak` 那样判断指令长度。

**`syscall` 分发**，位置见 `kern/syscall/syscall.c`：

```c
void syscall(void)
{
    struct trapframe *tf = current->tf;
    uint64_t arg[5] = {
        tf->gpr.a1, tf->gpr.a2, tf->gpr.a3, tf->gpr.a4, tf->gpr.a5,
    };
    uint64_t num = tf->gpr.a0;

    if (num < NUM_SYSCALLS && syscalls[num] != NULL)
    {
        tf->gpr.a0 = syscalls[num](arg);
    }
    else
    {
        tf->gpr.a0 = -E_INVAL;
    }
}
```

分发使用无符号比较：`a0` 是 64 位寄存器，若先截断成 `int`，形如 `2^32 + 18` 的编号会被误判为合法的 18 号调用。分发表按 `SYS_*` 编号散列，中间存在大量空槽，因此除了范围检查还必须判断表项是否为 `NULL`。返回值统一写回 `tf->gpr.a0`，`RESTORE_ALL` 恢复通用寄存器时再把它装回用户 `a0`。

**九个 `sys_*`**，位置见 `kern/syscall/syscall.c`：

| 系统调用 | 实现 | 说明 |
|---|---|---|
| `sys_exit` | `do_exit(arg[0])` | 不返回，后续由调度器接管 |
| `sys_fork` | `do_fork(0, tf->gpr.sp, tf)` | 子进程继承父进程用户栈指针 |
| `sys_wait` | 校验 `store` 后 `do_wait(pid, store)` | `store == NULL` 表示不关心退出码 |
| `sys_exec` | 校验 `name`/`binary` 后 `do_execve` | 两个用户指针都必须可读 |
| `sys_yield` | `do_yield()` | 置 `need_resched`，延迟到 trap 返回前切换 |
| `sys_kill` | `do_kill(pid)` | 置目标 `PF_EXITING`，必要时唤醒 |
| `sys_getpid` | `current->pid` | 直接返回当前进程号 |
| `sys_putc` | `cputchar(arg[0])`，返回 0 | 用户 `cprintf` 的最终落点 |
| `sys_pgdir` | 返回 0 | 本移植只有 `pmm.h` 声明，没有内核实现 |

`sys_wait` 的 `store` 是可选输出参数，只有用户传了指针才检查它是否落在可写 VMA 内；`sys_exec` 的 `name` 与 `binary` 是输入参数，按读权限检查。`badarg` 中 `waitpid(pid, (void *)0xC0000000)` 期望返回非 0，正是依靠 `sys_wait` 的 `user_mem_check` 拒绝非法地址。

**S/U 双向 `RESTORE_ALL`**，位置见 `kern/trap/trapentry.S`：

```asm
LOAD s1, 32*REGBYTES(sp)      # sstatus
LOAD s2, 33*REGBYTES(sp)      # sepc
LOAD s3, 34*REGBYTES(sp)      # stval
LOAD s4, 35*REGBYTES(sp)      # scause

andi s0, s1, SSTATUS_SPP      # 只保留 SPP 位：1=S 态，0=U 态
bnez s0, _restore_context     # SPP=1（回内核）→ 保持 sscratch=0
_save_kernel_sp:
addi s0, sp, 36 * REGBYTES    # sp 是 trapframe 基址，+288 是内核栈顶
csrw sscratch, s0             # 下次从 U 态 trap 时用它找内核栈
_restore_context:
csrw sstatus, s1
csrw sepc, s2
csrw sbadaddr, s3
csrw scause, s4
```

`SAVE_ALL` 在入口处用 `csrrw sp, sscratch, sp` 判断来源：来自 U 态时，`sscratch` 保存内核栈顶，交换后 `sp` 直接指向内核栈，用户 `sp` 被存进 `trapframe` 的第 2 槽；来自 S 态时 `sscratch` 为 0，交换后 `sp` 为 0，再从 `sscratch` 取回内核栈。随后 `csrrw s0, sscratch, x0` 把 `sscratch` 清零，防止内核态递归异常误判来源。

返回时的问题在于：如果本次 trap 来自 U 态，即 `SPP=0`，`sscratch` 已被 `SAVE_ALL` 清零，必须重新写入内核栈顶，否则下一次用户 trap 会把用户栈当作内核栈使用。`sp` 此时指向 `trapframe` 基址，加上 288 字节正好是内核栈顶。`SPP=1` 时保持 `sscratch=0`，符合 S 态运行时 `sscratch` 为 0 的约定。通用寄存器中 `x2` 最后恢复，因为前面的 `LOAD` 仍以旧 `sp` 为基址。

分支任务的 gdb 停点确认了这条路径的存在：用户 `ecall` 位于 `0x800100`，返回时的 `sret` 位于 `__trapret` 的 `0xffffffffc0200f0e`。按 `SAVE_ALL`/`RESTORE_ALL` 源码，进入 `__alltraps` 时 `sscratch` 保存内核栈顶，执行 `csrrw` 后与用户 `sp` 交换；`SAVE_ALL` 减去 288 字节建立 `trapframe`；返回前 `RESTORE_ALL` 把内核栈顶写回 `sscratch`，最后从 `trapframe` 第 2 槽恢复用户 `sp`。本次截图没有读取这些寄存器的具体数值。

#### 实现迭代过程

本模块的实现经历了 2 次迭代，过程如下：

##### 第一次迭代

- **首版结果**：`exception_handler`、分发表和九个 `sys_*` 按上述 spec 生成，`make -k` 可编译；
- **复核发现**：`syscall` 中使用了 `int num = tf->gpr.a0`。`a0` 是 64 位寄存器，先截断成 32 位会把高 32 位非零的编号误判为合法调用，例如 `2^32 + 18` 会被当成 `SYS_getpid`；
- **边界检查**：分发表稀疏，仅判断 `num < NUM_SYSCALLS` 不足以排除空槽。

##### 第二次迭代

- **修正**：编号改为 `uint64_t` 并按无符号比较，同时增加 `syscalls[num] != NULL` 检查；非法编号统一返回 `-E_INVAL`；
- **验证**：`make -k` 中 `trapentry.S`、`trap.c`、`syscall.c` 均编译通过；队友模块补齐后 `make grade` 的 `[Test Syscall] PASS`，用户程序 `badarg` 也通过，说明 `user_mem_check` 与 `-E_INVAL` 路径正确。

**最终结果：**

- ✅ 三个文件编译通过；
- ✅ `[Test Syscall] PASS`；
- ✅ `make grade` 130/130，覆盖 `badarg`、`pgdir`、`exit` 等用户态用例。

---

### 功能模块二：创建并加载第一个用户进程

**负责人：** 2412195-邵毅

#### 模块功能描述

**需要实现/修改的函数：**

```c
static struct proc_struct *alloc_proc(void);
int kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags);
static int init_main(void *arg);
int do_wait(int pid, int *code_store);
static int user_main(void *arg);
static int kernel_execve(const char *name, unsigned char *binary, size_t size);
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size);
static int load_icode(unsigned char *binary, size_t size);
```

**功能说明：**

本模块在内核线程的基础上建立第一个用户进程。它位于 `kern/process/proc.c`，需要实现八个函数：

| 函数 | 职责 |
|---|---|
| `alloc_proc` | 分配并初始化一个干净的 PCB |
| `kernel_thread` | 把函数入口和参数包装成内核线程首次运行的 `trapframe` |
| `init_main` | 创建 `user_main`，并用 `do_wait` 等待用户进程退出 |
| `user_main` | 过渡内核线程，选择镜像内嵌的用户程序并调用 `kernel_execve` |
| `kernel_execve` | 完成 `do_execve` 后进入异常返回路径 |
| `do_execve` | 回收旧地址空间并触发新程序装载 |
| `load_icode` | 解析 ELF、建立用户地址空间、设置用户态 `trapframe` |
| `do_wait` | 等待并回收僵尸子进程 |

启动链为：

```text
proc_init()
  → alloc_proc()                         // idleproc
  → kernel_thread(init_main, "Hello world!!")
      → do_fork(... | CLONE_VM, 0, &tf)  // initproc
  → cpu_idle → schedule → proc_run → switch_to
  → forkret → forkrets → __trapret → sret → kernel_thread_entry
  → init_main()
      → kernel_thread(user_main, NULL, 0)
      → while (do_wait(0, NULL) == 0) {}
```

`init_main` 创建 `user_main` 后进入 `do_wait` 循环，作为启动阶段的收尾控制点：用户进程全部退出并被回收后，它才结束。

#### 最终提示词

以下是经过迭代优化后，最终成功实现该功能的提示词：

````text
[PROMPT]
在 ucore lab5 中实现功能模块二：init_main、alloc_proc、kernel_thread、do_wait、
user_main、kernel_execve、do_execve、load_icode。只修改 kern/process/proc.c 中
对应函数区段，保留 lab5 注释，不修改测试、数据结构与其它模块。

[RELY]
proc_struct/mm_struct/vma_struct/trapframe/elfhdr/proghdr；KERNEL_EXECVE 与
KERNEL_EXECVE2 宏及 _binary_obj___user_<name>_out_start/_size 符号；
mm_create/setup_pgdir/mm_map/exit_mmap/put_pgdir/mm_destroy；
pgdir_alloc_page/memcpy/memset；kernel_thread_entry/forkrets/__trapret；
SSTATUS_SPP/SPIE、PTE_U/R/W/X/V、USTACKTOP、KSTACKSIZE；current/idleproc/initproc。

[GUARANTEE]
函数签名与 static 属性不变。alloc_proc 的 pgdir 使用 boot_pgdir_pa；
kernel_thread 构造 S 态 trapframe 并以 esp=0 调 do_fork(...|CLONE_VM)；
init_main 创建 user_main 后循环 do_wait(0,NULL)；
kernel_execve 在 do_execve 成功后必须调用 forkrets(current->tf)；
load_icode 必须设置 tf->status（清 SPP、置 SPIE）、tf->epc=e_entry、
tf->gpr.sp=USTACKTOP，并在返回前切换 satp。

[SPECIFICATION]
- do_wait：store 非空先做 user_mem_check；pid>0 指定子进程且必须 parent==current；
  pid==0 等待任一子进程；pid<0 返回 -E_BAD_PROC；有子但无僵尸时置
  PROC_SLEEPING/WT_CHILD 并 schedule，唤醒后重扫；僵尸则写 exit_code、
  unhash_proc/remove_links、put_kstack/kfree。
- load_icode：校验 ELF magic 与 program header 范围；每个 PT_LOAD 建立 VMA、
  分配物理页、复制 filesz、清零 memsz 尾部与纯 BSS 段；建立用户栈 VMA 并
  实际映射 4 页；失败路径完整回滚。
- 验收：make 通过；[Test Process Create] PASS；make qemu 输出
  kernel_execve: pid = 2, name = "exit" 及用户程序输出。
````

#### 核心函数与实现理解

**`alloc_proc`**：`kmalloc` 后把 PCB 初始化为空白状态，`pgdir` 直接取内核页表根物理地址 `boot_pgdir_pa`，内核栈、PID 和挂链留给后续步骤。物理地址而不是虚拟地址的原因是 `proc_run` 会把 `pgdir` 右移页内偏移后直接写入 `satp`。

**`proc_init`**：初始化进程链表和哈希桶，把当前执行现场包装成 `idleproc`，pid=0，复用 `bootstack`，并置 `need_resched=1`，令 `current=idleproc` 后再创建 `initproc`，pid=1。`idleproc` 不挂入 `proc_list`，只作调度兜底。

**`kernel_thread`**：在栈上构造内核态 `trapframe`，入口和参数放入 `s0/s1`，`epc` 指向 `kernel_thread_entry`，并设置 `status` 使 `sret` 返回 S 态且开中断：

```c
tf.gpr.s0 = (uintptr_t)fn;
tf.gpr.s1 = (uintptr_t)arg;
tf.epc = (uintptr_t)kernel_thread_entry;
tf.status = (read_csr(sstatus) & ~(uintptr_t)SSTATUS_SIE) |
            SSTATUS_SPP | SSTATUS_SPIE;
```

**`kernel_execve`**：调用 `do_execve` 成功后执行 `forkrets(current->tf)`，而不是普通 `return`：

```c
int ret = do_execve(name, strlen(name), binary, size);
if (ret < 0) {
    return ret;
}
forkrets(current->tf);                       // 进入 __trapret → RESTORE_ALL → sret
panic("kernel_execve: forkrets returned.\n");
```

`do_execve` 只完成地址空间和 `trapframe` 的准备，CPU 仍在 S 态，且当前内核线程没有可借用的用户 trap 返回现场。`forkrets` 把 `sp` 指向 `current->tf` 后跳转 `__trapret`，复用异常返回路径；`load_icode` 写入的 `SPP=0` 使 `sret` 返回 U 态。若直接 `return`，`user_main` 会继续在 S 态执行并最终 panic，用户程序永远不会启动。

**`load_icode` 的交接字段**，位置见 `proc.c`：

```c
struct trapframe *tf = current->tf;
memset(tf, 0, sizeof(struct trapframe));
tf->status = (read_csr(sstatus) & ~SSTATUS_SPP) | SSTATUS_SPIE;
tf->epc = elf.e_entry;      // 用户程序入口
tf->gpr.sp = USTACKTOP;     // 用户栈顶
```

`SPP=0` 决定 `sret` 返回 U 态；`SPIE=1` 保证用户态开中断；`SUM` 位由 `idt_init` 设置，内核仍可读写用户指针。装载完成后调用 `lsatp()` 写入新页表根并刷新 TLB，返回后由 `forkrets` 完成 U 态切换。

**`do_wait`**：先检查 `code_store` 是否可写；`pid>0` 时查找指定 pid 且必须是当前进程的子进程，`pid==0` 时遍历 `current->cptr` 链表，`pid<0` 直接返回 `-E_BAD_PROC`。找到僵尸子进程时写退出码并完成 `unhash_proc`/`remove_links`/`put_kstack`/`kfree`；有子进程但都未退出时置 `WT_CHILD` 睡眠，被唤醒后重新扫描，避免丢失唤醒。

#### 实现迭代过程

本模块的实现经历了 2 次迭代，过程如下：

##### 第一次迭代

- **首版提示词**：只要求“实现 `kernel_execve`，调用 `do_execve` 装载用户程序”，没有写明执行流必须进入异常返回路径；
- **复核发现**：按首版约束生成的 `kernel_execve` 会在 `do_execve` 后普通返回，执行流仍停留在 S 态；`user_main` 随后落到 panic，用户程序无法启动；
- **关联问题**：`load_icode` 若不显式写 `tf->status` 的 `SPP/SPIE`，即使装入了 ELF，`sret` 也会回到错误特权级或保持关中断。

##### 第二次迭代

- **修正**：在 `[GUARANTEE]` 中明确“`kernel_execve` 成功后必须 `forkrets(current->tf)`”，并补充 `load_icode` 必须设置 `status/epc/gpr.sp` 三个字段；`do_wait` 增加 `WT_CHILD` 睡眠与唤醒后重扫的约束；
- **验证**：`[Test Process Create] PASS`；`make qemu` 中 `initproc` 创建 `user_main` 后进入 `do_wait`，用户程序输出 `exit pass.`，最终 `all user-mode processes have quit.` 与 `init check memory pass.`。

**最终结果：**

- ✅ 编译通过；
- ✅ `[Test Process Create] PASS`；
- ✅ 第一个用户程序成功从 U 态运行并退出。

---

### 功能模块三：复制用户进程

**负责人：** 2412352-王治中

#### 模块功能描述

**需要实现/修改的函数：**

```c
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);
int dup_mmap(struct mm_struct *to, struct mm_struct *from);
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share);
```

**功能说明：**

本模块把父进程的执行环境复制成新的子进程，使子进程拥有自己的 PCB、内核栈、`trapframe` 和用户地址空间映像。涉及三个文件：

| 函数 | 位置 | 职责 |
|---|---|---|
| `do_fork` | `kern/process/proc.c` | 创建子进程并接入进程树的总入口 |
| `copy_mm` | `kern/process/proc.c` | 决定共享还是复制用户地址空间 |
| `dup_mmap` | `kern/mm/vmm.c` | 按 VMA 粒度复制虚拟内存区间 |
| `copy_range` | `kern/mm/pmm.c` | 按页复制内容并建立新映射 |

创建子进程时不能只复制页表，还要一并建立运行上下文：现场、内核栈、进程号和进程关系都要正确。普通用户 `fork` 与内核线程必须区分：前者复制用户地址空间，后者不复制用户地址空间，继续使用内核页表。Challenge 1 在普通 `fork` 之外增加写时复制路径，复用同一套创建流程，只把逐页复制改为共享只读，详见 Challenge 1。

#### 最终提示词

以下是经过迭代优化后，最终成功实现该功能的提示词：

````text
[PROMPT]
在 ucore lab5 中实现功能模块三：do_fork、copy_mm、dup_mmap、copy_range。
只修改 kern/process/proc.c、kern/mm/vmm.c、kern/mm/pmm.c 中对应函数区段，
保留 lab5 注释，不修改测试、数据结构与其它模块。

[RELY]
alloc_proc/setup_kstack/copy_thread/get_pid/set_links/hash_proc/wakeup_proc；
mm_create/setup_pgdir/lock_mm/unlock_mm/find_vma/exit_mmap/put_pgdir/mm_destroy；
get_pte/page_insert/page2kva/pte2page/alloc_page/page_ref_inc/set_page_ref；
current/proc_list/hash_list；proc_struct/mm_struct/vma_struct。

[GUARANTEE]
函数签名不变。do_fork 失败路径先释放内核栈再释放 PCB；PID、哈希、链表与
nr_process 在同一关中断临界区内完成。copy_mm 必须区分三条路径：
current->mm==NULL 的内核线程、带 CLONE_VM 的共享路径、普通 fork 的复制路径。
copy_range 的 share=0 时新页引用计数为 1，share=1 时只增加源页引用计数。

[SPECIFICATION]
- copy_mm：oldmm==NULL → 直接返回 0；clone_flags & CLONE_VM → mm=oldmm，
  mm_count_inc，proc->pgdir=PADDR(mm->pgdir)；否则 mm_create → setup_pgdir →
  lock_mm(oldmm) 内 dup_mmap → unlock_mm。
- dup_mmap：按 from->mmap_list 顺序为每个 VMA 建立同区间同权限的新 VMA，
  调 copy_range 复制页；失败时 unmap/exit 已复制区间并清空 mm。
- copy_range：逐页 get_pte；源页有效时为目标页分配页、复制 PGSIZE 内容、
  保留 PTE_USER 权限位、写入目标页表并失效 TLB；共享路径只增加引用计数。
- 语义：父进程 fork 返回子进程 pid，子进程返回 0。
- 验收：make 通过；forktest/forktree 等用户程序正确运行。
````

#### 核心函数与实现理解

**`do_fork`**：依次完成容量检查、`alloc_proc`、`setup_kstack`、`copy_mm`、`copy_thread`，然后在关中断临界区内分配 PID、挂哈希表、接入进程树并增加 `nr_process`，最后 `wakeup_proc` 唤醒子进程。失败路径先释放内核栈再释放 PCB，避免在 PCB 释放后读取 `proc->kstack`。

**父子返回值**：父进程的 `sys_fork` 返回 `do_fork` 的 pid，`syscall` 把它写回父进程 `tf->gpr.a0`；子进程在 `copy_thread` 中被显式置 `gpr.a0 = 0`，首次调度时经 `forkret → forkrets → __trapret` 恢复出自己的 0 返回值。

**`copy_mm` 的路径**，位置见 `proc.c`：

- 内核线程：`current->mm == NULL`，直接返回 0，`proc->mm` 保持 `NULL`，`pgdir` 继续使用内核页表；
- `CLONE_VM`：共享父进程的 `mm`，只做 `mm_count_inc`，`proc->pgdir` 指向同一页表物理地址；
- 普通 `fork`：`mm_create`、`setup_pgdir`，该函数复制内核页表，并在 `lock_mm(oldmm)` 保护下调用 `dup_mmap`；
- `CLONE_COW`，属于 Challenge 1：同样建立新 `mm` 与页表，但调用 `dup_mmap_cow`，共享用户页并清除 `PTE_W`，写缺页时再复制。

**`dup_mmap`**：遍历父进程的 `mmap_list`，为每个 VMA 调用 `vma_create` 建立同 `start/end/flags` 的新区间，插入子进程的 VMA 链表，再调 `copy_range` 复制该区间的页。失败时先 `unmap_range`、`exit_range`，再释放已插入的 VMA。

**`copy_range`**：逐页定位源页表项；源页有效时为目标页分配物理页，`memcpy` 整页内容，保留 `PTE_USER` 权限位，直接写目标页表项并失效 TLB。`share=0` 时新页 `set_page_ref(page, 1)`；`share=1` 时只增加源页引用计数。这里直接写 PTE 而不是调用 `page_insert`，是为了避免 `page_insert` 额外的引用计数递增。

#### 实现迭代过程

本模块的实现经历了 2 次迭代，过程如下：

##### 第一次迭代

- **首版提示词**：只要求“`copy_mm` 复制当前进程地址空间”，没有区分内核线程和 `CLONE_VM`；
- **复核发现**：按首版约束生成的 `copy_mm` 对内核线程也会 `mm_create` 并复制页表，`kernel_thread` 创建的线程因此获得独立的 `mm/pgdir`；而内核线程本应共享内核地址空间，切换 `satp` 后会破坏内核映射；
- **关联问题**：`copy_range` 若通过 `page_insert` 建立映射，会再次增加引用计数，导致子进程退出时页无法按预期回收。

##### 第二次迭代

- **修正**：在 `[GUARANTEE]` 中写明 `oldmm==NULL`、`CLONE_VM` 与普通 fork 三条路径，并要求 `copy_range` 直接写 PTE、显式设置新页引用计数；`CLONE_COW` 路径属于 Challenge 1，见后文；
- **验证**：`make` 通过；`forktest` 的 32 个子进程全部创建并回收，`make grade` 130/130。

**最终结果：**

- ✅ 编译通过；
- ✅ `forktest` 通过，父子返回值与进程回收正确；
- ✅ 普通 `fork` 与内核线程共享路径均正常。

---

### 功能模块四：其余系统调用

**负责人：** 2412195-邵毅

#### 模块功能描述

**需要实现/修改的函数：**

```c
int do_exit(int error_code);
int do_yield(void);
int do_kill(int pid);
```

**功能说明：**

本模块实现退出、让出处理器、终止指定进程三个内核函数：

| 函数 | 职责 |
|---|---|
| `do_exit` | 释放用户地址空间、置僵尸态、唤醒父进程、过继孤儿、调度离开 |
| `do_yield` | 置 `need_resched`，请求重新调度 |
| `do_kill` | 置目标进程 `PF_EXITING`，必要时唤醒 |

`do_exit` 不能释放自己的内核栈和 PCB：代码仍在该内核栈上执行，PCB 也仍被 `current` 引用。这两项由父进程的 `do_wait` 在僵尸回收阶段完成。

#### 最终提示词

以下是经过迭代优化后，最终成功实现该功能的提示词：

````text
[PROMPT]
在 ucore lab5 中实现功能模块四：do_exit、do_yield、do_kill，并补上时钟中断
对 need_resched 的设置。只修改 kern/process/proc.c 的对应函数区段与
kern/trap/trap.c 的 IRQ_S_TIMER 分支，保留 lab5 注释，不修改测试与其它模块。

[RELY]
current/schedule/wakeup_proc/user_mem_check/exit_mmap/put_pgdir/mm_destroy/
unhash_proc/remove_links/local_intr_save/local_intr_restore；
proc_struct/mm_struct；PF_EXITING/PROC_ZOMBIE/WT_CHILD/WT_INTERRUPTED；
lsatp、flush_tlb、mm_count_dec。

[GUARANTEE]
do_exit 不释放当前进程的内核栈与 PCB；释放 mm 前先切回 boot 页表；
mm_count_dec 归零才销毁 mm；置 PROC_ZOMBIE 后 schedule，不返回。
do_yield 置 current->need_resched=1 并返回 0。
do_kill 对不存在 pid 返回 -E_INVAL，对已置 PF_EXITING 的进程返回 -E_KILLED，
对 WT_INTERRUPTED 睡眠者调用 wakeup_proc。

[SPECIFICATION]
- do_exit：lsatp(boot_pgdir_pa)+flush → mm_count_dec；归零则 exit_mmap、
  put_pgdir、mm_destroy，并置 current->mm=NULL；state=PROC_ZOMBIE，
  exit_code=error_code；关中断下若 parent->wait_state==WT_CHILD 则唤醒父；
  把子进程过继给 initproc；schedule。
- do_wait 回收：取 exit_code、unhash_proc、remove_links、put_kstack、kfree。
- 时钟：IRQ_S_TIMER 中 current 非空时置 need_resched=1，使不让出的用户进程
  也能在下次返回用户态时被切换。
- 验收：exit、badarg、spin、forktest 通过；make grade 130/130。
````

#### 核心函数与实现理解

**`do_exit`**，位置见 `proc.c`：

```c
lsatp(boot_pgdir_pa);
flush_tlb();
if (mm_count_dec(current->mm) == 0) {
    exit_mmap(current->mm);
    put_pgdir(current->mm);
    mm_destroy(current->mm);
}
current->mm = NULL;
current->state = PROC_ZOMBIE;
current->exit_code = error_code;
```

释放 mm 前必须先切回内核页表，否则页表根被释放后仍被 `satp` 引用。`mm_count_dec` 用于区分普通进程与共享 `mm` 的线程：只有计数归零才真正销毁地址空间。

随后在关中断临界区内完成两件事：若父进程正以 `WT_CHILD` 睡眠则唤醒它；把当前进程的所有子进程从 `cptr` 链表摘下并改挂到 `initproc`，避免产生无人回收的孤儿僵尸。最后调用 `schedule()` 让出 CPU，正常情况下不再返回。

**`do_wait` 的回收**：父进程找到僵尸子进程后，先写 `*code_store = proc->exit_code`，再在关中断下 `unhash_proc` 与 `remove_links`，最后 `put_kstack` 与 `kfree`。退出码只通过 `exit_code` 字段传递，PCB 与内核栈的释放必须留给父进程，因为退出进程自己已经无法安全执行这些操作。

**`do_yield`**：只置 `current->need_resched = 1`，真正切换发生在 `trap()` 返回用户态之前。这种延迟调度保证系统调用返回路径完整执行。

**`do_kill`**：置目标 `flags |= PF_EXITING`，目标进程不立即终止。若目标正睡在 `WT_INTERRUPTED`，其中 `WT_CHILD` 包含该标志，则 `wakeup_proc` 唤醒它；目标在下一次从 trap 返回用户态时看到 `PF_EXITING`，由 `trap()` 调用 `do_exit(-E_KILLED)` 完成退出。

**时钟抢占**，位置见 `trap.c`：`IRQ_S_TIMER` 在计时后执行：

```c
if (current != NULL) {
    current->need_resched = 1;
}
```

Lab 4 的调度是纯协作式的，线程不主动让出就不会切换。Lab 5 的用户程序可能执行 `while (1);`，必须依靠时钟中断置位 `need_resched`，才能在下次 trap 返回用户态时被抢占。`spin` 测试中，父进程在子进程自旋期间要靠这个机制拿回 CPU 执行 `kill`，否则会永久挂起。

#### 实现迭代过程

本模块的实现经历了 2 次迭代，过程如下：

##### 第一次迭代

- **首版提示词**：要求 `do_exit` “释放进程占用的全部资源”，没有区分哪些资源必须由父进程回收；
- **复核发现**：按首版约束生成的 `do_exit` 会调用 `put_kstack` 和 `kfree(current)`。此时进程仍在该内核栈上运行，释放后立即产生 use-after-free；
- **关联问题**：首版没有要求时钟中断置 `need_resched`，内核仍保持 lab4 的协作式调度，`spin` 这类不让出的用户进程无法被切换。

##### 第二次迭代

- **修正**：在 `[GUARANTEE]` 中明确“`do_exit` 不释放自身内核栈与 PCB，留给 `do_wait`”，补充 `mm_count_dec`、孤儿过继与父进程唤醒；同时在 `IRQ_S_TIMER` 中增加 `need_resched=1`；
- **验证**：`exit`、`badarg`、`spin`、`forktest` 全部通过，`make grade` 130/130。

**最终结果：**

- ✅ 编译通过；
- ✅ 退出、等待、终止与抢占路径均通过用户程序测试。

---

### 练习：分支任务 gdb 调试系统调用以及返回

**负责人：** 2411353-李行阳

#### 调试思路与符号准备

用户程序不能直接调用内核函数，最终由用户库把调用号和参数放进 `a0`～`a5` 后执行 `ecall`。因此 `ecall` 是观察 U→S 切换的停点；系统调用处理结束后，控制流经异常返回路径的 `sret` 回到用户态，`sret` 是观察 S→U 切换的停点。

用户程序以 link-in-kernel 方式编进内核镜像，`make debug`/`make gdb` 只加载内核符号，直接对用户库源码下断点会提示 `No source file named`。按指导书在 guest gdb 中先加载用户 ELF 的符号：

```gdb
add-symbol-file obj/__user_exit.out
```

`tools/user.ld` 把用户程序静态链接到 `0x800020`，ELF 头里带有装载地址，不需要再手工指定。

#### 实际操作与观察

guest gdb 反汇编确认用户 `ecall` 位于 `0x800100`，即 `syscall+44`，下一条指令是 `0x800104`。对 `ecall` 执行 `si` 后，截图显示 PC 为 `0x800104`。观察返回时，guest gdb 在 `trapentry.S:151` 下断点，命中 `__trapret` 的 `sret`，地址为 `0xffffffffc0200f0e`。

host gdb 在 QEMU 的异常上报函数 `riscv_raise_exception` 和陷阱处理函数 `riscv_cpu_do_interrupt` 上设断点，实际命中前者，输出为 `exception=8`、`pc=0`，与用户 `ecall` 的 cause 为 8 一致；`riscv_cpu_do_interrupt` 只设置了断点，截图中未继续命中。观察 `sret` 时，host gdb 在 `helper_sret` 命中，可见 `env=0x62b9970f3f30`、`cpu_pc_deb=18446744072637910798`，后者即 `0xffffffffc0200f0e`。



![gdb 观测 ecall：guest 停在 ecall，host gdb 命中 riscv_raise_exception](image/lab5_gdb_ecall.png)

![gdb 观测 sret：guest 停在 __trapret 的 sret，host gdb 命中 helper_sret](image/lab5_gdb_sret.png)

#### QEMU 对 ecall 与 sret 的处理

按 QEMU 4.1.1 源码，`ecall` 在翻译阶段由 `trans_ecall` 生成抛出用户 ecall 异常的代码；辅助函数把异常号写入 CPU 状态并跳出当前翻译块。主循环发现异常后进入陷阱处理：按当前特权级把统一的 ecall 编号映射成真实 cause，检查委托位后完成硬件动作，即保存旧中断使能到 `SPIE`、把来源特权级写入 `SPP`、关闭 `SIE`、写 `scause`/`sepc`、把 PC 指向 `stvec`，并切换到 S 态。

`sret` 走另一条路径：翻译阶段生成对 `helper_sret` 的调用；辅助函数检查特权级，取出 `sepc` 作为返回地址，把 `SPIE` 恢复为 `SIE`、清零 `SPIE`、把 `SPP` 清零，切回用户态后把返回地址写回 PC。因此 `sret` 之后 PC 回到 `ecall` 的下一条指令 `0x800104`。

**TCG 翻译机制。** QEMU 并不直接解释执行 guest 指令，而是先由前端把指令翻译成中间表示，再由后端生成宿主机器码，结果以翻译块（TranslationBlock）为单位缓存并链接；异常或 `sret` 这类会改变控制流的指令会结束当前翻译块。前端由 `gen_intermediate_code` 完成，RISC-V 的前端实现位于 `target/riscv/translate.c`；`tb_gen_code` 在 `accel/tcg/translate-all.c` 中调度前后端；后端生成机器码的入口 `tcg_gen_code` 位于 `tcg/tcg.c`。Lab 2 的双重 gdb 调试同样涉及这套机制：guest 访存会被翻译成软 MMU 的 TLB 查找辅助函数，地址翻译就在这些辅助函数中完成。

#### 调试中的问题与 AI 协作

1. **用户符号缺失**：直接对用户库源码下断点会报 `No source file named`。原因是 link-in-kernel 的用户 ELF 没有符号进入 `bin/kernel`；按指导书用 `add-symbol-file obj/__user_exit.out` 补入符号后，反汇编能正常解析出 `syscall+44`。
2. **U 态 CSR 读不到**：在用户态停住时读取 `sepc` 等 CSR 会返回 `Could not fetch register ... remote failure reply '14'`。指导书建议 CSR 只在内核态停点读取，或者跳过；
3. **host gdb 重复下点**：截图里 `helper_sret` 被连续设置了 3 个断点，断点号 3、4、5 指向同一地址。
4. **QEMU 源码理解**：借助 AI 查清了 `ecall`/`sret` 在 QEMU 中的翻译与辅助函数路径，再对照 `op_helper.c`、`cpu_helper.c`、`insn_trans/trans_privileged.inc.c` 和 `translate-all.c` 核实。

---

### Challenge 1：Copy-on-Write

**负责人：** 2412352-王治中

#### 功能描述

COW 的目标是把 `fork` 的页复制成本推迟到真正发生写操作时：父进程创建子进程时，双方先共享同一物理页，页表项清除写位并打上 COW 标记；任意一方写入时触发写保护缺页，由缺页处理程序复制出私有页并恢复写权限。

本实现通过显式标志 `CLONE_COW` 选择 COW 语义，普通 `SYS_fork` 仍保持完整复制，二者互不影响。用户库新增 `cowfork()` 与 `cowtest()`；`SYS_cowtest` 仅作为内核自测入口。涉及的主要文件：

| 文件 | 作用 |
|---|---|
| `kern/mm/mmu.h` | 定义 `PTE_COW`、`PTE_COW_WAS_W` 软件位 |
| `kern/mm/pmm.c` | `copy_range` 的 `SHARE_COW` 模式 |
| `kern/mm/vmm.c` | `dup_mmap_cow`、`do_pgfault`、COW 回滚与自测 |
| `kern/process/proc.c` | `copy_mm` 的 `CLONE_COW` 分支 |
| `kern/trap/trap.c` | 用户页错误分派到 `do_pgfault` |
| `kern/syscall/syscall.c` | `SYS_clone`、`SYS_cowtest` 分发 |
| `user/cowtest.c`、`Makefile` | 用户态 COW 测试与 `make test-cow` |

#### 最终提示词

以下是经过迭代优化后，最终成功实现该功能的提示词：

````text
[PROMPT]
**任务**：在当前 ucore 项目中实现 Copy on Write（COW）：fork 时不逐页复制，而是将用户空间页置为只读、父子共享同一物理页；任一方写入触发 page fault 后，内核分配新页、复制内容并恢复可写，保证父子修改互不可见。同时模拟并修复 https://dirtycow.ninja/ 的 COW 竞态错误。

**操作要求**：在项目中修改实际文件，保留代码中现有 fork 的全量复制路径（do_fork/copy_mm/dup_mmap/copy_range 的原语义）；可新增 static 辅助函数、宏、测试钩子与开关，不改测试框架接口。有 bug / 已修复两种行为须能在同一构建中切换验证。

**输出要求**：直接进行文件操作，依据 [RELY]、[GUARANTEE]、[SPECIFICATION] 实现，不引入无关功能。

[RELY]
依赖 vmm/pmm 的页表与映射维护，以及 kern/trap/trapentry.S 中已扩展的 RESTORE_ALL 用户态返回。已有：COW 标记用 PTE_SOFT，状态位 PTE_V/W/R/U/A/D；缺页码 CAUSE_LOAD_PAGE_FAULT、CAUSE_STORE_PAGE_FAULT、CAUSE_FETCH_PAGE_FAULT，缺页地址 tf->tval，当前地址空间 current->mm/current->pgdir。可用：find_vma、get_pte、page_insert/page_remove、unmap_range、alloc_page/free_page、page2kva/pte2page、page_ref_inc/dec、tlb_invalidate、lock_mm/unlock_mm、local_intr_save/restore；trap.c 的 exception_handler 分发同步异常。

[GUARANTEE]
必须实现或修改：
​```c
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);
int dup_mmap(struct mm_struct *to, struct mm_struct *from);
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share);
int do_pgfault(struct mm_struct *mm, uint32_t error_code, uintptr_t addr);
​```
另需 trap.c 分发三类缺页异常、vmm.h 声明新接口，新增软件位 PTE_COW_WAS_W（记录本次 fork 清掉的父页 PTE_W）和测试钩子 cow_inject_hook（BUG/FIXED 两种模式）；允许测试用静态辅助函数、条件编译钩子与开关，不改变现有 fork 全量复制语义。

[SPECIFICATION]

## fork 路径（copy_mm / dup_mmap / copy_range）
**Pre-Condition**: 用户进程 fork，当前 mm 有效；COW 路径用单独标志或 share 参数与现有全量复制路径区分。
**Post-Condition**: fork 快速返回，父子 PTE 指向同一物理页，均清 PTE_W 并置 COW 标记，引用计数等于共享映射数；非 COW 路径保持现有 fork 的逐页复制语义。
  **Case 1**: COW：不复制内容，仅增引用计数并建立映射，保留 PTE_U 但不可写。
  **Case 2**: 普通 fork：逐页复制，不置 COW 标记。
**Requirements**: COW 标记不得被误判为可写；失败须回滚引用计数、已建映射，并按 PTE_COW_WAS_W 恢复父页表项。

## do_pgfault
**Pre-Condition**: 用户态访问 COW 页触发缺页异常，addr 为故障地址，mm 为当前进程 mm。
**Post-Condition**: 合法 COW 写/取指处理后返回 0，故障地址映射为本进程独占可写页，原页引用计数减一；非 COW 或非法访问返回错误，不静默修复。
  **Case 1**: COW 标记且在合法 vma 内：分配新页、复制整页、去 COW 标记并恢复写权限（保留 PTE_U）、更新 TLB；不推进 tf->epc，重执故障指令。
  **Case 2**: 仅剩一个映射：只清 COW 标记并恢复可写，不复制。
  **Case 3**: 非 COW、地址非法或内核异常：返回 -E_INVAL 或按既有策略处理，不按 COW 复制。
**Requirements**: COW 意图须独立记录，不能仅靠 PTE_W；检查、分配复制、更新 PTE 全程由 lock_mm 或关中断串行化；复制后重读 PTE，映射已变则丢弃私有页并重试。

## exception_handler（trap.c）
**Pre-Condition**: 同步异常 cause 为三类页错误之一，current 与 current->tf 有效。
**Post-Condition**: 调用 do_pgfault(current->mm, cause, tf->tval) 并返回；其他异常分支保持原行为。
**Requirements**: 不为 COW 推进 epc；失败按既有路径报告，不吞异常。

## 竞态错误模拟与修复（dirtycow.ninja）
**Pre-Condition**: 已建立共享只读 COW 页；测试钩子 cow_inject_hook 在 do_pgfault 判定 COW 后、写回 PTE 前触发一次，把该 PTE 改为无 COW 标记的原页只读映射（等价 Linux 的 MADV_DONTNEED 撤映射）并失效 TLB。
**Post-Condition**: 有 bug 模式须复现写操作越过只读保护、落到原共享页；修复模式下同一序列不再篡改共享页，写入要么重试后在私有页成功，要么被拒绝。
  **Case 1**: 有 bug：不重检映射，继续使用过期页指针，把可写映射装回仍与父进程共享的物理页，后续写入落在共享页上。
  **Case 2**: 修复：沿用独立 COW 意图，写回前按 do_pgfault 的 Requirements 重检 PTE 并重试（可结合 PTE_D）。
  **Case 3**: 未启用注入时走正常 COW，开关不影响现有 fork 与写故障行为。
**Requirements**: 注入点确定性复现，不依赖时钟调度；测试断言两种模式下共享页内容不同。

## 测试交付与解释
- 测试用例：父子写隔离、只读共享、引用计数、Dirty COW 注入（两种模式断言共享页差异）。
- 解释：竞态成因、注入点对应步骤、修复原理。
- 验收：make 通过，新增测试 PASS，项目现有测试（tools/test_lab5.c）不退化。
````

#### 核心机制与实现理解

**软件位设计**，位置见 `kern/mm/mmu.h`：

```c
#define PTE_SOFT 0x300
#define PTE_COW        0x100
#define PTE_COW_WAS_W  0x200
#define PTE_COW_MASK   (PTE_COW | PTE_COW_WAS_W)
```

`PTE_COW` 单独记录这是 COW 映射，不依赖 `PTE_W` 是否被清除；`PTE_COW_WAS_W` 记录本次 fork 是否清掉了一个原本可写的父页表项。这样即使父页因为其他原因本来只读，也能区分需要恢复写位和本来就不可写两种情况，失败回滚时不会凭空加回写权限。

**COW fork 的页表建立**，位置见 `kern/mm/pmm.c`：

```c
if (share == SHARE_COW) {
    page = pte2page(src_pte);
    page_ref_inc(page);
    pte_t child_pte = (src_pte & ~(PTE_W | PTE_A | PTE_D)) | PTE_COW;
    if (src_pte & PTE_W) {
        child_pte |= PTE_COW_WAS_W;
    }
    *nptep = child_pte;
    *ptep = (src_pte & ~(PTE_W | PTE_A | PTE_D)) | PTE_COW;
    tlb_invalidate(to, start);
    tlb_invalidate(from, start);
}
```

父子页表项指向同一物理页，引用计数加一，双方都清除写位并置 `PTE_COW`；`A/D` 位清除，避免把共享状态误当成已写。COW 复制按虚拟内存区间遍历，每页都以共享模式建立映射；任一页失败时，内核依据 `PTE_COW_WAS_W` 标记判断这一页原本是否可写，精确恢复父页表项，再回滚子进程已经建立的映射。

**写缺页处理**，位置见 `kern/mm/vmm.c`：`trap.c` 把用户态的三类缺页异常都交给 `do_pgfault`，并保持 `epc` 不变，使故障指令在返回后重新执行；`do_pgfault` 只处理其中的写缺页和取指缺页，核心判断如下：

```c
pte_t cur = *ptep;
if (cur & PTE_COW) {
    intent = cur;
} else if (intent == 0 || PTE_ADDR(cur) != PTE_ADDR(intent)) {
    break;                       // 非 COW 缺页，不静默修复
}
if (cur & PTE_W) { ret = 0; break; }

if (page_ref(src_page) > 1) {
    new_page = alloc_page();
    memcpy(page2kva(new_page), page2kva(src_page), PGSIZE);
    set_page_ref(new_page, 1);
}
```

复制前保存当前映射，复制后重新读取页表项：如果映射在复制期间发生变化，就释放刚分配的私有页并重试，最多重试 `COW_FAULT_MAX_RETRY` 次。只有确认页表项未被改动，才把旧页引用计数减一、写入新的可写页表项并失效 TLB。若引用计数为 1，说明这是最后一个映射，不需要复制，直接把该页恢复为可写即可。

COW 页仍保留读权限，正常读取不会缺页；内核虽然把读、写、取指三类页错误都送到缺页处理函数，但只有写和取指的合法 COW 缺页会被修复，普通只读缺页按错误返回，避免误当成 COW 修复。

**状态转换**：

| 状态 | PTE 特征 | 触发事件 | 结果 |
|---|---|---|---|
| 共享只读 | `COW=1, W=0`，ref≥2，父子同 PPN | `fork(CLONE_COW)` | 引用计数加一 |
| 写缺页，多映射 | `COW=1, W=0`，ref>1 | 用户写 | 分配私有页并复制，旧页 ref−1，新 PTE `COW=0, W=1` |
| 写缺页，最后映射 | `COW=1, W=0`，ref=1 | 用户写 | 不复制，原页 `COW=0, W=1` |
| fork 失败 | 子页 `COW=1`，父页可能被清 W | 分配/复制失败 | 按 `PTE_COW_WAS_W` 恢复父页 |
| 非法缺页 | 无 VMA、非可写或非 COW | 用户访存 | 返回 `-E_INVAL`，打印 trapframe |

**Dirty COW 模拟**，位置见 `kern/mm/vmm.c`：`cow_inject_hook` 模拟 `MADV_DONTNEED`，在判定为 COW 缺页之后、写回 PTE 之前丢弃映射。BUG 模式下，处理程序继续使用过期的 `src_page` 指针，把可写映射装回仍与父进程共享的物理页；子进程写入后父进程能看到修改。FIXED 模式检测到 PTE 变化，释放刚复制的私有页，用保留的 `intent` 重试，最终安装私有页。自测中三项均为 PASS，Difference 一项输出 `bug=88 fixed=83`；`bug=88` 和 `fixed=83` 分别是字符 `'X'` 与 `'S'` 的 ASCII 值，说明 BUG 模式下共享页被写成 `'X'`，FIXED 模式下父进程仍看到原来的 `'S'`。

**用户态验证**，代码见 `user/cowtest.c`：子进程先读取共享页验证内容，再写入 `cow_buf[0]` 与 `cow_buf[1000]` 触发 COW；父进程 `wait` 后检查共享页未被修改。第二组测试在父进程写完 `'Q'` 后再 `cowfork`，验证双向隔离；最后检查子进程能看到父进程最新的 `'Q'`，说明 COW 共享的是当前内容而不是 fork 时的旧副本。

#### 实现迭代过程

本模块的实现经历了 2 次迭代，过程如下：

##### 第一次迭代

- **首版提示词**：要求“COW fork 共享只读页、写缺页复制、恢复写权限”，没有要求 fork 失败时恢复父页表项，也没有要求写回前重新验证 PTE；
- **复核发现**：`dup_mmap_cow` 中途失败时，父进程已被清掉 `PTE_W` 的部分页不会自动恢复，父进程会在没有子进程的情况下继续以只读方式运行；同时，复制与写回之间若映射被并发改变，使用过期页指针会复现 Dirty COW 式写入。

##### 第二次迭代

- **修正**：增加 `PTE_COW_WAS_W` 与 `cow_undo_parent_range`/`cow_restore_parent_range`，在 fork 失败时精确恢复父页；`do_pgfault` 保存 COW `intent`、复制后重新读取 PTE、映射变化时丢弃私有页并重试；增加 `cow_inject_hook` 的 BUG/FIXED 两种模式与自测；
- **验证**：`make test-cow` 的 12 个 COW 测试全部 PASS，`cowtest pass.`；`make grade` 仍为 130/130。

**最终结果：**

- ✅ 12 项内核/用户态 COW 测试全部通过；
- ✅ Dirty COW 的 BUG 与 FIXED 行为差异可复现；
- ✅ 普通 `fork`、`forktest` 等原有语义未受影响。

---

### Challenge 2：用户程序的预加载时机与加载方式

**负责人：** 2411353-李行阳

**预加载的时机。** 用户程序在**内核链接时**就被嵌入内核镜像。`Makefile` 使用

```text
$(LD) -T tools/kernel.ld -o bin/kernel $(KOBJS) --format=binary $(USER_BINS) --format=default
```

构建系统先用 `tools/user.ld` 把用户程序与用户库链接成静态 ELF，装载地址为 `0x800020`；再在链接内核时用 `--format=binary` 把这些 ELF 嵌入 `bin/kernel`，并生成对应的起始、结束与长度符号，`KERNEL_EXECVE` 宏引用其中的起始与长度符号。QEMU 启动时整个内核镜像被装载到 `0x80200000`，因此用户 ELF 的全部字节从开机起就常驻内核物理内存。

**用户地址空间的建立时机。** 字节常驻内核内存不等于用户进程已经拥有地址空间。真正的用户页在第一次 `exec` 时建立：内核解析 ELF 头和段表，为每个可装载段建立虚拟区间、分配物理页、复制内容并清零 BSS；随后建立用户栈、写好用户现场并切换页表。因此可以概括为：**二进制在内核链接时预加载，用户页在首次 `exec` 时建立并复制**。

**与常用操作系统的区别。** 常用 OS 的 ELF 存放在磁盘文件系统中；`exec` 时内核读取文件头、建立 VMA，按需分页，只有真正访问到的页才从磁盘读入，并借助页缓存、按需调页和写时复制共享文件页。本实验没有文件系统与磁盘驱动，用户程序只能以 link-in-kernel 方式编入内核镜像，`load_icode` 在 exec 时一次性复制全部段，不存在按需加载。

**原因。** 这是实验环境的简化：避免在 lab5 引入文件系统、块设备驱动和页缓存，保证测试可重复、启动路径短；代价是内核镜像随用户程序增大，只能运行预先编入的程序，无法像通用 OS 一样执行任意磁盘文件。

---

## 五、测试与验证

**测试截图：**

### 5.1 `make qemu` 运行观察

`make qemu` 启动后，物理内存、页表、VMA 自检依次通过，`initproc` 创建 `user_main`，`user_main` 执行 `exit` 用户程序；父进程 `fork` 出子进程并 `waitpid` 回收，最后 `init_main` 的 `do_wait` 收尾。截图中的最后一行是 `kernel panic at kern/process/proc.c:640: initproc exit.`，来自 `init_main` 返回后 `kernel_thread_entry` 调用 `do_exit`，而 `do_exit` 对 `initproc` 有禁止退出的保护；该 panic 发生在所有检查点打印之后，不影响测试结果。

![make qemu：系统自检通过，第一个用户程序 exit 正常运行并退出](image/lab5_make_qemu.png)

### 5.2 `make grade` 评分测试

`make grade` 由 `tools/inject.py` 注入内核测试，并用 QEMU 依次运行 13 个用户程序。每个用例检查 `[Test Process Create]`、`[Test Syscall]`、`[Test Process Control]` 与对应的用户态输出，单项 10 分，总分 130 分。实测结果：

| 测试项 | 结果 | 主要检查点 |
|---|---|---|
| `badsegment` | OK | 占位用例，验证启动与收尾 |
| `divzero` | OK | 除零输出 `value is -1.` |
| `softint` | OK | 占位用例，验证正常退出与收尾 |
| `faultread` | OK | 打印用户态缺页现场，进程不退出，靠定时关机收尾 |
| `faultreadkernel` | OK | 用户读内核地址触发缺页，打印现场后靠定时关机收尾 |
| `hello` | OK | 第一个用户程序输出 |
| `testbss` | OK | BSS 清零与越界写 |
| `pgdir` | OK | `sys_pgdir` 返回成功 |
| `yield` | OK | 主动让出与重新调度 |
| `badarg` | OK | 非法用户指针返回错误 |
| `exit` | OK | 父子进程与退出码 |
| `spin` | OK | 时钟抢占与 `kill` |
| `forktest` | OK | 32 个子进程创建与回收 |

最终一行为 `Total Score: 130/130`。`faultread`、`faultreadkernel`、`testbss` 耗时约 12 秒，原因是故障进程不会主动退出，需要等待 `SHUTDOWN_AFTER=10`，即 1000 ticks，触发关机；这是测试设计，不是内核卡死。

![make grade：13 个用例全部通过，Total Score 130/130](image/lab5_make_grade.png)

COW 不改变 `make grade` 的 130 分构成，由独立目标 `make test-cow` 验证。

### 5.3 `make test-cow` COW 自测

`make test-cow` 运行 `cowtest` 用户程序：先通过 `SYS_cowtest` 执行内核侧 COW 自测，再由父子进程验证写隔离。12 项检查全部通过：

| 测试项 | 验证内容 |
|---|---|
| `Readonly Sharing` | COW fork 后双方 PTE 均为只读且带 `PTE_COW`，指向同一物理页，引用计数为 2 |
| `Trap Dispatch` | 写缺页经 `exception_handler` 进入 `do_pgfault`，`epc` 保持不变 |
| `Refcount` | 写缺页后子进程获得私有页，旧页引用计数减一，新页引用计数为 1 |
| `Write Isolation` | 子进程写私有页不影响父进程共享页 |
| `Last Mapping` | 只剩一个映射时写缺页不复制，直接恢复写位 |
| `Invalid Fault` | 空 mm、非 COW 页、LOAD 缺页、越界地址均返回 `-E_INVAL` |
| `DirtyCOW Bug` | 过期页指针写回共享页，父进程看到子进程的修改 |
| `DirtyCOW Fixed` | 重新验证 PTE 并重试，父进程保持原值 |
| `DirtyCOW Difference` | 两种模式的结果差异：`bug=88` 对应 `'X'`，`fixed=83` 对应 `'S'` |
| `Child Read` | 子进程能读到 fork 前父进程写入的共享内容 |
| `Parent Isolated` | 子进程写入不泄漏到父进程 |
| `Bidirectional Isolation` | 父进程先写再 COW fork，子进程看到父进程的最新值 |

截图显示 12 项全部 PASS，随后输出 `cowtest pass.`，并以 `initproc exit` panic 收尾。

![make test-cow：12 项 COW 测试全部 PASS，cowtest pass.](image/lab5_cowtest.png)

### 5.4 分支任务调试记录

分支任务中，guest gdb 确认用户 `ecall` 位于 `0x800100`，`si` 后 PC 为 `0x800104`，`sret` 位于 `__trapret` 的 `0xffffffffc0200f0e`；host gdb 命中 QEMU 的 `riscv_raise_exception` 与 `helper_sret` 断点。调试过程与截图见第四章分支任务一节。

---

## 六、实验总结与收获

### 对操作系统的理解

- **特权级隔离由硬件与内核约定共同完成**：`ecall` 只负责把请求送到更高特权级，真正的参数检查、地址校验和资源更新都在内核完成；`sret` 依据 `SPP`、`SPIE` 恢复特权级和中断状态，用户程序无法自行提升权限。
- **陷入现场是 U/S 往返的完整快照**：通用寄存器与关键 CSR 一起保存，返回时从同一结构恢复；栈指针必须最后恢复，否则后续恢复会失去基址。
- **两个栈依靠 `sscratch` 约定区分**：U 态运行时它保存内核栈顶，S 态运行时为 0；保存现场时据此判断来源并换栈，返回 U 态前再写回内核栈顶。缺少这一步，第二次用户陷入会把用户栈当作内核栈。
- **第一个用户进程依靠人工构造的现场启动**：装载完成后不能普通返回，必须借异常返回路径完成第一次进入 U 态；现场中的特权级、中断使能、入口和栈指针决定第一次用户态执行的位置和状态。
- **进程从创建到回收由父子进程配合完成**：创建时复制地址空间与上下文，退出时释放用户资源并转为僵尸，最后由父进程完成 PCB 与内核栈回收；父子关系、唤醒条件和孤儿过继必须严格匹配。
- **写时复制把复制成本推迟到写操作**：COW fork 只增加引用计数、清除写位并置 `PTE_COW`，写缺页时才分配私有页；这样可以显著减少 `fork` 后立即 `exec` 或只读场景的页复制。
- **并发缺页处理要重新验证映射**：Dirty COW 的成因是：在检查 PTE 与写回 PTE 之间，映射被并发修改。修复方式是在复制后重新读取 PTE，确认未被修改才写回，否则丢弃私有页并以保留的 COW 意图重试。
- **预加载与按需加载是两种不同的工程取舍**：link-in-kernel 把用户 ELF 编入内核镜像，启动即可用、测试可重复，但镜像变大且不能运行任意程序；通用 OS 通过文件系统与按需分页获得灵活性，代价是更复杂的加载与缓存机制。

#### 本实验重要知识点及对应 OS 原理

| 本实验知识点 | 对应 OS 原理 | 含义、关系与差异 |
|---|---|---|
| U/S 特权级与 `ecall` | 系统调用与特权级隔离 | 用户态只能通过受控入口请求内核服务；本实验用 `ecall` 实现，通用 OS 还涉及系统调用表、参数校验与安全策略 |
| `trapframe` 与 `RESTORE_ALL` | 中断/异常上下文 | 硬件只保存少量 CSR，完整现场由软件保存；本实验保存 32 个通用寄存器，通用 OS 还要处理浮点、向量与信号现场 |
| `sscratch` 双栈约定 | 内核栈与用户栈分离 | 用户进程有独立用户栈，陷入后必须切到内核栈；本实验用 `sscratch` 保存内核栈顶，通用 OS 通常由硬件或每 CPU 变量定位内核栈 |
| `syscall` 分发表 | 系统调用实现 | 用户传编号、内核查表分发；本实验是固定稀疏表，通用 OS 使用系统调用表并配合权限检查、审计与兼容层 |
| `fork`/`copy_range` | 进程创建与地址空间复制 | 普通 fork 逐页复制；CLONE_COW 共享只读页并在写缺页时复制，与通用 OS 的 COW 语义一致 |
| `PTE_COW`/`do_pgfault`/Dirty COW | 写时复制与缺页异常 | 本实验用软件位标记 COW 并在写缺页复制私有页；Dirty COW 模拟说明检查与写回之间必须重新验证映射，通用 OS 还需处理并发、锁与内存屏障 |
| `do_exit`/`do_wait` | 进程终止与回收 | 僵尸态保存退出码，父进程负责最终回收；通用 OS 还涉及信号、进程组、会话与孤儿回收策略 |
| 时钟中断置 `need_resched` | 抢占式调度 | 本实验在 trap 返回用户态前抢占，内核态长循环仍不可抢占；通用 OS 通过时间片、优先级与完全抢占式内核实现更细粒度调度 |
| link-in-kernel 预加载 | 程序加载 | 本实验把 ELF 编入内核并在 exec 时整段复制；通用 OS 从文件系统读 ELF、建立 VMA 并按需调页 |

#### OS 原理中重要但本实验没有对应的知识点

- **按需分页与页面置换**：本实验在 `load_icode` 中一次性复制所有段，没有缺页异常驱动的按页加载，也没有页面换入换出。
- **文件系统与磁盘执行**：用户程序不在文件系统中，`exec` 不读取磁盘文件，缺少文件描述符、页缓存与可执行文件权限检查。
- **信号与进程控制**：`do_kill` 只置退出标志，没有完整的信号排队、捕获、屏蔽与进程组语义。
- **多核与同步**：实验运行在单核 QEMU 上，关中断即可保护临界区；通用 OS 需要自旋锁、原子操作与内存屏障处理 SMP 竞争。
- **调度策略**：本实验使用简单的就绪队列轮转，没有优先级、时间片配额、实时调度与负载均衡。

### AI 协作开发的经验

- **把需求写成可验证的接口契约**：四段式提示词，即 `[PROMPT]`、`[RELY]`、`[GUARANTEE]`、`[SPECIFICATION]`，写清输入、输出、边界与验收标准，只描述行为、不规定实现步骤；生成结果用编译、`test_lab5` 断言和用户程序输出逐条验证。
- **提示词迭代比一次生成更可靠**：模块二首版遗漏“必须进入异常返回路径”，模块三首版遗漏内核线程的 `CLONE_VM` 路径，模块四首版让 `do_exit` 释放自身内核栈；这些问题在复核阶段被发现，第二版提示词补充约束后才通过测试。
- **框架约定比算法更容易出错**：页表根必须用物理地址、切换上下文必须指向保存的陷入现场、恢复现场时必须最后恢复栈指针，这些细节一旦写错就会在切换后立即崩溃；生成后逐条对照规格检查，比只看能否编译更有效。
- **用真实运行结果校验结论**：`make qemu`、`make grade`、双重 gdb 的输出都保留为验证依据。
- **调试工具本身也需要理解**：link-in-kernel 导致用户符号缺失、单步 `ecall` 后停点与预期不同、U 态 CSR 读不到，这些问题都需要结合 QEMU/gdb 的实现来解释，而不是反复重试。
