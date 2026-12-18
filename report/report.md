# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|---|---|
| **实验名称** | Lab 7：同步与互斥 |
| **小组成员** | 2411353-李行阳、2412195-邵毅、2412352-王治中 |
| **完成日期** | 2026-12-18 |

### 小组分工

| 成员 | 负责的练习/模块 |
|---|---|
| 2411353-李行阳 | 模块一、定时器与调度衔接 |
| 2412195-邵毅 | 模块二、并发测试 |
| 2412352-王治中 | 模块三、Challenge 1 |

各成员负责对应模块及报告内容，李行阳负责统一整合。

---

## 一、实验目的

Lab 6 解决了就绪进程如何轮流使用 CPU 的问题。本实验进一步考虑多个线程访问同一资源时，哪些线程必须等待，以及条件满足后由谁继续执行。

1. 理解信号量、等待队列与进程调度的关系，掌握阻塞与唤醒过程。
2. 用条件变量实现管程中的执行权交接，解决哲学家就餐问题。
3. 跟踪线程对互斥资源的申请，识别循环等待、重入和临界区冲突。

---

## 二、实验环境

| 成员 | AI 编程工具 | 底层模型 | 负责范围 |
|---|---|---|---|
| 2411353-李行阳 | OpenAI Codex | GPT-6 | 模块一、定时器与调度衔接 |
| 2412195-邵毅 | OpenAI Codex | GPT-6 | 模块二、并发测试 |
| 2412352-王治中 | OpenAI Codex | GPT-6 | 模块三、Challenge 1 |

上表记录本次统一使用的开发环境。实验在 WSL 2 的 Ubuntu 24.04 LTS 中完成，使用 RISC-V GCC 11.5.0 和 GNU Make 4.3 编译，在 QEMU 4.1.1 的单核 RV64 `virt` 平台运行。

---

## 三、实验整体逻辑分析

### 3.1 本章节的逻辑主线

哲学家即使获得 CPU，也可能因邻居正在进餐而无法取叉。此时线程要让出管程并阻塞，使邻居有机会放叉。邻居放叉后先检查条件，满足条件才通知对应线程。调度器负责让被唤醒的线程重新运行。

Lab 7 在 Lab 6 的时钟路径上增加了定时器队列。`run_timer_list()` 唤醒到期的睡眠线程，末尾再调用 `sched_class_proc_tick()`。中断处理程序只转交一次节拍，避免重复扣减时间片。

### 3.2 功能的逐步实现

1. **条件变量。** 先确定等待者、通知者和新进入管程的线程分别在哪个信号量上等待。
2. **哲学家就餐。** 将相邻状态检查和进餐资格的授予放在同一个管程中。
3. **同步基础设施。** 从 `down` 和 `up` 追踪线程如何离开和重新进入运行队列。
4. **死锁与重入探测。** 在互斥资源上记录持有者和等待者，检查等待关系是否成环。

```text
phi_take_forks_condvar(i) → phi_test_condvar(i)
  ├─ 两侧均空闲 → EATING → 离开管程
  └─ 邻居进餐中 → cond_wait → down → wait_current_set → schedule
邻居放叉 → phi_test_condvar(i) → EATING → cond_signal
  → up → wakeup_wait → wakeup_proc → 线程 i 入队
  → 通知者等待 next → 线程 i 获选 → 返回管程 → 交还执行权
```

---

## 四、实验内容与实现

本章按练习顺序给出实现和验证过程。各任务使用的完整提示词收录在 [prompt.md](prompt.md)。

---

### 功能模块一：条件变量

**负责人：** 2411353-李行阳

#### 模块功能描述

**需要实现/修改的函数：**

```c
void cond_wait(condvar_t *cv);
void cond_signal(condvar_t *cv);
```

**功能说明：**

在 `kern/sync/monitor.c` 中利用信号量实现 Hoare 管程。等待者因条件不满足而交出执行权，通知者在交接后暂停，保证管程内同一时刻只有一个线程继续执行。

#### 最终提示词

````text
[PROMPT]
**任务**：补齐 kern/sync/monitor.c 的 lab7 function1，学号 2411353。
**范围**：沿用 monitor_init 和 monitor_free，按 Hoare 管程语义实现等待与通知。
**输出**：说明线程何时交出和取回管程执行权，给出验证结果。

[RELY]
monitor.h 定义 condvar_t.sem、count、owner 和 monitor_t.mutex、next、next_count。
sem.c 的 down 在资源不可用时挂起线程，up 可以唤醒一个等待者。

[GUARANTEE]
void cond_wait(condvar_t *cv);
void cond_signal(condvar_t *cv);
调用者已持有管程。只修改上述两个函数，不改等待队列和调度器。

