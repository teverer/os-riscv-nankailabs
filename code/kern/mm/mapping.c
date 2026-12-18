// Lab9 Challenge 2 2412195
#include <mapping.h>
#include <vmm.h>
#include <pmm.h>
#include <mmu.h>
#include <kmalloc.h>
#include <error.h>
#include <string.h>
#include <vfs.h>
#include <inode.h>
#include <iobuf.h>
#include <stat.h>

// File mappings with independent opens find the same object by inode.
// Anonymous shared mappings get a fresh object, inherited only by fork.
struct mapping {
    struct inode *node;             // pinned by the VMAs' file references
    unsigned users;
    list_entry_t pages, link;
};

struct cached_page {
    off_t offset;
    struct Page *page;              // one cache pin plus one ref per PTE
    list_entry_t link;
};

static list_entry_t objects;
static semaphore_t cache_lock;

#ifdef CHECK_MAPPINGS
#include <stdio.h>
static unsigned copies, upgrades;

void mapping_check(void)
{
    assert(list_empty(&objects));
    assert(copies > 0 && upgrades > 0);
    cprintf("[mmap] COW copies=%d, exclusive upgrades=%d, cache empty: PASS\n",
            copies, upgrades);
}
#endif

void mapping_init(void)
{
    list_init(&objects);
    sem_init(&cache_lock, 1);
}

static struct mapping *find_mapping(struct inode *node)
{
    for (list_entry_t *le = list_next(&objects); le != &objects; le = list_next(le)) {
        struct mapping *obj = to_struct(le, struct mapping, link);
        if (obj->node == node) return obj;
    }
    return NULL;
}

int mapping_attach(struct vma_struct *vma, struct inode *node)
{
    down(&cache_lock);
    struct mapping *obj = node ? find_mapping(node) : NULL;
    if (obj == NULL) {
        obj = kmalloc(sizeof(*obj));
        if (obj == NULL) {
            up(&cache_lock);
            return -E_NO_MEM;
        }
        obj->node = node;
        obj->users = 0;
        list_init(&obj->pages);
        list_add(&objects, &obj->link);
    }
    obj->users++;
    vma->mapping = obj;
    up(&cache_lock);
    return 0;
}

void mapping_clone(struct vma_struct *dst, struct vma_struct *src)
{
    if (src->mapping == NULL) return;
    down(&cache_lock);
    dst->mapping = src->mapping;
    dst->mapping->users++;
    up(&cache_lock);
}

void mapping_drop(struct vma_struct *vma)
{
    struct mapping *obj = vma->mapping;
    if (obj == NULL) return;
    down(&cache_lock);
    assert(obj->users > 0);
    obj->users--;
    list_entry_t *le = list_next(&obj->pages);
    while (le != &obj->pages) {
        struct cached_page *entry = to_struct(le, struct cached_page, link);
        le = list_next(le);
        // An anonymous page must survive until a child faults it in, even
        // if no PTE points at it between parent unmap and child access.
        if (!obj->users || (obj->node && page_ref(entry->page) == 1)) {
            list_del(&entry->link);
            assert(page_ref(entry->page) == 1);
            page_ref_dec(entry->page);
            free_page(entry->page);
            kfree(entry);
        }
    }
    if (!obj->users) {
        list_del(&obj->link);
        kfree(obj);
    }
    vma->mapping = NULL;
    up(&cache_lock);
}

static off_t page_offset(struct vma_struct *vma, uintptr_t addr)
{
    return (off_t)vma->vm_pgoff * PGSIZE + (addr - vma->vm_start);
}

static struct cached_page *find_page(struct mapping *obj, off_t offset)
{
    list_entry_t *head = &obj->pages;
    for (list_entry_t *le = list_next(head); le != head; le = list_next(le)) {
        struct cached_page *entry = to_struct(le, struct cached_page, link);
        if (entry->offset == offset) return entry;
    }
    return NULL;
}

static int fill_page(struct mapping *obj, off_t offset, struct cached_page **out)
{
    struct cached_page *entry = kmalloc(sizeof(*entry));
    if (entry == NULL) return -E_NO_MEM;
    struct Page *page = alloc_page();
    if (page == NULL) {
        kfree(entry);
        return -E_NO_MEM;
    }
    void *base = page2kva(page);
    memset(base, 0, PGSIZE);
    if (obj->node) {
        struct iobuf io;
        iobuf_init(&io, base, PGSIZE, offset);
        int ret = vop_read(obj->node, &io);
        if (ret || !iobuf_used(&io)) {
            free_page(page);
            kfree(entry);
            return ret ? ret : -E_FAULT;
        }
    }
    set_page_ref(page, 1);
    entry->page = page;
    entry->offset = offset;
    list_add(&obj->pages, &entry->link);
    *out = entry;
    return 0;
}

