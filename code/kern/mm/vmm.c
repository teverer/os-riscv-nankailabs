#include <vmm.h>
#include <mapping.h>
#include <sync.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include <error.h>
#include <pmm.h>
#include <riscv.h>
#include <swap.h>
#include <kmalloc.h>
#include <file.h>
#include <vfs.h>
#include <inode.h>
#include <iobuf.h>
#include <unistd.h>

/*
  vmm design include two parts: mm_struct (mm) & vma_struct (vma)
  mm is the memory manager for the set of continuous virtual memory
  area which have the same PDT. vma is a continuous virtual memory area.
  There a linear link list for vma & a redblack link list for vma in mm.
---------------
  mm related functions:
   golbal functions
     struct mm_struct * mm_create(void)
     void mm_destroy(struct mm_struct *mm)
     int do_pgfault(struct mm_struct *mm, uint32_t error_code, uintptr_t addr)
--------------
  vma related functions:
   global functions
     struct vma_struct * vma_create (uintptr_t vm_start, uintptr_t vm_end,...)
     void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma)
     struct vma_struct * find_vma(struct mm_struct *mm, uintptr_t addr)
   local functions
     inline void check_vma_overlap(struct vma_struct *prev, struct vma_struct *next)
---------------
   check correctness functions
     void check_vmm(void);
     void check_vma_struct(void);
     void check_pgfault(void);
*/

static void check_vmm(void);
static void check_vma_struct(void);
static void check_pgfault(void);

// mm_create -  alloc a mm_struct & initialize it.
struct mm_struct *
mm_create(void)
{
    struct mm_struct *mm = kmalloc(sizeof(struct mm_struct));

    if (mm != NULL)
    {
        list_init(&(mm->mmap_list));
        mm->mmap_cache = NULL;
        mm->pgdir = NULL;
        mm->map_count = 0;

        if (swap_init_ok)
            swap_init_mm(mm);
        else
            mm->sm_priv = NULL;

        set_mm_count(mm, 0);
        sem_init(&(mm->mm_sem), 1);
    }
    return mm;
}

// vma_create - alloc a vma_struct & initialize it. (addr range: vm_start~vm_end)
struct vma_struct *
vma_create(uintptr_t vm_start, uintptr_t vm_end, uint32_t vm_flags)
{
    struct vma_struct *vma = kmalloc(sizeof(struct vma_struct));

    if (vma != NULL)
    {
        vma->vm_start = vm_start;
        vma->vm_end = vm_end;
        vma->vm_flags = vm_flags;
        vma->mapping = NULL;
        vma->vm_files = NULL;
        vma->vm_file = NULL; // 初始化文件映射指针
        vma->vm_pgoff = 0;   // 初始化页偏移
    }
    return vma;
}

// find_vma - find a vma  (vma->vm_start <= addr <= vma_vm_end)
struct vma_struct *
find_vma(struct mm_struct *mm, uintptr_t addr)
{
    struct vma_struct *vma = NULL;
    if (mm != NULL)
    {
        vma = mm->mmap_cache;
        if (!(vma != NULL && vma->vm_start <= addr && vma->vm_end > addr))
        {
            bool found = 0;
            list_entry_t *list = &(mm->mmap_list), *le = list;
            while ((le = list_next(le)) != list)
            {
                vma = le2vma(le, list_link);
                if (vma->vm_start <= addr && addr < vma->vm_end)
                {
                    found = 1;
                    break;
                }
            }
            if (!found)
            {
                vma = NULL;
            }
        }
        if (vma != NULL)
        {
            mm->mmap_cache = vma;
        }
    }
    return vma;
}

// check_vma_overlap - check if vma1 overlaps vma2 ?
static inline void
check_vma_overlap(struct vma_struct *prev, struct vma_struct *next)
{
    assert(prev->vm_start < prev->vm_end);
    assert(prev->vm_end <= next->vm_start);
    assert(next->vm_start < next->vm_end);
}

