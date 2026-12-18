# Lab8 Prompt 汇总

## 一、功能模块一：进程文件表与地址空间【李行阳 2411353】

### 任务一：更新进程控制块初始化

~~~text
[PROMPT]
**任务**：在 kern/process/proc.c 的 lab8 function1-1 处填写 2411353。仅更新新建 PCB 的文件表指针。

[RELY]
proc_struct.filesp、kmalloc、proc_init 和 copy_files。分配器不保证内存清零。

[GUARANTEE]
static struct proc_struct *alloc_proc(void);

[SPECIFICATION]
**Pre-Condition**: 保留 Lab4～6 的全部字段初值和分配失败路径。
**Post-Condition**: 成功时 filesp 为 NULL，失败时不解引用空指针。
**Requirements**: 文件表由 idleproc 初始化或创建子进程时取得，禁止提前分配。
~~~

### 任务二：切换进程地址空间

~~~text
[PROMPT]
**任务**：在 kern/process/proc.c 的 lab8 function1-2 更新进程切换，标记 2411353。

[RELY]
local_intr_save、local_intr_restore、lsatp、flush_tlb、switch_to。pgdir 保存物理地址。

[GUARANTEE]
void proc_run(struct proc_struct *proc);

[SPECIFICATION]
**Pre-Condition**: 目标进程可运行，页表与内核栈有效。
**Case 1**: 当前进程再次获选时直接返回。
**Case 2**: 关中断后更新 current，加载目标页表、刷新 TLB，再切换上下文。
**Post-Condition**: 原执行流恢复后还原中断状态。用 fork 和 yield 检查切换。
~~~

### 任务三：复制文件表与错误回收

~~~text
[PROMPT]
**任务**：在 kern/process/proc.c 的 lab8 function1-3 接入文件表复制，学号 2411353。

[RELY]
copy_files、put_files、copy_mm、setup_kstack、put_kstack、copy_thread、set_links。

[GUARANTEE]
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);

[SPECIFICATION]
**Pre-Condition**: 父进程已有文件表，保留原进程数量检查。
**Post-Condition**: CLONE_FS 共享文件表，否则复制打开文件状态。成功时完成 PID、亲属关系和唤醒。
**Case 1**: copy_files 失败只回收内核栈和 PCB。
**Case 2**: 地址空间复制失败还需先 put_files，保留实际错误码。
**Requirements**: 不重写辅助函数。联调后在子进程中读父进程打开的文件。
~~~

## 二、功能模块二：SFS 文件读写【邵毅 2412195】

~~~text
[PROMPT]
在 kern/fs/sfs/sfs_inode.c 的 lab8 function2 写入完整定义并填写 2412195。
同时支持读和写，保留调用者的锁和 iobuf 更新。

[RELY]
SFS_BLKSIZE、SFS_MAX_FILE_SIZE、sfs_bmap_load_nolock、sfs_rbuf、sfs_wbuf、
sfs_rblock、sfs_wblock、sin->din 和 sin->dirty。逻辑块相邻不保证磁盘块相邻。

[GUARANTEE]
static int sfs_io_nolock(struct sfs_fs *sfs, struct sfs_inode *sin, void *buf,
                         off_t offset, size_t *alenp, bool write);

[SPECIFICATION]
**Pre-Condition**: 调用方已锁定 inode。输入长度来自 *alenp。
**Case 1**: 检查负偏移、零长度和大小上限，避免加法溢出。读取截止于 EOF。
**Case 2**: 每段先映射逻辑块。首尾非对齐段按块内偏移访问，中间整块按块访问。
**Case 3**: 映射或传输失败立即停止，返回错误码并保留已经完成的长度。
**Post-Condition**: 成功返回 0，所有路径写回实际长度。仅扩展写入更新大小及 dirty。
**Requirements**: 通过跨块写回、非对齐读、EOF 和文件大小测试，保留评分工具。
~~~

## 三、功能模块三：从 SFS 加载 ELF【王治中 2412352】

~~~text
[PROMPT]
按 lab8 function3 在 kern/process/proc.c 实现文件版 ELF 加载，署名 2412352。
核对 user/libs/initcode.S 的入口约定，同时处理首次启动和 Shell 子进程 exec。

[RELY]
load_icode_read、mm_create、setup_pgdir、mm_map、pgdir_alloc_page、page2kva、
lsatp、flush_tlb、trapframe、exit_mmap、put_pgdir 和 mm_destroy。

[GUARANTEE]
static int load_icode(int fd, int argc, char **kargv);
调用者负责关闭 fd、释放内核参数。失败返回负错误码。

[SPECIFICATION]
**Pre-Condition**: 旧地址空间已卸下，fd 可读，kargv 位于内核。
**Case 1**: 校验 ELF 头、程序头、地址区间及文件长度，只装载 PT_LOAD 段。
按标志建立 VMA 和 R/W/X/U 权限，处理页内起点。文件只读 p_filesz 字节，其余 BSS 清零。
**Case 2**: 在用户栈范围内准备参数、指针数组和终止空指针，按 RV64 对齐栈。
**Post-Condition**: 成功后安装新 mm、页表和用户陷阱帧，设置入口、栈、argc、argv 与特权位。
**Requirements**: 读失败、段非法、映射或分配失败均按取得顺序逆向回收。
执行 make qemu 进入 sh，运行 hello、exit、forktest、yield，再执行 make grade。
~~~

## 四、Challenge 1：UNIX 管道设计【李行阳 2411353】

~~~text
[PROMPT]
**任务**：为 2411353 的扩展练习设计 ucore 单向匿名管道。查阅 Linux 资料并注明来源。

[RELY]
Lab7 管程与条件变量、Lab8 文件表复制、文件读写和关闭路径。

[GUARANTEE]
提交报告中的 C 结构体、接口语义、同步设计和验证方案，无须新增系统调用实现。

[SPECIFICATION]
**Pre-Condition**: 创建时申请同一个缓冲区和一对可继承的文件描述符。
**Requirements**: 说明空读、满写、并发读写、原子短写、最后一个端点关闭和错误回滚。
**Post-Condition**: fork、dup 和 close 后引用保持一致，阻塞者不会因关闭丢失通知。
~~~

## 五、Challenge 2：UNIX 软链接和硬链接【王治中 2412352】

~~~text
[PROMPT]
结合 Linux 实现和 Lab8 的 VFS/SFS，给出软链接和硬链接的设计方案，负责人 2412352。

[RELY]
核对 sfs_disk_inode、sfs_disk_entry、SFS_TYPE_LINK、inode 引用和目录查找接口。
查阅 Linux 内核源码及手册，在报告对应段落注明来源。

[GUARANTEE]
给出具体的 C 结构体及 link、symlink、readlink、unlink 和路径解析接口的语义。
本题只交设计，区分已有字段与拟增加的接口。

[SPECIFICATION]
**Pre-Condition**: 检查源、目标目录、同名项、跨文件系统限制和链接计数上限。
**Case 1**: 硬链接共享 inode。区分删除名字、关闭文件和回收磁盘块的时机。
**Case 2**: 软链接保存路径，处理相对路径、悬空链接、循环和末级是否跟随。
**Post-Condition**: 同步目录项和引用计数。说明锁顺序、失败回滚及并发验证场景。
~~~
