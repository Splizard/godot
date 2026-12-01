// GCC's __sync and __atomic builtins as C11's atomics, for cmd/cc (-include).
#ifndef _COMPILER_GD_SYNC_H
#define _COMPILER_GD_SYNC_H
#include <stdatomic.h>
#define __GD_ATOMIC(p) ((_Atomic(__typeof__(*(p))) *)(p))
#define __ATOMIC_SEQ_CST memory_order_seq_cst
#define __atomic_load_n(p, o) atomic_load(__GD_ATOMIC(p))
#define __sync_lock_test_and_set(p, v) atomic_exchange(__GD_ATOMIC(p), v)
#define __sync_lock_release(p) atomic_store(__GD_ATOMIC(p), 0)
#define __sync_fetch_and_add(p, v) atomic_fetch_add(__GD_ATOMIC(p), v)
#define __sync_fetch_and_sub(p, v) atomic_fetch_sub(__GD_ATOMIC(p), v)
#define __sync_or_and_fetch(p, v) (atomic_fetch_or(__GD_ATOMIC(p), v) | (v))
#define __sync_bool_compare_and_swap(p, o, n) ({ __typeof__(*(p)) __o = (o); atomic_compare_exchange_strong(__GD_ATOMIC(p), &__o, n); })
#define __sync_val_compare_and_swap(p, o, n) ({ __typeof__(*(p)) __o = (o); atomic_compare_exchange_strong(__GD_ATOMIC(p), &__o, n); __o; })
#define __sync_synchronize() atomic_thread_fence(memory_order_seq_cst)
#endif
