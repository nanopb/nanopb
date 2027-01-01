/* pb_common.c: Nanopb support functions for pb_encode.c and pb_decode.c.
 *
 * Copyright (c) 2011 Petteri Aimonen <jpa at nanopb.mail.kapsi.fi>
 *
 * This software is provided 'as-is', without any express or
 * implied warranty. In no event will the authors be held liable
 * for any damages arising from the use of this software.
 *
 * Permission is granted to anyone to use this software for any
 * purpose, including commercial applications, and to alter it and
 * redistribute it freely, subject to the following restrictions:
 *
 * 1. The origin of this software must not be misrepresented; you
 *    must not claim that you wrote the original software. If you use
 *    this software in a product, an acknowledgment in the product
 *    documentation would be appreciated but is not required.
 *
 * 2. Altered source versions must be plainly marked as such, and
 *    must not be misrepresented as being the original software.
 *
 * 3. This notice may not be removed or altered from any source
 *    distribution.
 */

#include "nanopb/pb_common.h"

// The order of the pb_ltype_to_wire_type_map array must match PB_LTYPE definition.
PB_STATIC_ASSERT( \
    PB_LTYPE_BOOL               == 0 && \
    PB_LTYPE_VARINT             == 1 && \
    PB_LTYPE_UVARINT            == 2 && \
    PB_LTYPE_SVARINT            == 3 && \
    PB_LTYPE_FIXED32            == 4 && \
    PB_LTYPE_FIXED64            == 5 && \
    PB_LTYPE_BYTES              == 6 && \
    PB_LTYPE_STRING             == 7 && \
    PB_LTYPE_SUBMESSAGE         == 8 && \
    PB_LTYPE_SUBMSG_W_CB        == 9 && \
    PB_LTYPE_EXTENSION          == 10, \
    PB_LTYPE_ARRAY_WRONG_ORDER
)

#if !PB_NO_FIXED_COUNT
PB_STATIC_ASSERT(PB_LTYPE_FIXED_LENGTH_BYTES == 11, PB_LTYPE_ARRAY_WRONG_ORDER)
#endif

const pb_byte_t pb_ltype_to_wire_type_map[PB_LTYPE_MASK + 1] =
{
    /* PB_LTYPE_BOOL               */ (pb_byte_t)PB_WT_VARINT,
    /* PB_LTYPE_VARINT             */ (pb_byte_t)PB_WT_VARINT,
    /* PB_LTYPE_UVARINT            */ (pb_byte_t)PB_WT_VARINT,
    /* PB_LTYPE_SVARINT            */ (pb_byte_t)PB_WT_VARINT,
    /* PB_LTYPE_FIXED32            */ (pb_byte_t)PB_WT_32BIT,
    /* PB_LTYPE_FIXED64            */ (pb_byte_t)PB_WT_64BIT,
    /* PB_LTYPE_BYTES              */ (pb_byte_t)PB_WT_STRING,
    /* PB_LTYPE_STRING             */ (pb_byte_t)PB_WT_STRING,
    /* PB_LTYPE_SUBMESSAGE         */ (pb_byte_t)PB_WT_STRING,
    /* PB_LTYPE_SUBMSG_W_CB        */ (pb_byte_t)PB_WT_STRING,
    /* PB_LTYPE_EXTENSION          */ (pb_byte_t)PB_WT_INVALID,
    /* PB_LTYPE_FIXED_LENGTH_BYTES */ (pb_byte_t)PB_WT_STRING,
    (pb_byte_t)PB_WT_INVALID,
    (pb_byte_t)PB_WT_INVALID,
    (pb_byte_t)PB_WT_INVALID,
    (pb_byte_t)PB_WT_INVALID,
};

