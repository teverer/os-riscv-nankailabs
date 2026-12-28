# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|---|---|
| **实验名称** | Lab 6：进程调度 |
| **小组成员** | 2411353-李行阳、2412195-邵毅、2412352-王治中 |
| **完成日期** | 2026-12-18 |

### 小组分工

| 成员 | 负责的练习/模块 |
|---|---|
| 2411353-李行阳 | 模块一、前序代码迁移与整合测试 |
| 2412195-邵毅 | 模块二、Challenge 1 |
| 2412352-王治中 | 模块三 |

各成员完成对应部分及报告内容，李行阳负责统一整合。

---

## 一、实验目的

Lab 5 已经实现了用户进程的创建、执行和退出。当多个进程同时就绪时，`schedule()` 沿全局进程链表 `proc_list` 查找下一个可运行进程。本实验在此基础上引入调度类和运行队列，在同一套进程管理代码中实现不同的调度算法。

本实验的主要目的有以下三点。

1. 理解调度类与运行队列的作用，掌握进程从唤醒入队、获得 CPU 到交出 CPU 的完整过程。
2. 掌握时间片轮转（Round Robin，RR）和 Stride 调度算法，理解时钟中断如何触发抢占，以及优先级如何影响 CPU 时间的分配。
3. 通过先来先服务（FIFO）、短作业优先（SJF）与 RR 的对照实验，分析作业到达顺序对响应时间、等待时间和周转时间的影响。

各模块的具体任务如下。

- 更新 `kern/process/proc.c` 中的 `alloc_proc` 和 `kern/trap/trap.c` 中的 `interrupt_handler`，分析调度器框架，对应功能模块一。
- 在 `kern/schedule/default_sched.c` 中实现 RR 调度类，对应功能模块二。
- 在 `kern/schedule/default_sched_stride.c` 中实现 Stride 调度类，并在 `sched_init` 中将其设为默认调度类，对应功能模块三。
- 在 `kern/schedule/extra_sched.c` 中实现 FIFO 和 SJF，编写用户测试程序和统计脚本，对应 Challenge 1。

---

## 二、实验环境

本实验使用的 AI 工具如下表所示。

| 成员 | AI 编程工具 | 底层模型 | 备注 |
|---|---|---|---|
| 2411353-李行阳 | Claude Code 终端 | DeepSeek-V4.1-flash | |
| 2412195-邵毅 | DeepSeek Harness Web UI | DeepSeek-flash | |
| 2412352-王治中 | ZCode 终端 Agent | GLM-5.3-Flash | |

实验在 WSL 2 的 Ubuntu 24.04 LTS 下完成，使用 GNU Make 4.3 和 RISC-V GCC 11.5.0 交叉编译，QEMU 4.1.1 模拟单核 RV64 `virt` 平台。Challenge 1 使用 Python 3.12.3 运行测试脚本。

---

## 三、实验整体逻辑分析

### 3.1 本章节的逻辑主线

以父进程调用 `wait` 等待子进程为例。若子进程尚未退出，父进程就进入睡眠，调用 `schedule()` 交出 CPU。子进程退出时唤醒父进程，父进程重新入队，等调度器选中它后才从 `schedule()` 返回，继续回收子进程。

这一过程中，进程管理、调度器框架和具体调度算法分别完成以下工作。

- **进程管理决定哪些进程可以运行。** `do_wait()` 将父进程置为 `PROC_SLEEPING`，`wakeup_proc()` 将它恢复为 `PROC_RUNNABLE` 并加入运行队列。
- **调度器框架决定何时重新调度。** 进程在等待或退出时直接调用 `schedule()`。时间片耗尽时，调度类置位 `need_resched`，内核在返回用户态前检查该标志。
- **调度算法决定下一个运行的进程。** RR 取链表首项，Stride 取累计值最小的进程。框架将选中的进程移出队列，必要时调用 `proc_run()` 切换执行现场。

### 3.2 功能的逐步实现

1. **模块一，调度器框架。** 迁入 Lab 2～5 的内存管理、进程管理和陷入处理代码。补齐进程控制块中的调度字段，将时钟节拍交给调度类，使后续算法共用同一套入口。
2. **模块二，RR 调度。** 先用双向链表实现队尾入队、队首选择，检查进程能否按时间片轮流运行。
3. **模块三，Stride 调度。** 保留时间片机制，改用斜堆按累计值选择进程。用相同的 `priority` 程序比较两种算法分配的 CPU 时间。
4. **Challenge 1，FIFO 和 SJF。** 在相同的作业序列下比较两种非抢占式算法，再加入 RR，观察抢占对首次响应和作业完成时间的影响。

从内核启动到第一次调度的调用顺序如下。

```text
kern_init()
  → cons_init() → print_kerninfo() → dtb_init()
  → pmm_init() → pic_init() → idt_init() → vmm_init()
  → sched_init()
      → list_init(&timer_list)
      → 选定 sched_class，设置 rq 和 max_time_slice
      → sched_class->init(rq)
  → proc_init()
      → alloc_proc()                         // 创建 idleproc，作为 current
      → kernel_thread(init_main, ...)        // 创建 initproc
          → do_fork() → wakeup_proc() → sched_class_enqueue()
  → clock_init() → intr_enable()
  → cpu_idle() → schedule() → proc_run(initproc) → switch_to()
```

---

## 四、实验内容与实现

本章按练习顺序说明三个功能模块和 Challenge 1。各模块分别给出功能描述、最终提示词、核心函数与实现理解以及实现迭代过程。完整提示词另存于 [prompt.md](prompt.md)。

---

### 功能模块一：调度器框架准备、代码更新与理解

**负责人：** 2411353-李行阳

#### 模块功能描述

**需要实现/修改的函数：**

```c
static struct proc_struct *alloc_proc(void);
void interrupt_handler(struct trapframe *tf);
```

**功能说明：**

本模块将 Lab 5 的进程创建和中断处理代码接入 Lab 6 的调度器框架。

| 任务 | 文件 | 功能 |
|---|---|---|
| 任务一 | [kern/process/proc.c](../code/kern/process/proc.c) | 初始化进程控制块（PCB）中的调度字段 |
| 任务二 | [kern/trap/trap.c](../code/kern/trap/trap.c) | 在 `IRQ_S_TIMER` 分支中向调度类传递时钟节拍 |
| 任务三 | [kern/schedule/sched.h](../code/kern/schedule/sched.h)、[sched.c](../code/kern/schedule/sched.c) | 分析调度类、运行队列和进程切换过程 |

#### 最终提示词

**任务一，进程控制块初始化**

````text
[PROMPT]
**任务**：在 kern/process/proc.c 的 alloc_proc 中补齐 Lab6 调度字段。
**操作要求**：直接修改项目实际文件，在 //lab6 function1-1 YOUR CODE update alloc_proc
处将 YOUR CODE 换为 2411353。保留 Lab4、Lab5 已有的字段初始化和失败路径。
**输出要求**：列出新增字段的初值，说明新进程何时才会进入运行队列。

[RELY]
kern/process/proc.h 中的 struct proc_struct；kmalloc、list_init、skew_heap_init。
do_fork 完成进程创建后调用 wakeup_proc；lab6_set_priority 将优先级 0 修正为 1。

[GUARANTEE]
static struct proc_struct *alloc_proc(void);
沿用原函数及返回值约定，不修改 PCB 结构、do_fork 或 wakeup_proc。

