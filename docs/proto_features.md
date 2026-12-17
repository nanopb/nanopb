# Nanopb: Supported protobuf features

This section of the documentation lists the [Protocol Buffers](https://protobuf.dev/) features supported by nanopb and provides specific guidance on how to use them.

## Protocol buffers versions

The protobuf specification has gone through several versions over the years.
Currently nanopb supports the following versions:

* [proto2](https://protobuf.dev/programming-guides/proto2/): The first public protobuf specification from 2008, with `required` and `optional` fields.
* [proto3](https://protobuf.dev/programming-guides/proto3/): Released in 2016, `proto3` replaces the required and optional field types with singular fields. Later `optional` fields were added back.
* [editions](https://protobuf.dev/programming-guides/editions/): Released in 2023, editions allow combining features from different protobuf versions. Nanopb currently supports editions `2023` and `2024`.

Internally the encoding of all versions is very similar, and most of the differences are in how field presence is determined. Nanopb maps the different presence rules to C structures as follows:

| Protobuf version  | Field type  | C structure        | Field presence rule |
|-------------------|-------------|--------------------|---------------------|
|`proto2`           |`required`   | `int32_t field;`   | Always present on encoding, error message if missing on decode.
|`proto2` / `proto3`|`optional`   | `bool has_field;` `int32_t field;` | Present if `has_field` is true.
|`proto3`           |(singular)   | `int32_t field;`   | Present if non-zero, or always with encode context flag `PB_ENCODE_CTX_FLAG_IMPLICIT_PRESENT`.
|(any)              |`repeated`   | `pb_size_t field_count;` `int32_t field[...];` | Present if count is non-zero.

Field presence rules in nanopb can be customized with generator option `proto3`, build option `PB_NO_REQUIRED_FIELD_CHECK` and encode context flag `PB_ENCODE_CTX_FLAG_IMPLICIT_PRESENT`.

## Numerical data types

Nanopb supports all of the protobuf numerical data types. The default mapping to C datatypes is shown below:

| Protobuf   | C structure |
|------------|-------------|
| `bool`     | `bool`      |
| `int32`    | `int32_t`   |
| `sint32`   | `int32_t`   |
| `uint32`   | `uint32_t`  |
| `int64`    | `int64_t`   |
| `sint64`   | `int64_t`   |
| `uint64`   | `uint64_t`  |
| `fixed32`  | `uint32_t`  |
| `sfixed32` | `int32_t`   |
| `fixed64`  | `uint64_t`  |
| `sfixed64` | `int64_t`   |
| `float`    | `float`     |
| `double`   | `double`    |

Protocol buffers does not natively have support for 8- or 16-bit datatypes.
Nanopb has a custom option `int_size` that can be used to freely specify the size of integer generated in the C structure. The encoding in protobuf format remains compatible with the original type, and value range is checked by nanopb on decoding.

Some embedded platforms lack support for 64-bit integer or floating point types.
The [build options](reference_buildopt.md) `PB_WITHOUT_64BIT` and `PB_CONVERT_DOUBLE_FLOAT` can be used when needed.

## String data type

By default, the protobuf `string` data type maps to a statically allocated `char mystring[]` in the C message structure. For static allocation, it is necessary to know the maximum length of the string at compile time. This can be provided using `max_size` [generator option](reference_generator.md):

    message MyMessage {
        string my_name = 2;
        string my_date = 3 [(nanopb).max_size = 10];
    }

gives in the generated `.pb.h` the following structure:

    /* Default sizes for fields. Can be overridden using compiler settings */
    /* or using nanopb_generator options. */
    #ifndef MyMessage_my_name_max_size
    #define MyMessage_my_name_max_size 32
    #endif

    /* Struct definitions */
    typedef struct MyMessage {
        char my_name[MyMessage_my_name_max_size];
        char my_date[10];
    } MyMessage;

When the maximum size is not provided in the `.proto` file, the generator creates a C preprocessor `#define` symbol. The end effect is the same, causing the C compiler to allocate fixed amount of storage for the string. The nanopb decoder code knows this length through the message descriptor and will give an error if the value in the decoded message is longer than this.

C strings are terminated with a null byte and nanopb enforces this.
For this reason a field with `max_size = 10` can store at most 9 characters.
The alternative option `max_length = 9` automatically adds one byte to the size.

If you cannot determine a suitable maximum size for the string, you can instead specify `(nanopb).type` as `FT_POINTER` or `FT_CALLBACK` to use [dynamic memory allocation](concepts.md#memory-allocation) or [field callbacks](concepts.md#field-callbacks).

Protobuf specification requires that string contents is valid UTF-8 encoded text.
Nanopb checks this on encoding and decoding since version 1.0.
Build option `PB_NO_VALIDATE_UTF8` or context settings `PB_DECODE_CTX_FLAG_NO_VALIDATE_UTF8` and `PB_ENCODE_CTX_FLAG_NO_VALIDATE_UTF8` can be used to disable the validation if needed.

## Bytes data type

The protobuf `bytes` data type is meant for arbitrary binary data.
In nanopb it maps to a generated structure:

    typedef struct MyMessage_my_data_t {
        pb_size_t size;
        pb_byte_t bytes[MyMessage_my_data_max_size];
    } MyMessage_my_data_t;

    typedef struct MyMessage {
        MyMessage_my_data_t my_data;
    } MyMessage;

Similarly to string fields described above, the maximum size can be set using either the C preprocessor symbol or using `max_size` [generator option](reference_generator.md).
Unlike strings, there is no null terminator and the length of the data is indicated by the `size` member.

For `FT_POINTER` fields, the structure used contains a pointer to the data payload:

    typedef struct pb_bytes_s {
        pb_size_t size;
        pb_byte_t *bytes;
    } pb_bytes_t;

### Fixed-length bytes fields

The nanopb-specific generator option `fixed_length` removes the separate `size` field.
Instead, the bytes field is simply a `pb_byte_t` array in the structure.

The length of the fixed length bytes field is always equal to its maximum size.
When decoding, nanopb will give an error if the data length in the message does not match the `max_size` specified.
The encoded representation remains compatible with other protobuf libraries, as long as the data length matches.

## Repeated fields

Repeated fields map to a C array, or in the case of strings, array of character arrays.

    message MyMessage {
        repeated int32 my_numbers = 1;
        repeated string my_names = 2;
    }

gives the C structure

    typedef struct MyMessage {
        pb_size_t my_numbers_count;
        int32_t my_numbers[MyMessage_my_numbers_max_count];
        pb_size_t my_names_count;
        char my_names[MyMessage_my_names_max_count][MyMessage_my_names_max_size];
    } MyMessage;

The array size can be specified by defining the preprocessor symbol or by giving the generator option `max_count`. During decoding, nanopb gives an error if the number of items would exceed the array size.

If you cannot determine a suitable maximum size for the array, you can instead specify `(nanopb).type` as `FT_POINTER` or `FT_CALLBACK` to use [dynamic memory allocation](concepts.md#memory-allocation) or [field callbacks](concepts.md#field-callbacks).

### Fixed count arrays

The nanopb-specific generator option `fixed_count` removes the separate `count` field.
The number of items in the array will always equal its maximum size.
Encoded format of the array remains compatible with other protobuf implementations.

In the rules below, a fixed count field is an `FT_STATIC` or `FT_POINTER` field with `fixed_count`.
The decoder does not check the number of entries of an `FT_CALLBACK` field with `fixed_count`, and such a field has no effect on these rules.

During decoding, nanopb checks the number of entries of each fixed count field that is in the input.
If the input has too few entries, `pb_decode()` returns the error `"fixed_count mismatch"`.
If it has too many entries, `pb_decode()` returns the error `"array overflow"`.
The entries can be in several parts in the input (packed, unpacked or both), with other fields between the parts.

Because of technical limitations, nanopb can not decode multiple intermingled fixed count fields.
These do not occur in the normal protobuf encoding order, but are technically valid protobuf messages.
If another fixed count field starts before all entries of a fixed count field are decoded, `pb_decode()` returns `"fixed_count mismatch"`.

Protobuf message [merge](https://protobuf.dev/programming-guides/encoding/#last-one-wins) concatenates the entries of a repeated field.
This gives a fixed count field too many entries.
When a fixed count field occurs again after all its entries were decoded:

* `FT_POINTER` field: `pb_decode()` returns `"array overflow"`.
* `FT_STATIC` field: `pb_decode()` returns `"array overflow"` when the two occurrences are in the same message instance (the top-level input, or one occurrence of a submessage), with no other fixed count field between them.
  In the other cases (another fixed count field between the two occurrences, a parent submessage that occurs again, or a second `pb_decode()` call with [`PB_DECODE_CTX_FLAG_NOINIT`](reference_pb_decode_h.md#control-flags-and-field-initialization)),
  the field gets the new entries from index 0, over the prior entries.
  If the new occurrence has fewer entries than the count, `pb_decode()` returns `"fixed_count mismatch"`.
  Scalar, string and bytes entries are replaced.
  Submessage entries are merged into the prior entries, as for a submessage that occurs two times in the input:
  for example, a repeated field with a `count` field in the entry gets the new entries after its prior entries.

## Map fields

Protobuf `map` fields are internally represented as a repeated list of key-value pairs.
C does not have a native hashmap type, and nanopb does not implement one either.
Instead, the map data is available as a normal repeated field.

There is an example on how to process `map` fields in [tests/map/](../tests/map/).

## Oneof

Protocol Buffers supports
[oneof](https://protobuf.dev/programming-guides/proto2/#oneof)
sections, where only one of the fields contained within can be present. Here is an example of `oneof` usage:

~~~~ protobuf
message MsgType1 {
    required int32 value = 1;
}

message MsgType2 {
    required bool value = 1;
}

message MsgType3 {
    required int32 value1 = 1;
    required int32 value2 = 2;
} 

message MyMessage {
    required uint32 common = 1;
    
    oneof payload {
        MsgType1 msg1 = 4;
        MsgType2 msg2 = 5;
        MsgType3 msg3 = 6;
    }
}
~~~~

Nanopb will generate `payload` as a C `union` type and add an additional field
`which_payload`:

    typedef struct _MyMessage {
      uint32_t common;
      pb_size_t which_payload;
      union {
          MsgType1 msg1;
          MsgType2 msg2;
          MsgType3 msg3;
      } payload;
    } MyMessage;

`which_payload` indicates which of the `oneof` fields is actually set.
The user is expected to set the field manually using the correct field
tag:

    MyMessage msg = MyMessage_init_zero;
    memset(&msg.payload, 0, sizeof(msg.payload));
    msg.payload.msg2.value = true;
    msg.which_payload = MyMessage_msg2_tag;

### Initializing oneof fields

Normally using the `MyMessage_init_zero` initializer zeros out all the fields in the message.
However, the C standard does not guarantee this for `union` fields.
Especially with [GCC 15 and later](https://gcc.gnu.org/gcc-15/changes.html), union fields may remain partially uninitialized.

You can avoid this by using `memset()` to zero out the union field or the whole message before setting your values before encoding. During decoding, `pb_decode()` automatically calls `memset()` for union fields.

### Field callbacks inside oneofs

Structure-bound field callbacks are problematic to use in combination with oneofs when decoding.
This is because the type of the field is not known in advance, and the different union fields share the same storage area so that callback pointers would get overwritten.
It is recommended to use either name-bound or context-bound callbacks instead.
See [concepts.md](concepts.md#field-callbacks).

If necessary, there exist workarounds for combining structure-bound callbacks with oneofs.
See [tests/oneof_callback/decode_oneof.c](../tests/oneof_callback/decode_oneof.c)
for an example on this.

## Extension fields

Protocol Buffers supports a concept of [extension
fields](https://protobuf.dev/programming-guides/editions/#extensions),
which are additional fields to a message, but defined outside the actual
message. The definition can even be in a completely separate .proto
file.

The base message is declared as extensible by keyword `extensions` in
the .proto file:

~~~~ protobuf
message MyMessage {
    .. fields ..
    extensions 100 to 199;
}
~~~~

For each extensible message, `nanopb_generator.py` declares an
additional callback field called `extensions`. The field and associated
datatype `pb_extension_t` forms a linked list of handlers. When an
unknown field is encountered, the decoder calls each handler in turn
until either one of them handles the field, or the list is exhausted.

The actual extensions are declared using the `extend` keyword in the
.proto, and are in the global namespace:

~~~~ protobuf
extend MyMessage {
    optional int32 myextension = 100;
}
~~~~

For each extension, `nanopb_generator.py` creates a constant of type
`pb_extension_type_t`. To link together the base message and the
extension, you have to:

1.  Allocate storage for your field, matching the datatype in the
    .proto. For example, for a `int32` field, you need a `int32_t`
    variable to store the value.
2.  Create a `pb_extension_t` constant, with pointers to your variable
    and to the generated `pb_extension_type_t`.
3.  Set the `message.extensions` pointer to point to the
    `pb_extension_t`.

An example of this is available in [tests/extensions/](../tests/extensions/)

## Unknown fields

New fields can be added to protobuf message types without breaking compatibility.
Most protobuf libraries offer programmatic access to detect whether a message contains any fields that were not included in the schema when the program was compiled.

In nanopb, unknown fields are passed to [context-bound field callback](concepts.md#context-bound-callbacks) when decoding.
See [tests/extra_fields/](../tests/extra_fields/) for an example on how to handle them.

## Any type

Protobuf has [google.protobuf.Any type](https://protobuf.dev/programming-guides/editions/#any) which can represent a variant field type:

    message Any {
        string type_url = 1;
        bytes value = 2;
    }

In nanopb, the `Any` type itself can be handled using the normal encoding and decoding mechanisms.
User code can then separately decode or encode the payload contained in the `value` field.
An example of this is available in [tests/any_type/](../tests/any_type/).

## Cyclic messages

Protobuf messages can contain themselves recursively, but statically allocated C structures cannot.
Nanopb will automatically break dependency loops by converting the fields into callbacks:

    message TreeNode {
        TreeNode left = 1;
        TreeNode right = 2;
    }

gives

    typedef struct TreeNode {
        pb_callback_t left;
        pb_callback_t right;
    } TreeNode;

See [tests/cyclic_messages/](../tests/cyclic_messages/) for an example on this.
Note that the example is written using struct-bound field callbacks, but [context-bound callbacks](concepts.md#context-bound-callbacks) are now preferred.

## Default values

The `proto2` syntax version supports user definable default values that can be given in .proto file:

~~~~ protobuf
message MyMessage {
    optional bytes foo = 1 [default = "ABC\x01\x02\x03"];
    optional string bar = 2 [default = "åäö"];
}
~~~~

Nanopb will generate both static and runtime initialization for the
default values. In `myproto.pb.h` there will be a
`#define MyMessage_init_default {...}` that can be used to initialize
whole message into default values:

    MyMessage msg = MyMessage_init_default;

In addition to this, `pb_decode()` will initialize message fields to defaults at runtime.
If this is not desired, `PB_DECODE_CTX_FLAG_NOINIT` can be used instead.

The build option `PB_NO_DEFAULT_VALUES` can be used to disable the code associated with runtime initialization of default values.
This can be used to reduce code size if they are not needed.

## Message framing

Protocol Buffers does not specify a method of framing the messages for
transmission. This is something that must be provided by the library
user, as there is no one-size-fits-all solution. Typical needs for a
framing format are to:

1.  Encode the message length.
2.  Encode the message type.
3.  Perform any synchronization and error checking that may be needed
    depending on application.

For example UDP packets already fulfill all the requirements, and TCP
streams typically only need a way to identify the message length and
type. Lower level interfaces such as serial ports may need a more robust
frame format, such as HDLC (high-level data link control).

There are examples of a few framing methods in [tests/framing](../tests/framing).
The examples use custom [stream callbacks](concepts.md#streams) to avoid allocating memory for buffering.
Alternatively, if you are not short on RAM, you can simply store the encoded message data in a memory buffer and handle framing separately in your own code.

## Reflection / introspection

Many protobuf libraries give programmatic access to iterate over the fields in the message definition.
The C programming language does not natively have any reflection mechanisms.

Nanopb provides some helper functions for basic introspection:

* `enum_to_string` generator option generates a function for converting numeric value to enum value string
* `enum_validate` generates a function that checks for valid enum values

The functions in [pb_common.h](reference_pb_common_h.md) offer programmatic access to nanopb `pb_msgdesc_t` definitions.
These definitions allow iterating over message fields, but do not have detailed information on e.g. field names.

Some level of compile-time introspection is possible using the [X-macro](https://en.wikipedia.org/wiki/X_macro) that is defined in the generated `.pb.h` file.