// Get the pointer to start of data, based on if the field is a pointer
static inline void* field_data_base_ptr(const pb_field_iter_t *iter)
{
    if (!iter->pField)
    {
        return NULL;
    }
    else if (PB_ATYPE(iter->type) == PB_ATYPE_POINTER)
    {
        if (PB_HTYPE(iter->type) != PB_HTYPE_REPEATED &&
            PB_LTYPE(iter->type) == PB_LTYPE_BYTES)
        {
            // Pointer-type bytes field store the size in the main structure
            // and have pointer only for the data.
            return iter->pField;
        }
        else
        {
            // Other pointer types are directly a pointer in the structure
            return *(void**)iter->pField;
        }
    }
    else
    {
        return iter->pField;
    }
}

// Check that the pointer is valid pointer to data in the field
static bool validate_data_pointer(pb_field_iter_t *iter, void *ptr)
{
    char *queryptr = (char*)ptr;
    char *baseptr = (char*)field_data_base_ptr(iter);

    if (!queryptr || !baseptr)
        return false; // Null pointer

    if (queryptr == baseptr)
        return true; // Base pointer is always valid

    if (PB_HTYPE(iter->type) != PB_HTYPE_REPEATED)
        return false; // Only base pointer is valid for non-repeated fields

    if (queryptr < baseptr)
        return false; // Pointer points before start of field

    pb_size_t count = *(pb_size_t*)iter->pSize;
    if (count > iter->array_size &&
        PB_ATYPE(iter->type) != PB_ATYPE_POINTER)
    {
        count = iter->array_size;
    }

    if (queryptr >= baseptr + (size_t)iter->data_size * count)
        return false; // Past the end of the field

    // Alignment should always be correct if pointer is otherwise valid
    PB_OPT_ASSERT((pb_size_t)(queryptr - baseptr) % iter->data_size == 0);

    return true;
}

// Load field iterator values from the descriptor array and setup pointers
static bool load_descriptor_values(pb_field_iter_t *iter)
{
    iter->pField = NULL;
    iter->pData = NULL;
    iter->pSize = NULL;

    if (iter->index >= iter->descriptor->field_count)
    {
        /* This is used to indicate end of message.
         * It is used in pb_walk() and also for empty message types.
         */
        iter->tag = 0;
        iter->type = 0;
        iter->data_size = iter->array_size = 0;
        return false;
    }

    const uint32_t *field_info = &iter->descriptor->field_info[iter->field_info_index];
    pb_size_t size_offset, data_offset;

#if !PB_NO_LARGEMSG
    if (iter->descriptor->msg_flags & PB_MSGFLAG_LARGEDESC)
    {
        // Load descriptor values for large format (5 words)
        uint32_t word0 = PB_PROGMEM_READU32(field_info[0]);
        uint32_t word1 = PB_PROGMEM_READU32(field_info[1]);

        iter->tag = (pb_tag_t)(word0 & 0x1FFFFFFF);
        iter->type = (pb_type_t)(((word0 >> 21) & 0x700) | (word1 >> 24));
        iter->array_size = (pb_size_t)(word1 & 0xFFFFFF);
        iter->data_size = (pb_size_t)PB_PROGMEM_READU32(field_info[2]);

        size_offset = (pb_size_t)PB_PROGMEM_READU32(field_info[3]);
        data_offset = (pb_size_t)PB_PROGMEM_READU32(field_info[4]);
    }
    else
#endif
    {
        // Load descriptor values for small descriptor format (2 words)
        uint32_t word0 = PB_PROGMEM_READU32(field_info[0]);
        uint32_t word1 = PB_PROGMEM_READU32(field_info[1]);

        iter->tag = (pb_tag_t)(word0 & 0xFFF);
        iter->type = (pb_type_t)(word1 >> 24);
        iter->data_size = (pb_size_t)(word1 & 0xFFF);
        iter->array_size = (pb_size_t)(word0 >> 24);

        data_offset = (pb_size_t)((word0 >> 12) & 0xFFF);
        size_offset = (pb_size_t)((word1 >> 12) & 0xFFF);
    }

    // Get pointer to submessage type
    if (PB_LTYPE_IS_SUBMSG(iter->type))
    {
        iter->submsg_desc = (const pb_msgdesc_t*)PB_PROGMEM_READPTR(iter->descriptor->submsg_info[iter->submessage_index]);
    }
    else
    {
        iter->submsg_desc = NULL;
    }

    // Calculate pField and pSize pointers from the offsets given by descriptor
    // If message is NULL, the pointers can remain NULL.
    if (iter->message)
    {
        iter->pField = (char*)iter->message + data_offset;

        if (size_offset != data_offset)
        {
            iter->pSize = (char*)iter->message + size_offset;
        }
        else if (PB_HTYPE(iter->type) == PB_HTYPE_REPEATED &&
                 (PB_ATYPE(iter->type) == PB_ATYPE_STATIC ||
                  PB_ATYPE(iter->type) == PB_ATYPE_POINTER))
        {
#if PB_NO_FIXED_COUNT
            PB_OPT_ASSERT(false); // Compiled without fixed count array support
#endif

            /* Fixed count array */
            iter->type |= PB_TYPE_FLAG_FIXARRAY;
            iter->pSize = &iter->array_size;
        }
        else
        {
            // No size field
            iter->pSize = NULL;
        }

        iter->pData = field_data_base_ptr(iter);
    }

    return true;
}

