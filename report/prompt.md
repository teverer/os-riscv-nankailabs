# Lab5 Prompt 汇总

> 每个模块的提示词按四段式书写：`[PROMPT]` 给任务与修改范围，`[RELY]` 给最小可信上下文，`[GUARANTEE]` 给接口与硬约束，`[SPECIFICATION]` 给可验证的前置/后置/边界行为。模块二/三/四的最终版均为第二次迭代后的提示词，首版遗漏的约束见文末“提示词迭代说明”。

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
在 ucore lab5 上实现 Challenge 1 的 Copy-on-Write：新增 CLONE_COW fork 语义、
写保护缺页处理、失败回滚与 Dirty COW 模拟测试。
修改 mmu.h、pmm.c/h、vmm.c/h、proc.c、trap.c、syscall.c、libs/unistd.h、
user/libs 下 syscall/ulib 接口、user/cowtest.c 与 Makefile 的 test-cow 目标；
不修改既有评分脚本与其它模块的既有语义。

[RELY]
do_fork/copy_mm/dup_mmap/copy_range；get_pte/page_ref/page2kva/alloc_page；
PTE_SOFT=0x300 软件位；trapframe 的 cause/tval/epc；current->mm；
CLONE_COW 标志；user/cowtest.c 与 cow_selftest 自测入口。

[GUARANTEE]
PTE_COW 与 PTE_COW_WAS_W 独立于 PTE_W，清除写位不能被误判为“非 COW”。
COW fork：建立新 mm 与页表，复制 VMA，双方 PTE 指向同一物理页，引用计数加一，
清除 PTE_W/A/D 并置 PTE_COW；PTE_COW_WAS_W 记录父页原本可写。
do_pgfault：仅处理用户 STORE/FETCH 缺页；要求 VMA 可写且 PTE 带 COW 标记；
引用计数大于 1 时分配并复制私有页，否则只恢复写位；写回前必须重新读取 PTE，
若映射已变化则丢弃私有页并以保留的 COW intent 重试；非 COW 缺页返回 -E_INVAL；
不修改 epc，让故障指令重新执行。fork 失败时通过 PTE_COW_WAS_W 恢复父页表项。

[SPECIFICATION]
- 状态：共享只读（COW=1,W=0,ref>=2）→ 写缺页且 ref>1 → 私有可写
  （COW=0,W=1,ref=1，旧页 ref-1）；最后一个映射写缺页 → 直接恢复 W，不复制；
  非法/非 COW 缺页 → -E_INVAL 并打印 trapframe。
- Dirty COW：在识别 COW 之后、写回 PTE 之前注入“映射被丢弃”的竞态；
  BUG 模式使用过期页指针写回共享页，FIXED 模式检测 PTE 变化并重试。
- 验收：make 通过；make test-cow 的 12 个 [Test COW ...] 全部 PASS，
  cowtest pass.；make grade 仍为 130/130。
~~~

## 提示词迭代说明

- **模块一**：首版 `syscall` 用 `int num = tf->gpr.a0`，复核发现 64 位 `a0` 截断风险；第二版改为 `uint64_t` 无符号比较，并增加稀疏表空槽检查。
- **模块二**：首版未写明执行流切换约束，生成的 `kernel_execve` 在 `do_execve` 后普通返回，执行流仍停留在 S 态；第二版明确必须 `forkrets(current->tf)`，并要求 `load_icode` 设置 `status/epc/gpr.sp`、`do_wait` 使用 `WT_CHILD` 与唤醒后重扫。
- **模块三**：首版未区分内核线程与 `CLONE_VM`，`copy_mm` 对内核线程也会创建 mm；第二版补充三条路径，并要求 `copy_range` 直接写 PTE、正确设置新页引用计数。
- **模块四**：首版要求 `do_exit` 释放“全部资源”，生成的代码会释放自身内核栈与 PCB，造成 use-after-free；第二版明确这两项留给 `do_wait`，并补充 `mm_count_dec`、孤儿过继与时钟 `need_resched`。
- **Challenge 1**：首版未要求 fork 失败时恢复父页表项，也未要求写回前重新验证 PTE；第二版增加 `PTE_COW_WAS_W` 与父页回滚，`do_pgfault` 保存 COW `intent`、复制后重读 PTE，映射变化时丢弃私有页并重试，同时加入 Dirty COW 的 BUG/FIXED 注入测试。
