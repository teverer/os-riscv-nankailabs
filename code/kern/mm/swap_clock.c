#include <defs.h>
#include <riscv.h>
#include <stdio.h>
#include <string.h>
#include <swap.h>
#include <swap_clock.h>
#include <list.h>

#include <error.h>
#include <mmu.h>

// lab9 function1: 2412352. The first entry is the clock hand.
static int
_clock_init_mm(struct mm_struct *mm)
{
    if (mm == NULL) return -E_INVAL;
    list_init(&mm->pra_head);
    mm->sm_priv = &mm->pra_head;
    return 0;
}

static int
_clock_map_swappable(struct mm_struct *mm, uintptr_t addr, struct Page *page, int swap_in)
{
    if (mm == NULL || mm->sm_priv == NULL || page == NULL || page->pra_owner != NULL)
        return -E_INVAL;
    page->pra_owner = mm;
    page->pra_vaddr = ROUNDDOWN(addr, PGSIZE);
    page->visited = 1;
    list_add_before(mm->sm_priv, &page->pra_page_link);
    return 0;
}

static int
_clock_swap_out_victim(struct mm_struct *mm, struct Page **ptr_page, int in_tick)
{
    if (mm == NULL || mm->sm_priv == NULL || ptr_page == NULL || in_tick)
        return -E_INVAL;
    list_entry_t *head = mm->sm_priv;
    while (!list_empty(head)) {
        list_entry_t *link = list_next(head);
        struct Page *page = le2page(link, pra_page_link);
        list_del_init(link);
        page->pra_owner = NULL;
        // Standalone replacement tests have no page table.
        if (mm->pgdir != NULL) {
            pte_t *pte = get_pte(mm->pgdir, page->pra_vaddr, 0);
            if (pte == NULL || !(*pte & PTE_V) || pte2page(*pte) != page)
                continue;
            if (*pte & PTE_A) {
                page->visited = 1;
                *pte &= ~PTE_A;
                tlb_invalidate(mm->pgdir, page->pra_vaddr);
            }
        }
        if (!page->visited) {
            *ptr_page = page;
            return 0;
        }
        page->visited = 0;
        page->pra_owner = mm;
        list_add_before(head, link);
    }
    return -E_INVAL;
}

static int
_clock_check_swap(void) {
#ifdef ucore_test
    int score = 0, totalscore = 5;
    cprintf("%d\n", &score);
    ++ score; cprintf("grading %d/%d points", score, totalscore);
    *(unsigned char *)0x3000 = 0x0c;
    assert(pgfault_num==4);
    *(unsigned char *)0x1000 = 0x0a;
    assert(pgfault_num==4);
    *(unsigned char *)0x4000 = 0x0d;
    assert(pgfault_num==4);
    *(unsigned char *)0x2000 = 0x0b;
    ++ score; cprintf("grading %d/%d points", score, totalscore);
    assert(pgfault_num==4);
    *(unsigned char *)0x5000 = 0x0e;
    assert(pgfault_num==5);
    *(unsigned char *)0x2000 = 0x0b;
    assert(pgfault_num==5);
    ++ score; cprintf("grading %d/%d points", score, totalscore);
    *(unsigned char *)0x1000 = 0x0a;
    assert(pgfault_num==5);
    *(unsigned char *)0x2000 = 0x0b;
    assert(pgfault_num==5);
    *(unsigned char *)0x3000 = 0x0c;
    assert(pgfault_num==5);
    ++ score; cprintf("grading %d/%d points", score, totalscore);
    *(unsigned char *)0x4000 = 0x0d;
    assert(pgfault_num==5);
    *(unsigned char *)0x5000 = 0x0e;
    assert(pgfault_num==5);
    assert(*(unsigned char *)0x1000 == 0x0a);
    *(unsigned char *)0x1000 = 0x0a;
    assert(pgfault_num==6);
    ++ score; cprintf("grading %d/%d points", score, totalscore);
#else 
    *(unsigned char *)0x3000 = 0x0c;
    assert(pgfault_num==4);
    *(unsigned char *)0x1000 = 0x0a;
    assert(pgfault_num==4);
    *(unsigned char *)0x4000 = 0x0d;
    assert(pgfault_num==4);
    *(unsigned char *)0x2000 = 0x0b;
    assert(pgfault_num==4);
    *(unsigned char *)0x5000 = 0x0e;
    assert(pgfault_num==5);
    *(unsigned char *)0x2000 = 0x0b;
    assert(pgfault_num==5);
    *(unsigned char *)0x1000 = 0x0a;
    assert(pgfault_num==5);
    *(unsigned char *)0x2000 = 0x0b;
    assert(pgfault_num==5);
    *(unsigned char *)0x3000 = 0x0c;
    assert(pgfault_num==5);
    *(unsigned char *)0x4000 = 0x0d;
    assert(pgfault_num==5);
    *(unsigned char *)0x5000 = 0x0e;
    assert(pgfault_num==5);
    assert(*(unsigned char *)0x1000 == 0x0a);
    *(unsigned char *)0x1000 = 0x0a;
    assert(pgfault_num==6);
#endif
    return 0;
}


static int
_clock_init(void)
{
    return 0;
}

static int
_clock_set_unswappable(struct mm_struct *mm, uintptr_t addr)
{
    if (mm == NULL || mm->sm_priv == NULL) return -E_INVAL;
    list_entry_t *head = mm->sm_priv;
    for (list_entry_t *le = list_next(head); le != head; le = list_next(le)) {
        struct Page *page = le2page(le, pra_page_link);
        if (page->pra_vaddr == ROUNDDOWN(addr, PGSIZE)) {
            list_del_init(le);
            page->pra_owner = NULL;
            return 0;
        }
    }
    return -E_INVAL;
}

static int
_clock_tick_event(struct mm_struct *mm)
{ return 0; }


struct swap_manager swap_manager_clock =
{
     .name            = "clock swap manager",
     .init            = &_clock_init,
     .init_mm         = &_clock_init_mm,
     .tick_event      = &_clock_tick_event,
     .map_swappable   = &_clock_map_swappable,
     .set_unswappable = &_clock_set_unswappable,
     .swap_out_victim = &_clock_swap_out_victim,
     .check_swap      = &_clock_check_swap,
};
