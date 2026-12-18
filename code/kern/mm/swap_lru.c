// Lab9 Challenge 1 2412352
#include <swap_lru.h>
#include <swap_clock.h>
#include <error.h>
#include <mmu.h>

static int lru_init(void)
{
    return 0;
}

// Clock and LRU use the same per-mm queue and append new pages at the tail.
static int lru_init_mm(struct mm_struct *mm)
{
    return swap_manager_clock.init_mm(mm);
}

static int lru_map(struct mm_struct *mm, uintptr_t va, struct Page *page, int swap_in)
{
    return swap_manager_clock.map_swappable(mm, va, page, swap_in);
}

static int lru_remove(struct mm_struct *mm, uintptr_t va)
{
    return swap_manager_clock.set_unswappable(mm, va);
}

// Sample after every reference for exact LRU. A coarser sampling interval
// preserves the old relative order of pages touched within the same interval.
static int lru_sample(struct mm_struct *mm)
{
    if (mm == NULL || mm->sm_priv == NULL) return -E_INVAL;
    if (mm->pgdir == NULL) return 0;
    list_entry_t *head = mm->sm_priv, *last = list_prev(head);
    for (list_entry_t *le = list_next(head); le != head; ) {
        list_entry_t *next = list_next(le);
        struct Page *page = le2page(le, pra_page_link);
        pte_t *pte = get_pte(mm->pgdir, page->pra_vaddr, 0);
        if (pte == NULL || !(*pte & PTE_V) || pte2page(*pte) != page) {
            list_del_init(le);
            page->pra_owner = NULL;
        } else if (*pte & PTE_A) {
            *pte &= ~PTE_A;
            tlb_invalidate(mm->pgdir, page->pra_vaddr);
            list_del(le);
            list_add_before(head, le);
        }
        if (le == last) break;
        le = next;
    }
    return 0;
}

static int lru_victim(struct mm_struct *mm, struct Page **victim, int in_tick)
{
    if (victim == NULL || in_tick || lru_sample(mm) != 0 || list_empty(mm->sm_priv))
        return -E_INVAL;
    list_entry_t *first = list_next((list_entry_t *)mm->sm_priv);
    list_del_init(first);
    *victim = le2page(first, pra_page_link);
    (*victim)->pra_owner = NULL;
    return 0;
}

static int lru_check(void)
{
    // The boot self-test populates pages 1..4 in order. Touch page 1 again.
    assert(lru_sample(check_mm_struct) == 0);
    assert(*(volatile unsigned char *)0x1000 == 0x0a);
    assert(lru_sample(check_mm_struct) == 0);
    *(volatile unsigned char *)0x5000 = 0x0e;
    assert(pgfault_num == 5);
    assert(!(*get_pte(check_mm_struct->pgdir, 0x2000, 0) & PTE_V));
    return 0;
}

struct swap_manager swap_manager_lru = {
    .name = "lru swap manager",
    .init = lru_init,
    .init_mm = lru_init_mm,
    .map_swappable = lru_map,
    .set_unswappable = lru_remove,
    .tick_event = lru_sample,
    .swap_out_victim = lru_victim,
    .check_swap = lru_check,
};