[SPECIFICATION]
## alloc_proc
**Pre-Condition**: 内核分配器已可用，不能假设 kmalloc 返回的内存已清零。
**Post-Condition**: 成功时返回处于 PROC_UNINIT 的独立 PCB，失败时返回 NULL。
  **Case 1**: 分配成功，rq=NULL，run_link 的前后指针均指向自身，time_slice=0；
  lab6_run_pool 的 parent、left、right 均为空，lab6_stride=0，lab6_priority=1。
  **Case 2**: 分配失败，不解引用 proc，不改变任何队列。
**Requirements**: 不提前入队或分配时间片。编译 obj/kern/process/proc.o，
核对普通进程和 idleproc 均经过此初始化路径，原有页表、亲属关系和等待状态不变。
````

**任务二，时钟中断与框架分析**

````text
[PROMPT]
**任务**：将 IRQ_S_TIMER 的节拍交给调度类，跟踪中断发生到返回用户态的执行路径。
**操作要求**：直接修改项目文件 kern/trap/trap.c，只更新 interrupt_handler 的
时钟分支，将 //lab6 function1-2 YOUR CODE update interrupt_handler 中的 YOUR CODE
换为 2411353。保留其他中断、异常和 trap 返回逻辑。
**输出要求**：给出编译结果，结合源码回答任务三的理解题并画出调度流程图。

[RELY]
tf->cause、IRQ_S_TIMER、clock_set_next_event()、ticks、current、idleproc；
kern/schedule/sched.c 的 sched_class_proc_tick、sched_init、wakeup_proc、schedule；
kern/schedule/sched.h 的 sched_class 和 run_queue；trap、cpu_idle、proc_run。

[GUARANTEE]
void interrupt_handler(struct trapframe *tf);
保留中断原因解码，由 sched_class_proc_tick(current) 统一转交节拍。

[SPECIFICATION]
## interrupt_handler
**Pre-Condition**: tf 有效，时钟中断到来时 current 可能为空。
**Post-Condition**: 每次 IRQ_S_TIMER 先设置下一次事件，再递增 ticks，二者各一次。
  **Case 1**: current 非空，向框架提交一次节拍。普通进程由 proc_tick 处理，
  idleproc 由框架置 need_resched。删除旧分支中每拍直接置位的操作。
  **Case 2**: current 为空，完成计时后返回，不访问 PCB。其他中断按原路径分发。
**Requirements**: 中断内不扣时间片、不调用 schedule、不按固定拍数关机。
先编译 obj/kern/trap/trap.o。整合后用 make qemu 核对时钟连续性和进程切换。

## 任务三：按调用顺序分析
- 从 kern_init 追到 sched_init，说明默认类如何绑定、运行队列何时初始化。
  逐一说明五个函数指针的职责、调用时机及采用函数指针的理由。
- 对照 Lab5 扫描 proc_list 的做法，说明当时没有独立的 run_queue，Lab6 为何
  同时预留链表和斜堆。比较 sched_init 的引入及 wakeup_proc、schedule 的变化。
- 用 Mermaid 画出时钟中断 → proc_tick → need_resched → trap 返回检查 →
  schedule → 按状态入队 → pick_next → 出队 → proc_run，标出无需切换、
  空队列回退 idleproc 和唤醒入队的分支，解释标志的置位与清除时机。
- 以 Stride 为例指出新增调度类、声明及切换位置，说明哪些通用流程可保持不变。
- 最终整合时核对四处 lab6 标记和学号。RR、Stride 均已定义后执行 make clean、
  make、make grade，记录两项调度测试、用户进程退出和内存回收结果。
````

#### 核心函数与实现理解

**`alloc_proc` 与 `interrupt_handler`**

`alloc_proc()` 分配成功后将 `rq` 置空，让 `run_link` 自环，并清空斜堆节点的父、左、右指针。`time_slice` 与 `lab6_stride` 初值均为 0，`lab6_priority` 初值为 1。此时进程仍处于 `PROC_UNINIT`。`do_fork()` 完成内核栈、地址空间和父子关系的设置后，才调用 `wakeup_proc()` 使它就绪。

```c
case IRQ_S_TIMER:
    clock_set_next_event();
    ticks++;
    if (current != NULL)
    {
        sched_class_proc_tick(current);
    }
    break;
```

`current` 的检查放在 `ticks++` 之后。即使当前进程尚未建立，内核也能设置下一次时钟事件并继续计时。

#### 任务三：调度器框架理解分析

##### 1. 调度类结构体分析（`struct sched_class`）

[sched.h](../code/kern/schedule/sched.h) 中的 `struct sched_class` 包含调度类名称 `name` 和五个函数指针，将通用调度框架与具体调度策略分离：

| 成员 | 调用时机 | 职责 |
|---|---|---|
| `name` | `sched_init()` 初始化完成后打印 | 标识当前启用的调度器名称（如 `RR_scheduler`、`stride_scheduler`） |
| `init` | `sched_init()` 选定调度类并设置 `rq` 后 | 初始化空运行队列、清零进程计数并确保时间片上限有效 |
| `enqueue` | `wakeup_proc()` 唤醒进程，或 `schedule()` 中当前进程仍可运行时 | 将就绪进程加入本策略维护的运行队列并更新计数与时间片 |
| `pick_next` | `schedule()` 完成当前进程状态处理后 | 按当前策略选出下一个候选进程，队列为空时返回 `NULL` |
| `dequeue` | `schedule()` 取得非空候选进程后 | 将被选中的进程从运行队列中移除并同步计数 |
| `proc_tick` | `IRQ_S_TIMER` 经 `sched_class_proc_tick()` 传入普通进程时 | 按策略更新剩余时间片，并在耗尽时置位 `need_resched` |

**为什么使用函数指针而不是直接实现固定调度函数：**

1. **在 C 语言中实现多态与策略解耦。** 函数指针表相当于面向对象中的抽象接口，`sched.c` 只需面向 `struct sched_class` 编程，负责“何时调度、如何关中断与切换上下文”，而具体算法只负责“维护队列与选择下一个进程”。
2. **避免修改调用方与条件分支膨胀。** 若直接硬编码固定调度函数，每新增一种算法都需要改动 `wakeup_proc()`、`schedule()` 和时钟处理逻辑，或堆砌大量 `if/else` 分支；采用函数指针后，替换策略只需更换一次指针绑定。
3. **便于独立测试与扩展。** `tools/test_lab6.c` 可直接通过结构体指针分别验证 RR 与 Stride，内核也预留了未来扩展多核负载均衡接口（`load_balance` / `get_proc`）的空间。

##### 2. 运行队列结构体分析（`struct run_queue`）

- **Lab 5 与 Lab 6 的差异：** Lab 5 的 `kern/schedule/sched.h` 中**没有定义 `struct run_queue`**，只声明了 `schedule()` 与 `wakeup_proc()`。Lab 5 调度时直接遍历全局进程链表 `proc_list`，其中混杂了 `PROC_SLEEPING`、`PROC_ZOMBIE` 等不可运行进程，查找复杂度为 $O(N)$。Lab 6 新增独立的 `struct run_queue`，包含四个字段：双向链表头 `run_list`、排队进程数 `proc_num`、时间片上限 `max_time_slice` 以及斜堆根指针 `lab6_run_pool`，仅存放当前等待 CPU 的就绪进程。
- **为什么同时支持链表和斜堆：** 不同调度算法对就绪队列的操作特征不同。RR（以及 FIFO）按先来先服务轮转，使用循环双向链表 `run_list` 即可实现 $O(1)$ 的队尾插入与队首取出；Stride 每次需要选出 `lab6_stride` 最小的进程，若用链表扫描需要 $O(n)$，而使用斜堆 `lab6_run_pool` 可将插入、删除与合并降至均摊 $O(\log n)$ 且取最小值为 $O(1)$。在同一结构体中同时保留两个字段，使通用框架只需维护一个静态 `struct run_queue __rq`，各策略按需使用自己的结构即可。

