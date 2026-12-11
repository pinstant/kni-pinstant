/* GPL-2.0-or-later: native Mesa routing with the actual OS admission checker.
 * Fake GPU completion proves fences and ownership, not computed values. */
#define main queue_fixture_unused_main
#include "test_queue_driver.c"
#undef main
#include "compute_vk.h"
#include "gpu_submit_check.h"
#include "probe.h"
#include <stdarg.h>
static atomic_uint compute_jobs;
static unsigned fail_ordinal, temporary_allocations;
static int allocation_failed;
static int checked_create(uint64_t size,uint32_t flags,struct pin_bo *out) {
  if(fail_ordinal && on_main && atomic_load(&compute_jobs)==14) {
    if(++temporary_allocations>=fail_ordinal)allocation_failed=1;
  }
  if(allocation_failed)return PIN_E_NOMEM;
  return create(size,flags,out);
}
static int csd_param(uint32_t p, uint64_t *v) {
  if (p == PIN_V3D_PARAM_SUPPORTS_CSD) {
    *v = 1;
    return 0;
  }
  return param(p, v);
}
static int owned_range(void *owner, uint32_t address, uint64_t size) {
  (void)owner;
  for (unsigned i = 1; i <= bo_count; i++)
    if (bos[i].map && address >= bos[i].offset &&
        (uint64_t)address - bos[i].offset < bos[i].size &&
        size <= bos[i].size - ((uint64_t)address - bos[i].offset))
      return 1;
  return 0;
}
static int owned_handle(void *owner, uint32_t h) {
  (void)owner;
  return h && h <= bo_count && bos[h].map;
}
static int64_t csd_submit(const struct pin_v3d_submit_csd *s) {
  assert(context() == 0);
  int r =
      gpu_csd_check(s, NULL, owned_range, owned_handle, 0, UINT64_MAX, 4096);
  if (r) {
    fprintf(stderr, "CSD admission rejected %d cfg %x %x %x %x %x %x %x\n", r,
            s->cfg[0], s->cfg[1], s->cfg[2], s->cfg[3], s->cfg[4], s->cfg[5],
            s->cfg[6]);
    abort();
  }
  if (!atomic_load(&compute_jobs))
    atomic_store(&gate, 0);
  atomic_fetch_add(&compute_jobs, 1);
  return atomic_fetch_add(&submitted, 1) + 1;
}
void compute_log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vprintf(fmt, ap);
  va_end(ap);
  puts("");
  fflush(stdout);
}
int compute_setup(const struct pin_loading_desc *d,
                  int (*fn)(const struct pin_vk_setup *, void *), void *arg) {
  (void)d;
  return fn(NULL, arg);
}
int compute_cancelled(const struct pin_vk_setup *j) {
  (void)j;
  return 0;
}
static void pending(VkDevice device, VkFence fence) {
  static int checked;
  if (checked)
    return;
  uint64_t end = clock_us() + 2000000;
  while (!atomic_load(&compute_jobs)) {
    assert(clock_us() < end);
    sched_yield();
  }
  assert(vkGetFenceStatus(device, fence) == VK_NOT_READY);
  assert(vkWaitForFences(device, 1, &fence, VK_TRUE, 0) == VK_TIMEOUT);
  checked = 1;
  atomic_store(&gate, 1);
}
int main(int argc,char **argv) {
  if(argc>1) {
    fail_ordinal=(unsigned)atoi(argv[1]);
    setenv("V3DV_MAX_BO_CACHE_SIZE","0",1);
  }
  main_thread = pthread_self();
  struct pin_abi api = {.abi_major = PIN_ABI_MAJOR,
                        .size = sizeof(api),
                        .gpu_get_param = csd_param,
                        .gpu_bo_create = checked_create,
                        .gpu_bo_free = release,
                        .gpu_bo_info = info,
                        .gpu_submit_cl = ordinary_submit,
                        .gpu_submit_csd = csd_submit,
                        .gpu_wait = ordinary_wait,
                        .gpu_wait_bo = wait_bo};
  assert(!pinstant_v3d_init_threaded(&api, &threads));
  compute_resolve = vk_icdGetInstanceProcAddr;
  /* Let the initial CL fills finish, then gate the first CSD admission. */
  atomic_store(&gate, 1);
  int result = compute_probe_run(0, 0, pending);
  for (unsigned i = 1; i <= bo_count; i++)
    assert(!bos[i].map);
  unsigned csd = atomic_load(&compute_jobs), total = atomic_load(&submitted);
  if(fail_ordinal) {
    assert(result && allocation_failed && csd==14);
    printf("Compute allocation failure PASS: ordinal=%u BOs=%u all freed\n",fail_ordinal,bo_count);
    return 0;
  }
  assert(!result && csd == 29 && total > csd);
  printf(
      "Compute native contract PASS: CSD_jobs=%u CL_jobs=%u BOs=%u all freed\n",
      csd, total - csd, bo_count);
  return result ? 1 : 0;
}