// insert_vma_struct -insert vma in mm's list link
void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma)
{
    assert(vma->vm_start < vma->vm_end);
    list_entry_t *list = &(mm->mmap_list);
    list_entry_t *le_prev = list, *le_next;

    list_entry_t *le = list;
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *mmap_prev = le2vma(le, list_link);
        if (mmap_prev->vm_start > vma->vm_start)
        {
            break;
        }
        le_prev = le;
    }

    le_next = list_next(le_prev);

    /* check overlap */
    if (le_prev != list)
    {
        check_vma_overlap(le2vma(le_prev, list_link), vma);
    }
    if (le_next != list)
    {
        check_vma_overlap(vma, le2vma(le_next, list_link));
    }

    vma->vm_mm = mm;
    list_add_after(le_prev, &(vma->list_link));

    mm->map_count++;
}

// lab9 function2 2412195. The descriptor lives inside its owner's file table.
static void
vma_attach_file(struct vma_struct *vma, struct file *file, int pgoff,
                struct files_struct *files)
{
    vma->vm_file = file;
    vma->vm_pgoff = pgoff;
    vma->vm_files = files;
    fopen_count_inc(file);
    if (files != NULL) files_count_inc(files);
}

static void
vma_destroy(struct vma_struct *vma)
{
    mapping_drop(vma);
    if (vma->vm_file != NULL) fd_array_release(vma->vm_file);
    if (vma->vm_files != NULL && files_count_dec(vma->vm_files) == 0)
        files_destroy(vma->vm_files);
    kfree(vma);
}

// mm_destroy - free mm and mm internal fields
void mm_destroy(struct mm_struct *mm)
{
    assert(mm_count(mm) == 0);

    list_entry_t *list = &(mm->mmap_list), *le;
    while ((le = list_next(list)) != list)
    {
        list_del(le);
        vma_destroy(le2vma(le, list_link)); // kfree vma
    }
    kfree(mm); // kfree mm
    mm = NULL;
}

int mm_map(struct mm_struct *mm, uintptr_t addr, size_t len, uint32_t vm_flags,
           struct vma_struct **vma_store)
{
    uintptr_t start = ROUNDDOWN(addr, PGSIZE), end = ROUNDUP(addr + len, PGSIZE);
    if (!USER_ACCESS(start, end))
    {
        return -E_INVAL;
    }

    assert(mm != NULL);

    int ret = -E_INVAL;

    struct vma_struct *vma;
    if ((vma = find_vma(mm, start)) != NULL && end > vma->vm_start)
    {
        goto out;
    }
    ret = -E_NO_MEM;

    if ((vma = vma_create(start, end, vm_flags)) == NULL)
    {
        goto out;
    }
    insert_vma_struct(mm, vma);
    if (vma_store != NULL)
    {
        *vma_store = vma;
    }
    ret = 0;

out:
    return ret;
}

// Lab9 Challenge 2 2412195. Both parent and child must fault on the
// next private write, including pages copied by an earlier COW fault.
static void protect_private(struct vma_struct *vma)
{
    pde_t *pgdir = vma->vm_mm->pgdir;
    for (uintptr_t va = vma->vm_start; va < vma->vm_end; ) {
        pte_t *pte = get_pte(pgdir, va, 0);
        if (pte == NULL) {
            va = ROUNDDOWN(va + PTSIZE, PTSIZE);
            continue;
        }
        if ((*pte & PTE_V) && (*pte & PTE_W)) {
            *pte = (*pte & ~PTE_W) | PTE_COW;
            tlb_invalidate(pgdir, va);
        }
        va += PGSIZE;
    }
}

//lab5 function3 2412352
int
dup_mmap(struct mm_struct *to, struct mm_struct *from)
{
    assert(to != NULL && from != NULL && to != from);
    int ret = -E_NO_MEM;
    list_entry_t *list = &(from->mmap_list), *le = list;
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma, *n_vma;
        vma = le2vma(le, list_link);
        // recreate this vma in 'to' with the same range and permissions
        if ((n_vma = vma_create(vma->vm_start, vma->vm_end, vma->vm_flags)) == NULL)
        {
            ret = -E_NO_MEM;
            goto failed;
        }
        if (vma->vm_file != NULL)
            vma_attach_file(n_vma, vma->vm_file, vma->vm_pgoff, vma->vm_files);
        mapping_clone(n_vma, vma);
        insert_vma_struct(to, n_vma);
        if ((vma->vm_flags & VM_PRIVATE) && (vma->vm_flags & VM_WRITE))
            protect_private(vma);
        bool share = (vma->vm_flags & (VM_SHARED | VM_PRIVATE)) != 0;
        if ((ret = copy_range(to->pgdir, from->pgdir, vma->vm_start,
                              vma->vm_end, share)) != 0)
        {
            goto failed;
        }
    }
    return 0;