// Get field type without loading rest of the descriptor
// All field info formats have type in highest 8 bits of second word
static inline pb_type_t get_type_quick(const pb_msgdesc_t *msgdesc, pb_fieldidx_t field_info_index)
{
    uint32_t word1 = PB_PROGMEM_READU32(msgdesc->field_info[field_info_index + 1]);
    return (pb_type_t)(word1 >> 24);
}

// Get field tag without loading rest of the descriptor
static inline pb_tag_t get_tag_quick(const pb_msgdesc_t *msgdesc, pb_fieldidx_t field_info_index)
{
    uint32_t word0 = PB_PROGMEM_READU32(msgdesc->field_info[field_info_index]);

#if !PB_NO_LARGEMSG
    if (msgdesc->msg_flags & PB_MSGFLAG_LARGEDESC)
        return (pb_tag_t)(word0 & 0x1FFFFFFF);
    else
#endif
        return (pb_tag_t)(word0 & 0xFFF);
}

// Return number of words per descriptor entry
static inline pb_fieldidx_t descsize(const pb_field_iter_t *iter)
{
#if !PB_NO_LARGEMSG
    return (iter->descriptor->msg_flags & PB_MSGFLAG_LARGEDESC) ? 5 : 2;
#else
    PB_UNUSED(iter);
    return 2;
#endif
}

// Go to next field but do not load descriptor data yet
static void advance_iterator(pb_field_iter_t *iter, bool wrap)
{
    iter->index++;

    if (wrap && iter->index >= iter->descriptor->field_count)
    {
        // Restart from beginning
        iter->index = 0;
        iter->field_info_index = 0;
        iter->submessage_index = 0;
        iter->required_field_index = 0;
    }
    else
    {
        // Increment indexes based on previous field type.
        // The cast to pb_fieldidx_t is needed to avoid -Wconversion warning.
        // Because the data is is constants from generator, there is no danger of overflow.
        pb_type_t prev_type = get_type_quick(iter->descriptor, iter->field_info_index);
        iter->field_info_index = (pb_fieldidx_t)(iter->field_info_index + descsize(iter));
        iter->required_field_index = (pb_fieldidx_t)(iter->required_field_index + (PB_HTYPE(prev_type) == PB_HTYPE_REQUIRED));
        iter->submessage_index = (pb_fieldidx_t)(iter->submessage_index + PB_LTYPE_IS_SUBMSG(prev_type));
    }
}

bool pb_field_iter_begin(pb_field_iter_t *iter, const pb_msgdesc_t *msgdesc, void *message)
{
    memset(iter, 0, sizeof(*iter));

#if PB_NO_LARGEMSG
    PB_OPT_ASSERT(!(msgdesc->msg_flags & PB_MSGFLAG_LARGEDESC));
#endif

    iter->descriptor = msgdesc;
    iter->message = message;

    return load_descriptor_values(iter);
}

