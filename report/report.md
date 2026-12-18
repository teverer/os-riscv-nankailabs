# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|---|---|
| **实验名称** | Lab 9：页面置换与虚拟内存映射 |
| **小组成员** | 2411353-李行阳、2412195-邵毅、2412352-王治中 |
| **完成日期** | 2026-12-18 |

### 小组分工

| 成员 | 负责的练习/模块 |
|---|---|
| 2411353-李行阳 | 模块三、文件系统与缺页路径联调 |
| 2412195-邵毅 | 模块二、用户态映射测试 |
| 2412352-王治中 | 模块一、Challenge 1 |

各成员负责对应模块及报告内容，李行阳负责统一整合。

---

## 一、实验目的

Lab 8 通过 `read` 显式读取文件。本次实验把文件区间映射到用户地址空间，使进程可以通过访存读取文件内容。

1. 理解页面访问标记和第二次机会机制，实现 Clock 页面置换。
2. 用 Best-Fit 选择虚拟地址，区分建立映射与缺页时分配物理页的过程。
3. 掌握完整解除映射时页表、文件引用与 VMA 的回收顺序。
4. 实现 LRU，在同一访问序列下比较三种算法的换出顺序。

---

## 二、实验环境

| 成员 | AI 编程工具 | 底层模型 | 负责范围 |
|---|---|---|---|
| 2411353-李行阳 | OpenAI Codex | GPT-6 | 模块三、文件系统与缺页路径联调 |
| 2412195-邵毅 | OpenAI Codex | GPT-6 | 模块二、用户态映射测试 |
| 2412352-王治中 | OpenAI Codex | GPT-6 | 模块一、Challenge 1 |

上表记录本次统一使用的开发环境。实验在 WSL 2 的 Ubuntu 24.04 LTS 中完成，使用 RISC-V GCC 11.5.0 和 GNU Make 4.3 编译，在 QEMU 4.1.1 的单核 RV64 `virt` 平台运行。

---

## 三、实验整体逻辑分析

### 3.1 本章节的逻辑主线

以读取 `/hello` 的 ELF 文件头为例。`mmap` 先登记映射起址、长度、权限和文件偏移。第一次读取 `p[0]` 时还没有有效页表项，CPU 触发缺页异常。内核查找 VMA，分配物理页，按文件偏移读入数据。返回用户态后，原来的读指令重新执行。

当可用页框耗尽时，置换管理器负责选页，`swap_out` 负责保存内容并释放页框。本实验用内核自检限制可用页框，单独验证这一过程。

### 3.2 功能的逐步实现

1. **选择换出页。** 对比 FIFO 队列顺序与 Clock 访问标记，检查换入页重新登记的过程。
2. **建立映射。** 在有序 VMA 链表中选址，保存权限和文件引用，按需调页。
3. **解除映射。** 先确认边界，再释放物理映射和 VMA，检查相邻地址仍能访问。
4. **比较算法。** 为 LRU 记录命中顺序，逐次核对被换出的页。

```text
mmap → sysfile_mmap → do_mmap → insert_vma_struct
首次访存 → pgfault_handler → do_pgfault → 分配页并清零 / 读取文件 / 换入
自检中页框不足 → swap_out → swap_out_victim → 保存页面 → 释放页框
munmap → sysfile_munmap → do_munmap → unmap_range → exit_range → vma_destroy
```

---

## 四、实验内容与实现

本章按练习顺序给出实现和验证过程。各任务使用的完整提示词收录在 [prompt.md](prompt.md)。

---

### 功能模块一：Clock 页面置换

**负责人：** 2412352-王治中

#### 模块功能描述

**需要实现/修改的函数：**

```c
static int _clock_init_mm(struct mm_struct *mm);
static int _clock_map_swappable(struct mm_struct *mm, uintptr_t addr,
                                struct Page *page, int swap_in);
static int _clock_swap_out_victim(struct mm_struct *mm,
                                 struct Page **ptr_page, int in_tick);
```

