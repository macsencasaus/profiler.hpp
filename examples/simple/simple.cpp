#include "../../profiler.hpp"

#include <unistd.h>

void function1() {
  TIME_FUNC();

  sleep(1);
}

void function2() {
  TIME_FUNC();

  sleep(2);

  function1();
}

int main(void) {
  start_profiler();

  {
    TIME_BLOCK("TEST BLOCK");

    sleep(1);
  }

  function1();
  function2();

  end_and_print_profiler();
}
