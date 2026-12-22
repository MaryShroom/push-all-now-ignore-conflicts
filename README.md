# Push All Now, Ignore Conflicts

Push All Now, Ignore Conflicts, or PANIC for short, is a small, CPU-light IDE with a graphical git UI. C++20, Qt 6, Linux.

See [TODO.md](TODO.md) for the plan.

# Build

``` bash
cmake -S . -B build -G Ninja
cmake --build build
./build/panic
``` 

## Idle CPU check

`tools/idle-cpu.sh -p "$(pidof panic)" -s 10` reports CPU and wakeups while PANIC sits idle.