##### 3. 调度器框架函数分析（`sched_init`、`wakeup_proc`、`schedule`）

| 函数 | Lab 5 实现 | Lab 6 实现变化 |
|---|---|---|
| `sched_init()` | 无此函数 | 新增初始化入口：初始化 `timer_list`，绑定 `sched_class`，将 `rq` 指向静态 `__rq`，设置 `rq->max_time_slice = MAX_TIME_SLICE`（5 拍），并调用 `sched_class->init(rq)` |
| `wakeup_proc()` | 关中断后仅将状态改为 `PROC_RUNNABLE` 并清除 `wait_state` | 在修改状态和清除 `wait_state` 后，对非 `current` 进程额外调用 `sched_class_enqueue(proc)` 将其放入就绪队列（重复唤醒可运行进程时仅告警） |
| `schedule()` | 关中断、清 `need_resched`，沿全局 `proc_list` 环形线性查找下一个 `PROC_RUNNABLE` 进程 | 改为通用三段式骨架：若 `current` 仍可运行则经 `sched_class_enqueue(current)` 回队 → 调用 `sched_class_pick_next()` 选出候选 → 非空则 `sched_class_dequeue(next)` 出队，否则回退 `idleproc` → 仅当 `next != current` 时执行 `proc_run(next)` |

**如何与具体调度算法解耦：** [sched.c](../code/kern/schedule/sched.c) 定义了静态内联包装函数 `sched_class_enqueue()`、`sched_class_dequeue()`、`sched_class_pick_next()` 以及对外节拍接口 `sched_class_proc_tick()`，由包装层统一屏蔽 `idleproc`（不入队、收到时钟直接置 `need_resched = 1`）并转发到 `sched_class->xxx`。因此 `wakeup_proc()`、`schedule()` 和 `trap.c` 完全不依赖底层是链表还是斜堆，也不包含任何特定算法逻辑。

##### 4. 调度类初始化流程与 `default_sched_class` 的关联

从内核启动到调度器初始化完成并进入首次调度的完整路径如下（见 [init.c](../code/kern/init/init.c)）：

```text
kern_init()
  → cons_init() → print_kerninfo() → dtb_init()
  → pmm_init() → pic_init() → idt_init() → vmm_init()
  → sched_init()                       // 必须在 proc_init() 之前完成
      → list_init(&timer_list)
      → sched_class = &default_sched_class  // 初始框架绑定 RR，模块三后切换为 Stride
      → rq = &__rq; rq->max_time_slice = MAX_TIME_SLICE
      → sched_class->init(rq)
  → proc_init()                        // 创建 idleproc 和 initproc（唤醒 initproc 会触发 enqueue）
  → clock_init() → intr_enable()
  → cpu_idle() → schedule() → proc_run(initproc)
```

`sched_init()` 必须排在 `proc_init()` 之前，因为 `proc_init()` 通过 `kernel_thread()` 创建 `initproc` 时会调用 `do_fork()` → `wakeup_proc()` → `sched_class_enqueue()`，此时调度类和运行队列必须已就绪。

**`default_sched_class` 与框架建立关联的方式：**
1. [default_sched.c](../code/kern/schedule/default_sched.c) 定义全局结构体实例 `struct sched_class default_sched_class`，将其五个函数指针成员分别绑定到 `RR_init`、`RR_enqueue`、`RR_dequeue`、`RR_pick_next`、`RR_proc_tick`。
2. [default_sched.h](../code/kern/schedule/default_sched.h) 通过 `extern struct sched_class default_sched_class;` 导出外部符号声明。
3. [sched.c](../code/kern/schedule/sched.c) 包含 `default_sched.h`，在 `sched_init()` 中将文件内静态指针 `static struct sched_class *sched_class` 指向 `&default_sched_class`，随后调用 `sched_class->init(rq)`，后续所有 `sched_class_*` 调用即自动路由到 RR 的实现。

##### 5. 进程调度流程与 `need_resched` 的作用

时钟中断抢占、进程阻塞/退出触发调度以及唤醒入队的完整流程如下：

```mermaid
flowchart TD
    T0["IRQ_S_TIMER 时钟中断"] --> T1["clock_set_next_event() 与 ticks++"]
    T1 --> T2{"current 是否为空?"}
    T2 -- "是" --> T_END["结束本次中断处理"]
    T2 -- "否" --> T3["sched_class_proc_tick(current)"]
    T3 --> T4{"current == idleproc?"}
    T4 -- "是" --> T5["置 need_resched = 1"]
    T5 --> T6["返回 cpu_idle() 循环"]
    T6 --> S0
    T4 -- "否" --> T7["sched_class->proc_tick(rq, current)"]
    T7 --> T8["trap() 返回前检查"]
    T8 --> T9{"来自用户态?"}
    T9 -- "否(内核态)" --> T_RET_K["恢复原内核执行流(保留标志)"]
    T9 -- "是" --> T10{"已设 PF_EXITING?"}
    T10 -- "是" --> T_EXIT["do_exit(-E_KILLED)"]
    T10 -- "否" --> T11{"need_resched == 1?"}
    T11 -- "否" --> T_RET_U["返回用户态继续执行"]
    T11 -- "是" --> S0

    W1["do_wait() 睡眠阻塞"] --> S0
    W2["do_exit() 变为 PROC_ZOMBIE"] --> W3["必要时 wakeup_proc(parent) -> sched_class_enqueue()"]
    W3 --> S0

    S0["schedule(): 关中断, current->need_resched = 0"] --> S1{"current 为 RUNNABLE 且非 idleproc?"}
    S1 -- "是" --> S2["sched_class_enqueue(current)"]
    S1 -- "否" --> S3
    S2 --> S3["next = sched_class_pick_next()"]
    S3 --> S4{"next != NULL?"}
    S4 -- "是" --> S5["sched_class_dequeue(next)"]
    S4 -- "否(空队列)" --> S6["next = idleproc"]
    S5 --> S7["next->runs++"]
    S6 --> S7
    S7 --> S8{"next != current?"}
    S8 -- "是" --> S9["proc_run(next) -> switch_to()"]
    S8 -- "否(无需切换)" --> S10["保持当前进程运行"]
    S9 --> S11["local_intr_restore() 返回"]
    S10 --> S11
```

**`need_resched` 标志的作用与生命周期：**
- **置位时机：** 普通进程时间片耗尽时由 `proc_tick()` 置 `1`；`idleproc` 收到时钟中断时由 `sched_class_proc_tick()` 置 `1`；进程调用 `do_yield()` 主动让出 CPU 时置 `1`。
- **检查时机：** 中断处理函数本身不直接调用 `schedule()`，而是由 `trap()` 在返回用户态前检查 `current->need_resched`，或由 `cpu_idle()` 在主循环中轮询检查。若时钟中断发生在内核态，`trap()` 不立即切换，保留该标志直到安全调度点再处理，避免了内核态重入风险。
- **清除时机：** 进入 `schedule()` 关中断后立即执行 `current->need_resched = 0`，避免重复触发调度。若就绪队列仅有当前进程，重新选中它后 `next->runs` 仍会递增，但因为 `next == current` 不会触发 `proc_run()` 上下文切换。

##### 6. 调度算法切换机制

以新增并切换为 Stride 调度（以及 Challenge 1 新增 FIFO/SJF）为例，只需修改以下三处代码：

