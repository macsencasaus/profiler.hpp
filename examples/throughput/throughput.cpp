#include "../../profiler.hpp"

void copy_ints(int* __restrict dest, const int* __restrict src, size_t n) {
  TIME_FUNC(/* bytes */ n * sizeof(int), /* elements */ n);

  for (size_t i = 0; i < n; ++i) {
    dest[i] = src[i];
  }
}

int main() {
  start_profiler();

  static constexpr size_t n = 0x10000;
  int *a, *b;

  {
    TIME_BLOCK("Creating arrays", 2 * n * sizeof(int));

    a = new int[n]{};
    b = new int[n]{};
  }

  copy_ints(a, b, n);

  {
    TIME_BLOCK("Deleting arrays", 2 * n * sizeof(int));
    delete[] b;
    delete[] a;
  }

  end_and_print_profiler();
}
