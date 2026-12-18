# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|---|---|
| **实验名称** | Lab 8：文件系统 |
| **小组成员** | 2411353-李行阳、2412195-邵毅、2412352-王治中 |
| **完成日期** | 2026-12-18 |

### 小组分工

| 成员 | 负责的练习/模块 |
|---|---|
| 2411353-李行阳 | 模块一、Challenge 1 |
| 2412195-邵毅 | 模块二、SFS 读写测试 |
| 2412352-王治中 | 模块三、ELF 加载、Challenge 2 |

各成员负责对应模块及报告内容，李行阳负责统一整合。

---

## 一、实验目的

Lab 7 的用户程序直接嵌入内核镜像。Lab 8 将用户程序放在 SFS 中，内核按文件名打开可执行文件，读取 ELF 后才建立用户地址空间。

1. 理解进程文件表的复制、共享和释放，掌握页表切换与 TLB 刷新的时机。
2. 实现按字节访问 SFS 文件，处理磁盘块边界、文件尾和部分传输错误。
3. 从文件加载 ELF，建立用户栈并运行 Shell，分析如何在现有文件接口上设计匿名管道。
4. 设计软链接和硬链接，区分目录项、inode、路径字符串和打开文件引用。

---

## 二、实验环境

| 成员 | AI 编程工具 | 底层模型 | 负责范围 |
|---|---|---|---|
| 2411353-李行阳 | OpenAI Codex | GPT-6 | 模块一、Challenge 1 |
| 2412195-邵毅 | OpenAI Codex | GPT-6 | 模块二、SFS 读写测试 |
| 2412352-王治中 | OpenAI Codex | GPT-6 | 模块三、ELF 加载、Challenge 2 |

上表记录本次统一使用的开发环境。实验在 WSL 2 的 Ubuntu 24.04 LTS 中完成，使用 RISC-V GCC 11.5.0 和 GNU Make 4.3 编译，在 QEMU 4.1.1 的单核 RV64 `virt` 平台运行。

---

## 三、实验整体逻辑分析

### 3.1 本章节的逻辑主线

在 Shell 中执行 `hello` 时，父进程先 `fork`。子进程继承文件表和当前目录，随后执行 `exec`。内核读入程序段，构造新的用户现场。父进程睡眠等待，直到子进程退出并被回收后才再次显示提示符。

### 3.2 功能的逐步实现

1. **进程文件表。** 先使子进程能够通过文件描述符访问文件，并在调度时恢复正确的地址空间。
2. **SFS 读写。** 将文件偏移转换为逻辑块号与块内偏移，再由 SFS 完成磁盘块映射。
3. **程序加载。** 复用读文件路径读取 ELF 头、程序头和段内容，最后返回用户态。
4. **管道设计。** 将两个文件描述符关联到同一缓冲区，利用上一实验的管程协调读写。
5. **软硬链接设计。** 复用目录项与 inode，明确路径跟随、并发修改和删除规则。

```text
kern_init → proc_init → ide_init → fs_init → cpu_idle
  → init_main → vfs_set_bootfs → user_main → kernel_execve("sh")
  → do_execve → sysfile_open → load_icode
      → load_icode_read → sysfile_seek → sysfile_read
          → file_read → sfs_read → sfs_io → sfs_io_nolock
      → mm_map → pgdir_alloc_page → lsatp → 设置 trapframe
  → forkrets → __trapret → sret → _start → umain → sh
```

---

## 四、实验内容与实现

本章按练习顺序给出实现和验证过程。各任务使用的完整提示词收录在 [prompt.md](prompt.md)。

---

### 功能模块一：进程文件表与地址空间的必要更新

**负责人：** 2411353-李行阳

#### 模块功能描述

**需要实现/修改的函数：**

```c
static struct proc_struct *alloc_proc(void);
void proc_run(struct proc_struct *proc);
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);
```

**功能说明：**

在 `kern/process/proc.c` 中把进程文件表接入创建、切换和回收路径，保留原有父子关系、调度字段及地址空间管理。

#### 最终提示词

**任务一：更新进程控制块初始化**

````text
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
````

**任务二：切换进程地址空间**

````text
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
````

**任务三：复制文件表与错误回收**

````text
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
````

#### 核心函数与实现理解

**`alloc_proc`** 将 `filesp` 初始化为 `NULL`，因为 `kmalloc` 返回的区域可能残留旧指针。`idleproc` 没有父进程，由 `proc_init` 显式创建文件表并增加引用。其余进程通过 `copy_files` 取得文件表。