[SPECIFICATION]
## cond_wait
**Pre-Condition**: cv 和所属管程已初始化，当前线程需要等待条件成立。
**Post-Condition**: 等待期间计入 cv->count，先让已有通知者恢复，否则让出入口互斥权。
在条件信号量上阻塞，获通知后恢复管程执行权并撤销等待计数，不重复申请 mutex。
## cond_signal
**Case 1**: 没有等待者时直接返回，不积累通知。
**Case 2**: 有等待者时只交给一个线程执行，通知者计入 next_count 并等待交还。
**Requirements**: 禁止忙等。检查通知者恢复顺序、等待人数和空通知，联调后运行 make grade。
````

#### 核心函数与实现理解

**`cond_wait`**

`cv->count` 在让出管程前加一。若有通知者等待恢复，就先唤醒它，否则开放管程入口。线程随后在自己的条件信号量上阻塞。

```c
cv->count++;
up(mt->next_count ? &mt->next : &mt->mutex);
down(&cv->sem);
cv->count--;
```

被通知的线程已获得进入管程的资格。若此时再申请 `mutex`，通知者还在等待它交还执行权，双方就可能相互等待。

**`cond_signal`**

`count` 为零时直接返回，因此空通知不会留给未来的等待者。有人等待时，通知者增加 `next_count`，用 `up(&cv->sem)` 唤醒一人，再阻塞在 `next` 上。被唤醒者退出或再次等待时交还管程，通知者恢复后将 `next_count` 减一。

#### 实现迭代过程

##### 第一次迭代

- **首版结果**　按 `monitor.h` 规定的交接顺序实现两个函数，`monitor.o` 单独编译通过。
- **验证**　接入模块二后检查空通知、等待者人数和通知者恢复顺序。

**最终结果：**

- ✅ Condition Variable 通过，得分 50/50。

---

### 功能模块二：基于管程的哲学家就餐

**负责人：** 2412195-邵毅

#### 模块功能描述

**需要实现/修改的函数：**

```c
static void phi_test_condvar(int32_t i);
static void phi_take_forks_condvar(int32_t i);
static void phi_put_forks_condvar(int32_t i);
```

**功能说明：**

`kern/sync/check_sync.c` 为五位哲学家各分配一个条件变量。函数参数沿用测试回调定义的 `int32_t`。每位哲学家思考和进餐时都在管程外睡眠。

#### 最终提示词

````text
[PROMPT]
在 kern/sync/check_sync.c 的 lab7 function2 处填写 2412195。
实现五位哲学家的进餐协议，保留信号量版本、线程入口、打印和回收代码。

[RELY]
N、LEFT、RIGHT、state_condvar、mtp、THINKING、HUNGRY、EATING。
使用 down、up、cond_wait、cond_signal，回调参数用测试头文件中的 int32_t。

[GUARANTEE]
static void phi_test_condvar(int32_t i);
static void phi_take_forks_condvar(int32_t i);
static void phi_put_forks_condvar(int32_t i);

[SPECIFICATION]
## 取叉与放叉
**Pre-Condition**: 0 <= i < N，管程已初始化，每人对应一个条件变量。
**Case 1**: 只有饥饿者且左右都未进餐时才能转为 EATING，先修改状态再通知本人。
**Case 2**: 取叉时在管程内登记饥饿，不能进餐就阻塞。返回时已获得两把叉子。
**Case 3**: 放叉后恢复思考，对左右邻居分别重新判断，允许互不相邻的两人同时进餐。
**Post-Condition**: 出管程优先交还 next。思考、进餐和睡眠期间不得持有入口互斥权。
**Requirements**: 用 make qemu 核对每人完成四轮，再用 make grade 检查相邻互斥、
左右阻塞与唤醒，禁止轮询和修改测试。
````

#### 核心函数与实现理解

**`phi_test_condvar`** 只检查处于 `HUNGRY` 的哲学家。若左右均未进餐，先把本人状态改为 `EATING`，再通知本人。即使此时本人尚未等待，进餐资格也已由状态数组记录。

**`phi_take_forks_condvar`** 进入管程后登记饥饿并检查两侧状态。若条件不满足，`while` 循环通过 `cond_wait` 阻塞，恢复后再检查。两把叉子一次取得，避免每人持有一把叉子等待另一把。

**`phi_put_forks_condvar`** 将本人置为 `THINKING`，分别检查左右邻居。例如 0 号放叉后，4 号和 1 号可以同时进餐。若第一位邻居被唤醒，放叉者恢复管程执行权后再检查第二位邻居。

