#include <stdint.h>
#include <stdio.h>
#include <sys/time.h>
#include <x86intrin.h>

#ifdef LIKWID_PERFMON
#include <likwid-marker.h>
#endif

#define REORDER_FENCE() asm volatile("" ::: "memory")
#define USE_SCALAR(x) asm volatile("" : : "r"(x) : "memory")
#define USE(x) asm volatile("" : : "m"(x) : "memory")
#define NOP() asm volatile("nop" :::)

#define NO_INLINE __attribute__((noinline))
#define ALWAYS_INLINE __attribute__((always_inline))
#define FLATTEN __attribute__((flatten))

static uint64_t get_os_timer_freq() {
  return 1000000;
}

static uint64_t read_os_timer() {
  struct timeval Value;
  gettimeofday(&Value, nullptr);

  uint64_t result = get_os_timer_freq() * static_cast<uint64_t>(Value.tv_sec) +
                    static_cast<uint64_t>(Value.tv_usec);
  return result;
}

ALWAYS_INLINE
static inline uint64_t read_cpu_timer() {
  return __rdtsc();
}

static uint64_t estimate_cpu_frequency() {
  uint64_t milliseconds_to_wait = 100;
  uint64_t os_freq = get_os_timer_freq();

  uint64_t cpu_start = read_cpu_timer();
  uint64_t os_start = read_os_timer();

  uint64_t os_end = 0;
  uint64_t os_elapsed = 0;

  uint64_t os_wait_time = os_freq * milliseconds_to_wait / 1000;

  while (os_elapsed < os_wait_time) {
    os_end = read_os_timer();
    os_elapsed = os_end - os_start;
  }

  uint64_t cpu_end = read_cpu_timer();
  uint64_t cpu_elapsed = cpu_end - cpu_start;

  uint64_t cpu_freq = 0;
  if (os_elapsed) {
    cpu_freq = os_freq * cpu_elapsed / os_elapsed;
  }

  return cpu_freq;
}

#ifndef PROFILER
#define PROFILER 1
#endif

#if PROFILER

struct Profile_Anchor {
  uint64_t tsc_elapsed_exclusive;
#ifndef LIKWID_PERFMON
  uint64_t tsc_elapsed_inclusive;
#else
  double tsc_elapsed_exclusive_s;
#endif
  uint64_t processed_byte_count;
  uint64_t processed_value_count;
  uint64_t hit_count;
  const char* label;
};

static const uint64_t n_anchors = 4096;
static Profile_Anchor global_profiler_anchors[n_anchors];
static uint32_t global_profiler_parent;

struct Profile_Block_Opt {
  uint64_t byte_count = 0;
  uint64_t value_count = 0;
};

struct Profile_Block {
  Profile_Block(const char* _label,
                uint32_t _anchor_index,
                Profile_Block_Opt opt) {
    parent_index = global_profiler_parent;

    anchor_index = _anchor_index;
    label = _label;
    byte_count = opt.byte_count;
    value_count = opt.value_count;

#ifdef LIKWID_PERFMON
    LIKWID_MARKER_START(label);
#else

    Profile_Anchor* anchor = global_profiler_anchors + anchor_index;
    old_tsc_elapsed_inclusive = anchor->tsc_elapsed_inclusive;

    global_profiler_parent = anchor_index;
    start_tsc = read_cpu_timer();
#endif
  }

  ALWAYS_INLINE
  ~Profile_Block() {
#ifdef LIKWID_PERFMON
    LIKWID_MARKER_STOP(label);
#else
    uint64_t elapsed = read_cpu_timer() - start_tsc;
    global_profiler_parent = parent_index;

    Profile_Anchor* parent = global_profiler_anchors + parent_index;
#endif

    Profile_Anchor* anchor = global_profiler_anchors + anchor_index;

#ifdef LIKWID_PERFMON
    int count;
    int nevents = 1;
    double elapsed;
    double elapsed_s;
    LIKWID_MARKER_GET(label, &nevents, &elapsed, &elapsed_s, &count);

    anchor->tsc_elapsed_exclusive = static_cast<uint64_t>(elapsed);
    anchor->tsc_elapsed_exclusive_s = elapsed_s;
#else
    parent->tsc_elapsed_exclusive -= elapsed;
    anchor->tsc_elapsed_exclusive += elapsed;
    anchor->tsc_elapsed_inclusive = old_tsc_elapsed_inclusive + elapsed;
#endif

    anchor->processed_byte_count = byte_count;
    anchor->processed_value_count = value_count;
    ++anchor->hit_count;
    anchor->label = label;
  }

  const char* label;
#ifndef LIKWID_PERFMON
  uint64_t old_tsc_elapsed_inclusive;
  uint64_t start_tsc;
#endif
  uint32_t parent_index;
  uint32_t anchor_index;
  uint64_t byte_count;
  uint64_t value_count;
};

static int __profiler__counter__;

#define NAME_CONCAT_2(A, B) A##B
#define NAME_CONCAT(A, B) NAME_CONCAT_2(A, B)