#if !PB_NO_EXTENSIONS
bool pb_field_iter_load_extension(pb_field_iter_t *iter, pb_extension_t *extension)
{
    const pb_msgdesc_t *old_msgdesc = iter->descriptor;
    void *old_msg = iter->message;

    // Load field information from the extension descriptor
    iter->descriptor = extension->type;
    iter->message = pb_get_extension_data_ptr(extension);
    iter->index = 0;
    iter->required_field_index = 0;
    iter->submessage_index = 0;
    iter->field_info_index = 0;
    bool status = load_descriptor_values(iter);

    // Restore descriptor pointer so that further iteration
    // will continue from the beginning of the parent message.
    iter->descriptor = old_msgdesc;
    iter->message = old_msg;
    iter->index = old_msgdesc->field_count;

    return status;
}

void *pb_get_extension_data_ptr(pb_extension_t *extension)
{
    const pb_msgdesc_t *msg = (const pb_msgdesc_t*)extension->type;

    pb_type_t type = get_type_quick(msg, 0);
    if (PB_ATYPE(type) == PB_ATYPE_POINTER && PB_LTYPE(type) != PB_LTYPE_BYTES)
    {
        /* For pointer extensions, the pointer is stored directly
         * in the extension structure. This avoids having an extra
         * indirection. Bytes fields are an exception, because
         * pb_bytes_t contains also the size and does not fit there. */
        return &extension->dest;
    }
    else
    {
        return extension->dest;
    }
}
#endif

bool pb_field_iter_next(pb_field_iter_t *iter)
{
    advance_iterator(iter, true);
    (void)load_descriptor_values(iter);
    return iter->index != 0;
}

bool pb_field_iter_find(pb_field_iter_t *iter, pb_tag_t tag, pb_extension_t **ext)
{
    if (ext) *ext = NULL;

    if (iter->tag == tag)
    {
        return true; // Nothing to do, correct field already.
    }

    if (tag > iter->descriptor->largest_tag &&
        (iter->descriptor->msg_flags & PB_MSGFLAG_EXTENSIBLE) == 0)
    {
        return false; // Tag is beyond last field of the message
    }

    pb_fieldidx_t field_count = iter->descriptor->field_count;

    if (tag < iter->tag)
    {
        // Fields are in tag number order, so we know that tag is between
        // 0 and our start position. Setting index to end forces
        // advance_iterator() call below to restart from beginning.
        iter->index = field_count;
    }

#if !PB_NO_EXTENSIONS
    bool seek_extension = (ext != NULL && (iter->descriptor->msg_flags & PB_MSGFLAG_EXTENSIBLE) != 0);
    pb_extension_t *extensions = NULL;
#endif

    pb_tag_t itertag = 0;
    do
    {
        // Advance iterator but don't load values yet
        advance_iterator(iter, true);

        // Compare tag and load values if match
        itertag = get_tag_quick(iter->descriptor, iter->field_info_index);

        if (itertag == tag)
        {
            (void)load_descriptor_values(iter);
            if (PB_LTYPE(iter->type) != PB_LTYPE_EXTENSION)
            {
                // Matching normal field was found
                return true;
            }
        }

#if !PB_NO_EXTENSIONS
        if (tag >= itertag && seek_extension)
        {
            // Store info for extension fields
            pb_type_t type = get_type_quick(iter->descriptor, iter->field_info_index);

            if (PB_LTYPE(type) == PB_LTYPE_EXTENSION)
            {
                (void)load_descriptor_values(iter);
                if (iter->data_size == sizeof(pb_extension_t*))
                {
                    // Store the extension pointer, but we will only
                    // check it if a matching normal field is not found.
                    extensions = *(pb_extension_t**)iter->pData;
                    seek_extension = false;
                }
            }
        }
#endif
    } while (tag > itertag && iter->index < field_count - 1);

    // Restore iterator to valid state after failed search
    (void)load_descriptor_values(iter);

#if !PB_NO_EXTENSIONS
    // No match found, check if there is a matching extension
    if (ext != NULL)
    {
        while (extensions != NULL)
        {
            const pb_msgdesc_t *ext_type = extensions->type;
            pb_tag_t ext_tag = get_tag_quick(ext_type, 0);

            if (ext_tag == tag)
            {
                // Found a match
                *ext = extensions;
                return true;
            }

            extensions = extensions->next;
        }
    }
#endif

    return false;
}