failed:
    // roll back: first unmap all pages built in 'to', then free the
    // now-empty page tables, and finally release the inserted vmas
    list = &(to->mmap_list), le = list;
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        unmap_range(to->pgdir, vma->vm_start, vma->vm_end);
    }
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        exit_range(to->pgdir, vma->vm_start, vma->vm_end);
    }
    while ((le = list_next(list)) != list)
    {
        list_del(le);
        vma_destroy(le2vma(le, list_link));
    }
    to->mmap_cache = NULL;
    to->map_count = 0;
    return ret;
}






void exit_mmap(struct mm_struct *mm)
{
    assert(mm != NULL && mm_count(mm) == 0);
    pde_t *pgdir = mm->pgdir;
    list_entry_t *list = &(mm->mmap_list), *le = list;
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        if (mapping_flush(vma) != 0)
            cprintf("exit_mmap: writeback failed at %p\n", vma->vm_start);
        unmap_range(pgdir, vma->vm_start, vma->vm_end);
    }
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        exit_range(pgdir, vma->vm_start, vma->vm_end);
    }
}

bool copy_from_user(struct mm_struct *mm, void *dst, const void *src, size_t len, bool writable)
{
    if (!user_mem_check(mm, (uintptr_t)src, len, writable))
    {
        return 0;
    }
    memcpy(dst, src, len);
    return 1;
}

bool copy_to_user(struct mm_struct *mm, void *dst, const void *src, size_t len)
{
    if (!user_mem_check(mm, (uintptr_t)dst, len, 1))
    {
        return 0;
    }
    memcpy(dst, src, len);
    return 1;
}

// vmm_init - initialize virtual memory management
//          - now just call check_vmm to check correctness of vmm
void vmm_init(void)
{
    mapping_init();
    check_vmm();
}

// check_vmm - check correctness of vmm
static void
check_vmm(void)
{
    // size_t nr_free_pages_store = nr_free_pages();

    check_vma_struct();
    check_pgfault();

    cprintf("check_vmm() succeeded.\n");
}

static void
check_vma_struct(void)
{
    // size_t nr_free_pages_store = nr_free_pages();

    struct mm_struct *mm = mm_create();
    assert(mm != NULL);

    int step1 = 10, step2 = step1 * 10;

    int i;
    for (i = step1; i >= 1; i--)
    {
        struct vma_struct *vma = vma_create(i * 5, i * 5 + 2, 0);
        assert(vma != NULL);
        insert_vma_struct(mm, vma);
    }

    for (i = step1 + 1; i <= step2; i++)
    {
        struct vma_struct *vma = vma_create(i * 5, i * 5 + 2, 0);
        assert(vma != NULL);
        insert_vma_struct(mm, vma);
    }

    list_entry_t *le = list_next(&(mm->mmap_list));

    for (i = 1; i <= step2; i++)
    {
        assert(le != &(mm->mmap_list));
        struct vma_struct *mmap = le2vma(le, list_link);
        assert(mmap->vm_start == i * 5 && mmap->vm_end == i * 5 + 2);
        le = list_next(le);
    }

    for (i = 5; i <= 5 * step2; i += 5)
    {
        struct vma_struct *vma1 = find_vma(mm, i);
        assert(vma1 != NULL);
        struct vma_struct *vma2 = find_vma(mm, i + 1);
        assert(vma2 != NULL);
        struct vma_struct *vma3 = find_vma(mm, i + 2);
        assert(vma3 == NULL);
        struct vma_struct *vma4 = find_vma(mm, i + 3);
        assert(vma4 == NULL);
        struct vma_struct *vma5 = find_vma(mm, i + 4);
        assert(vma5 == NULL);

        assert(vma1->vm_start == i && vma1->vm_end == i + 2);
        assert(vma2->vm_start == i && vma2->vm_end == i + 2);
    }

    for (i = 4; i >= 0; i--)
    {
        struct vma_struct *vma_below_5 = find_vma(mm, i);
        if (vma_below_5 != NULL)
        {
            cprintf("vma_below_5: i %x, start %x, end %x\n", i, vma_below_5->vm_start, vma_below_5->vm_end);
        }
        assert(vma_below_5 == NULL);
    }

    mm_destroy(mm);

    cprintf("check_vma_struct() succeeded!\n");
}

