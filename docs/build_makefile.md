# Makefiles

The `extra/nanopb.mk` file provides GNU Make rules for generating `.pb.c` and `.pb.h` files.
First install the [generator dependencies](installation.md#running-from-nanopb-source-folder).
Copy `simple.c` and `simple.proto` from [examples/simple](https://github.com/nanopb/nanopb/tree/master/examples/simple) into an empty directory.

Save the following as `Makefile` alongside the two files, using a tab before `$(CC)`:

```makefile
include $(NANOPB_ROOT)/extra/nanopb.mk

CPPFLAGS += -I$(NANOPB_INCLUDE)
SOURCES = simple.c simple.pb.c $(NANOPB_CORE)

simple: $(SOURCES) simple.pb.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SOURCES) $(LDFLAGS) $(LDLIBS) -o $@
```

Build and run the example on Linux:

```sh
make NANOPB_ROOT=/path/to/nanopb
./simple
```

The program prints `Your lucky number was 13!`.

Make generates both files from `simple.proto` before compiling the application.
If `simple.options` exists in the same directory, Make also checks it for changes.

For an existing firmware project, add `$(NANOPB_CORE)` and the generated `.pb.c` files to your sources.
Add `$(NANOPB_INCLUDE)` to the compiler's include path and make each object that includes a generated header depend on that header.
This lets parallel builds generate the header before the compiler needs it.