#if !PB_NO_NAME_FIELD_CALLBACK || !PB_NO_STRUCT_FIELD_CALLBACK
bool pb_default_field_callback(pb_decode_ctx_t *decctx, pb_encode_ctx_t *encctx, const pb_field_iter_t *field)
{
#if !PB_NO_STRUCT_FIELD_CALLBACK
    if (field->data_size == sizeof(pb_callback_t))
    {
        pb_callback_t *pCallback = (pb_callback_t*)field->pData;

        if (pCallback != NULL)
        {
            if (decctx != NULL && pCallback->funcs.decode != NULL)
            {
                return pCallback->funcs.decode(decctx, field, &pCallback->arg);
            }

            if (encctx != NULL && pCallback->funcs.encode != NULL)
            {
                return pCallback->funcs.encode(encctx, field, &pCallback->arg);
            }
        }
    }
#else
    PB_UNUSED(decctx);
    PB_UNUSED(encctx);
    PB_UNUSED(field);
#endif

    return true; /* Success, but didn't do anything */
}
#endif

bool pb_walk_init(pb_walk_state_t *state, const pb_msgdesc_t *msgdesc, const void *message, pb_walk_cb_t callback)
{
    state->callback = callback;
    state->stack = NULL;
    state->stacksize = 0;
    state->stack_remain = 0;
    state->next_stacksize = 0;
    state->ctx = NULL;
    state->flags = 0;
    state->depth = 0;
    state->max_depth = PB_MESSAGE_NESTING_MAX;
    state->retval = PB_WALK_EXIT_OK;

#if !PB_NO_ERRMSG
    state->errmsg = NULL;
#endif

    return pb_field_iter_begin_const(&state->iter, msgdesc, message);
}

static bool pb_walk_recurse(pb_walk_state_t *state)
{
#if !PB_NO_RECURSION
    void *old_stack = state->stack;
    pb_walk_stacksize_t old_stack_remain = state->stack_remain;

    PB_WALK_DECLARE_STACKBUF(PB_WALK_STACK_SIZE) stackbuf;
    PB_WALK_SET_STACKBUF(state, stackbuf);
    bool status = pb_walk(state);

    state->stack = old_stack;
    state->stack_remain = old_stack_remain;
    return status;
#else
    PB_RETURN_ERROR(state, "recursion disabled");
#endif
}

// Allocates a frame from the software-based stack and memsets it to 0.
// If there is not enough space, returns false.
static bool alloc_stackframe(pb_walk_state_t *state, pb_walk_stacksize_t size)
{
    if (state->stack_remain < size)
    {
        return false;
    }

    state->stacksize = size;

    if (size > 0)
    {
        state->stack_remain -= state->stacksize;
        state->stack = (char*)state->stack - state->stacksize;
        memset(state->stack, 0, state->stacksize);
    }

    return true;
}

// If function pointers are disabled, we only allow dispatching to predefined functions.
#if !PB_NO_FUNCTION_POINTERS
#define pb_walk_do_callback(state) state->callback(state)
#else