**功能说明：**

在 `kern/mm/swap_clock.c` 中维护各地址空间的可换出页。近期访问过的页面有一次保留机会，扫描从下一页继续。

#### 最终提示词

````text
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
````

#### 核心函数与实现理解

**初始化与登记。** `mm->sm_priv` 指向该地址空间内嵌的 `pra_head`。链表首项表示时钟指针。新页和换入页均从队尾加入，记录页对齐的 `pra_vaddr`，将 `visited` 置 1。`pra_owner` 防止同一个链表节点被重复登记到不同队列。

**选择换出页。** 每次先取下队首。有页表时检查有效位和物理页归属，跳过已经失效的映射。若 `PTE_A` 已置位，先把本次访问记入 `visited`，再清硬件访问位并刷新对应 TLB 项。接下来分两种情况。

- `visited == 1` 时清零并移到队尾，队首自然前移。
- `visited == 0` 时将该页交给 `swap_out`。返回前已摘链并解除归属。

以队列 `1、2、3` 和访问标记 `1、0、1` 为例，先把页 1 移到队尾，再选中页 2，下一次从页 3 开始。若全部为热页且没有新访问，扫描一圈后就能选中原队首。空队列返回错误，保留调用者原有的输出指针。

#### 实现迭代过程

##### 第一次迭代

- **实现**　评分用例直接设置 `Page.visited`，初始结构体缺少该字段。补齐访问标记和队列归属，移除与 FIFO 重名的全局队列，保留原有 FIFO 启动自检。
- **验证**　先编译置换相关文件，待映射模块完成后运行评分。再用两组独立的 `mm` 在同一虚拟地址登记不同物理页，检查换出结果。

**最终结果：**

- ✅ Clock 得分 40/40，空队列、第二次机会、全热回绕和重新换入检查通过。
- ✅ 专项测试中两个地址空间各自换出本队列的页。

---

### 功能模块二：虚拟内存映射

**负责人：** 2412195-邵毅

#### 模块功能描述

**需要实现/修改的函数：**

```c
uintptr_t do_mmap(struct mm_struct *mm, uintptr_t addr, size_t len,
                  uint32_t vm_flags, struct file *file, off_t offset);
```

**功能说明：**

在 `kern/mm/vmm.c` 中为匿名或文件映射创建 VMA。调用者指定地址时检查整个区间，地址为 0 时按 Best-Fit 自动选址。

#### 最终提示词

````text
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
````

#### 核心函数与实现理解

**范围检查。** 固定地址先检查 `len <= USERTOP - addr`，再将起点向下、原始终点向上对齐。以页内偏移 16、长度 4096 为例，末尾 16 字节位于下一页，因此需要两页。遍历有序链表，遇到 `cur->vm_start >= end` 即可停止，在此之前若 `cur->vm_end > start` 则发生重叠。

**自动选址。** `best_fit_gap` 从 `USERBASE` 开始，比较首个 VMA 之前、相邻 VMA 之间以及最后一个 VMA 到 `USERTOP` 的所有空隙。保留能放下请求的最小空隙，大小相同则选低地址。对于已排序的 n 个 VMA，遍历时间为 O(n)，额外空间为 O(1)。

**文件与缺页。** 校验完成后才调用 `vma_create`。匿名映射保留空文件指针。文件映射将字节偏移换算为 `vm_pgoff`，并持有文件及其所在文件表的引用。`insert_vma_struct` 负责插入和更新计数。首次缺页时先清零新页，文件映射按下式读取。

```c
off_t pos = (off_t)vma->vm_pgoff * PGSIZE + (addr - vma->vm_start);
```

这里的 `addr` 已经按页对齐。`vop_read` 通过 inode 与独立的 `iobuf` 读取，无需移动描述符的读写位置。`fork` 复制 VMA 时同步取得引用，因此即使父进程已经关闭描述符，子进程仍可首次访问文件页。

