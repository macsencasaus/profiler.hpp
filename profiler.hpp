#ifndef PROFILER_HPP_
#define PROFILER_HPP_

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>

#include <atomic>
#include <cassert>
#include <chrono>
#include <thread>

#if defined(__x86_64__) || defined(_M_X64)
#define PROFILER_BACKEND_X86_
#include <x86intrin.h>
#endif

#if defined(__aarch64__) || defined(_M_ARM64)
#define PROFILER_BACKEND_AARCH64_
#endif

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

// X86 doesn't have a nice way to get frequency of tsc
#if defined(PROFILER_BACKEND_X86_)
uint64_t get_os_timer_freq();
uint64_t read_os_timer();
#endif

ALWAYS_INLINE
inline uint64_t read_cpu_timer() {
#if defined(PROFILER_BACKEND_X86_)
  return __rdtsc();
#elif defined(PROFILER_BACKEND_AARCH64_)
  uint64_t tsc;
  __asm__ __volatile__("mrs %0, cntvct_el0" : "=r"(tsc));
  return tsc;
#endif
}

uint64_t get_cpu_frequency();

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
  uint64_t max_tsc_elapsed_hit;
  uint64_t max_tsc_elapsed_hit_alltime;
  const char* label;
};

constexpr uint64_t n_anchors = 4096;

extern Profile_Anchor global_profiler_anchors[n_anchors];
extern Profile_Anchor global_profiler_prev_anchors[n_anchors];
extern uint32_t global_profiler_parent;
extern std::atomic<uint32_t> global_profiler_anchor_counter;

uint32_t profiler_next_anchor_index();

inline uint64_t saturating_delta(uint64_t now, uint64_t prev) {
  return (now > prev) ? (now - prev) : 0;
}

void fold_max_hits();

Profile_Anchor anchor_delta(const Profile_Anchor& now,
                            const Profile_Anchor& prev);

struct Profile_Block_Options {
  uint64_t byte_count = 0;
  uint64_t value_count = 0;
};

