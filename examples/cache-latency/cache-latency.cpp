#include <immintrin.h>
#include <string.h>
#include <sys/mman.h>
#include <xmmintrin.h>

#include "../../profiler.hpp"

#define PTR_OFFSET(PTR, OFFSET) ((uint8_t*)(PTR) + (OFFSET))
#define PTR_OFFSET_CAST(TY, PTR, OFFSET) \
  reinterpret_cast<TY>(PTR_OFFSET(PTR, OFFSET))

ALWAYS_INLINE
void* map_memory(size_t size) {
  return mmap(NULL, size, PROT_READ | PROT_WRITE,
              MAP_ANONYMOUS | MAP_PRIVATE | MAP_POPULATE, -1, 0);
}

static void unmap_memory(void* p, size_t size) {
  if (p && p != MAP_FAILED)
    munmap(p, size);
}

static void prefault_and_warm(void* p, size_t n) {
  volatile uint8_t* b = (volatile uint8_t*)p;
  for (size_t i = 0; i < n; i += 64)
    b[i] = (uint8_t)i;
}

NO_INLINE
static void cpy_avx(void* dst, const void* src, size_t n) {
  static constexpr size_t vt = sizeof(__m256d);

  for (size_t i = 0; i < n; i += sizeof(__m256d) * 4) {
    __m256d x0 =
        _mm256_load_pd(PTR_OFFSET_CAST(const double*, src, i + 0 * vt));
    __m256d x1 =
        _mm256_load_pd(PTR_OFFSET_CAST(const double*, src, i + 1 * vt));
    __m256d x2 =
        _mm256_load_pd(PTR_OFFSET_CAST(const double*, src, i + 2 * vt));
    __m256d x3 =
        _mm256_load_pd(PTR_OFFSET_CAST(const double*, src, i + 3 * vt));

    _mm256_store_pd(PTR_OFFSET_CAST(double*, dst, i + 0 * vt), x0);
    _mm256_store_pd(PTR_OFFSET_CAST(double*, dst, i + 1 * vt), x1);
    _mm256_store_pd(PTR_OFFSET_CAST(double*, dst, i + 2 * vt), x2);
    _mm256_store_pd(PTR_OFFSET_CAST(double*, dst, i + 3 * vt), x3);
  }
}

int main(void) {
  start_profiler();

  static constexpr size_t n = 1llu << 14;
  static constexpr size_t vt = sizeof(__m256d);

  void* src_memcpy = map_memory(n);
  void* dst_memcpy = map_memory(n);
  void* src_cpy = map_memory(n);
  void* dst_cpy = map_memory(n);

  prefault_and_warm(src_memcpy, n);
  prefault_and_warm(dst_memcpy, n);
  prefault_and_warm(src_cpy, n);
  prefault_and_warm(dst_cpy, n);
  _mm_mfence();

  memcpy(dst_memcpy, src_memcpy, n);
  _mm_mfence();

  {
    TIME_BLOCK("memcpy", .byte_count = n, .value_count = n / vt * 2);
    memcpy(dst_memcpy, src_memcpy, n);
  }

  cpy_avx(dst_cpy, src_cpy, n);
  _mm_mfence();

  {
    TIME_BLOCK("cpy", .byte_count = n, .value_count = n / vt * 2);
    cpy_avx(dst_cpy, src_cpy, n);
  }

  unmap_memory(src_memcpy, n);
  unmap_memory(dst_memcpy, n);
  unmap_memory(src_cpy, n);
  unmap_memory(dst_cpy, n);

  end_and_print_profiler();
}
