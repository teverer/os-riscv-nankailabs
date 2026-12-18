# Lab7 Prompt 汇总

## 一、功能模块一：条件变量【李行阳 2411353】

~~~text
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
~~~

## 二、功能模块二：基于管程的哲学家就餐【邵毅 2412195】

~~~text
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
~~~

## 三、功能模块三：内核同步基础设施【王治中 2412352】

~~~text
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
~~~

## 四、Challenge 1：死锁与重入探测【王治中 2412352】

~~~text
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
~~~

## 五、Challenge 2：简化 RCU【李行阳 2411353】

~~~text
[PROMPT]
**任务**：参考 Linux RCU，在 Lab7 的单核 ucore 中实现读、复制、更新机制，标记 2411353。

[RELY]
内核线程、信号量、local_intr_save/restore、kmalloc 和 kfree。允许读线程被切换。

[GUARANTEE]
提供初始化、取得只读快照、结束读取和替换对象的接口，说明旧对象由谁回收。

[SPECIFICATION]
**Pre-Condition**: 写者先准备独立的新对象，发布后对象内容保持不变。
**Case 1**: 旧读者尚未结束时允许发布，新读者可立即取得新版本。
**Case 2**: 写者等待此前的读者全部退出，不应被新读者持续阻塞。串行化多个写者。
**Post-Condition**: 旧对象只在宽限期结束后释放一次。读者不持有写锁。
**Requirements**: 用 make challenge2 验证嵌套读取、跨调度读取、回收时机和连续更新。
~~~