int mapping_fault(struct vma_struct *vma, uintptr_t addr, uint32_t perm)
{
    struct mapping *obj = vma->mapping;
    off_t offset = page_offset(vma, addr);
    down(&cache_lock);
    struct cached_page *entry = find_page(obj, offset);
    int ret = entry ? 0 : fill_page(obj, offset, &entry);
    if (ret == 0) {
        // A cached file page is never writable through a private PTE.
        if ((vma->vm_flags & VM_PRIVATE) && (perm & PTE_W))
            perm = (perm & ~PTE_W) | PTE_COW;
        ret = page_insert(vma->vm_mm->pgdir, entry->page, addr, perm);
    }
    up(&cache_lock);
    return ret;
}

int mapping_cow(struct vma_struct *vma, uintptr_t addr, uint32_t perm)
{
    pde_t *pgdir = vma->vm_mm->pgdir;
    pte_t *pte = get_pte(pgdir, addr, 0);
    if (!(vma->vm_flags & VM_PRIVATE) || !(perm & PTE_W) ||
        pte == NULL || !(*pte & PTE_COW)) return -E_INVAL;
    struct Page *src = pte2page(*pte);
    // Cache pins prevent the unique-owner shortcut on file-backed pages.
    if (page_ref(src) == 1) {
#ifdef CHECK_MAPPINGS
        upgrades++;
#endif
        return page_insert(pgdir, src, addr, perm);
    }
    struct Page *copy = alloc_page();
    if (copy == NULL) return -E_NO_MEM;
    memcpy(page2kva(copy), page2kva(src), PGSIZE);
#ifdef CHECK_MAPPINGS
    copies++;
#endif
    int ret = page_insert(pgdir, copy, addr, perm);
    if (ret) free_page(copy);
    return ret;
}

int mapping_flush(struct vma_struct *vma)
{
    struct mapping *obj = vma->mapping;
    if (!obj || !obj->node || !(vma->vm_flags & VM_SHARED) ||
        !(vma->vm_flags & VM_WRITE)) return 0;

    // Only flush dirty PTEs belonging to this VMA. An explicit munmap
    // leaves the VMA intact on error so the caller can retry.
    down(&cache_lock);
    struct stat st;
    int ret = vop_fstat(obj->node, &st);
    off_t first = page_offset(vma, vma->vm_start);
    off_t end = page_offset(vma, vma->vm_end);
    list_entry_t *head = &obj->pages;
    for (list_entry_t *le = list_next(head); !ret && le != head; le = list_next(le)) {
        struct cached_page *entry = to_struct(le, struct cached_page, link);
        off_t pos = entry->offset;
        if (pos < first || pos >= end || pos >= st.st_size) continue;
        uintptr_t va = vma->vm_start + (pos - first);
        pte_t *pte = get_pte(vma->vm_mm->pgdir, va, 0);
        if (!pte || !(*pte & PTE_V) || !(*pte & PTE_D)) continue;
        assert(pte2page(*pte) == entry->page);
        size_t size = st.st_size - pos;
        struct iobuf io;
        iobuf_init(&io, page2kva(entry->page), size < PGSIZE ? size : PGSIZE, pos);
        ret = vop_write(obj->node, &io);
        if (!ret && io.io_resid) ret = -E_UNSPECIFIED;
    }
    up(&cache_lock);
    return ret;
}

// The SFS I/O path bypasses the mapping cache. Reconcile each successful
// byte range, including partial transfers, without locking blocking devices.
int mapping_io(struct inode *node, struct iobuf *io, bool write)
{
    if (!check_inode_type(node, sfs_inode))
        return write ? vop_write(node, io) : vop_read(node, io);

    char *buf = io->io_base;
    off_t pos = io->io_offset;
    down(&cache_lock);
    int ret = write ? vop_write(node, io) : vop_read(node, io);
    struct mapping *obj = find_mapping(node);
    while (obj && pos < io->io_offset) {
        off_t start = ROUNDDOWN(pos, PGSIZE);
        size_t n = PGSIZE - (pos - start);
        if (n > io->io_offset - pos) n = io->io_offset - pos;
        struct cached_page *entry = find_page(obj, start);
        if (entry) {
            char *resident = (char *)page2kva(entry->page) + (pos - start);
            if (write) memcpy(resident, buf, n);
            else memcpy(buf, resident, n);
        }
        pos += n;
        buf += n;
    }
    up(&cache_lock);
    return ret;
}