**`proc_run`** 在关中断保护下更新 `current`，调用 `lsatp(next->pgdir)` 和 `flush_tlb()` 后再切换内核上下文。文件操作从 `current->filesp` 找描述符，用户指针则由当前页表解释。若 TLB 保留旧映射，相同的缓冲区地址可能指向上一个进程的物理页。

**`do_fork`** 在内核栈建立后调用 `copy_files`。带 `CLONE_FS` 时共享同一文件表，否则创建新表并用 `dup_files` 复制打开项。`copy_files` 失败由辅助函数处理临时文件表。若随后 `copy_mm` 失败，则先调用 `put_files`，再释放内核栈和 PCB。进程正常退出时也通过 `put_files` 释放引用。

#### 实现迭代过程

##### 第一次迭代

- **首版结果**　三处更新后的 `proc.o` 编译通过。当时文件版 `load_icode` 尚未定义，先保留该练习位置。
- **验证**　整合后在 Shell 中运行 `forktest`、`yield`，并让子进程从父进程设置的文件偏移继续读取。

**最终结果：**

- ✅ 32 个子进程完成创建与回收，继承的描述符可用。

---

### 功能模块二：SFS 文件读写

**负责人：** 2412195-邵毅

#### 模块功能描述

**需要实现/修改的函数：**

```c
static int sfs_io_nolock(struct sfs_fs *sfs, struct sfs_inode *sin, void *buf,
                         off_t offset, size_t *alenp, bool write);
```

**功能说明：**

在 `kern/fs/sfs/sfs_inode.c` 中完成文件内容传输。上层 `sfs_io` 负责 inode 锁和 `iobuf` 位置，本函数返回错误码及实际传输长度。

#### 最终提示词

````text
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
````

#### 核心函数与实现理解

**块映射与传输。** 每次根据 `offset + done` 计算逻辑块号和块内偏移，先用 `sfs_bmap_load_nolock` 取得磁盘块号。读写两条路径对边界的计算相同，差别只有传输方向，因此可共用一个循环并按方向选择函数指针。

以从偏移 17 开始读到 8,265 字节的文件末尾为例，若一次提交完整请求，分段方式如下。

| 位置 | 长度 | 接口 |
|---|---:|---|
| 首块偏移 17 到块尾 | 4079 | `sfs_rbuf` |
| 中间完整块 | 4096 | `sfs_rblock` |
| 尾块 | 73 | `sfs_rbuf` |

上层 `sysfile_read` 还会按 4 KiB 缓冲区拆分请求，因此一次用户调用可能多次进入本函数。

**错误与文件大小。** 先判断偏移，再用上限减去偏移限制传输长度。读取最多到 EOF。每段成功后才累加 `done`，映射或传输失败时保留已传字节数。只有成功写入的末端超过原大小时才扩大文件并标记 `dirty`。

#### 实现迭代过程

##### 第一次迭代

- **首版结果**　SFS 读取路径可加载 Shell。自测使用 `O_CREAT` 新建文件时，在 `vfsfile.c` 触发 `vop_create` 断言。
- **原因分析**　框架的 SFS 目录未注册创建文件操作，测试在真正写入前就中止。

##### 第二次迭代

- **修正**　构建镜像时预置 `sfs-check`，测试以 `O_RDWR | O_TRUNC` 打开并写入，不依赖创建目录项。
- **验证**　`sfstest` 写入已知字节序列，从偏移 17 开始逐字节核对，再检查 EOF、零长度写入和文件大小。

**最终结果：**

- ✅ 8,265 字节文件读回正确，偏移 4,090 处的跨块读取在子进程中通过。

---

### 功能模块三：基于文件系统的用户程序加载与执行

**负责人：** 2412352-王治中

#### 模块功能描述

**需要实现/修改的函数：**

```c
static int load_icode(int fd, int argc, char **kargv);
```

**功能说明：**

`do_execve` 在旧地址空间仍有效时复制参数并打开程序，随后切回内核页表。`load_icode` 建立新地址空间，调用者在返回后关闭描述符并释放内核参数。

#### 最终提示词

````text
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
````

#### 核心函数与实现理解

**程序段装入。** 先检查 ELF 魔数、位数、字节序、机器类型以及程序头表的文件范围。逐个读取 `PT_LOAD` 段，拒绝 `p_filesz > p_memsz`、越过文件末尾或侵入用户栈的区间。按 R、W、X 建立 VMA 和页表权限，用户页设置 `PTE_U`。RISC-V 可写页还需设置读位。

