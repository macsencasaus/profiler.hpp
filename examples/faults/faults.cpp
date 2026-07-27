#include <sys/mman.h>
#include <unistd.h>

#include "../../profiler.hpp"

ALWAYS_INLINE
void* map_memory(size_t size, bool populate = false) {
  return mmap(NULL, size, PROT_READ | PROT_WRITE,
              MAP_ANONYMOUS | MAP_PRIVATE | (populate ? MAP_POPULATE : 0), -1,
              0);
}

int main() {
  start_profiler();

  size_t page_size = sysconf(_SC_PAGESIZE);
  size_t n_pages = 0x10000;
  size_t size = page_size * n_pages;
  size_t n_floats = size / sizeof(float);

  float *a, *b, *c;

  {
    TIME_BLOCK("No populate");

    {
      TIME_BLOCK("np mapping memory");
      a = (float*)map_memory(size);
      b = (float*)map_memory(size);
      c = (float*)map_memory(size);
    }

    {
      TIME_BLOCK("np loop", .value_count = n_floats);
      for (size_t i = 0; i < n_floats; ++i)
        c[i] = a[i] * b[i];
    }
  }

  {
    TIME_BLOCK("Populate");

    {
      TIME_BLOCK("p mapping memory");
      a = (float*)map_memory(size, /* populate */ true);
      b = (float*)map_memory(size, /* populate */ true);
      c = (float*)map_memory(size, /* populate */ true);
    }

    {
      TIME_BLOCK("p loop", .value_count = n_floats);
      for (size_t i = 0; i < n_floats; ++i)
        c[i] = a[i] * b[i];
    }
  }

  end_and_print_profiler();
}