1. **实现调度策略类：** 在 `kern/schedule/default_sched_stride.c`（或新建 `extra_sched.c`）中实现 `init`、`enqueue`、`dequeue`、`pick_next`、`proc_tick` 五个回调函数，并定义 `struct sched_class stride_sched_class`（或 `fifo_sched_class`、`sjf_sched_class`）。
2. **导出调度类声明：** 在 `kern/schedule/default_sched.h` 中添加对应的 `extern struct sched_class ...;` 声明（`stride_sched_class` 已预留声明，Challenge 1 新增了 FIFO/SJF 声明）。
3. **修改绑定指针：** 在 `kern/schedule/sched.c` 的 `sched_init()` 中将 `sched_class` 指针指向目标调度类（本实验最终代码默认选用 `&stride_sched_class`，并支持通过编译宏 `SCHED_RR`、`SCHED_FIFO`、`SCHED_SJF` 在构建时切换）。

**为什么该框架便于切换调度算法：** 调度策略通过 `struct sched_class` 接口完全封装，通用调度入口（`wakeup_proc()`、`schedule()`）、时钟中断分发（`trap.c`）和进程管理（`proc.c`）均只依赖统一抽象而不感知具体数据结构与选取规则。因此新增或切换算法符合开闭原则，改动面极小且不会破坏原有调度器。

#### 实现迭代过程

##### 第一次迭代

- **实现**　在 `alloc_proc()` 中初始化六个调度字段。将 Lab 5 每拍直接置位 `need_resched` 的操作改为调用 `sched_class_proc_tick(current)`，让调度类决定何时请求调度。
- **编译检查**　执行 `make obj/kern/process/proc.o obj/kern/trap/trap.o`，两个目标文件均编译通过。此时模块二尚未定义 `default_sched_class`，内核暂时无法链接。
- **整合验证**　接入 RR 后运行 `priority` 观察进程轮转，再用 `spin` 和 `waitkill` 检查抢占与唤醒。

**最终结果：**

- ✅ `proc.o`、`trap.o` 编译通过，接入 RR 后内核链接成功。
- ✅ `spin` 与 `waitkill` 均通过内存回收检查。

---

### 功能模块二：Round Robin 调度算法

**负责人：** 2412195-邵毅

#### 模块功能描述

**需要实现/修改的函数：**

```c
static void RR_init(struct run_queue *rq);
static void RR_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void RR_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *RR_pick_next(struct run_queue *rq);
static void RR_proc_tick(struct run_queue *rq, struct proc_struct *proc);
```

**功能说明：**

[default_sched.c](../code/kern/schedule/default_sched.c) 用循环双向链表保存等待运行的进程。队首进程获得 CPU，时间片耗尽后仍可运行的进程排到队尾。

#### 最终提示词

以下为实现 RR 调度类的最终提示词。

````text
[PROMPT]
**任务**：在 kern/schedule/default_sched.c 实现时间片轮转，按入队先后分配 CPU。
**操作要求**：直接在项目文件 //lab6 function2 YOUR CODE 处补全代码，保留注释并
将 YOUR CODE 换成 2412195。只改这个文件，不改 schedule、PCB 和测试。
**输出要求**：用两个进程轮转的例子解释队列变化，附实际运行命令和输出。

[RELY]
sched.h 的 struct sched_class、struct run_queue、MAX_TIME_SLICE=5；
proc.h 的 run_link、rq、time_slice、need_resched、idleproc；
list_init、list_empty、list_add_before、list_del_init、list_next、le2proc、assert。
框架负责关中断和排除 idleproc，先 pick_next 再 dequeue。评分用例会传入清零的队列。

[GUARANTEE]
static void RR_init(struct run_queue *rq);
static void RR_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void RR_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *RR_pick_next(struct run_queue *rq);
static void RR_proc_tick(struct run_queue *rq, struct proc_struct *proc);
struct sched_class default_sched_class;
类名为 "RR_scheduler"，按 init、enqueue、dequeue、pick_next、proc_tick 绑定上述函数。

[SPECIFICATION]
## RR_init
**Pre-Condition**: rq 可写，可能尚未配置时间片。
**Post-Condition**: run_list 为空，proc_num=0，斜堆根为空；保留有效的
max_time_slice，非正值取 MAX_TIME_SLICE。

## RR_enqueue / RR_dequeue
**Pre-Condition**: 队列已初始化。入队前节点自环且 proc->rq 为空，出队前属于当前队列。
**Post-Condition**: proc_num 始终等于链表中的进程数。
  **Case 1**: 入队插到队尾，关联 rq，计数加一。剩余时间片在 (0,max_time_slice]
  内则保留，否则补满。idleproc 不入队。
  **Case 2**: 出队只摘下指定节点，恢复自环，清空所属队列，计数减一。
**Requirements**: 修改前用断言检查重复入队、跨队列删除和计数下溢。

## RR_pick_next
**Pre-Condition**: rq 已初始化。
**Post-Condition**: 空队列返回 NULL，否则由队首 run_link 取得 PCB，不摘链、不改计数。

## RR_proc_tick
**Pre-Condition**: 框架传入当前普通进程，进程此时可以不在队列里。
**Post-Condition**: 正时间片每拍减一，耗尽或已为零则置 need_resched，不能减成负数，
不能清掉已有的调度请求或当场补满时间片。

## 验收与分析
- 选用 RR 运行 make qemu，观察 priority 的五个子进程是否大致均分 CPU。
  两个调度类齐备后运行 make grade，贴出实际输出，核对 [Test RR Scheduler] PASS。
  评分会直接调用两种调度类，不能为缺失的 Stride 添加占位实现。
- 对比 Lab5 与 Lab6 的 wakeup_proc，解释只改状态却不入队的后果。结合上例说明
  链表操作及边界处理，分析 RR 的优缺点和时间片长短对响应、切换开销的影响。
- 分别写出支持优先级和多核所需的补充提示词。先判断当前实现能否支持多核，
  再考虑优先级与防饥饿、队列加锁、CPU 归属和负载均衡，本次不实现这些扩展。
````

#### 核心函数与实现理解

**Lab 5 与 Lab 6 中的 `wakeup_proc`**

Lab 5 的 `schedule()` 扫描 `proc_list`，只要 `wakeup_proc()` 将进程状态改为 `PROC_RUNNABLE` 并清除 `wait_state`，下次调度就能找到它。Lab 6 的 RR 只访问 `rq->run_list`。如果仍沿用原来的唤醒代码，等待子进程的父进程即使已恢复为可运行状态，也不会出现在链表中，因而无法继续执行 `do_wait()`。

**RR 的五个调度接口**

提示词分别约定了每次操作后链表、进程归属和计数的变化。生成的五个函数通过 `default_sched_class` 注册，调度类名为 `RR_scheduler`。

| 函数 | 实现及边界处理 |
|---|---|
| `RR_init` | 建立空链表，清零计数，清空堆根。保留正的时间片上限，未设置时取 5 |
| `RR_enqueue` | 断言进程非空闲、无所属队列且节点自环。用 `list_add_before` 插到表头节点之前，即队尾，设置 `proc->rq` 并增加计数。时间片非正或超过上限时才补满 |
| `RR_pick_next` | 空表返回 `NULL`。否则用 `list_next` 取得首节点，再用 `le2proc` 找到 PCB，保留节点和计数 |
| `RR_dequeue` | 检查队列归属、节点和计数，用 `list_del_init` 摘下指定节点并恢复自环，清空 `proc->rq`，计数减一 |
| `RR_proc_tick` | 正时间片每拍减一，到零时置位 `need_resched`。已耗尽的时间片不再递减，已有调度请求也不会被清除 |

**时间片的消耗与保留**