对每个页面先清零，再读取页面与文件有效区间的交集。以 `sh` 为例，首个装载段从 `0x800020` 开始，入口为 `0x80002e`，首段的第一页保留 32 字节偏移。第二个装载段的 `p_filesz` 为 0，`p_memsz` 为 `0x3108`，整段按 BSS 处理。

**用户栈和返回现场。** 在 `[USTACKTOP − USTACKSIZE, USTACKTOP)` 建立可读写栈区，预先映射参数所在页面及下方四页。所有分配成功后安装新页表，刷新 TLB 和指令缓存，再写入栈中的参数。

```text
高地址 USTACKTOP
  参数字符串（各自以 NUL 结束）
  对齐填充
  argv[0] … argv[argc-1]，NULL  ← a1
  argc                         ← sp（16 字节对齐）
低地址
```

`_start` 直接调用 `umain`，因此还将 `argc` 写入 `a0`。`epc` 指向可执行段内的入口，清除 `SPP` 并设置 `SPIE`。首次启动经 `forkrets` 返回，普通 `exec` 经系统调用的陷入返回路径进入新程序。安装页表前若读取或映射失败，依次清理用户映射、页目录和 `mm`。

#### 实现迭代过程

##### 第一次迭代

- **首版结果**　QEMU 已打印 `user sh is running!!!` 和提示符，但键盘输入无法交给 Shell。
- **问题定位**　评分工具在临时副本中直接向标准输入提供命令，交互运行时还需要把控制台字符交给设备等待队列。

##### 第二次迭代

- **修正**　在时钟分支调用 `dev_stdin_write(cons_getc())`，让输入设备唤醒正在读字符的线程。
- **验证**　从实际终端执行 `hello`、`exit`、`forktest`、`yield` 和 `sfstest`，每次执行后均回到 Shell。

**最终结果：**

- ✅ 从 SFS 启动 Shell，用户程序正常执行和退出。

---

### Challenge 1：UNIX 管道机制设计

**负责人：** 2411353-李行阳

#### 功能描述

**功能说明：**

设计 `pipe(int fd[2])`，为调用进程分配一个读端和一个写端。两个端点引用同一个内核缓冲区。本题只提交设计方案。

#### 最终提示词

````text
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
````

#### 分析与设计

**数据结构**