struct Profile_Block {
  Profile_Block(const char* _label,
                uint32_t _anchor_index,
                Profile_Block_Options opt) {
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

    if (elapsed > anchor->max_tsc_elapsed_hit)
      anchor->max_tsc_elapsed_hit = elapsed;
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

#define NAME_CONCAT_2(A, B) A##B
#define NAME_CONCAT(A, B) NAME_CONCAT_2(A, B)

#define TIME_BLOCK(Name, ...)                                   \
  static const uint32_t NAME_CONCAT(ProfilerAnchor, __LINE__) = \
      profiler_next_anchor_index();                             \
  Profile_Block NAME_CONCAT(Block, __LINE__)(                   \
      Name, NAME_CONCAT(ProfilerAnchor, __LINE__), {__VA_ARGS__})

// TIME BLOCK for templated functions (every instantiation is its own
// block)
#define TIME_BLOCK_T(Name, ...)                                 \
  static const uint32_t NAME_CONCAT(ProfilerAnchor, __LINE__) = \
      profiler_next_anchor_index();                             \
  Profile_Block NAME_CONCAT(Block, __LINE__)(                   \
      Name, NAME_CONCAT(ProfilerAnchor, __LINE__), {__VA_ARGS__})

#define TIME_FUNC(...) TIME_BLOCK(__func__, __VA_ARGS__)
#define PROFILER_END_OF_COMPILATION_UNIT() static_assert(true, "")

void print_time_elapsed(uint64_t total_elapsed,
                        const Profile_Anchor* anchor,
                        uint64_t timer_freq,
                        bool print_loop_hit_count = true,
                        bool print_tsc_count = true,
                        bool use_alltime_max = false);

void print_anchor_data(uint64_t total_elapsed,
                       uint64_t timer_freq,
                       bool print_loop_hit_count = true,
                       bool print_tsc_count = true,
                       const Profile_Anchor* baseline = nullptr,
                       bool use_alltime_max = false);

#else

#define TIME_BLOCK(...)
#define TIME_BLOCK_T(...)
#define TIME_FUNC(...)
#define PROFILER_END_OF_COMPILATION_UNIT() static_assert(true, "")

#endif

struct Profiler {
  uint64_t start_tsc;
  uint64_t end_tsc;
  uint64_t last_report_tsc;
};

extern Profiler global_profiler;

void start_profiler();
void start_profiler_with_printing_thread(uint64_t refreshTimeStepMs = 1000);
void end_and_print_profiler();
void print_intermediate_profiler_result();
void clear_terminal();

#endif  // PROFILER_HPP_

#ifdef PROFILER_IMPLEMENTATION
#ifndef PROFILER_IMPLEMENTATION_ONCE_
#define PROFILER_IMPLEMENTATION_ONCE_

#if defined(PROFILER_BACKEND_X86_)
uint64_t get_os_timer_freq() {
  return 1000000;
}

uint64_t read_os_timer() {
  struct timeval Value;
  gettimeofday(&Value, nullptr);

  uint64_t result = get_os_timer_freq() * static_cast<uint64_t>(Value.tv_sec) +
                    static_cast<uint64_t>(Value.tv_usec);
  return result;
}
#endif

uint64_t get_cpu_frequency() {
#if defined(PROFILER_BACKEND_X86_)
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
  if (os_elapsed)
    cpu_freq = os_freq * cpu_elapsed / os_elapsed;

  return cpu_freq;
#elif defined(PROFILER_BACKEND_AARCH64_)
  uint64_t freq;
  __asm__ __volatile__("mrs %0, cntfrq_el0" : "=r"(freq));
  return freq;
#endif
}

Profiler global_profiler;

#if PROFILER

Profile_Anchor global_profiler_anchors[n_anchors];
Profile_Anchor global_profiler_prev_anchors[n_anchors];
uint32_t global_profiler_parent;
std::atomic<uint32_t> global_profiler_anchor_counter{0};

uint32_t profiler_next_anchor_index() {
  uint32_t Index =
      global_profiler_anchor_counter.fetch_add(1, std::memory_order_relaxed) +
      1;

  assert(Index < n_anchors && "Number of anchors exceeds max capacity");

  return (Index < n_anchors) ? Index : static_cast<uint32_t>(n_anchors - 1);
}

void fold_max_hits() {
  for (uint64_t i = 0; i < n_anchors; ++i) {
    Profile_Anchor* a = global_profiler_anchors + i;
    if (a->max_tsc_elapsed_hit > a->max_tsc_elapsed_hit_alltime)
      a->max_tsc_elapsed_hit_alltime = a->max_tsc_elapsed_hit;
  }
}

Profile_Anchor anchor_delta(const Profile_Anchor& now,
                            const Profile_Anchor& prev) {
  Profile_Anchor d = now;

  d.tsc_elapsed_exclusive =
      saturating_delta(now.tsc_elapsed_exclusive, prev.tsc_elapsed_exclusive);
#ifdef LIKWID_PERFMON
  d.tsc_elapsed_exclusive_s =
      now.tsc_elapsed_exclusive_s - prev.tsc_elapsed_exclusive_s;
#else
  d.tsc_elapsed_inclusive =
      saturating_delta(now.tsc_elapsed_inclusive, prev.tsc_elapsed_inclusive);
#endif

  d.hit_count = saturating_delta(now.hit_count, prev.hit_count);

  d.processed_byte_count = now.processed_byte_count * d.hit_count;
  d.processed_value_count = now.processed_value_count * d.hit_count;

  return d;
}

void print_time_elapsed(uint64_t total_elapsed,
                        const Profile_Anchor* anchor,
                        uint64_t timer_freq,
                        bool print_loop_hit_count,
                        bool print_tsc_count,
                        bool use_alltime_max) {
  double percent_exclusive =
      total_elapsed
          ? 100.0 * (static_cast<double>(anchor->tsc_elapsed_exclusive) /
                     static_cast<double>(total_elapsed))
          : 0.0;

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
  if (print_loop_hit_count && anchor->hit_count > 1)
    printf("[%lu]", anchor->hit_count);
  printf(":\n");

  printf("    ");
  if (print_tsc_count)
    printf("%lu, ", anchor->tsc_elapsed_exclusive);

  printf("%.2fms (%.2f%%)", 1000.0 * elapsed_exclusive_s, percent_exclusive);

  if (anchor->hit_count > 1)
    printf(" %.4fms/hit", 1000.0 * elapsed_exclusive_s /
                              static_cast<double>(anchor->hit_count));

  printf("\n");

#ifndef LIKWID_PERFMON
  if (anchor->tsc_elapsed_exclusive != anchor->tsc_elapsed_inclusive) {
    double percent_inclusive =
        total_elapsed
            ? 100.0 * static_cast<double>(anchor->tsc_elapsed_inclusive) /
                  static_cast<double>(total_elapsed)
            : 0.0;

    printf("      {");
    if (print_tsc_count)
      printf("%lu, ", anchor->tsc_elapsed_inclusive);

    printf("%.4fms (%.2f%%)", 1000.0 * elapsed_inclusive_s, percent_inclusive);

    if (anchor->hit_count > 1)
      printf(" %.4fms/hit", 1000.0 * elapsed_inclusive_s /
                                static_cast<double>(anchor->hit_count));

    printf(" w/children}\n");
  }
#endif

  double window_s = timer_freq ? static_cast<double>(total_elapsed) /
                                     static_cast<double>(timer_freq)
                               : 0.0;
  double hits_per_s = (window_s > 0.0)
                          ? static_cast<double>(anchor->hit_count) / window_s
                          : 0.0;

  uint64_t max_hit_tsc = use_alltime_max ? anchor->max_tsc_elapsed_hit_alltime
                                         : anchor->max_tsc_elapsed_hit;
  double max_hit_ms = timer_freq ? 1000.0 * static_cast<double>(max_hit_tsc) /
                                       static_cast<double>(timer_freq)
                                 : 0.0;

  if (anchor->hit_count > 1)
    printf("    %.4g hit/s, max %.4fms/hit\n", hits_per_s, max_hit_ms);

  printf("\n");

  if (anchor->processed_byte_count || anchor->processed_value_count)
    printf("  ");

  if (anchor->processed_byte_count) {
    double mb = static_cast<double>(anchor->processed_byte_count) / (1 << 20);

    double gb_per_s = (elapsed_inclusive_s > 0.0)
                          ? mb / (1 << 10) / elapsed_inclusive_s
                          : 0.0;

    printf("  %.1f mb at %.2f gb/s", mb, gb_per_s);
  }

  if (anchor->processed_value_count) {
    double values_per_s =
        (elapsed_inclusive_s > 0.0)
            ? static_cast<double>(anchor->processed_value_count) /
                  elapsed_inclusive_s
            : 0.0;
    double cpv = static_cast<double>(anchor->tsc_elapsed_inclusive) /
                 static_cast<double>(anchor->processed_value_count);

    printf("  (%.3e val/s, %g clock/val)", values_per_s, cpv);
  }

  if (anchor->processed_value_count || anchor->processed_byte_count)
    printf("\n");
}

void print_anchor_data(uint64_t total_elapsed,
                       uint64_t timer_freq,
                       bool print_loop_hit_count,
                       bool print_tsc_count,
                       const Profile_Anchor* baseline,
                       bool use_alltime_max) {
  for (uint64_t i = 0; i < n_anchors; ++i) {
    const Profile_Anchor* anchor = global_profiler_anchors + i;
    if (!anchor->label)
      continue;

    if (baseline) {
      Profile_Anchor delta = anchor_delta(*anchor, baseline[i]);
      print_time_elapsed(total_elapsed, &delta, timer_freq,
                         print_loop_hit_count, print_tsc_count,
                         use_alltime_max);
    } else {
      print_time_elapsed(total_elapsed, anchor, timer_freq,
                         print_loop_hit_count, print_tsc_count,
                         use_alltime_max);
    }
  }
}

#endif

void start_profiler() {
  global_profiler.start_tsc = read_cpu_timer();
  global_profiler.last_report_tsc = global_profiler.start_tsc;

#ifdef LIKWID_PERFMON
  LIKWID_MARKER_INIT;
#endif
}

#if PROFILER
static void profiler_thread_proc(uint64_t waitMs);
#endif

void start_profiler_with_printing_thread(uint64_t refreshTimeStepMs) {
#if PROFILER
  std::thread t(profiler_thread_proc, refreshTimeStepMs);
  t.detach();

  clear_terminal();
#else
  (void)refreshTimeStepMs;
#endif
  start_profiler();
}

void end_and_print_profiler() {
  global_profiler.end_tsc = read_cpu_timer();
  uint64_t timer_freq = get_cpu_frequency();

  uint64_t total_elapsed = global_profiler.end_tsc - global_profiler.start_tsc;
  double total_elapsed_s =
      static_cast<double>(total_elapsed) / static_cast<double>(timer_freq);

  if (timer_freq) {
    printf("\nTotal time: %0.4fms (timer freq: %lu)\n",
           1000.0 * total_elapsed_s, timer_freq);
  }

#if PROFILER
  fold_max_hits();
  print_anchor_data(total_elapsed, timer_freq,
                    /*print_loop_hit_count*/ true,
                    /*print_tsc_count*/ true,
                    /*baseline*/ nullptr,
                    /*use_alltime_max*/ true);
#endif

#ifdef LIKWID_PERFMON
  LIKWID_MARKER_CLOSE;
#endif
}

void print_intermediate_profiler_result() {
  auto tsc = read_cpu_timer();

#if PROFILER
  auto timer_freq = get_cpu_frequency();

  uint64_t interval_elapsed =
      saturating_delta(tsc, global_profiler.last_report_tsc);
  uint64_t total_elapsed = saturating_delta(tsc, global_profiler.start_tsc);

  if (timer_freq) {
    double interval_elapsed_s =
        static_cast<double>(interval_elapsed) / static_cast<double>(timer_freq);
    double total_elapsed_s =
        static_cast<double>(total_elapsed) / static_cast<double>(timer_freq);

    printf("\nLast %0.2fs (elapsed %0.2fs, time freq: %lu)\n",
           interval_elapsed_s, total_elapsed_s, timer_freq);
  }

  print_anchor_data(interval_elapsed, timer_freq,
                    /*print_loop_hit_count*/ false,
                    /*print_tsc_count*/ false,
                    /*baseline*/ global_profiler_prev_anchors);

  memcpy(global_profiler_prev_anchors, global_profiler_anchors,
         sizeof(global_profiler_anchors));

  fold_max_hits();
  for (uint64_t i = 0; i < n_anchors; ++i)
    global_profiler_anchors[i].max_tsc_elapsed_hit = 0;
#endif

  global_profiler.last_report_tsc = tsc;
}

void clear_terminal() {
  printf("\033[3J\033[H\033[2J");
  fflush(stdout);
}

#if PROFILER
static void profiler_thread_proc(uint64_t waitMs) {
  while (true) {
    std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));

    clear_terminal();
    print_intermediate_profiler_result();
  }
}
#endif

#endif  // PROFILER_IMPLEMENTATION_ONCE_
#endif  // PROFILER_IMPLEMENTATION
