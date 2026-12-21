# Push All Now, Ignore Conflicts

Push All Now, Ignore Conflicts, or PANIC for short, is a small, CPU-light IDE with a graphical git UI. C++20, Qt 6, Linux.

See [TODO.md](TODO.md) for the plan.

# Build

``` bash
cmake -S . -B build -G Ninja
cmake --build build
./build/panic
``` 
