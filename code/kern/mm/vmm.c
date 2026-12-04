#include <vmm.h>
#include <sync.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include <error.h>
#include <pmm.h>
#include <riscv.h>
#include <kmalloc.h>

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

        mm->sm_priv = NULL;

        set_mm_count(mm, 0);
        lock_init(&(mm->mm_lock));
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

// mm_destroy - free mm and mm internal fields
void mm_destroy(struct mm_struct *mm)
{
    assert(mm_count(mm) == 0);

    list_entry_t *list = &(mm->mmap_list), *le;
    while ((le = list_next(list)) != list)
    {
        list_del(le);
        kfree(le2vma(le, list_link)); // kfree vma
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

//lab5 function3 2412352

// cow_undo_parent_range - undo the parent PTE changes made by a failed COW
// fork.  A child PTE that has PTE_COW_WAS_W tells us that this fork cleared
// PTE_W in the parent; restore exactly that bit and drop our COW mark.  If
// the parent was already COW (or was read-only for another reason) the
// child PTE has no such hint and the parent PTE is left untouched.
static void
cow_undo_parent_range(pde_t *from_pgdir, pde_t *to_pgdir,
                      uintptr_t start, uintptr_t end)
{
    for (uintptr_t addr = start; addr < end; addr += PGSIZE)
    {
        pte_t *cptep = get_pte(to_pgdir, addr, 0);
        if (cptep == NULL || !(*cptep & PTE_COW))
        {
            continue;
        }
        pte_t *pptep = get_pte(from_pgdir, addr, 0);
        if (pptep == NULL || !(*pptep & PTE_V) ||
            PTE_ADDR(*cptep) != PTE_ADDR(*pptep))
        {
            continue;
        }
        pte_t restored = *pptep & ~(PTE_COW | PTE_A | PTE_D);
        if (*cptep & PTE_COW_WAS_W)
        {
            restored |= PTE_W;
        }
        *pptep = restored;
        tlb_invalidate(from_pgdir, addr);
    }
}

// dup_mmap_internal - common implementation of dup_mmap and dup_mmap_cow.
// cow == false keeps the original full-copy fork semantics; cow == true
// asks copy_range() for SHARE_COW mappings instead.
static int
dup_mmap_internal(struct mm_struct *to, struct mm_struct *from, bool cow)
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
            goto failed;
        }
        insert_vma_struct(to, n_vma);
        // COW shares the pages read-only; a normal fork copies them
        if ((ret = copy_range(to->pgdir, from->pgdir, vma->vm_start,
                              vma->vm_end, cow ? SHARE_COW : 0)) != 0)
        {
            goto failed;
        }
    }
    return 0;

failed:
    if (cow)
    {
        // restore the parent mappings of all ranges built so far
        list = &(to->mmap_list), le = list;
        while ((le = list_next(le)) != list)
        {
            struct vma_struct *vma = le2vma(le, list_link);
            cow_undo_parent_range(from->pgdir, to->pgdir,
                                  vma->vm_start, vma->vm_end);
        }
    }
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
        kfree(le2vma(le, list_link));
    }
    to->mmap_cache = NULL;
    to->map_count = 0;
    return ret;
}

// dup_mmap - original fork path: duplicate the vma list and copy every page.
int
dup_mmap(struct mm_struct *to, struct mm_struct *from)
{
    return dup_mmap_internal(to, from, 0);
}

// dup_mmap_cow - COW fork path: duplicate the vma list but share every
// mapped page read-only with a COW mark on both sides.
int
dup_mmap_cow(struct mm_struct *to, struct mm_struct *from)
{
    return dup_mmap_internal(to, from, 1);
}




void exit_mmap(struct mm_struct *mm)
{
    assert(mm != NULL && mm_count(mm) == 0);
    pde_t *pgdir = mm->pgdir;
    list_entry_t *list = &(mm->mmap_list), *le = list;
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        unmap_range(pgdir, vma->vm_start, vma->vm_end);
    }
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        exit_range(pgdir, vma->vm_start, vma->vm_end);
    }
}

/* ------------------------------------------------------------------ */
/* Copy on Write fault handling and the deterministic Dirty COW hook.  */
/* ------------------------------------------------------------------ */

#ifndef COW_DIRTYCOW_HOOK
#define COW_DIRTYCOW_HOOK 1
#endif
#ifndef COW_RACE_FIX
#define COW_RACE_FIX 1
#endif
#define COW_FAULT_MAX_RETRY 8

int cow_inject_mode = COW_INJECT_OFF;
uintptr_t cow_inject_addr = 0; /* 0: any COW address */
int cow_inject_fired = 0;
int cow_fault_count = 0;

