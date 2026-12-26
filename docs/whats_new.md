# New features in nanopb 1.0

This document showcases new features in nanopb 1.0 that are not immediately visible, but
that you may want to take advantage of.

A lot of effort has been spent in retaining backwards and forwards
compatibility with previous nanopb versions. For a list of breaking
changes, see [migration document](migration.md).

## Encode and decode contexts

Previously used `pb_istream_t` and `pb_ostream_t` types have been
expanded into `pb_decode_ctx_t` and `pb_encode_ctx_t`. The substream
implementation has been modified so that it is now safe to [expand
the contexts with custom fields](concepts.md#extensible-structures).
The `ctx` pointer passed to user callbacks is always the same value that
was passed to `pb_decode()`.

For example, this is now allowed:

     typedef struct {
        pb_decode_ctx_t ctx;
        ...
        my_type_t extra_stuff;
        ...
     } my_dec_ctx_t;

     bool callback(pb_decode_ctx_t *ctx, const pb_field_t *field, void **arg)
     {
        my_dec_ctx_t *myctx = (my_dec_ctx_t*)ctx;

        ... use myctx.extra_stuff ...
     }

     bool decode(pb_byte_t *buf, size_t msglen)
     {
        my_dec_ctx_t ctx;
        MyMessage msg;
        if (!pb_init_decode_ctx_for_buffer(&ctx.ctx, buf, msglen)) return false;
        if (!pb_decode(&ctx.ctx, MyMessage_fields, &msg)) return false;

        ...
     }

Note that this does not apply to backwards compatibility functions
`pb_make_string_substream` and `pb_close_string_substream` which still make
a full copy of the context structure. These legacy functions are only enabled
when [`PB_API_VERSION` build option](reference_buildopt.md#api-version-compatibility-flag) is defined.

## API updater script

Porting from earlier nanopb versions to 1.0 is easiest done using [tools/nanopb_api_updater.py](../tools/nanopb_api_updater.py) conversion script.
It automatically processes C source code and header files to make the required changes.
Effort has been made to make the conversion as robust as possible, and the script attempts to retain all existing code formatting such as indentation style.

Binary packages include `generator-bin/nanopb_api_updater` (`nanopb_api_updater.exe` on Windows).
It updates files in place. Use `generator-bin/nanopb_api_updater --stdout main.c` to preview the changes.
Only the Python script requires installing the `tree-sitter` and `tree-sitter-c` packages.

List of conversions that the script is able to perform automatically:

* Include path changes:
   * `#include <pb.h>` -> `#include <nanopb/pb.h>`
   * `#include <pb_encode.h>` -> `#include <nanopb/pb_encode.h>`
   * `#include <pb_decode.h>` -> `#include <nanopb/pb_decode.h>`
   * `#include <pb_common.h>` -> `#include <nanopb/pb_common.h>`
* Type name changes:
   * `pb_field_t` -> `pb_field_iter_t`
   * `pb_istream_t` -> `pb_decode_ctx_t`
   * `pb_ostream_t` -> `pb_encode_ctx_t`
* Function name and signature changes:
   * `pb_istream_from_buffer()` -> `pb_init_decode_ctx_for_buffer()`
   * `pb_ostream_from_buffer()` -> `pb_init_encode_ctx_for_buffer()`
   * `pb_decode_delimited()` -> `pb_decode()` with context flags
   * `pb_encode_delimited()` -> `pb_encode()` with context flags
   * `pb_decode_noinit()` -> `pb_decode()` with context flags
   * `pb_decode_ex()` -> `pb_decode()` with context flags
   * `pb_encode_ex()` -> `pb_encode()` with context flags
   * `pb_make_string_substream()` -> `pb_decode_open_substream()`
   * `pb_close_string_substream()` -> `pb_decode_close_substream()`
   * `pb_release()` now takes context argument (can be NULL)
* Struct member name changes:
   * `pb_istream_t.state` -> `pb_decode_ctx_t.stream_callback_state`
   * `pb_ostream_t.state` -> `pb_encode_ctx_t.stream_callback_state`
* Define name changes:
   * Feature macros `#ifndef PB_NO_xxxx` are replaced `#if !PB_NO_xxxx`
   * `#ifdef PB_ENABLE_MALLOC` -> `#if !PB_NO_MALLOC`
   * `SIZE_MAX` -> `PB_SIZE_MAX` only in arguments to `pb_init_de/encode_ctx_for_callback()`
   * `PB_BIND()` descriptor length argument is now `S` or `L`
* Other changes:
   * Manual `pb_istream_t` construction is changed to `pb_init_decode_ctx_for_callback()`, but manual editing is needed to account for [new stream callback function signature](migration.md#stream-callback-function-signature-changed). Compilation error alerts when this is needed.
   * Manual `pb_ostream_t` construction is changed to `pb_init_encode_ctx_for_callback()`

Required manual changes:

* Build system must be updated to find nanopb source code under `src/` instead of nanopb root directory.
* Build system must be updated to use include path `include/` instead of nanopb root directory.

## Per-context memory allocator support

Dynamic memory allocation can now be configured separately for each `pb_decode_ctx_t`.
This allows easier use of e.g. arena allocators, or enabling dynamic allocation only for some messages.
If no per-context allocator is given, default allocator is used, unless `PB_NO_DEFAULT_ALLOCATOR` is set.

## Per-context field callbacks

[Field callbacks](concepts.md#field-callbacks) are a central feature of nanopb, used to handle field data without first storing it in a intermediate message structure field.

The original design of nanopb stored field callbacks in a `pb_callback_t` struct inside message structures. This caused issues with `oneof` fields and was prone to security issues.

Nanopb 0.4 added support for name bound callbacks. These fixed the previous problems, but allowed only one callback function for each message type. This caused problems when the same message type was handled in different contexts in the same application.

Nanopb 1.0 retains support for the previous two methods, but adds a context-bound field callback. This function pointer is stored in `pb_decode_ctx_t` and `pb_encode_ctx_t` and receives a call for each callback field in any type of message.

It is expected that either name-bound or context-bound callbacks will suit all users, and struct-bound callbacks will eventually be deprecated. For now, they can be disabled using `PB_NO_STRUCT_FIELD_CALLBACK` to reduce code size.

## Direct pointer to raw bytes data

It is a common task to embed externally allocated data to a `bytes` field in a protobuf message.
Previously this required the use of field callbacks.

In nanopb-1.0, the type of `bytes` field with generator option `(nanopb).type = FT_POINTER` set was changed to a new `pb_bytes_t` structure:

   struct pb_bytes_s {
      pb_size_t size;
      pb_byte_t *bytes;
   };

When encoding, the `bytes` member can now be set to point to any block of memory.
This works even without dynamic allocation support.

When decoding, the decoder allocates `bytes` using the dynamic allocator.
Alternatively field callbacks can be used for custom decoding implementation.

## Single-pass encoding

Previously nanopb handled recursive messages in multiple passes.
The size of each submessage had to be calculated first before encoding the submessage data.
The overhead of this grew very large if messages were deeply nested.

In nanopb-1.0, the encoding always happens in a single pass when encoding into memory buffers.
This is done by patching in the submessage length prefix after the submessage data has been written.

## Buffered callback streams

Nanopb-1.0 prioritizes performance with memory buffers (`pb_init_decode_ctx_for_buffer()` / `pb_init_encode_ctx_for_buffer()`).
A memory buffer can be optionally provided for callback streams to benefit from the optimizations.

Best performance is achieved when the memory buffer is large enough to fit the encoded representation of the largest top-level submessage and its field tag.

## Better control over stack memory usage

Previously nanopb handled message nesting using recursive functions in C.
This often resulted in large stack memory usage, as a lot of stack variables were retained for each recursion level.

In nanopb-1.0 message nesting is instead handled using a new `pb_walk()` function.
This uses a software stack to store only the mandatory information for each message level.

## More granular feature disabling

Previously some [feature flags](reference_buildopt.md#feature-disable-flags) were negative when defined (such as `PB_BUFFER_ONLY`) and others positive (`PB_ENABLE_MALLOC`). In nanopb-1.0, the feature flags such as `PB_NO_STREAM_CALLBACK` have a value, which disables a feature when non-zero.

All features are enabled by default.
This simplifies building shared libraries, where ABI compatibility relies on a common configuration between built object files.

Features can be disabled individually, or `PB_MINIMAL` can be defined to disable all features by default.
In that case, individual features can be enabled by defining e.g. `PB_NO_STREAM_CALLBACK` to 0.

Build configuration can now be done in a separate `pb_config.h` file, if preferred.

## Disabling recursion and function pointers

The original design of nanopb relied heavily on recursion and function pointers.
Both of these are difficult for static code analysis tools to reason about, and are often forbidden in safety-critical code.

In nanopb-1.0 it is now possible to define `PB_NO_RECURSION` and `PB_NO_FUNCTION_POINTERS`.
Basic message encoding and decoding is supported, up to a predefined `PB_MESSAGE_NESTING` limit.
Callbacks are currently not supported without function pointers.