#ifdef PB_WEAK_FUNCTION
PB_WEAK_FUNCTION pb_walk_retval_t pb_encode_walk_cb(pb_walk_state_t *state)     { PB_UNUSED(state); return PB_WALK_EXIT_ERR; }
PB_WEAK_FUNCTION pb_walk_retval_t pb_decode_walk_cb(pb_walk_state_t *state)     { PB_UNUSED(state); return PB_WALK_EXIT_ERR; }
PB_WEAK_FUNCTION pb_walk_retval_t pb_defaults_walk_cb(pb_walk_state_t *state)   { PB_UNUSED(state); return PB_WALK_EXIT_ERR; }
PB_WEAK_FUNCTION pb_walk_retval_t pb_release_walk_cb(pb_walk_state_t *state)    { PB_UNUSED(state); return PB_WALK_EXIT_ERR; }
#endif

static pb_walk_retval_t pb_walk_do_callback(pb_walk_state_t *state)
{
    switch (state->callback)
    {
        case PB_WALK_CB_pb_encode_walk_cb:      return pb_encode_walk_cb(state);
        case PB_WALK_CB_pb_decode_walk_cb:      return pb_decode_walk_cb(state);
        case PB_WALK_CB_pb_defaults_walk_cb:    return pb_defaults_walk_cb(state);
        case PB_WALK_CB_pb_release_walk_cb:     return pb_release_walk_cb(state);
        default:                                return PB_WALK_EXIT_ERR;
    }
}
#endif

