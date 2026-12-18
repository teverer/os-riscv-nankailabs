# Lab6 Prompt 汇总

## 一、功能模块一：调度器框架准备、代码更新与理解【李行阳 2411353】

### 任务一：更新进程控制块初始化

~~~text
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
~~~

### 任务二：更新时钟中断处理与框架分析

~~~text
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
~~~

## 二、功能模块二：Round Robin 调度算法【邵毅 2412195】

~~~text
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
~~~

## 三、功能模块三：Stride Scheduling 调度算法【王治中 2412352】

~~~text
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
~~~

## 四、Challenge 1：FIFO、SJF 与调度性能对比【邵毅 2412195】

~~~text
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
~~~
