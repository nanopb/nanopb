# Nanopb: Basic concepts

The nanopb library design is based on the following basic concepts:

1. **[Protobuf schema files](#protobuf-schema-files):** Defines the message types, portable across all protobuf libraries.
2. **[Streams](#streams):** Encoded message data can be either stored in a memory buffer, or written/read directly from a custom stream callback function.
3. **[Memory allocation](#memory-allocation):** Nanopb prefers static memory allocation, but supports dynamic allocation.
4. **[Field callbacks](#field-callbacks):** Field callbacks provide low-level access to message data for direct processing, making it possible to handle messages larger than what fit in available RAM.
5. **[Extensible structures](#extensible-structures)**: Nanopb structures can be extended to store custom data for callbacks.
6. **[Return values and error handling](#return-values-and-error-handling):** Nanopb uses boolean return type for functions and optional error message variable.
7. **[Static assertions](#static-assertions):** Compile-time checking of data type bounds.
8. **[Message descriptors](#message-descriptors):** Nanopb's internal representation of data layout in the structures.

## Protobuf schema files

All [Protocol Buffers](https://protobuf.dev/) implementations use `.proto` files to describe the
message format. The point of these files is to be a portable interface description language.
The encoded message format is compatible between all libraries, even if they run on different platforms.

### Compiling .proto files for nanopb

Nanopb comes with a Python script to generate `.pb.c` and
`.pb.h` files from the `.proto` definition:

    user@host:~$ nanopb/generator/nanopb_generator.py message.proto
    Writing to message.pb.h and message.pb.c

Internally this script uses Google `protoc` to parse the input file.
If you do not have it available, you may receive an error message.
See [installation.md](installation.md) for installation instructions.

### Generated C structures

For each message type in the `.proto` file, nanopb_generator defines a C structure in the `.pb.h` file:

    message MyMessage {
        required int32 myfield = 1;
    }

becomes

    typedef struct MyMessage {
        int32_t myfield;
    } MyMessage;

### Modifying generator behaviour

Using generator options, you can set maximum sizes for fields in order
to allocate them statically. The preferred way to do this is to create
an .options file with the same name as your .proto file:

    # Foo.proto
    message Foo {
       required string name = 1;
    }

    # Foo.options
    Foo.name max_size:16

See [Generator options](reference_generator.md) and [Supported protobuf features](proto_features.md) for more information.

## Streams

Simplest way to process protobuf messages is to store the encoded message in a memory buffer.
If the messages being processed are large or the system is very limited in RAM, an alternative
is to read or write the messages directly from an external device using a stream callback function.

The input or output streams are part of the context types `pb_decode_ctx_t` and `pb_encode_ctx_t`.
To provide a custom input stream callback, use `pb_init_decode_ctx_for_callback()` for initialization.
Nanopb will then call your function every time it needs to read data during decoding.
Similarly `pb_init_encode_ctx_for_callback()` takes a callback function pointer for writing out the encoded message data.

See [pb_decode_ctx_read_callback_t](reference_pb_decode_h.md#pb_decode_ctx_read_callback_t) and
[pb_encode_ctx_write_callback_t](reference_pb_encode_h.md#pb_encode_ctx_write_callback_t) for details on the stream callback functions.

## Memory allocation

Embedded systems often prefer static allocation when possible.
The main benefit is in systems with low amount of RAM memory, where issues such as memory fragmentation could cause unexpected failures at runtime.
Static allocation allows verifying memory availability at compile time.

To permit message structures to be statically allocated, nanopb provides [generator options](reference_generator.md) for specifying the maximum size and count of e.g. string and array fields.

For larger systems and more complex messages, dynamic allocation may be preferred.
Nanopb 1.0 enables dynamic allocation support by default unless `PB_NO_MALLOC` is set.

By default dynamic memory is managed using `pb_realloc()` and `pb_free()`, which map to libc `realloc()` and `free()` by default.
Optionally `pb_allocator_t` in `pb_decode_ctx_t` can be used to specify a custom allocator before calling `pb_decode()`.

Nanopb tries to determine the final size of arrays at decode time, but that is not always possible.
When necessary, `realloc()` is used to resize an existing allocation when new entries are added.
Some memory allocators support resizing existing allocations, while others always make a new allocation and copy the old data.
Nanopb works with any standards-compliant `realloc()` implementation, but performance is better if in-place resizing of allocations is supported.

Dynamic allocation is only used for fields where `(nanopb).type` generator option is set to `FT_POINTER`.

## Field callbacks

The easiest way to handle repeated fields is to specify a maximum size for
them, as shown in the previous section. However, sometimes you need to be
able to handle arrays with unlimited length, possibly larger than available
RAM memory.

For these cases, nanopb provides a callback interface. Nanopb core invokes
the callback function when it gets to the specific field in the message.
Your code can then handle the field in custom ways, for example decode
the data piece-by-piece and store to filesystem.

It is recommended to read
[Google Protobuf Encoding Specification](https://developers.google.com/protocol-buffers/docs/encoding)
to better understand the low-level protobuf encoding that the callbacks process.

The implementation of callbacks has evolved over the years. Currently
there are three supported callback mechanisms:

* **Context-bound callbacks**: A single callback function is given in `pb_decode_ctx_t` or `pb_encode_ctx_t` and handles all callback-type fields.
* **Name-bound callbacks**: Callback function has a defined name such as `MyMessage_callback()` which is bound at compile time and handles all callback fields within the message.
* **Struct-bound callbacks (deprecated)**: Callback function is defined in a `pb_callback_t` inside the message structure. This causes problems with `oneof` fields and has been prone to security bugs in the past.

The feature disable macros `PB_NO_CONTEXT_FIELD_CALLBACK`, `PB_NO_NAME_FIELD_CALLBACK` and `PB_NO_STRUCT_FIELD_CALLBACK` can be used to disable unnecessary methods to save code size.

Field callbacks are only used for fields where `(nanopb).type` generator option is set to `FT_CALLBACK`.
Context-bound callback function is also called for any unknown fields.

The actual behavior of the callback function is different in encoding
and decoding modes. In encoding mode, the callback is called once and
should write out everything, including field tags. In decoding mode, the
callback is called repeatedly for every data item.

### General rules for encoding callbacks

When encoding, the callback should write out complete fields, including
the wire type and field number tag. It can write as many or as few
fields as it likes. For example, if you want to write out an array as
`repeated` field, you should do it all in a single call.

Usually you can use [pb_encode_tag_for_field](reference_pb_encode_h.md#pb-encode-tag-for-field) to
encode the wire type and tag number of the field. However, if you want
to encode a repeated field as a packed array, you must call
[pb_encode_tag](reference_pb_encode_h.md#pb-encode-tag) instead to specify a
wire type of `PB_WT_STRING`.

If the callback is used in a submessage and encoding target is not a memory buffer,
the callback will be called multiple times during a single call to `pb_encode()` in order to calculate submessage size prefixes.
In this case, it must produce the same amount of data every time, or the encoding process will error out.
When `pb_init_encode_ctx_for_buffer()` is used or the callback is on the top level, it is called only once.

### General rules for decoding callbacks

When decoding, the callback receives a length-limited context that
reads the contents of a single field. The field tag has already been
read. For `string` and `bytes`, the length value has already been
parsed, and is available at `ctx->bytes_left`.

The callback will be called multiple times for repeated fields. For
packed fields, you can either read multiple values until the stream
ends, or leave it to `pb_decode()` to call your
function over and over until all values have been read.

### Context-bound callbacks

The field callbacks functions are set as part of `pb_decode_ctx_t` and `pb_encode_ctx_t` structures:

    typedef bool (*pb_encode_ctx_field_callback_t)(pb_encode_ctx_t *ctx, const pb_field_iter_t *field);
    pb_encode_ctx_field_callback_t field_callback;
    void *field_callback_state;

    typedef bool (*pb_decode_ctx_field_callback_t)(pb_decode_ctx_t *ctx, const pb_field_iter_t *field);
    pb_decode_ctx_field_callback_t field_callback;
    void *field_callback_state;

The callback should check which fields it wants to handle.
For unhandled fields, return `true` to continue processing.

    bool my_encode_callback(pb_encode_ctx_t *stream, const pb_field_iter_t *field)
    {
        if (field->descriptor == &SubMessage_msg &&
            field->tag == SubMessage_stringvalue_tag)
        {
            char *str = "Hello world!";
            return pb_encode_tag_for_field(stream, field) &&
                   pb_encode_string(stream, (uint8_t*)str, strlen(str));
        }

        return true;
    }

The `field_callback_state` pointer in the context can be used to pass custom data to the field callback.
Additionally, the generator option `callback_datatype` can be used to generate custom field types inside the message struct, which can
then be accessed at `field->pData`. By default this generates name-bound callbacks, so to use context-bound callbacks you
need to additionally specify `name_bound_callbacks = false`.

See [tests/callbacks/encode_ctx_callbacks.c](../tests/callbacks/encode_ctx_callbacks.c) and
[tests/callbacks/decode_ctx_callbacks.c](../tests/callbacks/decode_ctx_callbacks.c) for examples of context-bound field callbacks.

### Name-bound callbacks

When the `callback_datatype` or `callback_function` generator options are given, the generator automatically
creates a prototype for a callback function for each message:

    extern bool MyMessage_callback(pb_decode_ctx_t *istream, pb_encode_ctx_t *ostream, const pb_field_iter_t *field);

Typically this feature is used by setting `callback_datatype` to e.g. `void\*` or even a struct type used to store encoded or decoded data. This can then be accessed at `field->pData`.

The callback should check which fields it wants to handle.
For unhandled fields, return `true` to continue processing.
If you want to mix struct-bound and name-bound callbacks, you can call `pb_default_field_callback()` for unhandled fields.

    bool MyMessage_callback(pb_decode_ctx_t *istream, pb_encode_ctx_t *ostream, const pb_field_iter_t *field)
    {
        if (!ostream) return true; // Only encode callbacks implemented here

        if (field->tag == SubMessage_stringvalue_tag)
        {
            char *str = "Hello world!";
            return pb_encode_tag_for_field(stream, field) &&
                   pb_encode_string(stream, (uint8_t*)str, strlen(str));
        }

        return true;
    }

See [tests/callbacks/encode_name_callbacks.c](../tests/callbacks/encode_name_callbacks.c) and
[tests/callbacks/decode_name_callbacks.c](../tests/callbacks/decode_name_callbacks.c) for examples of name-bound field callbacks.

### Struct-bound callbacks

The oldest field callback implementation in nanopb uses a `pb_callback_t` structure which is stored in the message:

    struct pb_callback_s {
        union {
            bool (*decode)(pb_decode_ctx_t *ctx, const pb_field_iter_t *field, void **arg);
            bool (*encode)(pb_encode_ctx_t *ctx, const pb_field_iter_t *field, void * const *arg);
        } funcs;
        void *arg;
    };

The callback function pointers are set prior to calling `pb_decode()` or `pb_encode()`.
The `arg` pointer can be used to pass custom data to the callbacks.

Struct-bound callbacks have a fundamental design problem.
Because the function pointers are stored inside the message struct, they are not easily accessible when `oneof` or `repeated` fields are used.
Any buffer overflow issues in user or nanopb code are also more likely to result in exploitable security issues when function pointers may get overwritten.

See [tests/callbacks/encode_struct_callbacks.c](../tests/callbacks/encode_struct_callbacks.c) and
[tests/callbacks/decode_struct_callbacks.c](../tests/callbacks/decode_struct_callbacks.c) for examples of struct-bound field callbacks.

## Extensible structures

Nanopb can be customized and extended by specifying callback functions for e.g. fields, streams and memory allocation.
Often there is a need to pass extra information from the user code that calls nanopb to the user code inside the callback function.

Nanopb provides two ways to do this:
1. A free `void*` state pointer reserved for the purpose in `pb_encode_ctx_t`, `pb_decode_ctx_t` and `pb_allocator_t`.
2. The context and allocator structures can be extended by user code.

Extending a structure in C means creating a new `struct` where the first member variable is the original structure:

    struct arena_allocator_t {
        pb_allocator_t allocator;
        void *arena;
        size_t arena_size;
        ....
    };

The C standard guarantees that the pointers to whole structure and to first member variable are equal. You can then pass the `pb_allocator_t*` to nanopb, and cast it back to `arena_allocator_t` in your own code.

See [tests/custom_allocator/arena_allocator.h](../tests/custom_allocator/arena_allocator.h) for an example on how to use an extended structure to implement a custom memory allocator for nanopb.

## Return values and error handling

Most functions in nanopb return `bool`: `true` means success, `false` means failure.

The encoding and decoding contexts have a `errmsg` variable for a textual error message.
This is meant primarily as a debugging aid, and can be disabled with the build option `PB_NO_ERRMSG`.
There are helper macros `PB_GET_ERROR`, `PB_SET_ERROR` and `PB_RETURN_ERROR` for accessing the `errmsg` member variable.

Common error messages are:

* **"array overflow"**:           Number of array entries exceeds the specified `max_count`.
* **"bytes overflow"**:           Length of a `bytes` field exceeds the specified `max_size`.
* **"callback failed"**:          Field callback returned `false` without setting `errmsg`.
* **"embedded null in string"**: String data contained a null byte, which cannot be represented in a C string.
* **"end-of-stream"**:            Input data ended at the middle of a protobuf element.
* **"failed to set defaults"**:   Internal error when decoding the default value for a field.
* **"fixed_count mismatch"**:     Decoded length didn't match the size of a `fixed_count` array.
* **"fixed_length mismatch"**:    Decoded length didn't match a `fixed_length` bytes field.
* **"invalid data_size"**:        Internal error or using `uint64_t` with `PB_WITHOUT_64BIT` set.
* **"invalid extension"**:        The `pb_extension_t` in a message did not point to a valid descriptor or had no destination.
* **"invalid field type"**:       Internal error or corrupted message descriptor data.
* **"invalid oneof tag"**:        The value of `which_` for a `oneof` doesn't match any member.
* **"invalid utf8"**:             String data was not valid UTF-8 encoded text.
* **"io error"**:                 Stream callback returned `false` without setting `errmsg`.
* **"max_depth exceeded"**:       Message hierarchy depth exceeded `PB_MESSAGE_NESTING_MAX`.
* **"missing required field"**:   A field with proto2 `required` specifier was not present in a message.
* **"need buffer"**:              Temporary buffer must be given to `pb_init_decode_ctx_for_callback()`.
* **"no allocator"**:             `PB_NO_DEFAULT_ALLOCATOR` was set and no context allocator was provided.
* **"no malloc support"**:        `PB_NO_MALLOC` was set and `FT_POINTER` field was being decoded.
* **"null descriptor"**:          Internal error or corrupted message descriptor data.
* **"onepass flush"**:            `pb_flush_write_buffer()` call during one-pass sizing (usually internal error).
* **"realloc failed"**:           Allocator returned `NULL`, typically indicating out-of-memory condition.
* **"recursion disabled"**:       `PB_NO_RECURSION` is set and `PB_MESSAGE_NESTING` was exceeded.
* **"size too large"**:           Memory allocation would exceed the limits of `pb_size_t` type.
* **"sizing failed"**:            Internal error when computing submessage size.
* **"stackframe too large"**:     Internal error, single frame exceeded `PB_WALK_STACK_SIZE`.
* **"stream full"**:              Stream `max_size` was hit when encoding.
* **"string overflow"**:          Length of a `string` field exceeds the specified `max_size`.
* **"struct_size mismatch"**:     Structure passed to `pb_en/decode()` did not match the descriptor.
* **"submsg size changed"**:      Field callback wrote different amount of data on second pass.
* **"unterminated string"**:      C string in the message structure does not have terminating 0-byte.
* **"varint overflow"**:          Value of decoded `varint` exceeds the limits of the structure field datatype.
* **"wrong tag"**:                Internal error when decoding a repeated pointer field.
* **"wrong wire type"**:          Decoded `wire_type` didn't match the expected type of the field.
* **"zero tag"**:                 Tag number 0 is forbidden in protobuf (maybe `msglen` is wrong?)

Errors that cannot necessarily be detected by nanopb include:

* **Invalid protobuf data**: Many types of corruption will just result in incorrect data contents being decoded.
* **Incorrect message length**: If the message ends between protobuf elements, it is a valid message with just some fields missing.
* **Stack overflow**: There is no standard C mechanism to detect running out of stack. `PB_MAX_MESSAGE_NESTING` and `PB_NO_RECURSION` can be used to limit stack usage.

## Static assertions

Nanopb code uses static assertions to check size of structures at the compile
time. The `PB_STATIC_ASSERT` macro is defined in `pb.h`. If ISO C11 standard
is available, the C standard `_Static_assert` keyword is used, otherwise a
negative sized array definition trick is used.

Common reasons for static assertion errors are:

1. `FIELDINFO_DOES_NOT_FIT_width2_field`:
    Message descriptor uses short format, but one of the field values is too
    large for this. Normally the generator will automatically recognize if the
    large format is needed. Often this error can be resolved by giving all
    `.proto` files as argument to `nanopb_generator.py` at the same time, to
    ensure submessage definitions are found. Alternatively
    `(nanopb).descriptorsize = DS_LARGE` option can be given manually.

2. `FIELDINFO_DOES_NOT_FIT_width5_field`:
    Message descriptor does not fit the larger format. Usually this means
    a bug in nanopb code and should be reported as such.

3. `DOUBLE_MUST_BE_8_BYTES`:
    Some platforms, most notably AVR, do not support the 64-bit `double` type,
    only 32-bit `float`. The compile time option `PB_CONVERT_DOUBLE_FLOAT` can
    be defined to convert between the types automatically. The conversion
    results in small rounding errors and takes unnecessary space in transmission,
    so changing the `.proto` to use `float` type is often better.

4.  `INT64_T_WRONG_SIZE`:
    The `stdint.h` system header is incorrect for the C compiler being used.
    This can result from erroneous compiler include path.
    If the compiler actually does not support 64-bit types, the compile time
    option `PB_WITHOUT_64BIT` can be used.

5.  `variably modified array size`:
    The compiler used has problems resolving the array-based static assert at
    compile time. Try setting the compiler to C11 standard mode if possible.
    If static assertions cannot be made to work on the compiler used, the
    compile-time option `PB_NO_STATIC_ASSERT` can be specified to turn them off.

## Message descriptors

For using the `pb_encode()` and `pb_decode()` functions, you need a
description of all the fields contained in a message. This description
is usually autogenerated from .proto file.

For example this submessage in the Person.proto file:

~~~~ protobuf
message Person {
    message PhoneNumber {
        required string number = 1 [(nanopb).max_size = 40];
        optional PhoneType type = 2 [default = HOME];
    }
}
~~~~

This in turn generates a macro list in the `.pb.h` file:

    #define Person_PhoneNumber_FIELDLIST(X, a) \
    X(a, STATIC,   REQUIRED, STRING,   number,            1) \
    X(a, STATIC,   OPTIONAL, UENUM,    type,              2)

Inside the `.pb.c` file there is a macro call to
`PB_BIND`:

    PB_BIND(Person_PhoneNumber, Person_PhoneNumber, AUTO)

These macros will in combination generate `pb_msgdesc_t`
structure and associated lists:

    const uint32_t Person_PhoneNumber_field_info[] = { ... };
    const pb_msgdesc_t * const Person_PhoneNumber_submsg_info[] = { ... };
    const pb_msgdesc_t Person_PhoneNumber_msg = {
      2,
      Person_PhoneNumber_field_info,
      Person_PhoneNumber_submsg_info,
      Person_PhoneNumber_DEFAULT,
      NULL,
    };

The encoding and decoding functions take a pointer to this structure and
use it to process each field in the message.