bool pb_walk(pb_walk_state_t *state)
{
    pb_walk_stacksize_t stack_remain_initial = state->stack_remain;
    pb_fieldidx_t depth_initial = state->depth;

    // Check whether pb_walk() was called recursively by itself or
    // if we are the first level.
    if (state->retval != PB_WALK_IN)
    {
        // Allocate stack for first message level
        if (!alloc_stackframe(state, PB_WALK_ALIGN(state->next_stacksize)))
        {
            if (state->stacksize > PB_WALK_STACK_SIZE)
                PB_RETURN_ERROR(state, "stackframe too large");

            return pb_walk_recurse(state);
        }

        // Invoke the first callback
        state->retval = pb_walk_do_callback(state);
    }

    // On error, unwind only the submessages entered by this call.
    while (state->retval > 0 || (state->retval < 0 && state->depth > depth_initial))
    {
        pb_field_iter_t *iter = &state->iter;

        if (state->retval == PB_WALK_IN)
        {
            /* Enter into a submessage */

            pb_walk_stacksize_t cb_stacksize = PB_WALK_ALIGN(state->next_stacksize);
            pb_walk_stacksize_t our_stacksize = PB_WALK_ALIGN(sizeof(pb_walk_stackframe_t));
            pb_walk_stacksize_t prev_stacksize = state->stacksize;

            if (state->depth >= state->max_depth)
            {
                PB_SET_ERROR(state, "max_depth exceeded");
                state->retval = PB_WALK_EXIT_ERR;
                continue;
            }

            if (!alloc_stackframe(state, cb_stacksize + our_stacksize))
            {
                /* Not enough space for new stackframe.
                 * Use recursion to allocate more stack.
                 */
                if (!pb_walk_recurse(state))
                {
                    state->retval = PB_WALK_EXIT_ERR;
                    continue;
                }

                if (state->retval <= 0)
                {
                    break;
                }

                if (state->stack_remain >= stack_remain_initial && state->depth > 0)
                {
                    // Exit to caller from the level we started at
                    // Used by decode/encode when reusing the walk state across callbacks.
                    return true;
                }
            }
            else
            {
                state->depth++;

                // Store iterator state in area above the callback stack reservation.
                // It gets restored on PB_WALK_OUT.
                state->stacksize -= our_stacksize;
                pb_walk_stackframe_t *frame = (pb_walk_stackframe_t*)((char*)state->stack + state->stacksize);
                frame->descriptor = iter->descriptor;
                frame->message = iter->message;
                frame->index = iter->index;
                frame->required_field_index = iter->required_field_index;
                frame->submessage_index = iter->submessage_index;
                frame->prev_stacksize = prev_stacksize;

                if (!iter->submsg_desc)
                {
                    PB_SET_ERROR(state, "null descriptor");
                    state->retval = PB_WALK_EXIT_ERR;
                    continue;
                }

                // Reset iterator to submessage
                (void)pb_field_iter_begin(&state->iter, iter->submsg_desc, iter->pData);
            }
        }
        else if (state->retval == PB_WALK_OUT || state->retval < 0)
        {
            /* Return from submessage */

            if (state->depth == 0)
            {
                // Exit from topmost level
                state->retval = PB_WALK_EXIT_OK;
                break;
            }
            state->depth--;

            // Restore previous stack frame
            pb_walk_stacksize_t cb_stacksize = PB_WALK_ALIGN(state->stacksize);
            pb_walk_stacksize_t our_stacksize = PB_WALK_ALIGN(sizeof(pb_walk_stackframe_t));
            pb_walk_stackframe_t *frame = (pb_walk_stackframe_t*)((char*)state->stack + cb_stacksize);
            state->stack = (char*)state->stack + cb_stacksize + our_stacksize;
            state->stack_remain = (pb_walk_stacksize_t)(state->stack_remain + cb_stacksize + our_stacksize);
            state->stacksize = frame->prev_stacksize;

            PB_OPT_ASSERT(state->stack_remain <= stack_remain_initial);

            // Restore iterator state
            const void *old_desc = iter->descriptor;
            void *old_msg = iter->message;
            iter->descriptor = frame->descriptor;
            iter->message = frame->message;
            iter->index = frame->index;
            iter->required_field_index = frame->required_field_index;
            iter->submessage_index = frame->submessage_index;
            iter->field_info_index = descsize(&state->iter) * frame->index;
            (void)load_descriptor_values(&state->iter);

            if (iter->index >= iter->descriptor->field_count)
            {
                // The submessage was in an extension field, which is not part
                // of the message descriptor. Restore the pointers in case the
                // callback wants to enter the same submessage again.
                iter->submsg_desc = (const pb_msgdesc_t*)old_desc;
                iter->pData = old_msg;
            }

            // Restore pData value for PB_WALK_NEXT_ITEM to work
            if (PB_HTYPE(iter->type) == PB_HTYPE_REPEATED &&
                PB_LTYPE_IS_SUBMSG(iter->type) &&
                PB_ATYPE(iter->type) != PB_ATYPE_CALLBACK &&
                old_desc == iter->submsg_desc)
            {
                // Only restore the pointer value if it is within the bounds of the
                // array. The callback is free to modify the iterator so pData could
                // have been e.g. NULL instead.
                if (validate_data_pointer(iter, old_msg))
                {
                    iter->pData = old_msg;
                }
            }

#if !PB_NO_EXTENSIONS
            if (PB_LTYPE(iter->type) == PB_LTYPE_EXTENSION)
            {
                // Find extension that contained this dest
                // Both type and data pointer need to match
                pb_extension_t **ext = (pb_extension_t**)iter->pData;

                while (ext != NULL && *ext != NULL)
                {
                    if ((*ext)->type == old_desc)
                    {
                        if ((*ext)->dest == old_msg || &(*ext)->dest == old_msg)
                        {
                            break; // Found the matching extension
                        }
                    }
                    ext = &(*ext)->next;
                }

                if (ext)
                    iter->pData = ext;
                else
                    iter->pData = NULL;
            }
#endif

            // Do not invoke callbacks while propagating an error.
            if (state->retval < 0)
                continue;

            if (state->stack_remain >= stack_remain_initial && state->depth > 0)
            {
                // Exit to caller from the level we started at.
                // Used by pb_walk_recurse() and by decode/encode when
                // reusing the walk state across callbacks.
                return true;
            }
        }
        else
        {
            bool go_next_field = true;

            if (state->retval == PB_WALK_NEXT_ITEM && iter->pData != NULL)
            {
                if (PB_HTYPE(iter->type) == PB_HTYPE_REPEATED &&
                    PB_ATYPE(iter->type) != PB_ATYPE_CALLBACK)
                {
                    pb_size_t count = *(pb_size_t*)iter->pSize;
                    if (count > iter->array_size && PB_ATYPE(iter->type) != PB_ATYPE_POINTER)
                    {
                        PB_SET_ERROR(state, "array overflow");
                        state->retval = PB_WALK_EXIT_ERR;
                        continue;
                    }

                    char *newptr = (char*)iter->pData + iter->data_size;
                    if (validate_data_pointer(iter, newptr))
                    {
                        iter->pData = newptr;
                        go_next_field = false;
                    }
                }
#if !PB_NO_EXTENSIONS
                else if (PB_LTYPE(iter->type) == PB_LTYPE_EXTENSION)
                {
                    if (iter->data_size != sizeof(pb_extension_t*))
                    {
                        PB_SET_ERROR(state, "invalid extension");
                        state->retval = PB_WALK_EXIT_ERR;
                        continue;
                    }

                    // Go to next linked list node
                    pb_extension_t *ext = *(pb_extension_t**)iter->pData;
                    if (ext)
                    {
                        iter->pData = &ext->next;
                        go_next_field = false;
                    }
                }
#endif
            }

            if (go_next_field)
            {
                // Go to next field, do not wrap at the end of message
                advance_iterator(&state->iter, false);
                (void)load_descriptor_values(&state->iter);
            }
        }

        state->retval = pb_walk_do_callback(state);
    }

    return state->retval == PB_WALK_EXIT_OK;
}