`RR_proc_tick()` 在时钟中断中执行，当前进程此时已经出队。函数只更新 PCB 中的两个字段。

```c
if (proc->time_slice > 0)
{
    proc->time_slice--;
}
if (proc->time_slice <= 0)
{
    proc->need_resched = 1;
}
```

以两个进程为例，A 正在执行，B 在队首。A 用完第 5 拍后，`schedule()` 将 A 插到 B 后面，队列变成 `[B, A]`。选出并移除 B 后，B 开始运行，队列只剩 A。如果 A 在第 2 拍后主动 `yield`，入队时还剩 3 拍，下次运行时可继续使用。

**RR 的优缺点与时间片大小**

本实验每拍约 10 ms，默认时间片约 50 ms。若有 n 个同时就绪的计算型进程，忽略切换开销，队尾进程首次运行前最多要等待前面 n−1 个完整时间片。缩短时间片可减少等待，但页表切换、TLB 刷新和寄存器保存会更频繁。时间片长到足以让多数作业一次完成时，执行顺序接近 FIFO。

RR 的队首选择和队尾插入均为常数时间，持续就绪的进程能轮流运行。但 RR 不区分优先级和作业长短，短作业排在长作业之后时也要等待前面的进程用完时间片或主动让出 CPU。

#### 拓展思考

**支持优先级的 RR。** 可在原提示词中增加以下要求。

> 每个优先级维护一条先进先出的队列。同级按固定时间片轮转，优先从有进程等待的最高优先级队列中选择。低优先级进程等待超过规定轮数后临时提升一级，运行后恢复原级。用同级轮转和高优先级作业持续到达两组用例检查顺序与最长等待时间。

**多核调度。** 现有代码使用全局 `current` 和单个运行队列，关闭本核中断无法阻止其他核同时修改它们，因此不支持多核并发调度。可补充以下要求。

> 每个 CPU 独立维护当前进程、空闲进程和运行队列。以自旋锁保护队列，记录进程所属 CPU，保证同一进程不能同时在两核运行。迁移时按 CPU 编号顺序加锁，空闲核可从繁忙核迁入任务。测试并发唤醒、跨核迁移和负载不均，检查重复入队、丢失唤醒及死锁。

#### 实现迭代过程

##### 第一次迭代

- **首版结果**　实现五个调度接口后，以 `RR_scheduler` 启动 QEMU。`priority` 的五个子进程完成的计算量接近，输出 `sched result: 1 1 1 1 1`。
- **边界检查**　评分用例直接对清零的队列调用 `RR_init()`，初始化后时间片上限为 5。另设上限为 7 时，剩余 9 拍的进程入队后修正为 7 拍，剩余 3 拍的进程仍保留 3 拍。时间片为 0 时再调用 `RR_proc_tick()`，时间片保持为 0，`need_resched` 置位。
- **轮转验证**　将两个进程依次入队，取出队首进程，确认其节点恢复自环后再将它插入队尾。下一次 `RR_pick_next()` 选中了另一个进程。

**最终结果：**

- ✅ 空队列、时间片边界和两进程轮转检查通过。
- ✅ 与 Stride 合并后，`make grade` 中 RR Scheduler 得分为 10/10。

---

### 功能模块三：Stride Scheduling 调度算法

**负责人：** 2412352-王治中

#### 模块功能描述

**需要实现/修改的函数：**

```c
static int proc_stride_comp_f(void *a, void *b);
static void stride_init(struct run_queue *rq);
static void stride_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void stride_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *stride_pick_next(struct run_queue *rq);
static void stride_proc_tick(struct run_queue *rq, struct proc_struct *proc);
void sched_init(void);
```

**功能说明：**

[default_sched_stride.c](../code/kern/schedule/default_sched_stride.c) 以 `lab6_stride` 记录进程的累计值。每次选择累计值最小的进程，并按优先级给它增加一个步长。优先级越高，步长越小，它的累计值就越容易再次成为最小值。

#### 最终提示词

以下为实现 Stride 调度类的最终提示词。

````text
[PROMPT]
**任务**：在 kern/schedule/default_sched_stride.c 实现基于斜堆的 Stride 调度，
在 kern/schedule/sched.c 的 sched_init 中选用 stride_sched_class。
**操作要求**：直接修改上述实际文件，将 //lab6 function3 YOUR CODE 中的 YOUR CODE
替换为 2412352。只改调度类实现和选择语句，保留 RR、通用调度流程及评分接口。
**输出要求**：给出步长与回绕比较的依据，用 user/priority.c 的实测数据检验分配比例。

[RELY]
rq->lab6_run_pool 是堆根指针，proc->lab6_run_pool 是内嵌斜堆节点；
lab6_stride、lab6_priority 均为 uint32_t。可用 le2proc、assert、list_init、
skew_heap_init/insert/remove、MAX_TIME_SLICE。libs/skew_heap.h 以 comp(a,b)==-1
判断 a 优先；schedule 选中进程后立即调用 dequeue。

[GUARANTEE]
static int proc_stride_comp_f(void *a, void *b);
static void stride_init(struct run_queue *rq);
static void stride_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void stride_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *stride_pick_next(struct run_queue *rq);
static void stride_proc_tick(struct run_queue *rq, struct proc_struct *proc);
struct sched_class stride_sched_class;
void sched_init(void);
类名为 "stride_scheduler"，绑定五个调度接口。BIG_STRIDE 在本文件定义为 0x7FFFFFFFU。

[SPECIFICATION]
## proc_stride_comp_f
**Pre-Condition**: a、b 指向进程的斜堆节点，待比较的实际累计值相差小于 2^31。
**Post-Condition**: 由节点取得 PCB，将两者 stride 的无符号差转为 int32_t，
按负、零、正返回 -1、0、1。验证 0xFFFFFFFE 应排在回绕后的 0x00000002 之前。

## stride_init / stride_enqueue / stride_dequeue
**Pre-Condition**: 初始化时 rq 可写；入堆前进程无所属队列，出堆前归属本队列。
**Post-Condition**: 堆根、proc_num 与 proc->rq 一致，空堆根为 NULL。
  **Case 1**: 初始化空链表、空堆和零计数，未配置有效时间片时取 MAX_TIME_SLICE。
  **Case 2**: 入堆保留历史 stride，仅在时间片非正或超过上限时补满。插入节点，
  保存新堆根，关联队列并递增计数，禁止 idleproc 和重复节点入堆。
  **Case 3**: 删除指定节点并接收返回的堆根，重置节点、清空归属、计数减一。
  修改前断言归属和计数有效，最后一个节点移除后队列为空。

## stride_pick_next
**Pre-Condition**: 非空时堆根对应当前最小 stride。
**Post-Condition**: 空堆返回 NULL；否则只给选中进程累加一次步长并返回其 PCB，
由框架紧接着出队。步长为 BIG_STRIDE / priority，优先级 0 按 1 处理，
商为 0 时取 1。允许 uint32_t 自然回绕，不能重复出堆或提前减少计数。

## stride_proc_tick
**Pre-Condition**: 框架向当前普通进程传递一个节拍。
**Post-Condition**: 仅递减正时间片，耗尽时置 need_resched，不清除已有请求，
不在时钟路径更新 stride。

## sched_init
**Pre-Condition**: 两个调度类均已定义，尚未创建进程。
**Post-Condition**: sched_class 指向 stride_sched_class，沿用框架初始化运行队列。