信号量版本用每人的 `s[i]` 保存许可，管程版本把资格记在 `state_condvar[i]` 中。两种方式都允许不相邻的哲学家并发进餐。有限轮次全部完成不能证明任意调度下绝无饥饿。

#### 实现迭代过程

##### 第一次迭代

- **首版结果**　保留框架中的线程创建、睡眠和回收代码，在取叉与放叉的两个出口优先唤醒 `next`。
- **验证**　检查左右邻居阻塞、放叉后两侧同时具备资格及并发运行时的相邻状态。

**最终结果：**

- ✅ 五人各完成四轮，Philosopher Monitor 得分 50/50。

---

### 功能模块三：内核同步基础设施

**负责人：** 2412352-王治中

#### 模块功能描述

**功能说明：**

结合 `sem.c`、`wait.c` 和 `sched.c`，分析线程 A 在资源不足时阻塞、线程 B 释放资源后 A 恢复的过程。

#### 最终提示词

````text
[PROMPT]
为 2412352 的理解题分析线程 A 在 down 中阻塞、B 执行 up 后 A 恢复的过程。

[RELY]
以 kern/sync/sem.c、wait.c、wait.h 和 kern/schedule/sched.c 的实际签名为准。

[GUARANTEE]
只写报告，按五个问题给出分析和纯文本调用链，保留框架代码。

[SPECIFICATION]
**Pre-Condition**: 信号量初值为 0，A 先请求，B 后释放。
**Requirements**: 区分资源计数和等待队列，说明 sem_init、try_down 和 down 的区别。
追踪 wait_queue_init、wait_current_set、wakeup_wait 和 wakeup_first 的关系。
比较 up 有、无等待者两条路径，指出关中断范围和恢复后对唤醒原因的检查。
**Post-Condition**: 说明睡眠、就绪、重新获选的状态变化以及真正切换 CPU 的位置。
````

#### 分析与设计

1. **信号量的作用。** `sem_init(&sem, 0)` 将可用资源数置零，用 `wait_queue_init` 建立空队列。`try_down` 在资源可用时减一并返回真，否则立即返回假。
2. **等待队列的作用。** 队列记录正在等这个信号量的线程。`wait_current_set` 在 A 的内核栈上初始化等待节点，将 A 置为 `PROC_SLEEPING`，登记 `WT_KSEM` 并入队。
3. **A 为什么阻塞。** `__down` 关中断后检查计数。若没有资源，就在同一临界区完成登记，恢复中断后调用 `schedule()`。A 已处于睡眠态，调度器跳过它。
4. **B 如何唤醒 A。** `__up` 在关中断保护下取队首。队列为空才增加计数，否则调用 `wakeup_wait(queue, wait, WT_KSEM, 1)`，摘除节点并写入唤醒原因，直接把资源交给等待者。`wakeup_first` 也能取队首并调用 `wakeup_wait`，本路径直接操作队首以便先核对等待原因。
5. **唤醒后为什么仍需调度。** `wakeup_proc` 将 A 改为 `PROC_RUNNABLE` 并入队。B 可以继续运行，直到调度器选中 A。A 从原先的 `schedule()` 返回，检查等待节点是否已摘除，核对 `wakeup_flags` 后从 `down` 返回。

#### 分析与复核过程

##### 第一次迭代

- **源码复核**　逐项比对等待节点的加入、删除和状态修改，按实际函数参数区分唤醒原因与是否摘链。

**最终结果：**

- ✅ 完成五项分析，保留原有信号量和等待队列实现。

---

### Challenge 1：简化的死锁与重入探测

**负责人：** 2412352-王治中

#### 功能描述

**需要实现/修改的函数：**

```c
void checked_init(checked_lock_t *lock, const char *name);
void checked_lock(checked_lock_t *lock);
void checked_unlock(checked_lock_t *lock);
void region_enter(checked_region_t *region);
void region_leave(checked_region_t *region);
```

**功能说明：**

`kern/sync/detect.c` 监测显式登记的独占锁和临界区。异常发生时输出类型、PID、资源和持有者，并调用 `kmonitor(NULL)`。普通构建关闭探测。

#### 最终提示词

````text
[PROMPT]
为 Lab7 增加可独立复现的死锁与临界区探测，扩展标记 2412352。
提供 make challenge1 和真实内核线程用例，保留常规构建与评分。

[RELY]
二值互斥资源、当前线程、信号量、单核关中断接口及 kmonitor。通知型信号量没有固定所有者。

[GUARANTEE]
为受监测资源提供初始化、申请、释放以及临界区进入和离开检查。
记录资源持有者与线程等待目标，检测到异常时打印类型、PID 和资源并进入内核监控器。