#if !PB_NO_VALIDATE_UTF8

/* This function checks whether a string is valid UTF-8 text.
 *
 * Algorithm is adapted from https://www.cl.cam.ac.uk/~mgk25/ucs/utf8_check.c
 * Original copyright: Markus Kuhn <http://www.cl.cam.ac.uk/~mgk25/> 2005-03-30
 * Licensed under "Short code license", which allows use under MIT license or
 * any compatible with it.
 */

bool pb_validate_utf8(const char *str)
{
    const pb_byte_t *s = (const pb_byte_t*)str;
    while (*s != 0)
    {
        if (*s < 0x80)
        {
            /* 0xxxxxxx */
            s++;
        }
        else if ((s[0] & 0xe0) == 0xc0)
        {
            /* 110XXXXx 10xxxxxx */
            if ((s[1] & 0xc0) != 0x80 ||
                (s[0] & 0xfe) == 0xc0)                        /* overlong? */
                return false;
            else
                s += 2;
        }
        else if ((s[0] & 0xf0) == 0xe0)
        {
            /* 1110XXXX 10Xxxxxx 10xxxxxx */
            if ((s[1] & 0xc0) != 0x80 ||
                (s[2] & 0xc0) != 0x80 ||
                (s[0] == 0xe0 && (s[1] & 0xe0) == 0x80) ||    /* overlong? */
                (s[0] == 0xed && (s[1] & 0xe0) == 0xa0) ||    /* surrogate? */
                (s[0] == 0xef && s[1] == 0xbf &&
                (s[2] & 0xfe) == 0xbe))                 /* U+FFFE or U+FFFF? */
                return false;
            else
                s += 3;
        }
        else if ((s[0] & 0xf8) == 0xf0)
        {
            /* 11110XXX 10XXxxxx 10xxxxxx 10xxxxxx */
            if ((s[1] & 0xc0) != 0x80 ||
                (s[2] & 0xc0) != 0x80 ||
                (s[3] & 0xc0) != 0x80 ||
                (s[0] == 0xf0 && (s[1] & 0xf0) == 0x80) ||    /* overlong? */
                (s[0] == 0xf4 && s[1] > 0x8f) || s[0] > 0xf4) /* > U+10FFFF? */
                return false;
            else
                s += 4;
        }
        else
        {
            return false;
        }
    }

    return true;
}

#endif