**Requirements**: make clean 后重新编译，make qemu 确认 sched class: stride_scheduler。
记录优先级 1～5 的 acc 和 time，比较归一化结果与 1:2:3:4:5，说明短时误差。
运行 make grade，核对 [Test Stride Scheduler] PASS。逐项检查生成代码的选取规则、
堆操作、溢出处理和接口绑定。对持续就绪、用满等长时间片的进程，从累计 stride
差有界推导长期获调度次数与优先级近似成正比，说明整数除法的影响。
````

#### 核心函数与实现理解

**调度规则与接口绑定**

提示词在 `[RELY]` 中指定框架提供的斜堆和 PCB 字段，在 `[GUARANTEE]` 中列出调度接口，在 `[SPECIFICATION]` 中分别规定最小值选择、步长更新和回绕比较规则。生成的 `stride_sched_class` 绑定了五个回调。启动时输出 `sched class: stride_scheduler`，说明 `sched_init()` 已选用该调度类。

**`stride_enqueue`、`stride_pick_next` 与 `stride_dequeue`**

`stride_init()` 清空堆根、链表和计数。`stride_enqueue()` 将进程内嵌的 `lab6_run_pool` 节点插入斜堆，保留历史累计值，按 RR 的规则处理剩余时间片。队列中的同名字段保存堆根，插入或删除后都要用返回值更新它。

`stride_pick_next()` 在空堆时返回 `NULL`，否则取出堆根对应的 PCB。步长只在进程获选时累加一次。

```c
uint32_t priority = proc->lab6_priority;
uint32_t step = BIG_STRIDE / (priority == 0 ? 1 : priority);
proc->lab6_stride += step == 0 ? 1 : step;
```

优先级为零时按 1 计算，整数除法得到零时取最小步长 1。更新堆根的累计值后，框架立即调用 `stride_dequeue()`，移除该节点并合并两棵子堆。出队时重置节点、清空队列归属并减少计数。`stride_proc_tick()` 只消耗时间片和设置调度请求，避免每拍重复增加步长。

**`proc_stride_comp_f` 与 32 位回绕**

`libs/skew_heap.h` 只在比较器返回 `-1` 时判定第一个节点更小。因此比较器既要处理回绕，又要把结果归一化为 `-1`、`0` 或 `1`。

```c
int32_t diff = (int32_t)(p->lab6_stride - q->lab6_stride);
return (diff > 0) - (diff < 0);
```

例如，两个累计值依次为 `0xFFFFFFFE` 和回绕后的 `0x00000002`。前者减后者的 32 位结果是 `0xFFFFFFFC`，按有符号数解释为 −4，故前者先运行。直接比较无符号数会颠倒顺序。

这个判断要求两者实际累计值之差的绝对值小于 `2^31`。本实验取 `BIG_STRIDE = 0x7FFFFFFFU`，使单次步长最多为 `2^31 − 1`。该界限适用于下面讨论的固定就绪集合。长期睡眠后重新入队的进程可能保留过旧的累计值，当前实现没有额外校正。

**时间片数与优先级的关系**

设一组进程从相同累计值开始，持续就绪、优先级固定，每次都用完整个时间片。令进程 i 的步长为 `sᵢ`，获选次数为 `nᵢ`，最大步长为 `M`。为便于推导，先按未回绕的累计值计算。

- 初始时最大值与最小值之差为 0。假设某轮开始时最小值为 m，所有值均在 `[m, m + M]` 内。该轮只增加一个最小值，增量至多为 M，所以更新后所有值仍在这个区间内。因此任意两进程始终满足 `|nᵢ × sᵢ − nⱼ × sⱼ| ≤ M`。
- 各进程的累计增量为 `nᵢ × sᵢ`。运行足够长后，固定上界 M 相对于累计增量越来越小，因此 `nᵢ / nⱼ ≈ sⱼ / sᵢ`。
- 当优先级为正、整数取整误差可忽略时，步长约为 `BIG_STRIDE / 优先级`。于是 **获选次数之比近似等于优先级之比**。在等长时间片下，CPU 时间也近似按此比例分配。

若进程经常提前阻塞，获选一次可能只运行很短时间。此时仅靠次数不能推断实际 CPU 份额。

#### 实现迭代过程

##### 第一次迭代

- **首版结果**　接入 `stride_sched_class` 后，`priority` 的 2 秒测试输出 `1 2 2 3 3`。优先级越高的进程完成的计算量越大，但比例与预期的 `1 2 3 4 5` 有偏差。
- **原因分析**　子进程首次获选后才能调用 `lab6_setpriority()`，第一次累加步长时五个进程的优先级均为 1。2 秒只够约 40 个完整时间片，初次分配对结果影响较大。
- **补充验证**　保留原调度代码，仅将测试副本的 `MAX_TIME` 从 2,000 ms 调至 12,000 ms，观察长期分配比例。
- **边界检查**　让 `0xFFFFFFFE` 与回绕后的 `0x00000002` 同时入堆，前者先获选。优先级为 0 和 `0xFFFFFFFF` 时，步长分别为 `BIG_STRIDE` 和 1。删除最后一个节点后堆根为空，`proc_num` 为 0。

**最终结果：**

- ✅ 12 秒测试输出 `sched result: 1 2 3 4 5`，原测试程序保留 2 秒上限。
- ✅ `make grade` 中 Stride Scheduler 得分为 10/10。

---

### Challenge 1：FIFO、SJF 与调度性能对比

**负责人：** 2412195-邵毅

#### 功能描述

**需要实现/修改的函数：**

```c
static void queue_init(struct run_queue *rq);
static void queue_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void queue_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *fifo_pick_next(struct run_queue *rq);
static struct proc_struct *sjf_pick_next(struct run_queue *rq);
static void nonpreempt_tick(struct run_queue *rq, struct proc_struct *proc);

void sched_init(void);
void wakeup_proc(struct proc_struct *proc);
void schedule(void);
static bool is_job(struct proc_struct *proc);
static void record_switch(struct proc_struct *prev, struct proc_struct *next);
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);

static void compute(unsigned int units);
int main(void);
```

**功能说明：**

[extra_sched.c](../code/kern/schedule/extra_sched.c) 实现两种非抢占式策略。FIFO 选择最早入队的进程，SJF 选择预计计算量最小的进程。两者共用入队、出队和时钟处理函数。

测试时，`sched.c` 和 `proc.c` 负责记录运行时间并传递预计工作量，`user/schedbench.c` 创建测试进程。`make challenge1` 调用 `tools/schedbench.py`，依次运行 RR、FIFO 和 SJF 并统计结果。

#### 最终提示词

以下为实现 FIFO、SJF 和性能测试的最终提示词。

````text
[PROMPT]
**任务**：在 ucore 上增加非抢占式 FIFO 和 SJF，用同一批长短作业与 RR 比较。
**操作要求**：在项目中实际新建 kern/schedule/extra_sched.c 和 user/schedbench.c，
注明 //lab6 challenge1 2412195。在 kern/schedule/default_sched.h 声明新类，
同目录 sched.c 负责选择和计时。仅在基准测试构建中允许 kern/process/proc.c 的
do_fork 传递作业估计值。保留 RR、Stride 和原测试。
**输出要求**：给出可复现的构建命令、各组原始记录、指标对照表及适用场景。

[RELY]
struct sched_class、run_queue 的 run_list/proc_num、进程的 run_link/rq；
list_add_before、list_del_init、list_next、list_empty、le2proc、ticks；
fork、waitpid、lab6_setpriority、gettime_msec。Makefile 支持 DEFS 和 build-schedbench。

