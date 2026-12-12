/* ntblocks: count executed translation blocks in a guest address window and
 * dump every one at exit (vaddr, instructions, executions, bytes).
 * Based on QEMU contrib/plugins/hotblocks.c (GPL-2.0-or-later), which only
 * prints the top 20; NanoTranslate needs the whole list to map onto
 * dyld-shared-cache functions.
 *   -plugin file=libntblocks.so,lo=0x20000000,hi=0x40000000,out=/path/blocks.tsv
 */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>
#include <qemu-plugin.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

static uint64_t lo = 0x20000000, hi = 0x40000000;
static char *out_path;
static GHashTable *blocks;
static GMutex lock;

typedef struct {
    uint64_t pc, size;
    unsigned insns;
    struct qemu_plugin_scoreboard *count;
} Block;

static void dump(qemu_plugin_id_t id, void *p)
{
    FILE *f = fopen(out_path ? out_path : "ntblocks.tsv", "w");
    if (!f) return;
    GHashTableIter it; gpointer k, v;
    g_mutex_lock(&lock);
    g_hash_table_iter_init(&it, blocks);
    while (g_hash_table_iter_next(&it, &k, &v)) {
        Block *b = v;
        uint64_t n = qemu_plugin_u64_sum(qemu_plugin_scoreboard_u64(b->count));
        if (n)
            fprintf(f, "%08" PRIx64 "\t%u\t%" PRIu64 "\t%" PRIu64 "\n", b->pc, b->insns, n, b->size);
    }
    g_mutex_unlock(&lock);
    fclose(f);
}

static void tb_trans(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
    uint64_t pc = qemu_plugin_tb_vaddr(tb);
    if (pc < lo || pc >= hi) return;
    size_t n = qemu_plugin_tb_n_insns(tb);
    struct qemu_plugin_insn *last = qemu_plugin_tb_get_insn(tb, n - 1);
    uint64_t size = qemu_plugin_insn_vaddr(last) + qemu_plugin_insn_size(last) - pc;
    g_mutex_lock(&lock);
    Block *b = g_hash_table_lookup(blocks, (gconstpointer)(uintptr_t)pc);
    if (!b) {
        b = g_new0(Block, 1);
        b->pc = pc; b->insns = n; b->size = size;
        b->count = qemu_plugin_scoreboard_new(sizeof(uint64_t));
        g_hash_table_insert(blocks, (gpointer)(uintptr_t)pc, b);
    } else if (n > b->insns) {
        b->insns = n; b->size = size;   /* retranslated with a different length */
    }
    g_mutex_unlock(&lock);
    qemu_plugin_register_vcpu_tb_exec_inline_per_vcpu(
        tb, QEMU_PLUGIN_INLINE_ADD_U64, qemu_plugin_scoreboard_u64(b->count), 1);
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info,
                                           int argc, char **argv)
{
    for (int i = 0; i < argc; i++) {
        g_auto(GStrv) t = g_strsplit(argv[i], "=", 2);
        if (!t[1]) continue;
        if (!strcmp(t[0], "lo")) lo = strtoull(t[1], NULL, 0);
        else if (!strcmp(t[0], "hi")) hi = strtoull(t[1], NULL, 0);
        else if (!strcmp(t[0], "out")) out_path = g_strdup(t[1]);
    }
    blocks = g_hash_table_new(NULL, NULL);
    qemu_plugin_register_vcpu_tb_trans_cb(id, tb_trans);
    qemu_plugin_register_atexit_cb(id, dump, NULL);
    return 0;
}