#define TIME_BLOCK(Name, ...)                                       \
  Profile_Block NAME_CONCAT(Block, __LINE__)(Name, __COUNTER__ + 1, \
                                             {__VA_ARGS__})

// TIME BLOCK for templated functions (every instantiation is its own block)
#define TIME_BLOCK_T(Name, ...)                                             \
  Profile_Block NAME_CONCAT(Block, __LINE__)(Name, ++__profiler__counter__, \
                                             {__VA_ARGS__})

#define TIME_FUNC(...) TIME_BLOCK(__func__, __VA_ARGS__)
#define PROFILER_END_OF_COMPILATION_UNIT()                       \
  static_assert(__COUNTER__ + __profiler__counter__ < n_anchors, \
                "Number of anchors exceeds max capacity")

static void print_time_elapsed(uint64_t total_elapsed,
                               double total_elapsed_s,
                               const Profile_Anchor* anchor,
                               uint64_t timer_freq) {
  double percent_exclusive =
      100.0 * (static_cast<double>(anchor->tsc_elapsed_exclusive) /
               static_cast<double>(total_elapsed));

#ifdef LIKWID_PERFMON
  double elapsed_exclusive_s = anchor->tsc_elapsed_exclusive_s;
  double elapsed_inclusive_s = elapsed_exclusive_s;
#else
  double elapsed_exclusive_s =
      static_cast<double>(anchor->tsc_elapsed_exclusive) /
      static_cast<double>(timer_freq);
  double elapsed_inclusive_s =
      static_cast<double>(anchor->tsc_elapsed_inclusive) /
      static_cast<double>(timer_freq);
#endif

  printf("  %s", anchor->label);
  if (anchor->hit_count > 1)
    printf("[%lu]", anchor->hit_count);
  printf(":\n");

  printf("    %lu, %.4fms (%.2f%%)", anchor->tsc_elapsed_exclusive,
         1000.0 * elapsed_exclusive_s, percent_exclusive);

#ifndef LIKWID_PERFMON
  if (anchor->tsc_elapsed_exclusive != anchor->tsc_elapsed_inclusive) {
    double percent_inclusive =
        100.0 * static_cast<double>(anchor->tsc_elapsed_inclusive) /
        static_cast<double>(total_elapsed);

    printf(" {%lu, %.4fms (%.2f%%) w/children}", anchor->tsc_elapsed_inclusive,
           1000.0 * elapsed_inclusive_s, percent_inclusive);
  }
#endif

  printf("\n");

  if (anchor->processed_byte_count || anchor->processed_value_count)
    printf("  ");

  if (anchor->processed_byte_count) {
    double mb = static_cast<double>(anchor->processed_byte_count) / (1 << 20);

    double gb_per_s = mb / (1 << 10) / elapsed_inclusive_s;

    printf("  %.1f mb at %.2f gb/s", mb, gb_per_s);
  }

  if (anchor->processed_value_count) {
    double values_per_s = static_cast<double>(anchor->processed_value_count) /
                          elapsed_inclusive_s;
    double cpv = static_cast<double>(anchor->tsc_elapsed_inclusive) /
                 static_cast<double>(anchor->processed_value_count);

    printf("  (%.3e val/s, %g clock/val)", values_per_s, cpv);
  }

  if (anchor->processed_value_count || anchor->processed_byte_count)
    printf("\n");
}

static void print_anchor_data(uint64_t total_elapsed,
                              double total_elapsed_s,
                              uint64_t timer_freq) {
  for (uint64_t i = 0; i < n_anchors; ++i) {
    Profile_Anchor* anchor = global_profiler_anchors + i;
    if (anchor->label) {
      print_time_elapsed(total_elapsed, total_elapsed_s, anchor, timer_freq);
    }
  }
}

#else

#define TIME_BLOCK(...)
#define TIME_BLOCK_T(...)
#define TIME_FUNC()

#endif

struct Profiler {
  uint64_t start_tsc;
  uint64_t end_tsc;
};

static Profiler global_profiler;

static void start_profiler() {
  global_profiler.start_tsc = read_cpu_timer();

#ifdef LIKWID_PERFMON
  LIKWID_MARKER_INIT;
#endif
}

static void end_and_print_profiler() {
  global_profiler.end_tsc = read_cpu_timer();
  uint64_t timer_freq = estimate_cpu_frequency();

  uint64_t total_elapsed = global_profiler.end_tsc - global_profiler.start_tsc;
  double total_elapsed_s =
      static_cast<double>(total_elapsed) / static_cast<double>(timer_freq);

  if (timer_freq) {
    printf("\nTotal time: %0.4fms (timer freq: %lu)\n",
           1000.0 * total_elapsed_s, timer_freq);
  }

#if PROFILER
  print_anchor_data(total_elapsed, total_elapsed_s, timer_freq);
#endif

#ifdef LIKWID_PERFMON
  LIKWID_MARKER_CLOSE;
#endif
}