[GUARANTEE]
struct sched_class fifo_sched_class, sjf_sched_class;
static void queue_init(struct run_queue *rq);
static void queue_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void queue_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *fifo_pick_next(struct run_queue *rq);
static struct proc_struct *sjf_pick_next(struct run_queue *rq);
static void nonpreempt_tick(struct run_queue *rq, struct proc_struct *proc);
void sched_init(void);
void wakeup_proc(struct proc_struct *proc);
void schedule(void);
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);
int main(void);
两类共用队列维护和节拍接口。用编译开关选择策略，关闭扩展时保持原有构建行为。

[SPECIFICATION]
## queue_init / queue_enqueue / queue_dequeue
**Pre-Condition**: 沿用框架的临界区，进程至多属于一个队列。
**Post-Condition**: 初始化空表和零计数；就绪时尾插，出队后节点自环且 rq 为空。
同步维护计数，排除 idleproc，防止重复入队和错误删除。

## fifo_pick_next / sjf_pick_next / nonpreempt_tick
**Pre-Condition**: 链表按本次就绪顺序排列，估计值在选择前可用。
**Post-Condition**: 空队列返回 NULL，否则只选择、不摘链。
  **Case 1**: FIFO 取队首。SJF 取预计 CPU 用时最短者，估计相同按 FIFO 排序。
  **Case 2**: 时钟节拍不强制抢占，也不清除已有请求。主动让出、阻塞或退出后
  仍可调度，重新就绪的进程排到队尾。

## main / do_fork / sched_init
**Pre-Condition**: 三种策略分别干净构建，使用相同的作业到达顺序和计算量。
**Post-Condition**: 仅在测试模式下，父进程在 fork 前用 lab6_setpriority 登记
下一作业的估计工作量，do_fork 在首次唤醒前复制到子进程的 lab6_priority。
SJF 只读取事先给出的估计值。子进程执行固定计算量，父进程逐一回收并检查退出码。

## wakeup_proc / schedule
**Pre-Condition**: 测试模式已开启，仅统计本组计算型子进程。
**Post-Condition**: 按 PID 记录首次就绪 A、首次运行 S、退出 F 及累计运行时间 T。
统一用 ticks 计时，响应=S-A，周转=F-A，无阻塞时等待=F-A-T。仅进程改变才计一次切换。
**Requirements**: 至少测长作业先到、短作业先到、等长并列三组，工作量须足以跨越
多个时钟节拍。每组重复运行，列均值并分析长作业阻塞、短作业优先和饥饿风险。
关闭扩展后重新构建并运行 make grade，确认两种必做调度器均可通过。
````

#### 核心机制与实现理解

**`fifo_pick_next` 与 `sjf_pick_next`**

两种策略都将就绪进程插入队尾。FIFO 直接取队首，SJF 遍历链表，只在遇到严格更小的估计值时更新候选进程，因而等长作业保持先来先服务。两者从空队列取进程都返回 `NULL`。`nonpreempt_tick()` 不主动请求调度，进程在让出、阻塞或退出时交出 CPU。

**预计工作量的传递**

SJF 在第一次选择子进程时就需要知道它的预计计算量。如果等子进程开始执行后再设置，首次选择已经结束。因此 [schedbench.c](../code/user/schedbench.c) 让父进程在每次 `fork()` 前调用 `lab6_setpriority(work)`。仅在 `SCHED_BENCH` 构建中，`do_fork()` 才在首次唤醒前把该值复制给子进程。这里数值越小表示作业越短，与 Stride 中数值越大份额越高的含义不同。

**工作量与计时**

每单位工作量执行 2,000 万次固定循环。若按墙钟时间结束，排队越久的进程实际计算量越小，无法公平比较周转时间。父进程逐一调用 `waitpid()` 并核对退出码。内核只统计计算型子进程，按 PID 记录以下时刻和时长。

| 记录 | 采集位置 | 含义 |
|---|---|---|
| A | `wakeup_proc()` | 从 `PROC_UNINIT` 首次转为就绪的时刻 |
| S | `record_switch()` | 首次切入的时刻 |
| F | `record_switch()` | 成为僵尸进程后最后一次切出的时刻 |
| T | `record_switch()` | 各次切出时刻减去对应切入时刻的累计值 |

[统计脚本](../code/tools/schedbench.py) 计算响应时间 `S − A` 和周转时间 `F − A`。子进程计算期间不等待 I/O，因此等待时间为 `F − A − T`。只有 `next != current` 才记录切换，`switch-ins` 包含首次切入。

#### 实现迭代过程

本部分经历了 2 次迭代，第二次修正了交互终端下 QEMU 被暂停的问题。

##### 第一次迭代

- **首版结果**　FIFO、SJF 和统计脚本在非交互环境下运行通过。加入 Makefile 入口后，在终端执行 `make challenge1`，输出停在 `+ ld bin/kernel` 和 `Leaving directory` 之后。
- **问题定位**　检查进程状态发现，`make qemu` 和 QEMU 都处于停止状态。`timeout` 创建了独立的进程组，`-nographic` 模式下的 QEMU 仍尝试从控制终端读取输入，触发了终端作业控制。

##### 第二次迭代

- **修正**　在 `run_policy()` 中用 `subprocess.Popen` 启动测试，将标准输入重定向至 `subprocess.DEVNULL`，逐行读取输出并显示当前策略、批次和轮次。每种策略保留 90 秒超时限制。
- **验证**　在交互终端重新执行 `make challenge1`。脚本逐轮核对作业顺序、切入次数和时间记录，确认 RR 发生轮转，FIFO 和 SJF 的每个作业只切入一次。

**最终结果：**

- ✅ 三种策略、三组工作量各运行 3 轮，共取得 81 条作业记录。
- ✅ 关闭测试模式后，`make grade` 得分为 60/60。

---

## 五、测试与验证

以下命令在 `code/` 目录执行。切换调度策略前先清理目标文件，避免沿用上一次编译时的宏定义。

**测试截图：**

### 5.1 `make qemu` 运行观察

```bash
# RR
make clean
make qemu DEFS=-DSCHED_RR

# Stride
make clean
make qemu
```

[user/priority.c](../code/user/priority.c) 创建 5 个子进程，分别设置优先级 1～5，执行相同的计算循环。子进程每完成 4,000 次循环检查一次系统时钟，超过 `MAX_TIME` 就打印计数并退出。`time` 是该次检查时的系统时间，`acc` 是完成的循环次数。相同负载下，`acc` 可以近似反映各进程获得的 CPU 时间。

下表按 `child pid` 行记录 `acc / time`（ms）。Stride 的 2 秒数据来自下方截图，另外两列来自对照实验的运行日志。

| 优先级 | PID | RR，2 秒 | Stride，2 秒 | Stride，12 秒 |
|---:|---:|---:|---:|---:|
| 1 | 3 | 360000 / 2010 | 140000 / 2030 | 740000 / 12020 |
| 2 | 4 | 356000 / 2010 | 216000 / 2030 | 1412000 / 12010 |
| 3 | 5 | 352000 / 2020 | 288000 / 2030 | 2092000 / 12010 |
| 4 | 6 | 356000 / 2020 | 360000 / 2020 | 2808000 / 12020 |
| 5 | 7 | 352000 / 2030 | 420000 / 2010 | 3456000 / 12010 |

父进程用 `(status[i] * 2 / status[0] + 1) / 2` 计算 `sched result`。以优先级为 1 的进程为基准，比较原始计数与取整结果。

- **RR，2 秒。** 五个计数在 352000～360000 之间，输出 `1 1 1 1 1`。各进程完成的计算量接近，符合 RR 轮流分配相同时间片的预期。
- **Stride，2 秒。** 计数比约为 `1 : 1.54 : 2.06 : 2.57 : 3.00`，程序输出 `sched result: 1 2 2 3 3`。优先级为 2 和 3 的进程虽然都输出 2，实际相差 72000 次循环。
- **Stride，12 秒。** 计数比约为 `1 : 1.91 : 2.83 : 3.79 : 4.67`，取整后为 `1 2 3 4 5`。观察时间延长后，首次分配所占的比重减小，CPU 份额更接近优先级之比。