void
cow_inject_config(int mode, uintptr_t addr)
{
    bool intr_flag;
    local_intr_save(intr_flag);
    cow_inject_mode = mode;
    cow_inject_addr = addr;
    cow_inject_fired = 0;
    local_intr_restore(intr_flag);
}

#if COW_DIRTYCOW_HOOK
// cow_inject_hook - the test hook placed *after* a COW write has been
// recognised and *before* its new PTE is written back.  It models the
// MADV_DONTNEED side of Dirty COW: the mapping is dropped (here reduced to a
// read-only mapping of the original page) and the TLB is invalidated.  The
// same injection is used in both modes; only the fault handler's reaction
// differs.
static bool
cow_inject_hook(pde_t *pgdir, pte_t *ptep, uintptr_t addr)
{
    if (cow_inject_mode == COW_INJECT_OFF || cow_inject_fired)
    {
        return 0;
    }
    if (cow_inject_addr != 0 && cow_inject_addr != addr)
    {
        return 0;
    }
    if (ptep == NULL || !(*ptep & PTE_V))
    {
        return 0;
    }
    *ptep = (*ptep & ~(PTE_W | PTE_COW | PTE_COW_WAS_W | PTE_A | PTE_D)) | PTE_R;
    tlb_invalidate(pgdir, addr);
    cow_inject_fired = 1;
    return 1;
}
#else
static bool
cow_inject_hook(pde_t *pgdir, pte_t *ptep, uintptr_t addr)
{
    return 0;
}
#endif

// do_pgfault - handle a user write/fetch fault on a COW page.
//   * legal COW page, more than one mapping: allocate and copy a private
//     page, drop one reference from the old page, restore PTE_W;
//   * last mapping left: just drop the COW mark and restore PTE_W;
//   * anything else (non-COW, invalid vma/address, kernel fault): -E_INVAL.
// epc is deliberately not touched: the faulting instruction is re-executed.
int
do_pgfault(struct mm_struct *mm, uint32_t error_code, uintptr_t addr)
{
    if (mm == NULL || !USER_ACCESS(addr, addr + 1))
    {
        return -E_INVAL;
    }
    if (error_code != CAUSE_STORE_PAGE_FAULT &&
        error_code != CAUSE_FETCH_PAGE_FAULT)
    {
        return -E_INVAL;
    }

    bool intr_flag;
    local_intr_save(intr_flag);
    lock_mm(mm);

    int ret = -E_INVAL;
    // The COW decision is kept in a local variable.  It does not depend on
    // PTE_W (which is always clear here) and survives the race injection.
    pte_t intent = 0;

    for (int attempt = 0; attempt < COW_FAULT_MAX_RETRY; attempt++)
    {
        struct vma_struct *vma = find_vma(mm, addr);
        if (vma == NULL || !(vma->vm_flags & VM_WRITE))
        {
            break;
        }
        pte_t *ptep = get_pte(mm->pgdir, addr, 0);
        if (ptep == NULL || !(*ptep & PTE_V))
        {
            break;
        }
        pte_t cur = *ptep;
        if (cur & PTE_COW)
        {
            intent = cur;
        }
        else if (intent == 0 || PTE_ADDR(cur) != PTE_ADDR(intent))
        {
            // No COW mark and no preserved intent: never silently repair
            // an ordinary fault.
            break;
        }
        if (cur & PTE_W)
        {
            ret = 0;
            break;
        }

        cow_fault_count++;
        struct Page *src_page = pte2page(intent);
        // Keep R/X/U/G (and A), drop all software COW bits; make it writable.
        uint32_t final_perm = (intent & (PTE_R | PTE_X | PTE_U | PTE_G | PTE_A)) | PTE_W;
        struct Page *new_page = NULL;
        if (page_ref(src_page) > 1)
        {
            new_page = alloc_page();
            if (new_page == NULL)
            {
                ret = -E_NO_MEM;
                break;
            }
            memcpy(page2kva(new_page), page2kva(src_page), PGSIZE);
            set_page_ref(new_page, 1);
        }

        if (cow_inject_hook(mm->pgdir, ptep, addr))
        {
            if (cow_inject_mode == COW_INJECT_BUG)
            {
                // BUG: the handler keeps using the stale page pointer and
                // installs a writable mapping to the still-shared page.
                // The re-executed store therefore modifies the shared page.
                if (new_page != NULL)
                {
                    free_page(new_page);
                }
                *ptep = pte_create(page2ppn(src_page), final_perm);
                tlb_invalidate(mm->pgdir, addr);
                ret = 0;
                break;
            }
#if COW_RACE_FIX
            // FIXED: the mapping changed while we were copying.  Throw the
            // private copy away and retry using the preserved COW intent.
            if (new_page != NULL)
            {
                free_page(new_page);
            }
            continue;
#endif
        }

        // Re-read the PTE before writing back: the mapping must still be the
        // one we inspected.  A/D may have been set by hardware, ignore them.
        pte_t *check = get_pte(mm->pgdir, addr, 0);
        if (check == NULL ||
            (*check & ~(PTE_A | PTE_D)) != (cur & ~(PTE_A | PTE_D)))
        {
            if (new_page != NULL)
            {
                free_page(new_page);
            }
            continue;
        }
        if (new_page != NULL)
        {
            if (page_ref_dec(src_page) == 0)
            {
                free_page(src_page);
            }
            *check = pte_create(page2ppn(new_page), final_perm);
        }
        else
        {
            *check = pte_create(page2ppn(src_page), final_perm);
        }
        tlb_invalidate(mm->pgdir, addr);
        ret = 0;
        break;
    }

    unlock_mm(mm);
    local_intr_restore(intr_flag);
    return ret;
}

