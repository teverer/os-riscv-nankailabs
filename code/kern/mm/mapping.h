#ifndef __KERN_MM_MAPPING_H__
#define __KERN_MM_MAPPING_H__

#include <defs.h>

struct vma_struct;
struct inode;
struct iobuf;

// Lab9 Challenge 2 2412195
void mapping_init(void);
int mapping_attach(struct vma_struct *vma, struct inode *node);
void mapping_clone(struct vma_struct *dst, struct vma_struct *src);
void mapping_drop(struct vma_struct *vma);
int mapping_fault(struct vma_struct *vma, uintptr_t addr, uint32_t perm);
int mapping_cow(struct vma_struct *vma, uintptr_t addr, uint32_t perm);
int mapping_flush(struct vma_struct *vma);
int mapping_io(struct inode *node, struct iobuf *io, bool write);

#endif
