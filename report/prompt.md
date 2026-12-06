# Lab5 Prompt 汇总

> 每个模块的提示词按四段式书写：`[PROMPT]` 给任务与修改范围，`[RELY]` 给最小可信上下文，`[GUARANTEE]` 给接口与硬约束，`[SPECIFICATION]` 给可验证的前置/后置/边界行为。模块二/三/四与 Challenge 1 的最终版均为第二次迭代后的提示词，首版遗漏的约束见文末“提示词迭代说明”。

## 一、功能模块一：用户态系统调用与 S/U 双向恢复【李行阳】

~~~text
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
~~~

## 二、功能模块二：创建并加载第一个用户进程【邵毅】

~~~text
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
~~~

## 三、功能模块三：复制用户进程【王治中】

~~~text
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
~~~

## 四、功能模块四：其余系统调用【邵毅】

~~~text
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
~~~

## 五、Challenge 1：Copy-on-Write（COW）【王治中】

~~~text
[PROMPT]
**任务**：在当前 ucore 项目中实现 Copy on Write（COW）：fork 时不逐页复制，而是将用户空间页置为只读、父子共享同一物理页；任一方写入触发 page fault 后，内核分配新页、复制内容并恢复可写，保证父子修改互不可见。同时模拟并修复 https://dirtycow.ninja/ 的 COW 竞态错误。

**操作要求**：在项目中修改实际文件，保留代码中现有 fork 的全量复制路径（do_fork/copy_mm/dup_mmap/copy_range 的原语义）；可新增 static 辅助函数、宏、测试钩子与开关，不改测试框架接口。有 bug / 已修复两种行为须能在同一构建中切换验证。

**输出要求**：直接进行文件操作，依据 [RELY]、[GUARANTEE]、[SPECIFICATION] 实现，不引入无关功能。

[RELY]
依赖 vmm/pmm 的页表与映射维护，以及 kern/trap/trapentry.S 中已扩展的 RESTORE_ALL 用户态返回。已有：COW 标记用 PTE_SOFT，状态位 PTE_V/W/R/U/A/D；缺页码 CAUSE_LOAD_PAGE_FAULT、CAUSE_STORE_PAGE_FAULT、CAUSE_FETCH_PAGE_FAULT，缺页地址 tf->tval，当前地址空间 current->mm/current->pgdir。可用：find_vma、get_pte、page_insert/page_remove、unmap_range、alloc_page/free_page、page2kva/pte2page、page_ref_inc/dec、tlb_invalidate、lock_mm/unlock_mm、local_intr_save/restore；trap.c 的 exception_handler 分发同步异常。

[GUARANTEE]
必须实现或修改：
```c
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);
int dup_mmap(struct mm_struct *to, struct mm_struct *from);
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share);
int do_pgfault(struct mm_struct *mm, uint32_t error_code, uintptr_t addr);
```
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
~~~

## 提示词迭代说明

- **模块一**：首版 `syscall` 用 `int num = tf->gpr.a0`，复核发现 64 位 `a0` 截断风险；第二版改为 `uint64_t` 无符号比较，并增加稀疏表空槽检查。
- **模块二**：首版未写明执行流切换约束，生成的 `kernel_execve` 在 `do_execve` 后普通返回，执行流仍停留在 S 态；第二版明确必须 `forkrets(current->tf)`，并要求 `load_icode` 设置 `status/epc/gpr.sp`、`do_wait` 使用 `WT_CHILD` 与唤醒后重扫。
- **模块三**：首版未区分内核线程与 `CLONE_VM`，`copy_mm` 对内核线程也会创建 mm；第二版补充三条路径，并要求 `copy_range` 直接写 PTE、正确设置新页引用计数。
- **模块四**：首版要求 `do_exit` 释放“全部资源”，生成的代码会释放自身内核栈与 PCB，造成 use-after-free；第二版明确这两项留给 `do_wait`，并补充 `mm_count_dec`、孤儿过继与时钟 `need_resched`。
- **Challenge 1**：首版未要求 fork 失败时恢复父页表项，也未要求写回前重新验证 PTE；第二版增加 `PTE_COW_WAS_W` 与父页回滚，`do_pgfault` 保存 COW `intent`、复制后重读 PTE，映射变化时丢弃私有页并重试，同时加入 Dirty COW 的 BUG/FIXED 注入测试。
