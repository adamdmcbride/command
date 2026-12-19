/* Stress test for lazy adjacency removal in util/register_allocate.c.
 * Build: cc -O1 -g -I src -I include -I src/util ra_stress.c src/util/register_allocate.c \
 *        src/util/ralloc.c src/util/blob.c ... (see run line)
 * Checks after every operation: for each node, the live entries of its list
 * (bit set) are exactly its bit-set neighbours, no live duplicates, and
 * q_total equals the sum of q over live neighbours.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "util/register_allocate.h"
#include "util/register_allocate_internal.h"
#include "util/bitset.h"

static unsigned long long rng = 88172645463325252ull;
static unsigned rnd(unsigned n) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (unsigned)(rng % n); }

static int bit(struct ra_graph *g, unsigned a, unsigned b)
{
   unsigned k1 = a > b ? a : b, k2 = a > b ? b : a;
   uint64_t idx = (uint64_t)k1 * (k1 - 1) / 2 + k2;
   return BITSET_TEST(g->adjacency, idx) != 0;
}

static unsigned qbias[100000];
static int check(struct ra_graph *g, const char *when)
{
   unsigned n = g->count;
   char *seen = calloc(n, 1);
   for (unsigned a = 0; a < n; a++) {
      memset(seen, 0, n);
      unsigned q = 0, live = 0;
      struct ra_list *l = &g->nodes[a].adjacency;
      for (unsigned i = 0; i < l->size; i++) {
         unsigned b = l->elems[i];
         if (b >= n || b == a) { printf("FAIL %s: bad elem %u in %u\n", when, b, a); return 1; }
         if (!bit(g, a, b)) {
            if (!BITSET_TEST(g->adj_dirty, a)) { printf("FAIL %s: stale %u in clean list %u\n", when, b, a); return 1; }
            continue;
         }
         if (seen[b]) { printf("FAIL %s: live duplicate %u in %u\n", when, b, a); return 1; }
         seen[b] = 1; live++;
         q += g->regs->classes[g->nodes[a].class]->q[g->nodes[b].class];
      }
      for (unsigned b = 0; b < n; b++)
         if (b != a && bit(g, a, b) && !seen[b]) { printf("FAIL %s: edge %u-%u missing from list of %u\n", when, a, b, a); return 1; }
      (void)live;
      if (q + qbias[a] != g->nodes[a].q_total) { printf("FAIL %s: q_total %u != %u at %u\n", when, g->nodes[a].q_total, q, a); return 1; }
   }
   free(seen);
   return 0;
}

int main(int argc, char **argv)
{
   int rounds = argc > 1 ? atoi(argv[1]) : 200;
   struct ra_regs *regs = ra_alloc_reg_set(NULL, 16, true);
   struct ra_class *c1 = ra_alloc_reg_class(regs);
   struct ra_class *c2 = ra_alloc_reg_class(regs);
   for (int r = 0; r < 16; r++) ra_class_add_reg(c1, r);
   for (int r = 0; r < 8; r++) ra_class_add_reg(c2, r);
   ra_set_finalize(regs, NULL);

   for (int round = 0; round < rounds; round++) {
      unsigned n0 = 20 + rnd(150);
      memset(qbias, 0, sizeof qbias);
      struct ra_graph *g = ra_alloc_interference_graph(regs, n0);
      for (unsigned i = 0; i < n0; i++) ra_set_node_class(g, i, rnd(3) ? c1 : c2);
      for (unsigned e = 0; e < n0 * 6; e++) {
         unsigned a = rnd(n0), b = rnd(n0);
         if (a != b) ra_add_node_interference(g, a, b);
      }
      if (check(g, "build")) return 1;
      for (int step = 0; step < 60; step++) {
         unsigned op = rnd(10);
         if (op < 3) {
            unsigned r = rnd(g->count);
            /* Upstream behaviour: reset leaves the node's own q_total. */
            ra_reset_node_interference(g, r);
            qbias[r] = g->nodes[r].q_total;
         } else if (op < 7) {
            unsigned a = rnd(g->count), b = rnd(g->count);
            if (a != b) ra_add_node_interference(g, a, b);
         } else if (op < 8) {
            unsigned nn = ra_add_node(g, rnd(2) ? c1 : c2);
            for (int k = 0; k < 5; k++) { unsigned b = rnd(g->count); if (b != nn) ra_add_node_interference(g, nn, b); }
         } else if (op < 9) {
            for (unsigned i = 0; i < g->count; i++) ra_set_node_spill_cost(g, i, 1.0f + rnd(10));
            (void)ra_get_best_spill_node(g);
         } else {
            (void)ra_allocate(g);
            if (g->any_adj_dirty) { printf("FAIL: dirty after allocate\n"); return 1; }
         }
         char w[64]; snprintf(w, sizeof w, "round %d step %d op %u", round, step, op);
         if (check(g, w)) return 1;
      }
      ralloc_free(g);
   }
   printf("PASS %d rounds\n", rounds);
   return 0;
}
