#include <coroutine>

// Toy stand-in for the HardwareJS suspend annotation. The real marker is a
// call that the whole-module pass turns into a coroutine suspend point.
struct SuspendPoint {
  bool await_ready() const noexcept { return false; }
  void await_suspend(std::coroutine_handle<>) const noexcept {}
  void await_resume() const noexcept {}
};

#define FORKABLE_SUSPEND co_await SuspendPoint {}

struct Task {
  struct promise_type {
    int result = 0;
    Task get_return_object() {
      return Task{std::coroutine_handle<promise_type>::from_promise(*this)};
    }
    std::suspend_never initial_suspend() noexcept { return {}; }
    std::suspend_always final_suspend() noexcept { return {}; }
    void return_value(int value) noexcept { result = value; }
    void unhandled_exception() {}
  };

  std::coroutine_handle<promise_type> handle;

  bool resume() {
    handle.resume();
    return handle.done();
  }

  int result() const { return handle.promise().result; }
};

static Task compute(int seed) {
  int first = seed + 1;
  FORKABLE_SUSPEND;
  int second = first * 2;
  FORKABLE_SUSPEND;
  co_return second + first;
}

extern "C" int run_toy(int seed) {
  Task task = compute(seed);
  task.resume();
  task.resume();
  task.resume();
  return task.result();
}
