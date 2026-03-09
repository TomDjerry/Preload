#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/objtool.h>
#include <linux/mm.h>
#include <linux/pgtable.h>
#include <linux/sched.h>

MODULE_AUTHOR("local");
MODULE_DESCRIPTION("preload transiently_load module");
MODULE_LICENSE("GPL");

#ifndef ANNOTATE_INTRA_FUNCTION_CALL
#define ANNOTATE_INTRA_FUNCTION_CALL ""
#endif
#ifndef ANNOTATE_RETPOLINE_SAFE
#define ANNOTATE_RETPOLINE_SAFE ""
#endif

static void transiently_load(u64 addr)
{
    asm volatile (
            ANNOTATE_INTRA_FUNCTION_CALL
            "call overwrite_arch_return_addr\n\t"
        "spec_return:\n\t"
            "movq (%0), %%rax\n\t"
        "infinite_loop:\n\t"
            "pause\n\t"
            "jmp infinite_loop\n\t"
        "overwrite_arch_return_addr:\n\t"
            "movq $arch_return, (%%rsp)\n\t"
            "clflush (%%rsp)\n\t"
            "xor %%rax, %%rax\n\t"
            "cpuid\n\t"
            ANNOTATE_RETPOLINE_SAFE
            "ret\n\t"
        "arch_return:\n\t"
        :
        : "r" (addr)
        : "%rax", "%rbx", "%rcx", "%rdx"
    );
}

static ssize_t transiently_load_write(struct file *filp, const char __user *buf, size_t len, loff_t *off)
{
    char kbuf[32];
    size_t n = min(len, sizeof(kbuf) - 1);
    u64 addr;

    if (copy_from_user(kbuf, buf, n)){
        return -EFAULT;
    }
    kbuf[n] = '\0';
    if (kstrtou64(kbuf, 0, &addr)){
        return -EINVAL;
    }

    transiently_load(addr);
    return len;
}

static const struct proc_ops transiently_load_fops = {
    .proc_write = transiently_load_write,
};

/* ---- VA->PA support ---- */
static void *g_user_addr;
static u64 g_last_phys;

static int page_table_walk(void *addr, pgd_t **pgd, p4d_t **p4d, pud_t **pud, pmd_t **pmd, pte_t **pte)
{
    unsigned long va = (unsigned long)addr;
    *pgd = pgd_offset(current->mm, va);
    if (pgd_none(**pgd) || pgd_bad(**pgd)) return -1;
    *p4d = p4d_offset(*pgd, va);
    if (p4d_none(**p4d) || p4d_bad(**p4d)) return -1;
    *pud = pud_offset(*p4d, va);
    if (pud_none(**pud) || pud_bad(**pud)) return -1;
    if (pud_trans_huge(**pud)) { return 1; }
    *pmd = pmd_offset(*pud, va);
    if (pmd_none(**pmd) || pmd_bad(**pmd)) return -1;
    if (pmd_trans_huge(**pmd)) { return 2; }
    *pte = pte_offset_kernel(*pmd, va);
    if (pte_none(**pte)) return -1;
    return 0;
}

static unsigned long virt_to_phys_k(void *addr)
{
    #define HUGEPAGE_SIZE (1ULL << 21)
    #define SUPERPAGE_SIZE (1ULL << 30)
    pgd_t *pgd; p4d_t *p4d; pud_t *pud; pmd_t *pmd; pte_t *pte; 
    unsigned long va = (unsigned long)addr;
    int rv = page_table_walk(addr, &pgd, &p4d, &pud, &pmd, &pte);
    if (rv < 0) return (unsigned long)-1;
    if (rv == 0 && pte) return pte_pfn(*pte)*PAGE_SIZE + va % PAGE_SIZE;
    if (rv == 2 && pmd) return pmd_pfn(*pmd)*PAGE_SIZE + va % HUGEPAGE_SIZE;
    if (rv == 1 && pud) return pud_pfn(*pud)*PAGE_SIZE + va % SUPERPAGE_SIZE;
    return (unsigned long)-1;
}

static ssize_t phys_addr_write(struct file *filp, const char __user *buf, size_t len, loff_t *off)
{
    char kbuf[32]; size_t n = min(len, sizeof(kbuf)-1); u64 addr;
    if (copy_from_user(kbuf, buf, n)){
        return -EFAULT;
    }
    kbuf[n]='\0';
    if (kstrtou64(kbuf, 0, &addr)){
        return -EINVAL;
    }
    g_user_addr = (void *)addr;

    /* Ensure page fault / pin */
    {
        struct page *page; long nr;
        nr = get_user_pages_fast((unsigned long)g_user_addr, 1, 0, &page);
        if (nr == 1) {
            g_last_phys = (u64)page_to_pfn(page) * PAGE_SIZE + ((u64)g_user_addr & (PAGE_SIZE-1));
            put_page(page);
            pr_info("phys_addr_write: GUP success va=%p phys=0x%llx\n", g_user_addr, g_last_phys);
            return len;
        }
    }

    g_last_phys = virt_to_phys_k(g_user_addr);
    pr_info("phys_addr_write: walk va=%p phys=0x%llx\n", g_user_addr, g_last_phys);
    return len;
}

static ssize_t phys_addr_read(struct file *filp, char __user *buf, size_t len, loff_t *off)
{
    char kbuf[24]; int l;
    if (*off > 0) return 0;
    l = scnprintf(kbuf, sizeof(kbuf), "%llx\n", (unsigned long long)g_last_phys);
    if (copy_to_user(buf, kbuf, l)) return -EFAULT;
    *off += l; return l;
}

static const struct proc_ops phys_addr_fops = {
    .proc_write = phys_addr_write,
    .proc_read  = phys_addr_read,
};

static struct proc_dir_entry *proc_dir;

static int __init preload_transient_init(void)
{
    proc_dir = proc_mkdir("preload_time", NULL);
    if (!proc_dir)
        return -ENOMEM;
    if (!proc_create("transiently_load", 0222, proc_dir, &transiently_load_fops))
        return -ENOMEM;
    if (!proc_create("phys_addr", 0666, proc_dir, &phys_addr_fops))
        return -ENOMEM;
    pr_info("preload transiently_load module loaded\n");
    return 0;
}

static void __exit preload_transient_exit(void)
{
    if (proc_dir)
        proc_remove(proc_dir);
    pr_info("preload transiently_load module unloaded\n");
}

module_init(preload_transient_init);
module_exit(preload_transient_exit);
