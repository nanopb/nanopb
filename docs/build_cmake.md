# CMake

The `FindNanopb.cmake` module builds the nanopb runtime and generates C files from your `.proto` files.
For a first build, follow the [installation instructions](installation.md#running-from-nanopb-source-folder) for the generator dependencies.
Copy `simple.c` and `simple.proto` from [examples/simple](https://github.com/nanopb/nanopb/tree/master/examples/simple) into an empty directory.

Save the following as `CMakeLists.txt` next to those two files:

```cmake
cmake_minimum_required(VERSION 3.15)
project(simple C)

list(APPEND CMAKE_MODULE_PATH "${NANOPB_SRC_ROOT_FOLDER}/extra")
find_package(Nanopb REQUIRED MODULE)
nanopb_generate_cpp(TARGET messages simple.proto)

add_executable(simple simple.c)
target_link_libraries(simple PRIVATE messages)
```

Pass the path to the nanopb source tree when you configure the project:

```sh
cmake -S . -B build -DNANOPB_SRC_ROOT_FOLDER=/path/to/nanopb
cmake --build build
./build/simple
```

With a single-configuration generator on Linux, the last command prints `Your lucky number was 13!`.

The `messages` target compiles `simple.pb.c` and makes the build directory containing `simple.pb.h` available to the application.
It also links the `nanopb` target, so you don't need to add the runtime sources or include directories to `simple`.

If you use a `simple.options` file, put it next to `simple.proto` before configuring.
Run CMake again if you add the options file later. Subsequent edits to either file trigger regeneration on the next build.