#### 实现迭代过程

##### 第一次迭代

- **实现**　将地址选择、VMA 登记和缺页处理分开，保留已有系统调用接口。检查文件映射在 `fork`、关闭描述符及进程退出时的引用。
- **验证**　先用内核测试核对最佳适配、跨区间重叠、非法偏移和延迟分配，再从 Shell 运行 `testmmap`，确认文件用例打印 `ELF header OK`。

**最终结果：**

- ✅ 映射得分 30/30，匿名、多页、文件和只读映射均通过。
- ✅ 关闭描述符再创建子进程，子进程仍读到了正确的 ELF 魔数。

---

### 功能模块三：取消映射

**负责人：** 2411353-李行阳

#### 模块功能描述

**需要实现/修改的函数：**

```c
int do_munmap(struct mm_struct *mm, uintptr_t addr, size_t len);
```

**功能说明：**

解除一个完整 VMA 的映射，保持页表、映射计数和文件引用一致。

#### 最终提示词

````text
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
````

#### 核心函数与实现理解

**先检查边界。** 复用 `mapping_bounds` 得到页对齐区间，沿链表查找起点匹配的 VMA，终点也相等才继续。仅覆盖前半段或跨到相邻 VMA 都会失败。查找过程不改 `mmap_cache`，失败时原映射仍然有效。

**再回收资源。** `unmap_range` 逐页解除映射并减少物理页引用，`exit_range` 回收空页表。一个上级目录可能同时覆盖多个 VMA，因此释放目录前要检查它的全部目录项。随后清空缓存、摘链、减少 `map_count`，最后由 `vma_destroy` 释放文件引用和 VMA。

**边界用例。** `mapedge` 在 `0x20000000` 建立两页映射，紧邻它和跨页表的位置各建一页。先尝试解除一页和三页，确认失败后原数据仍可读。再完整解除两页，分别检查其余两处保存的 22 和 33。

#### 实现迭代过程

##### 第一次迭代

- **实现**　先匹配完整区间，再回收页表。检查 `exit_range` 时发现原有判断只覆盖本次区间，补充了对整个上级目录的检查。
- **验证**　评分检查物理页引用、相邻 VMA、缓存和文件计数。另运行 `mapedge`，验证重复解除、跨页表保留及只读页写保护。

**最终结果：**

- ✅ 取消映射得分 30/30，错误请求未破坏原映射。
- ✅ 子进程写已驻留的只读页时以 `-E_INVAL` 退出，父进程成功回收。

---

### Challenge 1：LRU 页面置换

**负责人：** 2412352-王治中

#### 功能描述

**需要实现/修改的函数：**

```c
static int lru_sample(struct mm_struct *mm);
static int lru_victim(struct mm_struct *mm, struct Page **victim, int in_tick);
```

**功能说明：**

实现最近最少使用算法。在同样的四个页框中访问五个虚拟页，对比 FIFO、Clock 与 LRU。

#### 最终提示词

````text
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
````

#### 核心函数与实现理解

**记录命中。** `kern/mm/swap_lru.c` 沿用每个地址空间的置换队列，新页和换入页放在队尾。`lru_sample` 检查页表项的访问位，将访问过的页移至队尾，清除 `PTE_A` 并刷新 TLB。扫描以原队尾为界，避免重复处理刚移动的节点。需要换出时从队首取出最久未访问的页。

**采样粒度。** 预热按 1、2、3、4 的顺序依次写入，队列初始顺序与访问先后一致。后续每次访存后都通过 `tick_event` 采样，故命中也会改变队列。若只在周期性时钟中断时采样，两个时钟之间被访问的不同页面只有访问位，无法还原它们的先后顺序。本实现每次采样扫描 n 个驻留页，时间开销为 O(n)。