[SPECIFICATION]
**Pre-Condition**: 资源有唯一所有者，测试中线程退出前释放资源。
**Case 1**: 竞争但不存在等待环时允许阻塞，交接后更新持有者并清除等待关系。
**Case 2**: 两线程反序申请两把锁，在环闭合处报告涉及的线程和资源。
**Case 3**: 区分同线程重复申请与不同线程同时进入受保护区域。
**Requirements**: 维护记录时避免被抢占。正例必须完成并回收，异常用例分开启动，
验证监控器提示后退出 QEMU。限制测试时间，输出各用例结果并重跑 make grade。
````

#### 核心函数与实现理解

**循环等待。** 互斥锁记录 `owner`，`waiting[pid]` 记录线程申请的锁。申请时从当前线程出发，沿“等待的锁 → 持有者”逐步查找。遇到空闲锁或没有等待目标的线程就停止。若回到起点，说明在独占、持有并等待、不可抢占的前提下又出现循环等待。检查在真正阻塞前完成。

**所有权交接。** 在单核关中断保护下，释放者把锁的所有权预先转给队首线程，清除后者的等待记录，再执行 `up`。即使该线程尚未运行，其他申请者也能看到正确的持有者。

**重入与误入。** 同一线程重复取得非递归锁会触发 `reentry`。`region_enter` 额外检查临界区内已有的线程，可发现绕过加锁直接进入的 `overlap`。计数信号量和条件通知没有唯一持有者，不参与等待环判断。

#### 实现迭代过程

##### 第一次迭代

- **首版结果**　四个场景均触发预期行为，但监控器在无输入时连续打印 `K>`。
- **原因分析**　SBI 无字符时返回 −1，`getchar` 只在收到 0 时继续等待，负值导致 `readline` 提前返回。

##### 第二次迭代

- **修正**　在 `cons_getc` 中按控制台约定将负值转为 0。每个场景独立启动 QEMU，异常用例在检测到诊断和监控器提示后结束。
- **验证**　重新执行 `make challenge1`，核对四项结果和普通构建的评分。

**最终结果：**

- ✅ 正常竞争、循环等待、重复加锁及多线程误入均通过。

---

## 五、测试与验证

以下命令均在 `code/` 下执行，截图来自本次终端运行。

### 5.1 `make qemu` 运行观察

执行 `make clean`、`make` 后启动 QEMU。信号量版和管程版分别完成 20 次进餐。随后用户程序 `sleep` 连续睡眠 10 次，每次 100 拍，共用 10,000 ms。末尾 `initproc exit.` 来自 `init_main` 返回后的退出保护，发生在 `init check memory pass.` 之后。

![哲学家退出与 sleep 测试](image/make_qemu.png)

### 5.2 `make grade` 评分测试

`tools/inject.py` 在临时副本的 `check_sync` 开头注入两项测试，条件变量和管程就餐各得 50 分，总分 100/100。

![Lab7 评分](image/make_grade.png)

### 5.3 `make challenge1` 探测测试

| 场景 | 观测结果 |
|---|---|
| 正常竞争 | PID 2 等待 A，PID 1 释放后完成交接 |
| 循环等待 | PID 1 等待 B 的持有者 2，PID 2 又在等待 1 持有的 A |
| 重复申请 | PID 1 再次申请自己持有的 A |
| 同时进入 | PID 1 尚未离开 table，PID 2 尝试进入 |

后三项进入监控器。脚本核对异常类型和 `K>` 后终止对应虚拟机。

![探测测试](image/make_challenge1.png)

---

## 六、实验总结与收获

### 对操作系统的理解

互斥只能保证每次由一人在管程中修改状态。线程何时具备进餐资格，还要由共享状态和条件变量共同决定。

#### 本实验重要知识点及对应 OS 原理

| 实验实现 | OS 原理 | 联系与差异 |
|---|---|---|
| `down` 与 `up` | 阻塞式同步 | 有等待者时直接交接资源，避免其他线程抢走许可 |
| `cond_wait` 与 `cond_signal` | Hoare 管程 | 通知者暂停，新进入者排在通知者之后 |
| 等待关系检查 | 死锁检测 | 能检查登记过的独占资源，无法覆盖任意资源依赖 |

#### OS 原理中重要但本实验没有对应的知识点

- 多核环境需要在不同 CPU 间同步，关本核中断无法保护跨核共享状态。
- 优先级继承可以缓解持锁线程优先级过低造成的优先级反转。

### AI 协作开发的经验

- 提示词写清通知后谁继续执行，才能判断是否需要重新获取 `mutex`。
- 调试异常用例时，保留等待路径和控制台输出有助于区分真正的阻塞与监控器等待输入。