struct mm_struct *check_mm_struct;

// check_pgfault - check correctness of pgfault handler
static void
check_pgfault(void)
{
    size_t nr_free_pages_store = nr_free_pages();

    check_mm_struct = mm_create();
    assert(check_mm_struct != NULL);

    struct mm_struct *mm = check_mm_struct;
    pde_t *pgdir = mm->pgdir = boot_pgdir_va;
    assert(pgdir[0] == 0);

    struct vma_struct *vma = vma_create(0, PTSIZE, VM_WRITE);
    assert(vma != NULL);

    insert_vma_struct(mm, vma);

    uintptr_t addr = 0x100;
    assert(find_vma(mm, addr) == vma);

    int i, sum = 0;

    for (i = 0; i < 100; i++)
    {
        *(char *)(addr + i) = i;
        sum += i;
    }
    for (i = 0; i < 100; i++)
    {
        sum -= *(char *)(addr + i);
    }

    assert(sum == 0);

    pde_t *pd1 = pgdir, *pd0 = page2kva(pde2page(pgdir[0]));
    page_remove(pgdir, ROUNDDOWN(addr, PGSIZE));
    free_page(pde2page(pd0[0]));
    free_page(pde2page(pd1[0]));
    pgdir[0] = 0;
    flush_tlb();

    mm->pgdir = NULL;
    mm_destroy(mm);
    check_mm_struct = NULL;

    assert(nr_free_pages_store == nr_free_pages());

    cprintf("check_pgfault() succeeded!\n");
}
// page fault number
volatile unsigned int pgfault_num = 0;

// /* do_pgfault - interrupt handler to process the page fault execption
//  * @mm         : the control struct for a set of vma using the same PDT
//  * @error_code : the error code recorded in trapframe->tf_err which is setted by x86 hardware
//  * @addr       : the addr which causes a memory access exception, (the contents of the CR2 register)
//  *
//  * CALL GRAPH: trap--> trap_dispatch-->pgfault_handler-->do_pgfault
//  * The processor provides ucore's do_pgfault function with two items of information to aid in diagnosing
//  * the exception and recovering from it.
//  *   (1) The contents of the CR2 register. The processor loads the CR2 register with the
//  *       32-bit linear address that generated the exception. The do_pgfault fun can
//  *       use this address to locate the corresponding page directory and page-table
//  *       entries.
//  *   (2) An error code on the kernel stack. The error code for a page fault has a format different from
//  *       that for other exceptions. The error code tells the exception handler three things:
//  *         -- The P flag   (bit 0) indicates whether the exception was due to a not-present page (0)
//  *            or to either an access rights violation or the use of a reserved bit (1).
//  *         -- The W/R flag (bit 1) indicates whether the memory access that caused the exception
//  *            was a read (0) or write (1).
//  *         -- The U/S flag (bit 2) indicates whether the processor was executing at user mode (1)
//  *            or supervisor mode (0) at the time of the exception.
//  */