**实验方法。** `make challenge1` 在临时目录启用 `LAB9_CHALLENGE1`，复用内核的四页框自检环境。内核实际执行访存并校验读回数据，`tools/replacement.py` 从串口提取 `swap_out` 的地址和缺页计数，再按访问序列独立计算结果，逐项比较。普通构建保留 FIFO 启动自检，随后切换到 Clock。框架的交换区容量有限，压力测试限定在自检地址空间。

#### 实现迭代过程

##### 第一次迭代

- **实现**　先验证再次访问页 1 后应淘汰页 2，再在相同预热条件下对三种算法回放同一访问序列。
- **验证**　检查空队列、跨地址空间隔离、换出顺序、缺页次数和换入内容。专项测试后重新执行 `make grade`。

**最终结果：**

- ✅ 三种算法的实测换出序列均与独立计算一致，普通评分仍为 100/100。

---

## 五、测试与验证

以下命令均在 `code/` 下执行，截图来自本次终端运行。

### 5.1 `make qemu` 运行观察

依次执行 `make clean`、`make` 和 `make qemu`。进入 Shell 后运行 `testmmap` 和 `mapedge`。文件用例实际打开了 `/hello`，输出 `ELF header OK`。补充测试的三项检查全部通过。

![用户态映射及边界测试](image/make_qemu.png)

### 5.2 `make grade` 评分测试

| 测试项目 | 得分 |
|---|---:|
| Clock 页面置换 | 40/40 |
| 建立映射 | 30/30 |
| 取消映射 | 30/30 |
| **总分** | **100/100** |

![内核评分结果](image/make_grade.png)

### 5.3 `make challenge1` 置换对比

访问序列为 `1 2 3 4 1 2 5 2 1 3 4 5 1 2 1 2`，初次装入四页产生的四次缺页计入总数。

| 算法 | 依次换出的页 | 缺页次数 | 命中次数 |
|---|---|---:|---:|
| FIFO | 1、2、3 | 7 | 9 |
| Clock | 1、3、4、2、1、3 | 10 | 6 |
| LRU | 3、4、5、2、3 | 9 | 7 |

![同一访问序列下三种置换策略的实测结果](image/make_challenge1.png)

首次访问页 5 前，刚命中的页是 1 和 2。LRU 因此换出页 3，FIFO 和 Clock 都先换出页 1。随后再次访问页 2，使它在 Clock 中得到第二次机会。下一次缺页时，Clock 跳过页 2，换出马上要用的页 3。FIFO 恰好保留了接下来要用的页 3、4、5，因此本序列缺页最少。更换访问顺序后，三者的相对表现也可能改变。

---

## 六、实验总结与收获

### 对操作系统的理解

VMA 记录地址范围、权限和数据来源，页表记录当前哪些页已经驻留。建立映射只需先给出前者，首次访问再补全后者。置换保留地址区间和恢复页面的依据，取消映射则要同时撤销访问资格和相应资源。

#### 本实验重要知识点及对应 OS 原理

| 实验实现 | OS 原理 | 联系与差异 |
|---|---|---|
| Clock 与访问位 | 第二次机会 | 访问标记区分近期是否用过，不能表示精确时间 |
| Best-Fit | 可变分区分配 | 选择虚拟地址空隙，物理页在缺页时分配 |
| 文件映射 | 请求分页 | VMA 保存文件和页偏移，缺页时从 SFS 读取 |
| LRU | 时间局部性 | 逐次采集可以确定先后顺序，周期采样会丢失细节 |

#### OS 原理中重要但本实验没有对应的知识点

本次没有实现跨进程共享文件页、脏页写回和私有映射的写时复制，也没有支持只解除 VMA 的中间一段。

### AI 协作开发的经验

- 从实际测试反查接口，发现 `Page.visited` 在初始结构体中缺失，避免只补函数体导致编译失败。
- 核对用户程序的成功条件。`testmmap` 在文件缺失时也能继续执行，因此还要检查 ELF 魔数。
- 比较置换算法时同时记录缺页数和换出页，才能定位策略从哪次访问开始出现差异。