/* ----- kernel-side COW self test (selected by SYS_cowtest) ----- */
/* Only needed by the self test: exercise trap.c's page-fault dispatch. */
#include <proc.h>
#include <trap.h>
extern void exception_handler(struct trapframe *tf);

#define COW_TEST_VA (USERBASE + PGSIZE)

static struct mm_struct *
cow_test_new_mm(bool with_vma)
{
    struct mm_struct *mm = mm_create();
    if (mm == NULL)
    {
        return NULL;
    }
    struct Page *root = alloc_page();
    if (root == NULL)
    {
        mm_destroy(mm);
        return NULL;
    }
    mm->pgdir = page2kva(root);
    memset(mm->pgdir, 0, PGSIZE);
    if (with_vma &&
        mm_map(mm, COW_TEST_VA, PGSIZE, VM_READ | VM_WRITE, NULL) != 0)
    {
        free_page(root);
        mm_destroy(mm);
        return NULL;
    }
    return mm;
}

static void
cow_test_free_mm(struct mm_struct *mm)
{
    exit_mmap(mm);
    free_page(kva2page(mm->pgdir));
    mm_destroy(mm);
}

void
cow_selftest(void)
{
    // 1. COW fork sharing, reference count and write isolation
    struct mm_struct *parent = cow_test_new_mm(1);
    struct mm_struct *child = cow_test_new_mm(0);
    assert(parent != NULL && child != NULL);
    struct Page *shared = pgdir_alloc_page(parent->pgdir, COW_TEST_VA, PTE_USER);
    assert(shared != NULL);
    memset(page2kva(shared), 0, PGSIZE);
    *(char *)page2kva(shared) = 'A';
    assert(dup_mmap_cow(child, parent) == 0);

    pte_t *pptep = get_pte(parent->pgdir, COW_TEST_VA, 0);
    pte_t *cptep = get_pte(child->pgdir, COW_TEST_VA, 0);
    assert(pptep != NULL && cptep != NULL);
    assert((*pptep & PTE_COW) && !(*pptep & PTE_W));
    assert((*cptep & PTE_COW) && !(*cptep & PTE_W));
    assert(PTE_ADDR(*pptep) == PTE_ADDR(*cptep));
    assert(page_ref(shared) == 2);
    assert(*(char *)page2kva(pte2page(*cptep)) == 'A');
    cprintf("[Test COW Readonly Sharing] PASS\n");

    // Drive the real trap.c dispatch path and verify epc is not advanced:
    // the faulting store must be re-executed after COW fixup.
    struct trapframe fault_tf;
    memset(&fault_tf, 0, sizeof(fault_tf));
    fault_tf.cause = CAUSE_STORE_PAGE_FAULT;
    fault_tf.tval = COW_TEST_VA;
    fault_tf.epc = 0x12345678;
    struct mm_struct *saved_mm = current->mm;
    struct trapframe *saved_tf = current->tf;
    bool test_intr;
    local_intr_save(test_intr);
    current->mm = child;
    current->tf = &fault_tf;
    exception_handler(&fault_tf);
    current->mm = saved_mm;
    current->tf = saved_tf;
    local_intr_restore(test_intr);
    assert(fault_tf.epc == 0x12345678);
    cprintf("[Test COW Trap Dispatch] PASS\n");

    pptep = get_pte(parent->pgdir, COW_TEST_VA, 0);
    cptep = get_pte(child->pgdir, COW_TEST_VA, 0);
    assert(pptep != NULL && cptep != NULL);
    assert((*cptep & PTE_W) && !(*cptep & PTE_COW));
    assert(PTE_ADDR(*cptep) != PTE_ADDR(*pptep));
    assert(page_ref(shared) == 1);
    struct Page *private_page = pte2page(*cptep);
    assert(page_ref(private_page) == 1);
    *(char *)page2kva(private_page) = 'B';
    assert(*(char *)page2kva(shared) == 'A');
    cprintf("[Test COW Refcount] PASS\n");
    cprintf("[Test COW Write Isolation] PASS\n");

    // last mapping: no copy, only make it writable again
    assert(do_pgfault(parent, CAUSE_STORE_PAGE_FAULT, COW_TEST_VA) == 0);
    pptep = get_pte(parent->pgdir, COW_TEST_VA, 0);
    assert(pptep != NULL && (*pptep & PTE_W) && !(*pptep & PTE_COW));
    assert(PTE_ADDR(*pptep) == page2pa(shared));
    cprintf("[Test COW Last Mapping] PASS\n");
    cow_test_free_mm(parent);
    cow_test_free_mm(child);

    // 2. non-COW / illegal faults are not silently repaired
    struct mm_struct *mm = cow_test_new_mm(1);
    assert(mm != NULL);
    assert(pgdir_alloc_page(mm->pgdir, COW_TEST_VA, PTE_USER) != NULL);
    assert(do_pgfault(NULL, CAUSE_STORE_PAGE_FAULT, COW_TEST_VA) == -E_INVAL);
    assert(do_pgfault(mm, CAUSE_STORE_PAGE_FAULT, COW_TEST_VA) == -E_INVAL);
    assert(do_pgfault(mm, CAUSE_LOAD_PAGE_FAULT, COW_TEST_VA) == -E_INVAL);
    assert(do_pgfault(mm, CAUSE_STORE_PAGE_FAULT, USERBASE - 1) == -E_INVAL);
    cprintf("[Test COW Invalid Fault] PASS\n");
    cow_test_free_mm(mm);

    // 3. Dirty COW race: identical injection, buggy vs fixed handler
    int bug_shared = 0, fixed_shared = 0;
    for (int mode = COW_INJECT_BUG; mode <= COW_INJECT_FIXED; mode++)
    {
        parent = cow_test_new_mm(1);
        child = cow_test_new_mm(0);
        assert(parent != NULL && child != NULL);
        shared = pgdir_alloc_page(parent->pgdir, COW_TEST_VA, PTE_USER);
        assert(shared != NULL);
        memset(page2kva(shared), 0, PGSIZE);
        *(char *)page2kva(shared) = 'S';
        assert(dup_mmap_cow(child, parent) == 0);

        cow_inject_config(mode, COW_TEST_VA);
        assert(do_pgfault(child, CAUSE_STORE_PAGE_FAULT, COW_TEST_VA) == 0);
        assert(cow_inject_fired == 1);
        pptep = get_pte(parent->pgdir, COW_TEST_VA, 0);
        cptep = get_pte(child->pgdir, COW_TEST_VA, 0);
        assert(pptep != NULL && cptep != NULL);

        if (mode == COW_INJECT_BUG)
        {
            // The stale pointer writes into the page shared with the parent.
            assert(PTE_ADDR(*cptep) == PTE_ADDR(*pptep));
            assert(*cptep & PTE_W);
            *(char *)page2kva(pte2page(*cptep)) = 'X';
            bug_shared = *(char *)page2kva(shared);
            assert(bug_shared == 'X');
            cprintf("[Test COW DirtyCOW Bug] PASS\n");
        }
        else
        {
            // The fixed handler retried and installed a private page.
            assert(PTE_ADDR(*cptep) != PTE_ADDR(*pptep));
            assert((*cptep & PTE_W) && !(*cptep & PTE_COW));
            *(char *)page2kva(pte2page(*cptep)) = 'Y';
            fixed_shared = *(char *)page2kva(shared);
            assert(fixed_shared == 'S');
            cprintf("[Test COW DirtyCOW Fixed] PASS\n");
        }
        cow_inject_config(COW_INJECT_OFF, 0);
        cow_test_free_mm(parent);
        cow_test_free_mm(child);
    }
    cprintf("[Test COW DirtyCOW Difference] bug=%d fixed=%d PASS\n",
            bug_shared, fixed_shared);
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
    check_vmm();
}

// check_vmm - check correctness of vmm
static void
check_vmm(void)
{
    // size_t nr_free_pages_store = nr_free_pages();

    check_vma_struct();
    // check_pgfault();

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