int do_pgfault(struct mm_struct *mm, uint32_t error_code, uintptr_t addr)
{
    int ret = -E_INVAL;
    struct vma_struct *vma = find_vma(mm, addr);

    pgfault_num++;

    // 1. 地址合法性检查
    if (vma == NULL || vma->vm_start > addr)
    {
        cprintf("not valid addr %x, and can not find it in vma\n", addr);
        return -E_INVAL;
    }

    // RISC-V writable leaf entries must also be readable.
    uint32_t flags = vma->vm_flags, perm = PTE_U;
    if (flags & (VM_READ | VM_WRITE)) perm |= PTE_R;
    if (flags & VM_WRITE) perm |= PTE_W;
    if (flags & VM_EXEC) perm |= PTE_X;
    if ((error_code == CAUSE_STORE_PAGE_FAULT && !(perm & PTE_W)) ||
        (error_code == CAUSE_LOAD_PAGE_FAULT && !(perm & PTE_R)) ||
        (error_code == CAUSE_FETCH_PAGE_FAULT && !(perm & PTE_X)))
        return -E_INVAL;

    addr = ROUNDDOWN(addr, PGSIZE);
    pte_t *pte = get_pte(mm->pgdir, addr, 1);
    if (pte == NULL) return -E_NO_MEM;
    if (*pte & PTE_V) {
        if (error_code == CAUSE_STORE_PAGE_FAULT && (*pte & PTE_COW))
            return mapping_cow(vma, addr, perm);
        return -E_INVAL;
    }
    struct Page *page;
    if (*pte != 0) {
        if (!swap_init_ok) return -E_INVAL;
        if ((ret = swap_in(mm, addr, &page)) != 0) return ret;
        if ((ret = page_insert(mm->pgdir, page, addr, perm)) != 0) {
            free_page(page);
            return ret;
        }
        page->pra_vaddr = addr;
        return swap_map_swappable(mm, addr, page, 1);
    }

    if (vma->mapping != NULL) {
        ret = mapping_fault(vma, addr, perm);
        if (!ret && error_code == CAUSE_STORE_PAGE_FAULT && (*pte & PTE_COW))
            ret = mapping_cow(vma, addr, perm);
        return ret;
    }

    page = pgdir_alloc_page(mm->pgdir, addr, perm);
    if (page == NULL) return -E_NO_MEM;
    void *kva = page2kva(page);
    memset(kva, 0, PGSIZE);
    if (vma->vm_file != NULL) {
        // Read by inode: the fd may have been closed or inherited since mmap.
        off_t pos = (off_t)vma->vm_pgoff * PGSIZE + (addr - vma->vm_start);
        struct iobuf iob;
        iobuf_init(&iob, kva, PGSIZE, pos);
        if ((ret = vop_read(vma->vm_file->node, &iob)) != 0) {
            page_remove(mm->pgdir, addr);
            return ret;
        }
    }
    return 0;
}

bool user_mem_check(struct mm_struct *mm, uintptr_t addr, size_t len, bool write)
{
    if (mm != NULL)
    {
        if (!USER_ACCESS(addr, addr + len))
        {
            return 0;
        }
        struct vma_struct *vma;
        uintptr_t start = addr, end = addr + len;
        while (start < end)
        {
            if ((vma = find_vma(mm, start)) == NULL || start < vma->vm_start)
            {
                return 0;
            }
            if (!(vma->vm_flags & ((write) ? VM_WRITE : VM_READ)))
            {
                return 0;
            }
            if (write && (vma->vm_flags & VM_STACK))
            {
                if (start < vma->vm_start + PGSIZE)
                { // check stack start & size
                    return 0;
                }
            }
            start = vma->vm_end;
        }
        return 1;
    }
    return KERN_ACCESS(addr, addr + len);
}
bool copy_string(struct mm_struct *mm, char *dst, const char *src,
                 size_t maxn)
{
    size_t alen,
        part = ROUNDDOWN((uintptr_t)src + PGSIZE, PGSIZE) - (uintptr_t)src;
    while (1)
    {
        if (part > maxn)
        {
            part = maxn;
        }
        if (!user_mem_check(mm, (uintptr_t)src, part, 0))
        {
            return 0;
        }
        if ((alen = strnlen(src, part)) < part)
        {
            memcpy(dst, src, alen + 1);
            return 1;
        }
        if (part == maxn)
        {
            return 0;
        }
        memcpy(dst, src, part);
        dst += part, src += part, maxn -= part;
        part = PGSIZE;
    }
}

/*
 * find_free_area - 在VMA列表中查找足够大的空闲区域
 * @mm: 内存管理结构
 * @len: 需要的长度（已对齐到页）
 * @start_hint: 搜索起始地址提示
 *
 * 策略：First-Fit算法
 * 1. 从start_hint开始，在VMA之间的空隙中查找
 * 2. 如果找不到，从用户空间起始位置重新查找
 * 3. 返回找到的地址，失败返回0
 */