![默认 Stride 启动、priority 子进程计数及内存检查](image/make_qemu.png)

截图末尾的 `initproc exit.` 来自 `kern/process/proc.c:647`，发生在 `all user-mode processes have quit.` 和 `init check memory pass.` 之后。`init_main()` 完成回收检查后返回，`kernel_thread_entry` 随即调用 `do_exit()`，触发内核禁止 `initproc` 退出的保护分支。

### 5.2 `make grade` 评分测试

`make grade` 在临时副本中运行 `tools/inject.py`，将两项调度类测试放在 `sched_init()` 末尾。`tools/test_lab6.c` 用模拟队列直接调用 RR 和 Stride 的接口，因此一次评分可以同时检查两种策略。

| 评分项 | 主要检查内容 | 得分 |
|---|---|---:|
| RR Scheduler | 调度类、默认时间片、入队、选择、时间片耗尽与出队 | 10/10 |
| Stride Scheduler | 斜堆初始化、最小值选择、累计值更新、时间片与出队 | 10/10 |
| `priority` 用户程序 | 创建子进程、设置优先级、退出及回收，无用户态 panic | 30/30 |
| 内核启动检查 | 物理内存、页表、内核分配器、虚拟内存与时钟初始化 | 10/10 |
| **合计** | | **60/60** |

![make grade 评分截图，Total Score 60/60](image/make_grade.png)

评分脚本检查优先级设置和进程回收等输出，没有断言五个进程的计算量比例。长期份额需要由 `priority` 的运行数据单独验证。

### 5.3 `make challenge1` 性能对比

本节使用我们为 Challenge 1 自行设计的用户态测试用例（`user/schedbench.c`）及自动化测试脚本（`tools/schedbench.py`，已接入 `Makefile` 的 `challenge1` 目标）。执行 `make challenge1` 后，脚本在临时目录中分别构建 RR、FIFO 和 SJF。每种策略测试三组工作量，每组重复 3 轮，每轮 3 个作业。下表每行取 9 个作业的均值，时间单位为时钟节拍，每拍约 10 ms。工作量按创建顺序排列。

| 策略 | 工作量 | 响应时间 | 周转时间 | 等待时间 | 切入次数 |
|---|---|---:|---:|---:|---:|
| RR | (5, 3, 1) | 5.33 | 113.89 | 61.00 | 9.33 |
| RR | (1, 3, 5) | 5.44 | 110.33 | 57.11 | 9.22 |
| RR | (3, 3, 3) | 5.33 | 152.78 | 101.22 | 10.78 |
| FIFO | (5, 3, 1) | 67.67 | 114.78 | 67.67 | 1.00 |
| FIFO | (1, 3, 5) | 26.22 | 72.44 | 26.22 | 1.00 |
| FIFO | (3, 3, 3) | 47.89 | 94.89 | 47.89 | 1.00 |
| SJF | (5, 3, 1) | 26.22 | 72.67 | 26.22 | 1.00 |
| SJF | (1, 3, 5) | 26.00 | 72.67 | 26.00 | 1.00 |
| SJF | (3, 3, 3) | 48.00 | 95.00 | 48.00 | 1.00 |

![make challenge1 三种调度策略的实测均值](image/make_challenge1.png)

**长作业先到时，SJF 缩短了平均周转时间。** 在 `(5, 3, 1)` 组，采用 FIFO 时，后两个作业都要等待最长作业结束。SJF 先完成短作业，平均周转时间从 114.78 拍降到 72.67 拍，下降约 36.7%。短作业先到时，两者顺序相同，均值只相差 0.23 拍。

**等长作业能体现首次响应与完成时间的区别。** RR 的平均首次响应只需 5.33 拍，但三个进程轮流推进，直到接近整批结束才陆续完成，平均周转时间为 152.78 拍。FIFO 和 SJF 每个作业只切入一次，第一个作业可以连续运行到结束，平均周转时间约 95 拍。切入次数记录了调度频率，实验没有单独测量一次切换的耗时。

RR 适合需要及时响应的交互任务。FIFO 适合执行时间接近、希望减少切换的批处理。SJF 适合能提前估计工作量的批处理。本实验预先给出了准确的工作量，实际估计误差会改变选择顺序。如果短作业持续到达，长作业还可能长期得不到执行。

---

## 六、实验总结与收获

### 对操作系统的理解

- **运行中的进程也处于 `PROC_RUNNABLE` 状态。** 在 `priority` 中，五个子进程都可以运行，但当前占用 CPU 的子进程已从队列中移除。要判断一个进程是否正在运行，还需要看它是否为 `current`。
- **一次调度可能没有发生进程切换。** 当仅有一个可运行进程时，它的时间片耗尽后会重新入队并再次获选。统计切换次数时应检查 `next != current`。
- **响应快的作业未必先完成。** 在等长作业测试中，RR 让三个作业很快都获得了 CPU，FIFO 则让第一个作业连续运行到结束，平均周转时间更短。

#### 本实验重要知识点及对应 OS 原理

| 实验中的实现 | 对应 OS 原理 | 联系与差异 |
|---|---|---|
| `proc_list` 与运行队列 | 进程状态和就绪队列 | 进程控制块记录状态，运行队列只包含等待 CPU 的进程。ucore 用 `current` 区分同为 `PROC_RUNNABLE` 的就绪进程和运行进程 |
| `need_resched` 和 `trap()` | 时钟抢占与调度时机 | 时钟可提出调度请求，内核在规定位置处理。实验没有实现任意内核执行点上的抢占 |
| `sched_class` 和 `proc_run()` | 调度策略与上下文切换 | 策略选出候选进程。只有选中其他进程时，框架才调用 `proc_run()` 切换页表和寄存器上下文 |
| Stride 的累计值和步长 | 按权重分配 CPU | 本实现每次获选就累加步长。若进程提前让出 CPU，改用实际运行时长计算份额会更准确 |
| FIFO、SJF 与 RR 的测试 | 响应时间和周转时间 | 首次获得 CPU 与完成作业是两个时刻，优化其中一个指标未必改善另一个 |

#### OS 原理中重要但本实验没有对应的知识点

- **多核负载均衡**　多个 CPU 需要协调任务迁移，并考虑缓存亲和性和跨核唤醒成本。
- **实时调度**　固定优先级或按比例分配 CPU 都不能直接保证任务在截止期前完成，还需要分析执行时间和可调度性。
- **优先级反转**　高优先级进程等待低优先级进程持有的锁时，单纯提高调度权重无法解除阻塞，可能需要优先级继承。

### AI 协作开发的经验

- **先读调用方，再写提示词。** `schedule()` 在选中进程后会调用 `dequeue`，因此我们在 `[GUARANTEE]` 中列出接口，在 `[SPECIFICATION]` 中明确 `pick_next` 必须保留节点，避免同一节点被删除两次。
- **用具体数值说明边界条件。** Stride 的提示词给出 `0xFFFFFFFE` 和 `0x00000002` 的选择顺序。复核代码时还要检查斜堆对比较器返回值的要求，保证比较结果恰好是 `-1`、`0` 或 `1`。
- **把测试命令放到实际环境中运行。** Challenge 1 的脚本在非交互环境下能够完成，换到终端后 QEMU 却被暂停。通过检查子进程状态，我们将问题定位到标准输入和进程组，并在同一终端验证了修正结果。
