/* Big-graph check for util/register_allocate.c: node indices past 92,682,
 * where n*(n-1)/2 no longer fits 32 bits. Adds, resets and re-adds edges
 * among high nodes, allocates, and checks the high nodes' lists against the
 * bit matrix (64-bit index) and q_total.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "util/register_allocate.h"
#include "util/register_allocate_internal.h"
#include "util/bitset.h"

static unsigned long long rng = 1234567ull;
static unsigned rnd(unsigned n) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (unsigned)(rng % n); }

#define N 100000u
#define LO 95000u
#define K 300u

static int bit(struct ra_graph *g, unsigned a, unsigned b)
{
   unsigned k1 = a > b ? a : b, k2 = a > b ? b : a;
   uint64_t idx = (uint64_t)k1 * (k1 - 1) / 2 + k2;
   return BITSET_TEST(g->adjacency, idx) != 0;
}

static unsigned qbias[N];

static int check(struct ra_graph *g, const char *when)
{
   static char seen[K];
   for (unsigned a = LO; a < LO + K; a++) {
      memset(seen, 0, sizeof seen);
      unsigned q = 0;
      struct ra_list *l = &g->nodes[a].adjacency;
      for (unsigned i = 0; i < l->size; i++) {
         unsigned b = l->elems[i];
         if (b < LO || b >= LO + K) { printf("FAIL %s: elem %u out of range in %u\n", when, b, a); return 1; }
         if (!bit(g, a, b)) continue;
         if (seen[b - LO]) { printf("FAIL %s: live duplicate %u in %u\n", when, b, a); return 1; }
         seen[b - LO] = 1;
         q += g->regs->classes[g->nodes[a].class]->q[g->nodes[b].class];
      }
      for (unsigned b = LO; b < LO + K; b++)
         if (b != a && bit(g, a, b) && !seen[b - LO]) { printf("FAIL %s: edge %u-%u missing from list of %u\n", when, a, b, a); return 1; }
      if (q + qbias[a] != g->nodes[a].q_total) { printf("FAIL %s: q_total %u != %u+%u at %u\n", when, g->nodes[a].q_total, q, qbias[a], a); return 1; }
   }
   return 0;
}

int main(void)
{
   struct ra_regs *regs = ra_alloc_reg_set(NULL, 16, true);
   struct ra_class *c1 = ra_alloc_reg_class(regs);
   for (int r = 0; r < 16; r++) ra_class_add_reg(c1, r);
   ra_set_finalize(regs, NULL);

   struct ra_graph *g = ra_alloc_interference_graph(regs, N);
   for (unsigned i = 0; i < N; i++) ra_set_node_class(g, i, c1);
   for (unsigned e = 0; e < K * 8; e++) {
      unsigned a = LO + rnd(K), b = LO + rnd(K);
      if (a != b) ra_add_node_interference(g, a, b);
   }
   if (check(g, "build")) return 1;
   for (int step = 0; step < 4000; step++) {
      unsigned op = rnd(10);
      if (op < 3) {
         unsigned r = LO + rnd(K);
         ra_reset_node_interference(g, r);
         qbias[r] = g->nodes[r].q_total;
      } else if (op < 9) {
         unsigned a = LO + rnd(K), b = LO + rnd(K);
         if (a != b) ra_add_node_interference(g, a, b);
      } else {
         for (unsigned i = LO; i < LO + K; i++) ra_set_node_spill_cost(g, i, 1.0f + rnd(10));
         (void)ra_get_best_spill_node(g);
      }
      if (step % 50 == 0) {
         char w[64]; snprintf(w, sizeof w, "step %d op %u", step, op);
         if (check(g, w)) return 1;
      }
   }
   if (check(g, "end")) return 1;
   printf("PASS big graph (nodes %u..%u of %u)\n", LO, LO + K - 1, N);
   return 0;
}
