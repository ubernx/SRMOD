/* Deterministic constraint-order shuffle for QuickStep (SOR_LCP).
 * Replaces std::random_shuffle (CRT rand) with a small local LCG so that the
 * physics solution is reproducible for a given per-step seed. */

#ifndef _ODE_QUICKSTEP_SHUFFLE_H_
#define _ODE_QUICKSTEP_SHUFFLE_H_

#include <algorithm>

typedef struct dxShuffleRng { unsigned long state; } dxShuffleRng;

static inline unsigned long dShuffleRngNext (dxShuffleRng* r)
{
  r->state = (1664525UL * r->state + 1013904223UL) & 0xffffffffUL;
  return r->state;
}

static inline unsigned long dShuffleSeedMix (unsigned long base, int m, int nb)
{
  dxShuffleRng r;
  r.state = (base ^ ((unsigned long)m * 0x9E3779B1UL) ^ ((unsigned long)nb * 0x85EBCA77UL)) & 0xffffffffUL;
  return dShuffleRngNext (&r);
}

/* uniform-ish value in [0, n), n > 0 */
static inline int dShuffleRngBelow (dxShuffleRng* r, int n)
{
  return (int)(((unsigned long long)dShuffleRngNext (r) * (unsigned long long)n) >> 32);
}

/* the order of the m rows for the next iterations. stock: the original call, which draws from the rand() of the
 * calling thread; else the generator r */
template <class T> static inline void dShuffleOrder (T* order, int m, int stock, dxShuffleRng* r)
{
  if (stock) {
    std::random_shuffle (order,order+m);
    return;
  }
  for (int i=m-1; i>0; --i) {
    int k = dShuffleRngBelow (r, i+1);
    T tmp = order[i];
    order[i] = order[k];
    order[k] = tmp;
  }
}

#endif