参考 Linux 的 [pipe_inode_info](https://github.com/torvalds/linux/blob/master/include/linux/pipe_fs_i.h) 和 [管道读写实现](https://github.com/torvalds/linux/blob/master/fs/pipe.c)，在 ucore 中复用 Lab 7 的管程。两个条件变量分别表示可读和可写。

```c
struct pipe_buffer {
    monitor_t mt;
    size_t head, tail, used;
    unsigned readers, writers;
    unsigned active;
    unsigned char data[4096];
};
struct pipe_end {
    struct pipe_buffer *pipe;
    bool writable;
    unsigned refs;
};
```

**创建与继承。** `pipe` 先申请缓冲区、两个端点和两个文件表槽位，全部成功后才返回描述符。失败时逆序释放。文件项通过各自的 inode 访问端点。`fork` 复制文件项和 `dup` 增加端点引用，共享同一文件表时仅增加文件表引用。最后一个描述符释放端点时更新读写端数。

**读写与唤醒。** `read` 在管程内检查 `used`。空且仍有写端时等待可读条件，否则取走至多请求长度的数据，环形下标按容量取模，再通知写者。`write` 对不超过容量的短写等待足够空间，一次写完以免交错。更大的请求分段写入，每段完成后通知读者。多个写者等待的长度不同时，释放空间后逐一通知本轮等待者重新判断，避免只唤醒暂时无法写入的大请求。所有恢复执行的线程都要复查条件。

**关闭与回收。** 依据 [pipe(7)](https://man7.org/linux/man-pages/man7/pipe.7.html)，最后一个写端关闭后，读者先取完剩余数据，再得到 EOF。最后一个读端关闭时唤醒写者，ucore 可返回断管错误，已经部分写入时先报告已写长度。每次操作从取得端点到结束均计入 `active`，包括阻塞时间。两端均已关闭且 `active` 为零时才释放管程和缓冲区。

#### 分析与复核过程

##### 第一次迭代

- **设计复核**　分别推演空管道阻塞后关闭写端、满管道阻塞后关闭读端、父子进程关闭重复端点及两个写者并发短写的行为。

**最终结果：**

- ✅ 给出结构体、接口约定、互斥与资源回收方案。上述场景为设计推演。

---

### Challenge 2：UNIX 软链接与硬链接设计

**负责人：** 2412352-王治中

#### 功能描述

**功能说明：**

为同一份文件数据增加名字，或让一个名字保存通向另一文件的路径。设计需处理路径解析、删除、并发更新和最后一次引用释放。

#### 最终提示词

````text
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
````

#### 分析与设计

**数据结构。** `kern/fs/sfs/sfs.h` 已有 `sfs_disk_entry { ino, name }`、`sfs_disk_inode.nlinks` 和 `SFS_TYPE_LINK`。硬链接只新增目录项，两个名字指向同一 inode。软链接拥有独立 inode，用现有数据块保存目标路径，`size` 记录路径字节数。下面是拟增加的内存结构，磁盘布局沿用原有定义。

```c
struct link_walk {
    struct inode *dir;      // 持有当前目录的引用
    char *pending;          // 尚未解析的路径，长度受 FS_MAX_FPATH_LEN 限制
    unsigned followed;      // 整次查找已经跟随的软链接数
    bool follow_final;      // 是否跟随末级软链接
};

struct link_update {
    struct inode *parent;   // 目标父目录
    struct inode *target;   // 硬链接源或新建的软链接 inode
    uint32_t slot;          // 待更新的目录项位置
    uint16_t old_nlinks;    // 回滚用的原计数
    bool allocated;         // 此次操作是否新分配 inode
};
```

**接口语义。** `kern/fs/vfs/vfsfile.c` 中下列四个入口仍返回 `-E_UNIMP`。参考 Linux [fs/namei.c](https://github.com/torvalds/linux/blob/master/fs/namei.c) 的 `vfs_link` 与 `vfs_symlink`，由 VFS 完成路径解析和通用检查，再调用拟增加的 SFS 操作。

| 接口 | 操作与边界 |
|---|---|
| `vfs_link(old, new)` | 源按名字定位，末级软链接本身可被硬链接。拒绝目录、跨文件系统、目标重名和计数溢出。成功后新增目录项并将源 `nlinks` 加一，参见 [link(2)](https://man7.org/linux/man-pages/man2/link.2.html)。 |
| `vfs_symlink(target, path)` | 允许目标尚不存在。先写入路径内容并设置类型与长度，最后发布目录项。新 inode 的 `nlinks` 为 1。 |
| `vfs_readlink(path, iob)` | 不跟随末级链接，按缓冲区容量复制路径字节，不追加空字符。VFS 返回状态，由已传输字节数得到长度，参见 [readlink(2)](https://man7.org/linux/man-pages/man2/readlink.2.html)。 |
| `vfs_unlink(path)` | 不跟随末级链接。删除指定名字并将相应 inode 的 `nlinks` 减一。仍打开的文件可继续使用，最后一个引用释放后由 `sfs_reclaim` 回收无链接文件，参见 [unlink(2)](https://man7.org/linux/man-pages/man2/unlink.2.html)。 |

**路径解析。** 现有 `sfs_lookup` 只调用一次 `sfs_lookup_once`。拟在 VFS 中逐段解析路径，创建时解析到父目录。遇到需要跟随的链接，读取目标并拼接未解析的后缀。绝对路径从根目录重新开始，相对路径从链接所在目录开始。每次展开都检查长度，并按 Linux [路径解析规则](https://man7.org/linux/man-pages/man7/path_resolution.7.html) 将一次查找限制在 40 次跟随以内。悬空链接可用 `readlink` 查看，普通打开失败。

**同步与回滚。** 参考 [Linux 目录锁规则](https://docs.kernel.org/filesystems/directory-locking.html)，在本实验中拟用一个可睡眠的命名空间信号量串行化目录修改。先取得该信号量，再锁目标父目录和非目录目标 inode。路径遍历时保留引用，逐段释放目录锁，避免递归跟随软链接时再次获取同一把锁。查找者读取目录项时也持有该目录的锁，取得目标引用后再解锁。

在锁内重新检查源仍有效、目标不存在及 16 位链接计数上限。若写目录项失败，恢复原目录项和计数，释放新分配的软链接数据块及 inode。删除时也在同一临界区更新目录项和计数，按逆序解锁后再释放临时引用，避免回收路径重复加锁。运行期回滚不能保证掉电一致性，持久化还需日志等机制。

#### 分析与复核过程

##### 第一次迭代

- **设计**　核对现有磁盘结构和 VFS 占位接口，将路径展开状态与目录修改状态分开。
- **复核**　按两个名字共享同一 inode、相对软链接、并发创建及删除后继续读写四类场景逐步检查。

**最终结果：**

- ✅ 给出内存结构、接口语义、路径展开、锁顺序及失败回滚方案。本题按要求完成设计推演。

---

## 五、测试与验证

以下命令均在 `code/` 下执行，截图来自本次终端运行。

### 5.1 `make qemu` 运行观察

在 `make clean`、`make` 后执行 `make qemu`。挂载 `disk0` 后，PID 2 从 SFS 启动 `sh`。输入 `hello` 得到 `hello pass.`，输入 `exit` 后父进程回收子进程并输出 `exit pass.`。这里的 `exit` 是磁盘上的测试程序，执行完仍会显示 Shell 提示符。

![Shell 中执行 hello、exit 与 sfstest](image/make_qemu.png)

`sfstest` 的 `size=8265` 与写入长度一致，子进程跨块读取通过。另行运行 `forktest` 与 `yield`，前者打印编号 0～31 的子进程并通过，后者完成 5 次主动让出。

另在临时副本中让 `sfs_io_nolock` 写到第二块时返回错误。文件已有 17 字节，第一块还能写入 4096 − 17 = 4079 字节。实测 `write` 返回 4079，`fstat` 得到 4096，读回的 4096 字节逐一匹配。故障注入仅用于这次验证。

### 5.2 `make grade` 评分测试

| 项目 | 得分 |
|---|---:|
| 启动 sh 与进入用户态 | 20/20 |
| SFS 文件读取 | 25/25 |
| Shell 加载 hello | 15/15 |
| fork、wait 与文件表 | 20/20 |
| yield 与调度 | 10/10 |
| 内核异常检查 | 10/10 |
| **总分** | **100/100** |

![Lab8 评分](image/make_grade.png)

评分脚本在临时副本中检查 208 字节的 `canary` 并注入 Shell 命令。单独进行的交互测试还覆盖了控制台到标准输入的路径。

### 5.3 Challenge 2 设计验证

以下为接口实现后的预期行为，未作为已运行的内核测试计分。

| 操作 | 应观察到的结果 |
|---|---|
| 打开 A，建立硬链接 B，依次删除 A 和 B | `nlinks` 从 1 变为 2、1、0。已打开的描述符仍可读，关闭后才能回收 |
| 在 `/d` 创建指向 `a` 的链接 L，从其他目录打开 `/d/L` | 解析至 `/d/a`。删除目标后打开失败，`readlink` 仍返回 `a` |
| 建立互相指向的两个软链接 | 路径解析达到跟随上限后报错，不进入无限循环 |
| 两线程同时新建同名硬链接 | 仅一次成功，源计数只增加一次。目录写入失败时计数不变 |

---

## 六、实验总结与收获

### 对操作系统的理解

同一个文件偏移在 SFS 中决定磁盘块号和块内位置，在装载器中则决定某段内容应当放到用户页的什么位置。分清文件偏移和虚拟地址，才能正确处理未对齐的 ELF 段。

#### 本实验重要知识点及对应 OS 原理

| 实验实现 | OS 原理 | 联系与差异 |
|---|---|---|
| `copy_files` | 进程资源继承 | 共享文件表与复制打开项的引用范围不同 |
| `sfs_io_nolock` | 文件的字节流抽象 | 文件对外连续，底层逐块映射 |
| `load_icode` | 程序装载 | 本实验主动读入可加载段，页表权限来自 ELF 标志 |
| 软链接与硬链接设计 | 文件命名与生命周期 | 软链接解析路径，硬链接共享 inode，打开引用独立于名字数量 |

#### OS 原理中重要但本实验没有对应的知识点

- 日志文件系统在掉电后恢复多次元数据修改的一致性。
- 按需调页可以将程序段读取推迟到第一次访问时。

### AI 协作开发的经验

- 把用户入口汇编和 ELF 程序头同时作为提示词依据，才能核对参数寄存器和非对齐段的处理。
- 设计测试时要核对框架已经注册的操作。使用独立测试文件后，可以直接验证 SFS 写入和文件表继承。