// lab9 function2 2412195
static bool
mapping_bounds(uintptr_t addr, size_t len, uintptr_t *start, uintptr_t *end)
{
    if (!len || addr < USERBASE || addr >= USERTOP || len > USERTOP - addr)
        return 0;
    *start = ROUNDDOWN(addr, PGSIZE);
    *end = ROUNDUP(addr + len, PGSIZE);
    return 1;
}

// Include both boundary gaps. Equal-size candidates keep the lower address.
static uintptr_t
best_fit_gap(struct mm_struct *mm, size_t size)
{
    uintptr_t left = USERBASE, best = 0;
    size_t min_gap = USERTOP;
    list_entry_t *head = &mm->mmap_list;
    for (list_entry_t *le = list_next(head); ; le = list_next(le)) {
        struct vma_struct *vma = le == head ? NULL : le2vma(le, list_link);
        uintptr_t right = vma == NULL ? USERTOP : vma->vm_start;
        if (right > USERTOP) right = USERTOP;
        if (right > left && right - left >= size && right - left < min_gap) {
            min_gap = right - left;
            best = left;
        }
        if (vma == NULL || vma->vm_end >= USERTOP) break;
        if (vma->vm_end > left) left = ROUNDUP(vma->vm_end, PGSIZE);
    }
    return best;
}

uintptr_t
do_mmap(struct mm_struct *mm, uintptr_t addr, size_t len, uint32_t vm_flags,
        struct file *file, off_t offset)
{
    if (mm == NULL || !len || len > USERTOP - USERBASE ||
        !(vm_flags & (VM_READ | VM_WRITE | VM_EXEC)) ||
        (vm_flags & ~(VM_READ | VM_WRITE | VM_EXEC | VM_SHARED | VM_PRIVATE)) ||
        ((vm_flags & VM_SHARED) && (vm_flags & VM_PRIVATE)))
        return -E_INVAL;
    if (file != NULL && (file->status != FD_OPENED || !file->readable ||
        ((vm_flags & VM_SHARED) && (vm_flags & VM_WRITE) && !file->writable) ||
        offset < 0 || offset % PGSIZE || offset / PGSIZE > 0x7fffffff))
        return -E_INVAL;

    uintptr_t start, end;
    if (addr == 0) {
        size_t size = ROUNDUP(len, PGSIZE);
        start = best_fit_gap(mm, size);
        if (start == 0) return -E_NO_MEM;
        end = start + size;
    } else {
        if (!mapping_bounds(addr, len, &start, &end)) return -E_INVAL;
        list_entry_t *head = &mm->mmap_list;
        for (list_entry_t *le = list_next(head); le != head; le = list_next(le)) {
            struct vma_struct *cur = le2vma(le, list_link);
            if (cur->vm_start >= end) break;
            if (cur->vm_end > start) return -E_INVAL;
        }
    }

    struct vma_struct *vma = vma_create(start, end, vm_flags);
    if (vma == NULL) return -E_NO_MEM;
    // Legacy kernel callers pass protection bits only.
    if ((vm_flags & VM_SHARED) || (file && (vm_flags & VM_PRIVATE))) {
        int ret = mapping_attach(vma, file ? file->node : NULL);
        if (ret) {
            kfree(vma);
            return ret;
        }
    }
    if (file != NULL)
        vma_attach_file(vma, file, offset / PGSIZE, current ? current->filesp : NULL);
    insert_vma_struct(mm, vma);
    return start;
}

// lab9 function3 2411353
int
do_munmap(struct mm_struct *mm, uintptr_t addr, size_t len)
{
    uintptr_t start, end;
    if (mm == NULL || !mapping_bounds(addr, len, &start, &end))
        return -E_INVAL;

    list_entry_t *head = &mm->mmap_list;
    for (list_entry_t *le = list_next(head); le != head; le = list_next(le)) {
        struct vma_struct *vma = le2vma(le, list_link);
        if (vma->vm_start < start) continue;
        if (vma->vm_start != start || vma->vm_end != end) return -E_INVAL;

        if (mm->pgdir != NULL) {
            int ret = mapping_flush(vma);
            if (ret) return ret;
            unmap_range(mm->pgdir, start, end);
            exit_range(mm->pgdir, start, end);
        }
        mm->mmap_cache = NULL;
        list_del(le);
        mm->map_count--;
        vma_destroy(vma);
        return 0;
    }
    return -E_INVAL;
}
