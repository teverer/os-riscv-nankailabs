# Lab9 Prompt 汇总

## 一、功能模块一：Clock 页面置换【王治中 2412352】

~~~text
[PROMPT]
在 kern/mm/swap_clock.c 的 lab9 function1 实现 Clock，学号 2412352。
核对 Page 字段与已有 FIFO 的符号，保留框架的 swap_manager 接口和启动自检。

[RELY]
mm_struct、mm->sm_priv、Page.pra_page_link、pra_vaddr、visited、PTE_A。
按实际定义补齐缺少的访问标记。测试允许没有真实页表的独立置换队列。

[GUARANTEE]
static int _clock_init_mm(struct mm_struct *mm);
static int _clock_map_swappable(struct mm_struct *mm, uintptr_t addr, struct Page *page, int swap_in);
static int _clock_swap_out_victim(struct mm_struct *mm, struct Page **ptr_page, int in_tick);

[SPECIFICATION]
**Pre-Condition**: 每个 mm 拥有独立状态，页面只能出现在一条置换队列中。
**Case 1**: 新建或换入时登记页面地址和访问标记。禁止重复插入及跨 mm 误选。
**Case 2**: 近期访问过的页清除访问状态并获得第二次机会。扫描到尾部后回绕。
**Case 3**: 空队列返回失败，保留调用者原输出。不能选中已删除或失效的页。
**Post-Condition**: 选中页已摘链，后续扫描可继续前进，整圈全热时也能结束。
**Requirements**: 验证空队列、冷热混合、全热回绕和重新换入，保留 FIFO 测试。
~~~

## 二、功能模块二：虚拟内存映射【邵毅 2412195】

~~~text
[PROMPT]
在 kern/mm/vmm.c 的 lab9 function2 补齐 do_mmap，标记 2412195。
沿用映射系统调用和页表接口，检查匿名映射与文件映射的首次访问。

[RELY]
mmap_list 按地址排序，find_vma 只查包含点的 VMA。使用 USERBASE、USERTOP、
PGSIZE、vma_create、insert_vma_struct、fopen_count_inc 和现有缺页路径。

[GUARANTEE]
uintptr_t do_mmap(struct mm_struct *mm, uintptr_t addr, size_t len,
                  uint32_t vm_flags, struct file *file, off_t offset);

[SPECIFICATION]
**Pre-Condition**: 长度非零，权限位合法，文件偏移非负且页对齐。排除加法和取整溢出。
**Case 1**: 自动选址时遍历首部、中间和尾部空隙，用 Best-Fit 选择剩余最少的区间。
**Case 2**: 固定地址按原始首尾向外对齐，检查与每个已存在区间的交集。
**Post-Condition**: 成功返回起址，仅增加一个 VMA。匿名映射文件指针为空，
文件映射记录 vm_file 和按页计的 vm_pgoff，取得引用。缺页前不分配数据页。
**Requirements**: 失败返回负错误码且不改变计数或文件引用。验证最佳适配、跨区间重叠、
越界和偏移。运行 testmmap 并核对确实读到 /hello 的 ELF 魔数。
~~~

## 三、功能模块三：取消映射【李行阳 2411353】

~~~text
[PROMPT]
**任务**：完成 kern/mm/vmm.c 的 lab9 function3，学号 2411353。
**范围**：保留用户态接口和底层页表释放机制，按测试要求只接受完整区域。

[RELY]
find_vma、unmap_range、mmap_cache、map_count、list_del、kfree 和文件引用接口。
VMA 采用左闭右开区间，起点向下取整，原始终点向上取整。

[GUARANTEE]
int do_munmap(struct mm_struct *mm, uintptr_t addr, size_t len);

[SPECIFICATION]
**Pre-Condition**: mm 有效，范围在用户空间内，长度非零且地址不回绕。
**Case 1**: 找不到区域、仅匹配部分或跨越相邻 VMA 时失败，不改页表、链表和引用。
**Case 2**: 完整匹配时解除页映射，清除缓存、摘除节点、更新 map_count，
释放文件引用和 VMA 本身，保留相邻区间。
**Post-Condition**: 成功返回 0。确认文件映射和匿名映射均可解除，重复解除返回错误。
**Requirements**: 用 make grade 核对页引用与错误路径，运行用户态映射程序。
~~~

## 四、Challenge 1：LRU 页面置换【王治中 2412352】

~~~text
[PROMPT]
实现可接入 swap_manager 的 LRU，新增扩展标记 2412352。通过 make challenge1
在相同物理页数和访问序列下实测 FIFO、Clock 与 LRU。

[RELY]
现有 swap_out、swap_in、check_swap、PTE_A、PTE_V、pgfault_num 和可换出页链表。
准确的 LRU 需要命中次序，只记录缺页不足以决定最近使用者。

[GUARANTEE]
提供 LRU 管理器和记录页面访问的方法，在内核中运行可重复的访存序列。
常规评分不打开扩展，原有测试保持有效。

[SPECIFICATION]
**Pre-Condition**: 三种策略从相同初始驻留集出发。每次访存后记录访问顺序。
**Case 1**: 命中更新最近使用次序。新页和换入页登记为最近使用。
**Case 2**: 内存不足时淘汰最久未使用页并摘链，空队列返回失败。
**Post-Condition**: 输出每种策略的缺页数、换出顺序并检查数据正确性。
**Requirements**: 说明访问如何采集，区分准确记录和周期采样，分析算法代价和适用范围。
分别执行专项测试和普通 make grade，报告只使用实测数据。
~~~

## 五、Challenge 2：共享映射与写时复制【邵毅 2412195】

~~~text
[PROMPT]
扩展 Lab9 的 mmap、缺页、fork 和 munmap，完成共享文件页与私有写时复制，标记 2412195。

[RELY]
MAP_SHARED/MAP_PRIVATE 与 VM_READ/VM_WRITE 的数值重叠，先在系统调用层转换。
复用 VMA、inode、页偏移、PTE 软件位、page_insert、页引用和文件读写接口。

[GUARANTEE]
同一文件同一页的共享映射在不同进程中可见。私有写入不修改原文件。
保持原有 do_mmap 签名、最佳适配选址和完整 VMA 解除规则。

[SPECIFICATION]
**Pre-Condition**: 检查映射类型和描述符权限，私有可写映射允许只读文件。
**Case 1**: 共享页按文件和页号复用，解除映射或进程退出时写回脏数据，保留其他引用。
**Case 2**: 私有映射首次写入及 fork 后写入按需复制，刷新 TLB，不放宽只读保护。
**Post-Condition**: 回收页表、缓存和文件引用，失败时避免泄漏或破坏其他映射。
**Requirements**: 用 make challenge2 核对跨进程可见性、文件回读、偏移隔离、匿名共享、
私有写隔离和引用回收。重新运行 make grade、testmmap 和原有扩展测试。
~~~
