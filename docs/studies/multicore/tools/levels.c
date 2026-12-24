// levels.c: a QEMU user-mode plugin: inclusive and exclusive guest instruction counts by function, while the function named root= runs.
// arm (32-bit) guests. watch=<file>: one ELF symbol per line, whose calls are followed by the return address in lr.
#include <glib.h>
#include <qemu-plugin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;
typedef struct { char *name; uint64_t excl; int watch; uint64_t incl, calls; int depth; } Fn;
typedef struct { uint64_t pc; unsigned n; Fn *fn; int entry; } Block;
typedef struct { Fn *fn; uint64_t ret, start; } Frame;
static GHashTable *fns; static Fn *root; static __thread Frame st[256]; static __thread int top; static __thread uint64_t total;
static __thread struct qemu_plugin_register *lr;
static Fn *fn_of(const char *s) {
  if (!s) s = "?";
  Fn *f = g_hash_table_lookup(fns, s);
  if (!f) { f = g_new0(Fn, 1); f->name = g_strdup(s); g_hash_table_insert(fns, f->name, f); }
  return f;
}
static void vcpu_init(qemu_plugin_id_t id, unsigned v) {
  GArray *r = qemu_plugin_get_registers();
  for (unsigned i = 0; i < r->len; i++) { qemu_plugin_reg_descriptor *d = &g_array_index(r, qemu_plugin_reg_descriptor, i);
    if (!strcmp(d->name, "lr") || !strcmp(d->name, "r14")) lr = d->handle; }
}
static void exec(unsigned v, void *u) {
  Block *b = u;
  while (top && st[top-1].ret == b->pc) { Frame *f = &st[--top]; if (--f->fn->depth == 0) f->fn->incl += total - f->start; }
  if (b->entry && b->fn->watch && top < 255) {
    static __thread GByteArray *buf; if (!buf) buf = g_byte_array_new(); g_byte_array_set_size(buf, 0);
    if (lr && qemu_plugin_read_register(lr, buf) >= 4) {
      uint32_t ra; memcpy(&ra, buf->data, 4);
      st[top++] = (Frame){b->fn, ra & ~1u, total}; b->fn->depth++; b->fn->calls++;
    }
  }
  total += b->n;
  if (root->depth) b->fn->excl += b->n;
}
static GHashTable *entries;
static void trans(qemu_plugin_id_t id, struct qemu_plugin_tb *tb) {
  Block *b = g_new0(Block, 1); b->pc = qemu_plugin_tb_vaddr(tb); b->n = qemu_plugin_tb_n_insns(tb);
  b->fn = fn_of(qemu_plugin_insn_symbol(qemu_plugin_tb_get_insn(tb, 0)));
  b->entry = GPOINTER_TO_INT(g_hash_table_lookup(entries, GUINT_TO_POINTER((unsigned)b->pc)));
  qemu_plugin_register_vcpu_tb_exec_cb(tb, exec, QEMU_PLUGIN_CB_R_REGS, b);
}
static gint by(gconstpointer a, gconstpointer b) { const Fn *x = *(Fn *const*)a, *y = *(Fn *const*)b; return x->excl < y->excl ? 1 : -1; }
static void bye(qemu_plugin_id_t id, void *p) {
  GPtrArray *a = g_ptr_array_new(); GHashTableIter it; gpointer k, val; uint64_t all = 0;
  g_hash_table_iter_init(&it, fns); while (g_hash_table_iter_next(&it, &k, &val)) { g_ptr_array_add(a, val); all += ((Fn*)val)->excl; }
  g_ptr_array_sort(a, by); FILE *o = fopen(getenv("LEVELS_OUT") ? getenv("LEVELS_OUT") : "levels.txt", "w");
  for (unsigned i = 0; i < a->len; i++) { Fn *f = a->pdata[i]; if (f->watch) fprintf(o, "INCL %6.2f %12lu calls %9lu %s\n", 100.*f->incl/all, f->incl, f->calls, f->name); }
  for (unsigned i = 0; i < a->len && i < 60; i++) { Fn *f = a->pdata[i]; fprintf(o, "EXCL %6.2f %12lu %s\n", 100.*f->excl/all, f->excl, f->name); }
  fprintf(o, "TOTAL %lu\n", all); fclose(o);
}
QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv) {
  fns = g_hash_table_new(g_str_hash, g_str_equal); entries = g_hash_table_new(g_direct_hash, g_direct_equal);
  // watch file: "<hex address without the thumb bit> <symbol>", the first being the root
  const char *w = NULL; for (int i = 0; i < argc; i++) if (g_str_has_prefix(argv[i], "watch=")) w = argv[i] + 6;
  FILE *f = w ? fopen(w, "r") : NULL; if (!f) { fprintf(stderr, "levels: no watch file\n"); return -1; }
  unsigned ad; char s[4096]; while (fscanf(f, "%x %4095s", &ad, s) == 2) { Fn *g = fn_of(s); g->watch = 1; if (!root) root = g; g_hash_table_insert(entries, GUINT_TO_POINTER(ad & ~1u), GINT_TO_POINTER(1)); }
  fclose(f);
  qemu_plugin_register_vcpu_init_cb(id, vcpu_init); qemu_plugin_register_vcpu_tb_trans_cb(id, trans); qemu_plugin_register_atexit_cb(id, bye, NULL);
  return 0;
}
