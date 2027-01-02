/* Copyright (C) 2023-2027 CascadiaVoxel LLC

    nanoPRC is free software: you can redistribute it and/or modify it under
    the terms of the GNU Affero General Public License as published by the
    Free Software Foundation, either version 3 of the License, or (at your
    option) any later version.

    nanoPRC is distributed in the hope that it will be useful, but WITHOUT
    ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
    FITNESS FOR A PARTICULAR PURPOSE. See the GNU Affero General Public
    License for more details.

    You should have received a copy of the GNU Affero General Public License
    along with nanoPRC. If not, see <https://www.gnu.org/licenses/>.
*/

#include <stdlib.h>
#include <memory.h>
#include <string.h>
#include <stdio.h>
#include "prc_context.h"
#include "prc_pdf.h"
#include "prc_parse_file_structure.h"

int prc_uncompress(prc_context *ctx, const unsigned char *src, size_t src_len,
    unsigned char **dst);

static int
pdf_extract_prc_internal(prc_context *ctx, uint8_t *pdf_buff_in, uint32_t size_in,
    uint8_t **buff_out, uint32_t *size_out, prc_api_view **views,
    uint32_t *number_views, uint32_t recursive_depth);

static int
pdf_cleanup_seen_ptr(void **seen, uint32_t seen_count, void *p)
{
    uint32_t i;
    for (i = 0; i < seen_count; i++)
    {
        if (seen[i] == p)
        {
            return 1;
        }
    }
    return 0;
}

static void
pdf_cleanup_free_once(prc_context *ctx, void *p, const char *label,
    void **seen, uint32_t *seen_count, uint32_t seen_capacity)
{
#if PRC_DEBUG_MEMORY
    char msg[192];
#endif

    if (p == NULL)
    {
        return;
    }

    if (pdf_cleanup_seen_ptr(seen, *seen_count, p))
    {
#if PRC_DEBUG_MEMORY
        snprintf(msg, sizeof(msg),
            "Cleanup duplicate pointer skipped %s (%p)\n", label, p);
        prc_error(ctx, PRC_ERROR_PARSE, msg);
#endif
        return;
    }

    if (*seen_count < seen_capacity)
    {
        seen[*seen_count] = p;
        (*seen_count)++;
    }

#if PRC_DEBUG_MEMORY
    snprintf(msg, sizeof(msg), "Cleanup free %s (%p)\n", label, p);
    prc_error(ctx, PRC_ERROR_PARSE, msg);
#endif
    prc_free(ctx, p);
}

static void
pdf_cleanup_extract_state(prc_context *ctx, prc_pdf_head_xref *head_xref,
    prc_pdf_uncompressed_object_stream_list *stream_list, uint32_t **xref_offsets)
{
    uint32_t k;
    uint32_t seen_capacity = 8;
    uint32_t seen_count = 0;
    void **seen_ptrs = NULL;

    if (stream_list != NULL && stream_list->number_streams > 0)
    {
        seen_capacity = stream_list->number_streams * 2 + 8;
    }

    seen_ptrs = (void **)malloc(sizeof(void *) * seen_capacity);
    if (seen_ptrs == NULL)
    {
        seen_capacity = 0;
    }

    if (stream_list != NULL && stream_list->number_streams > 0 && stream_list->ustream != NULL)
    {
        for (k = 0; k < stream_list->number_streams; k++)
        {
            char label[80];
            snprintf(label, sizeof(label), "stream_list->ustream[%u].stream", k);
            pdf_cleanup_free_once(ctx, stream_list->ustream[k].stream, label,
                seen_ptrs, &seen_count, seen_capacity);
            stream_list->ustream[k].stream = NULL;

            snprintf(label, sizeof(label), "stream_list->ustream[%u].object_offsets", k);
            pdf_cleanup_free_once(ctx, stream_list->ustream[k].object_offsets, label,
                seen_ptrs, &seen_count, seen_capacity);
            stream_list->ustream[k].object_offsets = NULL;
        }

        pdf_cleanup_free_once(ctx, stream_list->ustream, "stream_list->ustream",
            seen_ptrs, &seen_count, seen_capacity);
        stream_list->ustream = NULL;
        stream_list->number_streams = 0;
    }

    if (xref_offsets != NULL && *xref_offsets != NULL)
    {
        pdf_cleanup_free_once(ctx, *xref_offsets, "xref_offsets",
            seen_ptrs, &seen_count, seen_capacity);
        *xref_offsets = NULL;
    }

    if (head_xref != NULL && head_xref->xref_objects != NULL)
    {
        pdf_cleanup_free_once(ctx, head_xref->xref_objects, "head_xref->xref_objects",
            seen_ptrs, &seen_count, seen_capacity);
        head_xref->xref_objects = NULL;
        head_xref->num_objects = 0;
    }

    if (seen_ptrs != NULL)
    {
        free(seen_ptrs);
    }
}

int
pdf_eat_white_space(prc_context *ctx, uint8_t **ptr, uint8_t *boundary)
{
    while (**ptr == ' ' || **ptr == '\n' || **ptr == '\r' || **ptr == '\t')
    {
        (*ptr)++;
        if (*ptr == boundary)
        {
            return PRC_ERROR_INTERNAL;
        }
    }
    return 0;
}

static int
pdf_get_next_line(prc_context *ctx, uint8_t **ptr, uint8_t *boundary)
{
    /* Start inside the buffer, and stop at or past its end: a pointer that begins at the boundary
       would otherwise be stepped over it and the loop would run on. */
    if (*ptr >= boundary)
    {
        return PRC_ERROR_INTERNAL;
    }
    while (**ptr != '\n')
    {
        (*ptr)++;
        if (*ptr >= boundary)
        {
            return PRC_ERROR_INTERNAL;
        }
    }
    (*ptr)++;
    return 0;
}

int32_t
pdf_search_for_tag(prc_context *ctx, uint8_t *ptr, uint8_t *boundary,
    uint8_t *tag_name, uint32_t tag_name_len, uint8_t *bound_tag_name,
    uint32_t bound_tag_name_len, uint8_t *found)
{
    uint32_t count = 0;

    *found = 0;
    while (ptr < boundary)
    {
        /* The immediate character after the string we are searching for can not be
           another letter character */
        if (strncmp((const char *)ptr, (const char *)tag_name, tag_name_len) == 0 &&
            !((ptr + tag_name_len < boundary) &&
            (((* (ptr + tag_name_len) >= 'a') && (* (ptr + tag_name_len) <= 'z')) ||
             ((* (ptr + tag_name_len) >= 'A') && (* (ptr + tag_name_len) <= 'Z')))))
        {
            *found = 1;
            return count;
        }
        if (bound_tag_name_len != 0)
        {
            if (strncmp((const char *)ptr, (const char *)bound_tag_name, bound_tag_name_len) == 0)
            {
                return 0;
            }
        }
        ptr++;
        count++;
    }
    return 0;
}

int
pdf_get_stream_info(prc_context *ctx, uint8_t *ptr_in, uint8_t *boundary,
    uint8_t **ptr_stream_start, uint32_t *stream_length, uint32_t *obj_num,
    uint32_t *gen_num)
{
    uint8_t *ptr_stream = NULL;
    uint8_t *ptr = ptr_in;
    int code;

    /* Read the obj_num and gen_num */
    code = sscanf((const char *)ptr, "%u %u obj", obj_num, gen_num);
    if (code != 2)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not read object number and generation number in PDF object\n");
        return PRC_ERROR_PARSE;
    }

    while (ptr < boundary)
    {
        if (strncmp((const char *)ptr, PDF_STREAM_NAME, PDF_STREAM_NAME_LEN) == 0)
        {
            /* Get to the next line */
            ptr += PDF_STREAM_NAME_LEN;
            code = pdf_get_next_line(ctx, &ptr, boundary);
            if (code < 0)
            {
                return code;
            }
            ptr_stream = ptr;
            break;
        }

        /* If we run into endobj that is an error */
        if (strncmp((const char *)ptr, PDF_ENDOBJ_NAME, PDF_ENDOBJ_NAME_LEN) == 0)
        {
            //prc_error(ctx, PRC_ERROR_PARSE, "Did not find stream in PDF object\n");
            return PRC_ERROR_PARSE;
        }
        ptr++;
    }

    if (ptr_stream == NULL)
    {
        //prc_error(ctx, PRC_ERROR_PARSE, "Did not find stream in PDF object\n");
        return PRC_ERROR_PARSE;
    }
    *ptr_stream_start = ptr_stream;

    /* Also get the Length */
    ptr = ptr_in;
    while (ptr < boundary)
    {
        if (strncmp((const char *)ptr, PDF_LENGTH_NAME, PDF_LENGTH_NAME_LEN) == 0)
        {
            ptr += PDF_LENGTH_NAME_LEN;
            code = pdf_eat_white_space(ctx, &ptr, boundary);
            if (code < 0)
            {
                return code;
            }
            /* Read the stream length */
            code = sscanf((const char*) ptr, "%u", stream_length);
            if (code != 1)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Did not read stream length in PDF object\n");
                return PRC_ERROR_PARSE;
            }

            /* The /Length value is attacker-controlled. Validate it against the
               bytes actually remaining after the stream start in this buffer
               before any caller uses it to allocate/copy, otherwise a crafted
               /Length larger than the real stream causes an out-of-bounds read. */
            if (ptr_stream > boundary || (size_t)*stream_length > (size_t)(boundary - ptr_stream))
            {
                prc_error(ctx, PRC_ERROR_PARSE, "PDF stream /Length exceeds available data\n");
                return PRC_ERROR_PARSE;
            }
            break;
        }

        /* If we hit stream then that is an error */
        if (strncmp((const char *)ptr, PDF_STREAM_NAME, PDF_STREAM_NAME_LEN) == 0)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not find Length in PDF object\n");
            return PRC_ERROR_PARSE;
        }
        ptr++;
    }
    return 0;
}

/* Brute force search for a particular object number */
static int
pdf_get_ptr_to_obj(prc_context *ctx, uint32_t object_num_in, uint8_t *ptr_in,
    uint8_t *boundary, uint8_t **ptr_out)
{
    uint8_t *ptr = ptr_in;
    uint8_t *ptr_temp;
    int code;
    uint32_t object_num = 0;

    while (ptr < boundary)
    {
        if (strncmp((const char *)ptr, PDF_OBJECT_NAME, PDF_OBJECT_NAME_LEN) == 0)
        {
            /* Make sure we are not at an endobj. Only look 3 bytes back if
               there actually are 3 bytes before ptr in this buffer. */
            if (ptr - ptr_in >= 3 && strncmp((const char *)(ptr - 3), PDF_ENDOBJ_NAME,
                PDF_ENDOBJ_NAME_LEN) == 0)
            {
                ptr += 3;
                continue;
            }
            /* Go to the start of the line */
            ptr_temp = ptr + PDF_OBJECT_NAME_LEN;
            while (ptr > ptr_in && !(*(ptr - 1) == '\n' || *(ptr - 1) == '\r'))
            {
                ptr--;
            }
            code = pdf_eat_white_space(ctx, &ptr, boundary);
            if (code < 0)
            {
                return code;
            }
            /* Read the object number */
            code = sscanf((const char*) ptr, "%u", &object_num);
            if (code != 1)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Did not read object number in PDF file\n");
                return PRC_ERROR_PARSE;
            }
            if (object_num == object_num_in)
            {
                /* We have found the object */
                code = pdf_eat_white_space(ctx, &ptr_temp, boundary);
                if (code < 0)
                {
                    return code;
                }
                *ptr_out = ptr_temp;
                return 0;
            }
            else
            {
                /* Not the object we are looking for. Go to the end of the line */
                ptr = ptr_temp;
            }
        }
        ptr++;
    }
    *ptr_out = NULL;
    return PRC_ERROR_INTERNAL;
}

/* Will return deflated buffer or buffer if not encoded */
int
pdf_get_stream_data(prc_context *ctx, uint8_t *ptr_in_obj, uint8_t *boundary,
    uint8_t *ptr_in_stream, uint32_t stream_length, uint8_t **buff_out,
    uint32_t *size_out)
{
    uint8_t *ptr;
    uint8_t must_deflate = 0;
    int code;
    uint8_t keyout[PDF_MAX_DICT_VALUE];
    uint32_t actual_keyout_len;

    ptr = ptr_in_obj;

    /* See if we need to deflate */
    code = prc_pdf_dict_get_type(ctx, ptr, boundary,
        PDF_FILTER_NAME, keyout, PDF_FLATEDECODE_NAME_LEN, &actual_keyout_len);
    if (code > 0 && strncmp((const char*) keyout, PDF_FLATEDECODE_NAME, actual_keyout_len) == 0)
    {
        must_deflate = 1;
    }

    if (!must_deflate)
    {
        /* The stream is not encoded. The copy is given one byte more, set to zero: the readers of PDF
           dictionaries that are handed this buffer (pdf_object_is_rich_media) use sscanf, which reads to the
           end of a run of digits, and a stream that ends in digits would be read past its end. */
        if (stream_length == UINT32_MAX)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "PDF stream too large\n");
            return PRC_ERROR_MEMORY;
        }
        *buff_out = (uint8_t *)prc_malloc(ctx, (size_t)stream_length + 1);
        if (*buff_out == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Did not allocate buff_out\n");
            return PRC_ERROR_MEMORY;
        }
        memcpy(*buff_out, ptr_in_stream, stream_length);
        (*buff_out)[stream_length] = 0;
        *size_out = stream_length;
    }
    else
    {
        /* The stream is deflated. We will inflate it here */
        uint8_t *buff_deflated;
        uint32_t size;

        buff_deflated = (uint8_t *)prc_malloc(ctx, stream_length);
        if (buff_deflated == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Did not allocate buff\n");
            return PRC_ERROR_MEMORY;
        }
        memcpy(buff_deflated, ptr_in_stream, stream_length);
        code = prc_uncompress(ctx, buff_deflated, stream_length, buff_out);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in prc_uncompress\n");
            prc_free(ctx, buff_deflated);
            if (*buff_out != NULL)
            {
                prc_free(ctx, *buff_out);
                *buff_out = NULL;
            }
            return code;
        }
        prc_free(ctx, buff_deflated);
        *size_out = code;
    }
    return 0;
}

/* Resolves a PDF value starting at ptr_in (after the key name) that is either
   a direct container ('<' for "<<...>>" or '[' for "[...]") or an indirect
   reference ("obj_num gen_num R").
   On success, *val_start points to '<' or '[', and *val_bound is a safe
   upper bound for parsing it. */
static int
pdf_resolve_container_or_ref(prc_context *ctx, prc_pdf_state *pdf_state,
    uint8_t *ptr_in, uint8_t *boundary, char expected_char,
    uint8_t **val_start, uint8_t **val_bound)
{
    uint8_t *ptr = ptr_in;
    int code;

    code = pdf_eat_white_space(ctx, &ptr, boundary);
    if (code < 0)
    {
        return code;
    }

    /* Case 1: Inline container ('<<' or '[') */
    if (ptr < boundary && *ptr == (uint8_t)expected_char)
    {
        if (expected_char == '<' && (ptr + 1 >= boundary || ptr[1] != '<'))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Expected << in PDF\n");
            return PRC_ERROR_PARSE;
        }
        *val_start = ptr;
        *val_bound = boundary;
        return 0;
    }

    /* Case 2: Indirect object reference (%u %u R) */
    uint32_t obj_num = 0;
    uint32_t gen_num = 0;
    if (sscanf((const char *)ptr, "%u %u", &obj_num, &gen_num) != 2)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Expected container or object reference in PDF\n");
        return PRC_ERROR_PARSE;
    }

    uint32_t size_out = 0;
    uint8_t is_object_stream_item = 0;
    uint8_t *obj_ptr = prc_pdf_get_ptr_to_obj(ctx, pdf_state, obj_num,
        &size_out, &is_object_stream_item);

    if (obj_ptr == NULL)
    {
        code = pdf_get_ptr_to_obj(ctx, obj_num, pdf_state->pdf_buff_in,
            pdf_state->pdf_buff_in + pdf_state->size_in, &obj_ptr);
        if (code < 0 || obj_ptr == NULL)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not find referenced object in PDF\n");
            return PRC_ERROR_PARSE;
        }
        is_object_stream_item = 0;
        size_out = pdf_state->size_in - (uint32_t)(obj_ptr - pdf_state->pdf_buff_in);
    }

    uint8_t *obj_end = obj_ptr + size_out;
    if (!is_object_stream_item)
    {
        uint8_t found_obj = 0;
        uint32_t offset = pdf_search_for_tag(ctx, obj_ptr, obj_end,
            (uint8_t *)PDF_OBJECT_NAME, PDF_OBJECT_NAME_LEN,
            (uint8_t *)PDF_ENDOBJ_NAME, PDF_ENDOBJ_NAME_LEN, &found_obj);
        if (found_obj)
        {
            obj_ptr += offset + PDF_OBJECT_NAME_LEN;
        }
    }

    code = pdf_eat_white_space(ctx, &obj_ptr, obj_end);
    if (code < 0)
    {
        return code;
    }

    if (obj_ptr >= obj_end || *obj_ptr != (uint8_t)expected_char ||
        (expected_char == '<' && (obj_ptr + 1 >= obj_end || obj_ptr[1] != '<')))
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Referenced object has unexpected type\n");
        return PRC_ERROR_PARSE;
    }

    *val_start = obj_ptr;
    *val_bound = obj_end;
    return 0;
}

/* Deals with encodings of the internal and external names for the views. Lenght
   is zero if we have a (text) encoding and dont know the length */
static int
pdf_parse_text_prc(prc_context *ctx, uint32_t length, uint8_t *ptr_in,
    uint8_t *boundary, char **name_out)
{
    uint8_t *ptr_temp = ptr_in;
    uint8_t *str_start;
    int code;
    char *name;
    uint32_t len_name = 0;
    uint8_t has_special_char = 0;
    uint8_t null_at_start = 0;
    uint8_t null_at_end = 0;
    uint32_t count = 0;

    /* Look at the first 2 bytes to see if we have FEFF or FFFE which indicate
       unicode encoding. This is English centric here. This really should be
       done differently, but that is not the focus of this project */
    if (ptr_temp[0] == 0xFE && ptr_temp[1] == 0xFF)
    {
        /* Null then character */
        ptr_temp += 2;
        null_at_start = 1;
    }
    else if (ptr_temp[0] == 0xFF && ptr_temp[1] == 0xFE)
    {
        /* Character then Null. Need to see this in a file still */
        ptr_temp += 2;
        null_at_end = 1;
    }
    count = count + 2;

    /* Read the characters into a string until we get to )
       But this is only the case if we dont know the length */
    while (!(*ptr_temp == ')' || (length != 0 && count == length)))
    {
        if (null_at_start)
        {
            ptr_temp++;
            count++;
        }
        if (ptr_temp >= boundary)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not read ) in PDF file\n");
            return PRC_ERROR_PARSE;
        }

        if (*ptr_temp == 0x5c && (*(ptr_temp+1) == ')' || *(ptr_temp+1) == '(')) /* This is a special case of \. We need to read the next character */
        {
            has_special_char = 1;
            ptr_temp++;
            count++;
            if (ptr_temp >= boundary)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Did not read ) in PDF file\n");
                return PRC_ERROR_PARSE;
            }
        }
        ptr_temp++;
        len_name++;
        count++;
        if (null_at_end)
        {
            ptr_temp++;
            count++;
        }
    }
    /* Now we have the string */
    name = (char *)prc_malloc(ctx, len_name + 1);
    if (name == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Did not allocate name\n");
        return PRC_ERROR_MEMORY;
    }

    if (null_at_end || null_at_start)
    {
        str_start = ptr_in + 2;
    }
    else
    {
        str_start = ptr_in;
    }

    if (has_special_char || null_at_end || null_at_start)
    {
        /* We need to copy the string and replace the special ( ) character
            and or get us to simple character string. The copy steps through
            the bytes exactly as the count above did -- one byte skipped per
            UTF-16 character whatever its value -- and never writes more than
            the len_name bytes that were counted. Skipping the other byte only
            when it was 0x00, as this loop used to, wrote two bytes for every
            character outside Latin-1 and ran past the allocation. */
        char *ptr_temp2 = name;
        char *name_end = name + len_name;
        while (str_start < ptr_temp && ptr_temp2 < name_end)
        {
            if (null_at_start)
            {
                str_start++;
                if (str_start >= ptr_temp)
                    break;
            }
            if (*str_start == 0x5c && str_start + 1 < ptr_temp &&
                (*(str_start + 1) == ')' || *(str_start + 1) == '(') )
            {
                *ptr_temp2 = *(str_start + 1);
                str_start++;
            }
            else
            {
                *ptr_temp2 = *str_start;
            }
            str_start++;
            ptr_temp2++;
            if (null_at_end)
            {
                str_start++;
            }
        }
        *ptr_temp2 = '\0';
    }
    else
    {
        memcpy(name, str_start, ptr_temp - str_start);
        name[ptr_temp - str_start] = '\0';
    }
    *name_out = name;

    return 0;
}

static int
prc_pdf_get_hexstring(prc_context *ctx, prc_pdf_decrypt_params *decrypt_params,
                      uint32_t obj_num, uint32_t gen_num, uint8_t *input_buffer,
                      uint8_t *buffer_end, char **name_out)
{
    uint8_t *ptr = input_buffer;
    size_t k = 0;
    uint8_t evennibble = 1;
    uint32_t num_digits = 0;
    uint32_t num_to_allocate;
    uint8_t found_end = 0;
    char *name;
    uint8_t *name_decrypted = NULL;
    uint32_t decypted_size = 0;
    uint8_t is_encrypted = (decrypt_params->version != 0);
    int code;

    /* First find the length of the string by counting the digits until we
       get to > */
    while (ptr < buffer_end)
    {
        if (ptr[0] == '>')
        {
            found_end = 1;
            break;
        }
        ptr++;
        num_digits++;
    }

    if (found_end == 0)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "No characters in encoded string\n");
        return PRC_ERROR_PARSE;
    }

    if ((num_digits % 2) == 1)
    {
        num_to_allocate = (num_digits + 1) / 2;
    }
    else
    {
        num_to_allocate = num_digits / 2;
    }

    /* One byte more than the digits fill, which calloc zeroes, so that an unencrypted name is
       a C string whatever its length: with an even number of hex digits every byte is used. */
    name = (char*) prc_calloc(ctx, (size_t)num_to_allocate + 1, 1);
    if (name == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed in allocation of view name\n");
        return PRC_ERROR_MEMORY;
    }

    ptr = input_buffer;
    while (ptr < buffer_end)
    {
        if (ptr[0] == '>')
            break;
        if ((ptr[0] >= '0' && ptr[0] <= '9') ||
            (ptr[0] >= 'A' && ptr[0] <= 'F') ||
            (ptr[0] >= 'a' && ptr[0] <= 'f'))
        {
            if (evennibble)
            {
                name[k] = 0;
                if (ptr[0] >= '0' && ptr[0] <= '9')
                    name[k] = (ptr[0] - '0') << 4;
                else if (ptr[0] >= 'A' && ptr[0] <= 'F')
                    name[k] = (ptr[0] - 'A' + 10) << 4;
                else
                    name[k] = (ptr[0] - 'a' + 10) << 4;
                evennibble = 0;
            }
            else
            {
                if (ptr[0] >= '0' && ptr[0] <= '9')
                    name[k] |= (ptr[0] - '0');
                else if (ptr[0] >= 'A' && ptr[0] <= 'F')
                    name[k] |= (ptr[0] - 'A' + 10);
                else
                    name[k] |= (ptr[0] - 'a' + 10);
                evennibble = 1;
                k++;
            }
        }
        ptr++;
    }

    /* Now we may need to decrypt this */
    if (is_encrypted)
    {
        code = pdf_decrypt_string(ctx, (uint8_t*) name, num_to_allocate, decrypt_params,
            obj_num, gen_num, &name_decrypted, &decypted_size);
        if (code < 0)
        {
            prc_error(ctx, code, "Failed in pdf_decrypt_string\n");
            prc_free(ctx, name);
            prc_free(ctx, name_decrypted);
            return code;
        }

        /* Now we need to decode it */
        code = pdf_parse_text_prc(ctx, decypted_size, name_decrypted,
            name_decrypted + decypted_size, name_out);

        prc_free(ctx, name_decrypted);
        prc_free(ctx, name);
        return code;
    }
    *name_out = name;
    return 0;
}

static void
pdf_free_view_array_partial(prc_context *ctx, prc_api_view *views, uint32_t count)
{
    uint32_t i;

    if (views == NULL)
    {
        return;
    }

    for (i = 0; i < count; i++)
    {
        prc_free(ctx, views[i].external_name);
        prc_free(ctx, views[i].internal_name);
    }
    prc_free(ctx, views);
}

static int
pdf_parse_projection_dict(prc_context *ctx, prc_pdf_state *pdf_state, uint8_t *ptr_in,
    uint8_t *boundary, prc_api_projection *projection)
{
    uint8_t *dict_start = NULL;
    uint8_t *dict_bound = NULL;
    uint8_t *dict_end = NULL;
    uint8_t *body_start = NULL;
    uint8_t *body_end = NULL;
    uint8_t *ptr = NULL;
    uint8_t found = 0;
    int code;

    /* 1. Resolve /P dictionary (inline <<...>> or N 0 R) */
    code = pdf_resolve_container_or_ref(ctx, pdf_state, ptr_in, boundary, '<',
        &dict_start, &dict_bound);
    if (code < 0)
    {
        return code;
    }

    code = pdf_find_dict_end(dict_start, dict_bound, &dict_end);
    if (code < 0)
    {
        return code;
    }

    body_start = dict_start + 2;
    body_end = dict_end - 2;

    /* Look for clipping style */
    projection->clip_style = PRC_API_PROJ_CLIP_ANF;
    code = pdf_search_for_tag(ctx, body_start, body_end,
        (uint8_t *)PDF_CS_NAME, PDF_CS_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        /* Get the enumerated type */
        ptr = body_start + code + PDF_CS_NAME_LEN;

        /* Possible values are  PDF_ANF_NAME PDF_XNF_NAME */
        code = pdf_search_for_tag(ctx, ptr, body_end,
            (uint8_t *)PDF_ANF_NAME, PDF_ANF_NAME_LEN, NULL, 0, &found);
        if (found)
        {
            projection->clip_style = PRC_API_PROJ_CLIP_ANF;
        }
        else
        {
            code = pdf_search_for_tag(ctx, ptr, body_end,
                (uint8_t *)PDF_XNF_NAME, PDF_XNF_NAME_LEN, NULL, 0, &found);
            if (found)
            {
                projection->clip_style = PRC_API_PROJ_CLIP_XNF;
            }
        }
    }

    /* Look for subtype (required) */
    code = pdf_search_for_tag(ctx, body_start, body_end,
        (uint8_t *)PDF_SUBTYPE_NAME, PDF_SUBTYPE_NAME_LEN, NULL, 0, &found);
    if (!found)
    {
        return PRC_ERROR_PARSE;
    }

    /* Value values are O and P */
    ptr = body_start + code + PDF_SUBTYPE_NAME_LEN;
    code = pdf_search_for_tag(ctx, ptr, body_end, 
        (uint8_t *)PDF_O_NAME, PDF_O_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        projection->projection_type = PRC_API_PROJ_ORTHO;
    }
    else
    {
        code = pdf_search_for_tag(ctx, ptr, body_end,
            (uint8_t *)PDF_P_NAME, PDF_P_NAME_LEN, NULL, 0, &found);
        if (found)
        {
            projection->projection_type = PRC_API_PROJ_PERSPECTIVE;
        }
        else
        {
            return PRC_ERROR_PARSE;
        }
    }

    /* Look for FOV value (number) */
    code = pdf_search_for_tag(ctx, body_start, body_end,
        (uint8_t *)PDF_FOV_NAME, PDF_FOV_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        projection->has_fov = 1;
        ptr = body_start + code + PDF_FOV_NAME_LEN;
        code = sscanf((const char *)ptr, "%lf", &projection->fov);
    }

    /* Look for far clip (number) */
    code = pdf_search_for_tag(ctx, body_start, body_end,
        (uint8_t *)PDF_F_NAME, PDF_F_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        projection->has_far_clip_dist = 1;
        ptr = body_start + code + PDF_F_NAME_LEN;
        code = sscanf((const char *)ptr, "%lf", &projection->far_clip_dist);
    }

    /* Look for orthographic scale value (number) */
    code = pdf_search_for_tag(ctx, body_start, body_end,
        (uint8_t *)PDF_OS_NAME, PDF_OS_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        projection->has_ortho_scale = 1;
        ptr = body_start + code + PDF_OS_NAME_LEN;
        code = sscanf((const char *)ptr, "%lf", &projection->ortho_scale);
    }

    /* Look for perspective scale value (a number or a name) */
    code = pdf_search_for_tag(ctx, body_start, body_end,
        (uint8_t *)PDF_PS_NAME, PDF_PS_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        ptr = body_start + code + PDF_PS_NAME_LEN;
        projection->has_perspec_scale = 1;
        /* Check if it is a number or a name */
        if (*ptr == '/')
        {
            /* We can have W, H, Min, or Max */
            projection->perspec_scale.enum_val = PRC_API_PROJ_SCALE_W; /* Default */
            code = pdf_search_for_tag(ctx, ptr, body_end,
                (uint8_t *)PDF_W_NAME, PDF_W_NAME_LEN, NULL, 0, &found);
            if (found)
            {
                projection->perspec_scale.enum_val = PRC_API_PROJ_SCALE_W;
                projection->ps_type = PRC_API_TYPE_ENUM;
            }
            else
            {
                code = pdf_search_for_tag(ctx, ptr, body_end,
                    (uint8_t *)PDF_H_NAME, PDF_H_NAME_LEN, NULL, 0, &found);
                if (found)
                {
                    projection->perspec_scale.enum_val = PRC_API_PROJ_SCALE_H;
                    projection->ps_type = PRC_API_TYPE_ENUM;
                }
                else
                {
                    code = pdf_search_for_tag(ctx, ptr, body_end,
                        (uint8_t *)PDF_Min_NAME, PDF_Min_NAME_LEN, NULL, 0, &found);
                    if (found)
                    {
                        projection->perspec_scale.enum_val = PRC_API_PROJ_SCALE_MIN;
                        projection->ps_type = PRC_API_TYPE_ENUM;
                    }
                    else
                    {
                        code = pdf_search_for_tag(ctx, ptr, body_end,
                            (uint8_t *)PDF_Max_NAME, PDF_Max_NAME_LEN, NULL, 0, &found);
                        if (found)
                        {
                            projection->perspec_scale.enum_val = PRC_API_PROJ_SCALE_MAX;
                            projection->ps_type = PRC_API_TYPE_ENUM;
                        }
                    }
                }
            }
        }
        else
        {
            code = sscanf((const char *)ptr, "%lf", &projection->perspec_scale.dble_val);
            projection->ps_type = PRC_API_TYPE_DOUBLE;
        }
    }

    /* Look for the binding scale method */
    code = pdf_search_for_tag(ctx, body_start, body_end,
        (uint8_t *)PDF_OB_NAME, PDF_OB_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        projection->has_overall_binding = 1;
        /* We can have W, H, Min, Max, or Absolute (default) */
        projection->overall_binding = PRC_API_PROJ_SCALE_ABSOLUTE; /* Default */
        code = pdf_search_for_tag(ctx, ptr, body_end,
            (uint8_t *)PDF_W_NAME, PDF_W_NAME_LEN, NULL, 0, &found);
        if (found)
        {
            projection->overall_binding = PRC_API_PROJ_SCALE_W;
        }
        else
        {
            code = pdf_search_for_tag(ctx, ptr, body_end,
                (uint8_t *)PDF_H_NAME, PDF_H_NAME_LEN, NULL, 0, &found);
            if (found)
            {
                projection->overall_binding = PRC_API_PROJ_SCALE_H;
            }
            else
            {
                code = pdf_search_for_tag(ctx, ptr, body_end,
                    (uint8_t *)PDF_Min_NAME, PDF_Min_NAME_LEN, NULL, 0, &found);
                if (found)
                {
                    projection->overall_binding = PRC_API_PROJ_SCALE_MIN;
                }
                else
                {
                    code = pdf_search_for_tag(ctx, ptr, body_end,
                        (uint8_t *)PDF_Max_NAME, PDF_Max_NAME_LEN, NULL, 0, &found);
                    if (found)
                    {
                        projection->overall_binding = PRC_API_PROJ_SCALE_MAX;
                    }
                }
            }
        }
    }

    return 0;
}

/* Watch out for null value in array*/
/* Looks up key inside [dict_body_start, dict_body_end). If found, resolves
   its value as either "[ a b c ]" or "N 0 R" -> "[ a b c ]" and writes 3 doubles.
   If null_mask != NULL, sets bit i (1 << i) when element i is "null".
   Returns 1 if found and parsed, 0 if key not present, < 0 on parse error. */
static int
pdf_dict_get_double3_or_ref(prc_context *ctx, prc_pdf_state *pdf_state,
    uint8_t *dict_body_start, uint8_t *dict_body_end,
    const char *key, uint32_t key_len, double out[3], uint8_t *null_mask)
{
    uint8_t found = 0;
    int32_t offset = pdf_search_for_tag(ctx, dict_body_start, dict_body_end,
        (uint8_t *)key, key_len, NULL, 0, &found);

    if (null_mask != NULL)
    {
        *null_mask = 0;
    }

    if (!found)
    {
        return 0;
    }

    uint8_t *arr_start = NULL;
    uint8_t *arr_bound = NULL;
    int code = pdf_resolve_container_or_ref(ctx, pdf_state,
        dict_body_start + offset + key_len, dict_body_end, '[',
        &arr_start, &arr_bound);
    if (code < 0)
    {
        return code;
    }

    uint8_t *ptr = arr_start + 1;
    for (int i = 0; i < 3; i++)
    {
        code = pdf_eat_white_space(ctx, &ptr, arr_bound);
        if (code < 0 || *ptr == ']')
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Expected 3 elements in array for %s\n", key);
            return PRC_ERROR_PARSE;
        }

        if (ptr + 4 <= arr_bound && strncmp((const char *)ptr, "null", 4) == 0)
        {
            out[i] = 0.0;
            if (null_mask != NULL)
            {
                *null_mask |= (uint8_t)(1u << i);
            }
            ptr += 4;
        }
        else
        {
            char *endptr = NULL;
            out[i] = strtod((const char *)ptr, &endptr);
            if (endptr == (char *)ptr || (uint8_t *)endptr > arr_bound)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Failed to read element %d for %s\n", i, key);
                return PRC_ERROR_PARSE;
            }
            ptr = (uint8_t *)endptr;
        }
    }

    return 1;
}

static int
pdf_parse_cross_section_dict(prc_context *ctx, prc_pdf_state *pdf_state, uint8_t *ptr_in,
    uint8_t *boundary, prc_api_cross_section *cross_section)
{
    uint8_t *dict_start = NULL;
    uint8_t *dict_bound = NULL;
    uint8_t *dict_end = NULL;
    uint8_t *body_start = NULL;
    uint8_t *body_end = NULL;
    uint8_t *ptr = NULL;
    uint8_t found = 0;
    int code;

    /* 1. Resolve dictionary (inline <<...>> or N 0 R) */
    code = pdf_resolve_container_or_ref(ctx, pdf_state, ptr_in, boundary, '<',
        &dict_start, &dict_bound);
    if (code < 0)
    {
        return code;
    }

    code = pdf_find_dict_end(dict_start, dict_bound, &dict_end);
    if (code < 0)
    {
        return code;
    }

    body_start = dict_start + 2;
    body_end = dict_end - 2;

    /* Set PDF spec defaults (ISO 32000-1 Table 313) */
    cross_section->center_of_rotation[0] = 0.0;
    cross_section->center_of_rotation[1] = 0.0;
    cross_section->center_of_rotation[2] = 0.0;

    cross_section->orientation_of_cutting_plane[0] = 0.0;
    cross_section->orientation_of_cutting_plane[1] = 0.0;
    cross_section->orientation_of_cutting_plane[2] = 0.0;

    cross_section->opacity = 0.5;

    cross_section->plane_color[0] = 1.0;
    cross_section->plane_color[1] = 1.0;
    cross_section->plane_color[2] = 1.0;

    cross_section->visibility = 0;

    cross_section->intersection_color[0] = 0.0;
    cross_section->intersection_color[1] = 1.0;
    cross_section->intersection_color[2] = 0.0;

    cross_section->orientation_null_mask = 0x07; /* All three angles are null */

    /* /C: Center of rotation [x y z] */
    code = pdf_dict_get_double3_or_ref(ctx, pdf_state, body_start, body_end,
        PDF_C_NAME, PDF_C_NAME_LEN, cross_section->center_of_rotation, NULL);

    /* /O: Orientation of cutting plane [rotX rotY rotZ] (elements may be null)  */
    code = pdf_dict_get_double3_or_ref(ctx, pdf_state, body_start, body_end,
        PDF_O_NAME, PDF_O_NAME_LEN, cross_section->orientation_of_cutting_plane,
        &cross_section->orientation_null_mask);
    if (code < 0)
    {
        return code;
    }

    /* /PO: Plane opacity (number) */
    code = pdf_search_for_tag(ctx, body_start, body_end,
        (uint8_t *)PDF_PO_NAME, PDF_PO_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        ptr = body_start + code + PDF_PO_NAME_LEN;
        if (sscanf((const char *)ptr, "%lf", &cross_section->opacity) != 1)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Failed to read /PO in cross section dict\n");
            return PRC_ERROR_PARSE;
        }
    }

    /* /PC: Plane color [r g b] */
    code = pdf_dict_get_double3_or_ref(ctx, pdf_state, body_start, body_end,
        PDF_PC_NAME, PDF_PC_NAME_LEN, cross_section->plane_color, NULL);

    /* /IV: Intersection visibility (boolean) */
    code = prc_pdf_dict_get_boolean(ctx, dict_start, dict_end,
        PDF_IV_NAME, &cross_section->visibility, 0);

    /* /IC: Intersection color [r g b] */
    code = pdf_dict_get_double3_or_ref(ctx, pdf_state, body_start, body_end,
        PDF_IC_NAME, PDF_IC_NAME_LEN, cross_section->intersection_color, NULL);

    return 0;
}

static int
pdf_parse_render_mode_dict(prc_context *ctx, prc_pdf_state *pdf_state, uint8_t *ptr_in,
    uint8_t *boundary, prc_api_render_mode *render_mode)
{
    uint8_t *dict_start = NULL;
    uint8_t *dict_bound = NULL;
    uint8_t *dict_end = NULL;
    uint8_t *body_start;
    uint8_t *body_end;
    uint8_t *ptr = NULL;
    uint8_t found = 0;
    char subtype_str[PDF_MAX_DICT_VALUE];
    int code;

    /* 1. Resolve /RM dictionary (inline <<...>> or N 0 R) */
    code = pdf_resolve_container_or_ref(ctx, pdf_state, ptr_in, boundary, '<',
        &dict_start, &dict_bound);
    if (code < 0)
    {
        return code;
    }

    code = pdf_find_dict_end(dict_start, dict_bound, &dict_end);
    if (code < 0)
    {
        return code;
    }

    body_start = dict_start + 2;
    body_end = dict_end - 2;

    /* Set PDF spec defaults (ISO 32000-1 Table 307) */
    render_mode->subtype = PRC_API_RM_SOLID;
    render_mode->auxillary_color[0] = 0.0;
    render_mode->auxillary_color[1] = 0.0;
    render_mode->auxillary_color[2] = 0.0;
    render_mode->face_color_use_background = 1;
    render_mode->face_color[0] = 0.0;
    render_mode->face_color[1] = 0.0;
    render_mode->face_color[2] = 0.0;
    render_mode->opacity = 0.5;
    render_mode->crease_value = 45.0;

    /* 2. /Subtype (Required) */
    code = prc_pdf_dict_get_bytestring(ctx, dict_start, dict_end,
        PDF_SUBTYPE_NAME, subtype_str, sizeof(subtype_str));
    if (code < 0)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find /Subtype in render mode dict\n");
        return code;
    }

    if (strcmp(subtype_str, "Solid") == 0)
        render_mode->subtype = PRC_API_RM_SOLID;
    else if (strcmp(subtype_str, "SolidWireframe") == 0)
        render_mode->subtype = PRC_API_RM_SOLID_WIREFRAME;
    else if (strcmp(subtype_str, "Transparent") == 0)
        render_mode->subtype = PRC_API_RM_TRANSPARENT;
    else if (strcmp(subtype_str, "TransparentWireframe") == 0)
        render_mode->subtype = PRC_API_RM_TRANSPARENT_WIREFRAME;
    else if (strcmp(subtype_str, "BoundingBox") == 0)
        render_mode->subtype = PRC_API_RM_BOUNDING_BOX;
    else if (strcmp(subtype_str, "TransparentBoundingBox") == 0)
        render_mode->subtype = PRC_API_RM_TRANSPARENT_BOUNDING_BOX;
    else if (strcmp(subtype_str, "TransparentBoundingBoxOutline") == 0)
        render_mode->subtype = PRC_API_RM_TRANSPARENT_BOUNDING_BOX_OUTLINE;
    else if (strcmp(subtype_str, "Wireframe") == 0)
        render_mode->subtype = PRC_API_RM_WIREFRAME;
    else if (strcmp(subtype_str, "ShadedWireframe") == 0)
        render_mode->subtype = PRC_API_RM_SHADED_WIREFRAME;
    else if (strcmp(subtype_str, "HiddenWireframe") == 0)
        render_mode->subtype = PRC_API_RM_HIDDEN_WIREFRAME;
    else if (strcmp(subtype_str, "Vertices") == 0)
        render_mode->subtype = PRC_API_RM_VERTICES;
    else if (strcmp(subtype_str, "ShadedVertices") == 0)
        render_mode->subtype = PRC_API_RM_SHADED_VERTICES;
    else if (strcmp(subtype_str, "Illustration") == 0)
        render_mode->subtype = PRC_API_RM_ILLUSTRATION;
    else if (strcmp(subtype_str, "SolidOutline") == 0)
        render_mode->subtype = PRC_API_RM_SOLID_OUTLINE;
    else if (strcmp(subtype_str, "ShadedIllustration") == 0)
        render_mode->subtype = PRC_API_RM_SHADED_ILLUSTRATION;
    else
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Unknown render mode /Subtype: %s\n", subtype_str);
        return PRC_ERROR_PARSE;
    }

    /* 3. /AC: Auxiliary color [r g b] (optional) */
    code = pdf_dict_get_double3_or_ref(ctx, pdf_state, body_start, body_end,
        PDF_AC_NAME, PDF_AC_NAME_LEN, render_mode->auxillary_color, NULL);

    /* 4. /FC: Face color - either /BG name or [r g b] array/ref (optional) */
    code = pdf_search_for_tag(ctx, body_start, body_end,
        (uint8_t *)PDF_FC_NAME, PDF_FC_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        ptr = body_start + code + PDF_FC_NAME_LEN;
        code = pdf_eat_white_space(ctx, &ptr, body_end);
        if (code < 0)
        {
            return code;
        }

        if (ptr + PDF_BG_NAME_LEN <= body_end &&
            strncmp((const char *)ptr, PDF_BG_NAME, PDF_BG_NAME_LEN) == 0)
        {
            render_mode->face_color_use_background = 1;
        }
        else
        {
            render_mode->face_color_use_background = 0;
            code = pdf_dict_get_double3_or_ref(ctx, pdf_state, body_start, body_end,
                PDF_FC_NAME, PDF_FC_NAME_LEN, render_mode->face_color, NULL);
            if (code < 0)
            {
                return code;
            }
        }
    }

    /* 5. /O: Opacity (optional number) */
    code = pdf_search_for_tag(ctx, body_start, body_end,
        (uint8_t *)PDF_O_NAME, PDF_O_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        ptr = body_start + code + PDF_O_NAME_LEN;
        if (sscanf((const char *)ptr, "%lf", &render_mode->opacity) != 1)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Failed to read /O in render mode dict\n");
            return PRC_ERROR_PARSE;
        }
    }

    /* 6. /CV: Crease value (optional number, in degrees) */
    code = pdf_search_for_tag(ctx, body_start, body_end,
        (uint8_t *)PDF_CV_NAME, PDF_CV_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        ptr = body_start + code + PDF_CV_NAME_LEN;
        if (sscanf((const char *)ptr, "%lf", &render_mode->crease_value) != 1)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Failed to read /CV in render mode dict\n");
            return PRC_ERROR_PARSE;
        }
    }
    return 0;
}

static int
pdf_create_lighting_scheme(prc_context *ctx, prc_api_lighting_scheme *lighting_scheme)
{
    int code;

    switch (lighting_scheme->subtype)
    {
    case PRC_API_LIGHT_ARTWORK:
    case PRC_API_LIGHT_NONE:
        lighting_scheme->num_sources = 0;
        lighting_scheme->has_ambient = 0;
        lighting_scheme->source_color = NULL;
        return 0;

    case PRC_API_LIGHT_WHITE:
    {
        /* Three blue-grey infinite lights, no ambient term */
        lighting_scheme->num_sources = 3;
        lighting_scheme->has_ambient = 0;

        lighting_scheme->source_color = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_color == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source colors\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_color[0] = 0.38;
        lighting_scheme->source_color[1] = 0.38;
        lighting_scheme->source_color[2] = 0.45;
        lighting_scheme->source_color[3] = 0.6;
        lighting_scheme->source_color[4] = 0.6;
        lighting_scheme->source_color[5] = 0.67;
        lighting_scheme->source_color[6] = 0.5;
        lighting_scheme->source_color[7] = 0.5;
        lighting_scheme->source_color[8] = 0.57;

        lighting_scheme->source_direction = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_direction == NULL)
        {
            prc_free(ctx, lighting_scheme->source_color);
            lighting_scheme->source_color = NULL;
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source directions\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_direction[0] = -2.0;
        lighting_scheme->source_direction[1] = -1.5;
        lighting_scheme->source_direction[2] = -0.5;
        lighting_scheme->source_direction[3] = 2.0;
        lighting_scheme->source_direction[4] = 1.1;
        lighting_scheme->source_direction[5] = -2.5;
        lighting_scheme->source_direction[6] = -0.5;
        lighting_scheme->source_direction[7] = 0.0;
        lighting_scheme->source_direction[8] = 2.0;

        return 0;
    }

    case PRC_API_LIGHT_DAY:
    {
        /* Three light-grey infinite lights, no ambient term */
        lighting_scheme->num_sources = 3;
        lighting_scheme->has_ambient = 0;

        lighting_scheme->source_color = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_color == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source colors\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_color[0] = 0.5;
        lighting_scheme->source_color[1] = 0.5;
        lighting_scheme->source_color[2] = 0.5;
        lighting_scheme->source_color[3] = 0.8;
        lighting_scheme->source_color[4] = 0.8;
        lighting_scheme->source_color[5] = 0.9;
        lighting_scheme->source_color[6] = 0.9;
        lighting_scheme->source_color[7] = 0.9;
        lighting_scheme->source_color[8] = 0.9;

        lighting_scheme->source_direction = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_direction == NULL)
        {
            prc_free(ctx, lighting_scheme->source_color);
            lighting_scheme->source_color = NULL;
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source directions\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_direction[0] = -2.0;
        lighting_scheme->source_direction[1] = -1.5;
        lighting_scheme->source_direction[2] = -0.5;
        lighting_scheme->source_direction[3] = 2.0;
        lighting_scheme->source_direction[4] = 1.1;
        lighting_scheme->source_direction[5] = -2.5;
        lighting_scheme->source_direction[6] = 0.02;
        lighting_scheme->source_direction[7] = 0.01;
        lighting_scheme->source_direction[8] = 2.0;

        return 0;
    }

    case PRC_API_LIGHT_NIGHT:
    {
        /* One yellow, one aqua, and one blue infinite light, no ambient term */
        lighting_scheme->num_sources = 3;
        lighting_scheme->has_ambient = 0;

        lighting_scheme->source_color = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_color == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source colors\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_color[0] = 1.0;
        lighting_scheme->source_color[1] = 0.75;
        lighting_scheme->source_color[2] = 0.39;
        lighting_scheme->source_color[3] = 0.31;
        lighting_scheme->source_color[4] = 0.47;
        lighting_scheme->source_color[5] = 0.55;
        lighting_scheme->source_color[6] = 0.5;
        lighting_scheme->source_color[7] = 0.5;
        lighting_scheme->source_color[8] = 1.0;

        lighting_scheme->source_direction = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_direction == NULL)
        {
            prc_free(ctx, lighting_scheme->source_color);
            lighting_scheme->source_color = NULL;
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source directions\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_direction[0] = -2.0;
        lighting_scheme->source_direction[1] = -1.5;
        lighting_scheme->source_direction[2] = -0.5;
        lighting_scheme->source_direction[3] = 2.0;
        lighting_scheme->source_direction[4] = 1.1;
        lighting_scheme->source_direction[5] = -2.5;
        lighting_scheme->source_direction[6] = 0;
        lighting_scheme->source_direction[7] = 0;
        lighting_scheme->source_direction[8] = 2.0;

        return 0;
    }

    case PRC_API_LIGHT_HARD:
    {
        /* Three grey infinite lights, moderate ambient term */
        lighting_scheme->num_sources = 3;
        lighting_scheme->has_ambient = 1;

        lighting_scheme->source_color = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_color == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source colors\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_color[0] = 0.5;
        lighting_scheme->source_color[1] = 0.5;
        lighting_scheme->source_color[2] = 0.5;
        lighting_scheme->source_color[3] = 0.8;
        lighting_scheme->source_color[4] = 0.8;
        lighting_scheme->source_color[5] = 0.9;
        lighting_scheme->source_color[6] = 0.9;
        lighting_scheme->source_color[7] = 0.9;
        lighting_scheme->source_color[8] = 0.9;

        lighting_scheme->source_direction = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_direction == NULL)
        {
            prc_free(ctx, lighting_scheme->source_color);
            lighting_scheme->source_color = NULL;
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source directions\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_direction[0] = -1.5;
        lighting_scheme->source_direction[1] = -1.5;
        lighting_scheme->source_direction[2] = -1.5;
        lighting_scheme->source_direction[3] = 1.5;
        lighting_scheme->source_direction[4] = 1.5;
        lighting_scheme->source_direction[5] = -1.5;
        lighting_scheme->source_direction[6] = -0.5;
        lighting_scheme->source_direction[7] = 0;
        lighting_scheme->source_direction[8] = 2.0;

        lighting_scheme->ambient_color[0] = 0.5;
        lighting_scheme->ambient_color[1] = 0.5;
        lighting_scheme->ambient_color[2] = 0.5;
        return 0;
    }

    case PRC_API_LIGHT_PRIMARY:
    {
        /* One red, one green, and one blue infinite light, no ambient term */
        lighting_scheme->num_sources = 3;
        lighting_scheme->has_ambient = 0;

        lighting_scheme->source_color = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_color == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source colors\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_color[0] = 1.0;
        lighting_scheme->source_color[1] = 0.2;
        lighting_scheme->source_color[2] = 0.5;
        lighting_scheme->source_color[3] = 0.2;
        lighting_scheme->source_color[4] = 1.0;
        lighting_scheme->source_color[5] = 0.5;
        lighting_scheme->source_color[6] = 0;
        lighting_scheme->source_color[7] = 0;
        lighting_scheme->source_color[8] = 1.0;

        lighting_scheme->source_direction = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_direction == NULL)
        {
            prc_free(ctx, lighting_scheme->source_color);
            lighting_scheme->source_color = NULL;
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source directions\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_direction[0] = -2.0;
        lighting_scheme->source_direction[1] = -1.5;
        lighting_scheme->source_direction[2] = -0.5;
        lighting_scheme->source_direction[3] = 2.0;
        lighting_scheme->source_direction[4] = 1.1;
        lighting_scheme->source_direction[5] = -2.5;
        lighting_scheme->source_direction[6] = 0;
        lighting_scheme->source_direction[7] = 0;
        lighting_scheme->source_direction[8] = 2.0;

        return 0;
    }

    case PRC_API_LIGHT_BLUE:
    {
        /* Three blue infinite lights, no ambient term */
        lighting_scheme->num_sources = 3;
        lighting_scheme->has_ambient = 0;

        lighting_scheme->source_color = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_color == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source colors\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_color[0] = 0.4;
        lighting_scheme->source_color[1] = 0.4;
        lighting_scheme->source_color[2] = 0.7;
        lighting_scheme->source_color[3] = 0.75;
        lighting_scheme->source_color[4] = 0.75;
        lighting_scheme->source_color[5] = 0.95;
        lighting_scheme->source_color[6] = 0.7;
        lighting_scheme->source_color[7] = 0.7;
        lighting_scheme->source_color[8] = 0.95;

        lighting_scheme->source_direction = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_direction == NULL)
        {
            prc_free(ctx, lighting_scheme->source_color);
            lighting_scheme->source_color = NULL;
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source directions\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_direction[0] = -2.0;
        lighting_scheme->source_direction[1] = -1.5;
        lighting_scheme->source_direction[2] = -0.5;
        lighting_scheme->source_direction[3] = 2.0;
        lighting_scheme->source_direction[4] = 1.1;
        lighting_scheme->source_direction[5] = -2.5;
        lighting_scheme->source_direction[6] = 0;
        lighting_scheme->source_direction[7] = 0;
        lighting_scheme->source_direction[8] = 2.0;

        return 0;
    }

    case PRC_API_LIGHT_RED:
    {
        /* Three red infinite lights, no ambient term */
        lighting_scheme->num_sources = 3;
        lighting_scheme->has_ambient = 0;

        lighting_scheme->source_color = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_color == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source colors\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_color[0] = 0.8;
        lighting_scheme->source_color[1] = 0.3;
        lighting_scheme->source_color[2] = 0.4;
        lighting_scheme->source_color[3] = 0.95;
        lighting_scheme->source_color[4] = 0.5;
        lighting_scheme->source_color[5] = 0.7;
        lighting_scheme->source_color[6] = 0.95;
        lighting_scheme->source_color[7] = 0.4;
        lighting_scheme->source_color[8] = 0.5;

        lighting_scheme->source_direction = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_direction == NULL)
        {
            prc_free(ctx, lighting_scheme->source_color);
            lighting_scheme->source_color = NULL;
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source directions\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_direction[0] = -2.0;
        lighting_scheme->source_direction[1] = -1.5;
        lighting_scheme->source_direction[2] = -0.5;
        lighting_scheme->source_direction[3] = 2.0;
        lighting_scheme->source_direction[4] = 1.1;
        lighting_scheme->source_direction[5] = -2.5;
        lighting_scheme->source_direction[6] = 0;
        lighting_scheme->source_direction[7] = 0;
        lighting_scheme->source_direction[8] = 2.0;

        return 0;
    }

    case PRC_API_LIGHT_GREEN:
    {
        /* Three green infinite lights, no ambient term */
        lighting_scheme->num_sources = 3;
        lighting_scheme->has_ambient = 0;

        lighting_scheme->source_color = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_color == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source colors\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_color[0] = 0.49;
        lighting_scheme->source_color[1] = 0.85;
        lighting_scheme->source_color[2] = 0.25;
        lighting_scheme->source_color[3] = 0.85;
        lighting_scheme->source_color[4] = 0.9;
        lighting_scheme->source_color[5] = 0.45;
        lighting_scheme->source_color[6] = 0.2;
        lighting_scheme->source_color[7] = 0.55;
        lighting_scheme->source_color[8] = 0.45;

        lighting_scheme->source_direction = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_direction == NULL)
        {
            prc_free(ctx, lighting_scheme->source_color);
            lighting_scheme->source_color = NULL;
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source directions\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_direction[0] = -2.0;
        lighting_scheme->source_direction[1] = -1.5;
        lighting_scheme->source_direction[2] = -0.5;
        lighting_scheme->source_direction[3] = 2.0;
        lighting_scheme->source_direction[4] = 1.1;
        lighting_scheme->source_direction[5] = -2.5;
        lighting_scheme->source_direction[6] = 0;
        lighting_scheme->source_direction[7] = 0;
        lighting_scheme->source_direction[8] = 2.0;

        return 0;
    }

    case PRC_API_LIGHT_CUBE:
    {
        /* Six grey infinite lights aligned with the major axes, no ambient term */
        lighting_scheme->num_sources = 6;
        lighting_scheme->has_ambient = 0;


        lighting_scheme->source_color = (double *)prc_calloc(ctx, 6 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_color == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source colors\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_color[0] = 0.4;
        lighting_scheme->source_color[1] = 0.4;
        lighting_scheme->source_color[2] = 0.4;
        lighting_scheme->source_color[3] = 0.4;
        lighting_scheme->source_color[4] = 0.4;
        lighting_scheme->source_color[5] = 0.4;
        lighting_scheme->source_color[6] = 0.4;
        lighting_scheme->source_color[7] = 0.4;
        lighting_scheme->source_color[8] = 0.4;
        lighting_scheme->source_color[9] = 0.4;
        lighting_scheme->source_color[10] = 0.4;
        lighting_scheme->source_color[11] = 0.4;
        lighting_scheme->source_color[12] = 0.4;
        lighting_scheme->source_color[13] = 0.4;
        lighting_scheme->source_color[14] = 0.4;
        lighting_scheme->source_color[15] = 0.4;
        lighting_scheme->source_color[16] = 0.4;
        lighting_scheme->source_color[17] = 0.4;

        lighting_scheme->source_direction = (double *)prc_calloc(ctx, 6 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_direction == NULL)
        {
            prc_free(ctx, lighting_scheme->source_color);
            lighting_scheme->source_color = NULL;
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source directions\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_direction[0] = 1.0;
        lighting_scheme->source_direction[1] = 0.01;
        lighting_scheme->source_direction[2] = 0.01;
        lighting_scheme->source_direction[3] = 0.01;
        lighting_scheme->source_direction[4] = 1.0;
        lighting_scheme->source_direction[5] = 0.01;
        lighting_scheme->source_direction[6] = 0.01;
        lighting_scheme->source_direction[7] = 0.01;
        lighting_scheme->source_direction[8] = 1.0;
        lighting_scheme->source_direction[9] = -1.0;
        lighting_scheme->source_direction[10] = 0.01;
        lighting_scheme->source_direction[11] = 0.01;
        lighting_scheme->source_direction[12] = 0.01;
        lighting_scheme->source_direction[13] = -1.0;
        lighting_scheme->source_direction[14] = 0.01;
        lighting_scheme->source_direction[15] = 0.01;
        lighting_scheme->source_direction[16] = 0.01;
        lighting_scheme->source_direction[17] = -1.0;

        return 0;
    }

    case PRC_API_LIGHT_CAD:
    {
        /* Three grey infinite lights and one light attached to the camera, no ambient term */
        lighting_scheme->num_sources = 4;
        lighting_scheme->has_ambient = 0;

        lighting_scheme->source_color = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_color == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source colors\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_color[0] = 0.72;
        lighting_scheme->source_color[1] = 0.72;
        lighting_scheme->source_color[2] = 0.81;
        lighting_scheme->source_color[3] = 0.2;
        lighting_scheme->source_color[4] = 0.2;
        lighting_scheme->source_color[5] = 0.2;
        lighting_scheme->source_color[6] = 0.32;
        lighting_scheme->source_color[7] = 0.32;
        lighting_scheme->source_color[8] = 0.32;
        lighting_scheme->source_color[9] = 0.36;
        lighting_scheme->source_color[10] = 0.36;
        lighting_scheme->source_color[11] = 0.36;

        lighting_scheme->source_direction = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_direction == NULL)
        {
            prc_free(ctx, lighting_scheme->source_color);
            lighting_scheme->source_color = NULL;
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source directions\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_direction[0] = 0;
        lighting_scheme->source_direction[1] = 0;
        lighting_scheme->source_direction[2] = 0;
        lighting_scheme->source_direction[3] = -2.0;
        lighting_scheme->source_direction[4] = -1.5;
        lighting_scheme->source_direction[5] = -0.5;
        lighting_scheme->source_direction[6] = 2.0;
        lighting_scheme->source_direction[7] = 1.1;
        lighting_scheme->source_direction[8] = -2.5;
        lighting_scheme->source_direction[6] = 0;
        lighting_scheme->source_direction[7] = 0;
        lighting_scheme->source_direction[8] = 2.0;

        return 0;
    }

    case PRC_API_LIGHT_HEADLAMP:
    {
        /* Single infinite light attached to the camera, low ambient term */
        lighting_scheme->num_sources = 1;
        lighting_scheme->has_ambient = 1;

        lighting_scheme->source_color = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_color == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source colors\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_color[0] = 0.8;
        lighting_scheme->source_color[1] = 0.8;
        lighting_scheme->source_color[2] = 0.9;

        lighting_scheme->source_direction = (double *)prc_calloc(ctx, 3 * lighting_scheme->num_sources, sizeof(double));
        if (lighting_scheme->source_direction == NULL)
        {
            prc_free(ctx, lighting_scheme->source_color);
            lighting_scheme->source_color = NULL;
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate lighting source directions\n");
            return PRC_ERROR_MEMORY;
        }
        lighting_scheme->source_direction[0] = 0;
        lighting_scheme->source_direction[1] = 0;
        lighting_scheme->source_direction[2] = 0;

        lighting_scheme->ambient_color[0] = 0.1;
        lighting_scheme->ambient_color[1] = 0.1;
        lighting_scheme->ambient_color[2] = 0.1;
        return 0;
    }
    }
    return 0;
}

static int
pdf_parse_lighting_scheme_dict(prc_context *ctx, prc_pdf_state *pdf_state, uint8_t *ptr_in,
    uint8_t *boundary, prc_api_lighting_scheme *lighting_scheme)
{
    uint8_t *dict_start = NULL;
    uint8_t *dict_bound = NULL;
    uint8_t *dict_end = NULL;
    uint8_t *ptr = NULL;
    uint8_t *body_start = NULL;
    uint8_t *body_end = NULL;
    uint8_t found = 0;
    int code;

    /* 1. Resolve /LS dictionary (inline <<...>> or N 0 R) */
    code = pdf_resolve_container_or_ref(ctx, pdf_state, ptr_in, boundary, '<',
        &dict_start, &dict_bound);
    if (code < 0)
    {
        return code;
    }

    code = pdf_find_dict_end(dict_start, dict_bound, &dict_end);
    if (code < 0)
    {
        return code;
    }

    body_start = dict_start + 2;
    body_end = dict_end - 2;

    /* Look for Subtype in the dictionary*/
    code = pdf_search_for_tag(ctx, body_start, body_end,
        (uint8_t *)PDF_SUBTYPE_NAME, PDF_SUBTYPE_NAME_LEN, NULL, 0, &found);
    if (!found)
    {
        return PRC_ERROR_PARSE;
    }

    /* Get the enumerated type */
    ptr = dict_start + 2 + code + PDF_SUBTYPE_NAME_LEN;

    /* Possible values are  PDF_Artwork_Name PDF_None_Name PDF_White_Name 
    PDF_Day_Name PDF_Night_Name PDF_Hard_Name PDF_Primary_Name
    PDF_Blue_Name PDF_Green_Name PDF_Red_Name PDF_Cube_Name PDF_CAD_Name PDF_Headlamp_Name */
    code = pdf_search_for_tag(ctx, ptr, body_end,
        (uint8_t *)PDF_Artwork_NAME, PDF_Artwork_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        lighting_scheme->subtype = PRC_API_LIGHT_ARTWORK;
        return 0;
    }

    code = pdf_search_for_tag(ctx, ptr, body_end,
        (uint8_t *)PDF_None_NAME, PDF_None_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        lighting_scheme->subtype = PRC_API_LIGHT_NONE;
        return 0;
    }

    code = pdf_search_for_tag(ctx, ptr, body_end,
        (uint8_t *)PDF_White_NAME, PDF_White_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        lighting_scheme->subtype = PRC_API_LIGHT_WHITE;
        return 0;
    }

    code = pdf_search_for_tag(ctx, ptr, body_end,
        (uint8_t *)PDF_Day_NAME, PDF_Day_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        lighting_scheme->subtype = PRC_API_LIGHT_DAY;
        return 0;
    }

    code = pdf_search_for_tag(ctx, ptr, body_end,
        (uint8_t *)PDF_Night_NAME, PDF_Night_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        lighting_scheme->subtype = PRC_API_LIGHT_NIGHT;
        return 0;
    }

    code = pdf_search_for_tag(ctx, ptr, body_end,
        (uint8_t *)PDF_Hard_NAME, PDF_Hard_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        lighting_scheme->subtype = PRC_API_LIGHT_HARD;
        return 0;
    }

    code = pdf_search_for_tag(ctx, ptr, body_end,
        (uint8_t *)PDF_Primary_NAME, PDF_Primary_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        lighting_scheme->subtype = PRC_API_LIGHT_PRIMARY;
        return 0;
    }

    code = pdf_search_for_tag(ctx, ptr, body_end,
        (uint8_t *)PDF_Blue_NAME, PDF_Blue_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        lighting_scheme->subtype = PRC_API_LIGHT_BLUE;
        return 0;
    }

    code = pdf_search_for_tag(ctx, ptr, body_end,
        (uint8_t *)PDF_Red_NAME, PDF_Red_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        lighting_scheme->subtype = PRC_API_LIGHT_RED;
        return 0;
    }

    code = pdf_search_for_tag(ctx, ptr, body_end,
        (uint8_t *)PDF_Cube_NAME, PDF_Cube_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        lighting_scheme->subtype = PRC_API_LIGHT_CUBE;
        return 0;
    }

    code = pdf_search_for_tag(ctx, ptr, body_end,
        (uint8_t *)PDF_CAD_NAME, PDF_CAD_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        lighting_scheme->subtype = PRC_API_LIGHT_CAD;
        return 0;
    }

    code = pdf_search_for_tag(ctx, ptr, body_end,
        (uint8_t *)PDF_Headlamp_NAME, PDF_Headlamp_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        lighting_scheme->subtype = PRC_API_LIGHT_HEADLAMP;
        return 0;
    }

    code = pdf_search_for_tag(ctx, ptr, body_end,
        (uint8_t *)PDF_Green_NAME, PDF_Green_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        lighting_scheme->subtype = PRC_API_LIGHT_GREEN;
        return 0;
    }

    return 0;
}

static int
pdf_parse_background_color_dict(prc_context *ctx, prc_pdf_state *pdf_state,
    uint8_t *ptr_in, uint8_t *boundary, double *background_color)
{
    uint8_t *dict_start = NULL;
    uint8_t *dict_bound = NULL;
    uint8_t *dict_end = NULL;
    uint8_t *arr_start = NULL;
    uint8_t *arr_bound = NULL;
    uint8_t *ptr;
    uint8_t found = 0;
    int code;
    uint8_t *body_start = NULL;
    uint8_t *body_end = NULL;

    /* 1. Resolve /BG dictionary (inline <<...>> or N 0 R) */
    code = pdf_resolve_container_or_ref(ctx, pdf_state, ptr_in, boundary, '<',
        &dict_start, &dict_bound);
    if (code < 0)
    {
        return code;
    }

    code = pdf_find_dict_end(dict_start, dict_bound, &dict_end);
    if (code < 0)
    {
        return code;
    }

    body_start = dict_start + 2;
    body_end = dict_end - 2;

    /* 2. Locate /C  */
    code = pdf_search_for_tag(ctx, body_start, body_end,
        (uint8_t *)PDF_C_NAME, PDF_C_NAME_LEN, NULL, 0, &found);
    if (!found)
    {
        background_color[0] = 0.0;
        background_color[1] = 0.0;
        background_color[2] = 0.0;
        return 0;
    }

    ptr = dict_start + 2 + code + PDF_C_NAME_LEN;

    /* 3. Resolve /C array (inline [...] or N 0 R) */
    code = pdf_resolve_container_or_ref(ctx, pdf_state, ptr, body_end, '[',
        &arr_start, &arr_bound);
    if (code < 0)
    {
        return code;
    }

    /* 4. Parse the 3 RGB doubles from "[ r g b ]" */
    ptr = arr_start + 1;
    if (sscanf((const char *)ptr, "%lf %lf %lf",
        &background_color[0], &background_color[1], &background_color[2]) != 3)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Failed to read 3 RGB values in /BG /C\n");
        return PRC_ERROR_PARSE;
    }

    return 0;
}

static int
pdf_parse_single_node_dict(prc_context *ctx, prc_pdf_state *pdf_state,
    uint32_t obj_num, uint32_t gen_num, uint8_t *ptr_in, uint8_t *boundary,
    prc_api_node_array *node)
{
    uint8_t *dict_start = NULL;
    uint8_t *dict_bound = NULL;
    uint8_t *dict_end = NULL;
    uint8_t *body_start = NULL;
    uint8_t *body_end = NULL;
    uint8_t *ptr = NULL;
    uint8_t found = 0;
    int code;

    /* 1. Resolve dictionary (inline <<...>> or N 0 R) */
    code = pdf_resolve_container_or_ref(ctx, pdf_state, ptr_in, boundary, '<',
        &dict_start, &dict_bound);
    if (code < 0)
    {
        return code;
    }

    code = pdf_find_dict_end(dict_start, dict_bound, &dict_end);
    if (code < 0)
    {
        return code;
    }

    body_start = dict_start + 2;
    body_end = dict_end - 2;

    /* Set defaults */
    node->opacity = 1.0;
    node->visible = 1;
    /* Identity 3x4 matrix [ 1 0 0  0 1 0  0 0 1  0 0 0 ] */
    node->transform[0] = 1.0;
    node->transform[4] = 1.0;
    node->transform[8] = 1.0;

    /* 1. /N: Node name (Required text string: literal (...) or hex <...>) */
    code = pdf_search_for_tag(ctx, body_start, body_end,
        (uint8_t *)PDF_NAME_NAME, PDF_NAME_NAME_LEN, NULL, 0, &found);
    if (!found)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find /N in 3D node dictionary\n");
        return PRC_ERROR_PARSE;
    }

    ptr = body_start + code + PDF_NAME_NAME_LEN;
    code = pdf_eat_white_space(ctx, &ptr, body_end);
    if (code < 0)
    {
        return code;
    }

    if (*ptr == '(')
    {
        code = pdf_parse_text_prc(ctx, 0, ptr + 1, body_end, &node->name);
        if (code < 0)
        {
            return code;
        }
    }
    else if (*ptr == '<')
    {
        code = prc_pdf_get_hexstring(ctx, pdf_state->decrypt_params, obj_num, gen_num,
            ptr + 1, body_end, &node->name);
        if (code < 0)
        {
            return code;
        }
    }
    else
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Expected ( or < for /N in 3D node dict\n");
        return PRC_ERROR_PARSE;
    }

    /* 2. /O: Opacity (optional number) */
    code = pdf_search_for_tag(ctx, body_start, body_end,
        (uint8_t *)PDF_O_NAME, PDF_O_NAME_LEN, NULL, 0, &found);
    if (found)
    {
        ptr = body_start + code + PDF_O_NAME_LEN;
        if (sscanf((const char *)ptr, "%lf", &node->opacity) != 1)
        {
            prc_free(ctx, node->name);
            node->name = NULL;
            prc_error(ctx, PRC_ERROR_PARSE, "Failed to read /O in 3D node dict\n");
            return PRC_ERROR_PARSE;
        }
    }

    /* 3. /V: Visibility (optional boolean) */
    code = prc_pdf_dict_get_boolean(ctx, dict_start, dict_end,
        PDF_V_NAME, &node->visible, 1);
    if (code < 0)
    {
        prc_free(ctx, node->name);
        node->name = NULL;
        return code;
    }

    /* 4. /M: 12-element transformation matrix (optional array or ref) */
    code = pdf_search_for_tag(ctx, body_start, body_end,
        (uint8_t *)PDF_M_NAME, PDF_M_NAME_LEN, NULL, 0, &found);
    node->has_transform = 0;
    if (found)
    {
        uint8_t *mat_start = NULL;
        uint8_t *mat_bound = NULL;
        ptr = body_start + code + PDF_M_NAME_LEN;

        code = pdf_resolve_container_or_ref(ctx, pdf_state, ptr, body_end, '[',
            &mat_start, &mat_bound);
        if (code < 0)
        {
            prc_free(ctx, node->name);
            node->name = NULL;
            return code;
        }

        ptr = mat_start + 1;
        for (int i = 0; i < 12; i++)
        {
            code = pdf_eat_white_space(ctx, &ptr, mat_bound);
            if (code < 0 || *ptr == ']')
            {
                prc_free(ctx, node->name);
                node->name = NULL;
                prc_error(ctx, PRC_ERROR_PARSE, "Expected 12 matrix entries in /M\n");
                return PRC_ERROR_PARSE;
            }
            char *endptr = NULL;
            node->transform[i] = strtod((const char *)ptr, &endptr);
            if (endptr == (char *)ptr || (uint8_t *)endptr > mat_bound)
            {
                prc_free(ctx, node->name);
                node->name = NULL;
                prc_error(ctx, PRC_ERROR_PARSE, "Failed to parse matrix entry in /M\n");
                return PRC_ERROR_PARSE;
            }
            ptr = (uint8_t *)endptr;
        }
        uint8_t is_identity =
            (node->transform[0] == 1.0 && node->transform[1] == 0.0 && node->transform[2] == 0.0 &&
                node->transform[3] == 0.0 && node->transform[4] == 1.0 && node->transform[5] == 0.0 &&
                node->transform[6] == 0.0 && node->transform[7] == 0.0 && node->transform[8] == 1.0 &&
                node->transform[9] == 0.0 && node->transform[10] == 0.0 && node->transform[11] == 0.0);
        node->has_transform = !is_identity;
    }
    return 0;
}

/* Parse the values %d %d R that are contained with the brackets [ to  ]
   When we call this we should already be sitting on a [ as the next character */
static int
pdf_parse_array_prc(prc_context *ctx, uint8_t *boundary,
    uint8_t *ptr_in, uint32_t *num_entries, uint32_t **list_obj,
    uint32_t **list_gen)
{
    int code;
    uint8_t *ptr = ptr_in;
    uint32_t val1, val2;
    uint32_t index = 0;
    uint32_t *obj_entries = NULL;
    uint32_t *gen_entries = NULL;

    if (*ptr != '[')
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not read [ in PDF file\n");
        return PRC_ERROR_PARSE;
    }
    ptr++;

    /* First find out how many R values there are before we hit ] */
    *num_entries = 0;
    while (ptr < boundary && *ptr != ']')
    {
        if (strncmp((const char *)ptr, "R", 1) == 0)
        {
            (*num_entries)++;
        }
        ptr++;
    }
    if (ptr >= boundary || *ptr != ']')
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not read ] in PDF file\n");
        return PRC_ERROR_PARSE;
    }
    if (*num_entries == 0)
    {
        /* No views in the array. I have seen this before*/
        return 0;
    }
    /* Now we have to allocate the entries */
    gen_entries = (uint32_t *)prc_calloc(ctx, *num_entries, sizeof(uint32_t));
    if (gen_entries == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Did not allocate entries\n");
        return PRC_ERROR_MEMORY;
    }
    obj_entries = (uint32_t *)prc_calloc(ctx, *num_entries, sizeof(uint32_t));
    if (obj_entries == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Did not allocate entries\n");
        prc_free(ctx, gen_entries);
        return PRC_ERROR_MEMORY;
    }

    /* Now we have to read the entries */
    ptr = ptr_in + 1;
    while (ptr < boundary && *ptr != ']')
    {
        /* The first pass counted the R characters up to the first ], and this pass takes an entry
           at a time by a different rule, so it can find more entries than were counted. */
        if (index >= *num_entries)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "More entries than references in PDF array\n");
            code = PRC_ERROR_PARSE;
            goto fail;
        }
        code = sscanf((const char *)ptr, "%u %u", &val1, &val2);
        if (code != 2)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not read entry in PDF file\n");
            goto fail;
        }
        /* Eat white space and the R character */
        code = pdf_eat_white_space(ctx, &ptr, boundary);
        if (code < 0)
        {
            goto fail;
        }
        obj_entries[index] = val1;
        gen_entries[index] = val2;
        index++;

        /* Move ptr past 'R', without going past the closing ] to find one */
        while (*ptr != 'R')
        {
            ptr++;
            if (ptr >= boundary || *ptr == ']')
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Did not read R in PDF file\n");
                code = PRC_ERROR_PARSE;
                goto fail;
            }
        }
        ptr++;
        /* Eat any white space */
        code = pdf_eat_white_space(ctx, &ptr, boundary);
        if (code < 0)
        {
            goto fail;
        }
    }
    if (ptr >= boundary || *ptr != ']')
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not read ] in PDF file\n");
        goto fail;
    }
    *list_obj = obj_entries;
    *list_gen = gen_entries;
    return 0;

fail:
    prc_free(ctx, obj_entries);
    prc_free(ctx, gen_entries);
    return (code < 0) ? code : PRC_ERROR_PARSE;
}

/* Parse the view object. */
static int
pdf_parse_view_prc(prc_context *ctx, prc_pdf_state *pdf_state, uint32_t obj_num,
    uint32_t gen_num, uint8_t *ptr_in, uint8_t *boundary, prc_api_view *view)
{
    /* Look for PDF_C2W_NAME, PDF_CO_NAME, PDF_IN_NAME, PDF_XN_NAME before endobj */
    int code;
    uint8_t *ptr_temp = ptr_in;
    uint8_t *str_start;
    uint8_t found;

    code = pdf_search_for_tag(ctx, ptr_temp, boundary, (uint8_t*) PDF_C2W_NAME, PDF_C2W_NAME_LEN,
                             (uint8_t *) PDF_ENDOBJ_NAME, PDF_ENDOBJ_NAME_LEN, &found);
    if (found)
    {
        ptr_temp += code;
        ptr_temp += PDF_C2W_NAME_LEN;
        /* Get rid of white spaces and read the [ */
        code = pdf_eat_white_space(ctx, &ptr_temp, boundary);
        if (code < 0)
        {
            return code;
        }
        if (strncmp((const char *)ptr_temp, "[", 1) != 0)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not read [ in PDF file\n");
            return PRC_ERROR_PARSE;
        }
        ptr_temp++;
        /* Now read the 12 matrix entries */
        code = sscanf((const char *)ptr_temp, "%lf %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf",
            &view->camera_to_world_matrix[0], &view->camera_to_world_matrix[1],
            &view->camera_to_world_matrix[2], &view->camera_to_world_matrix[3],
            &view->camera_to_world_matrix[4], &view->camera_to_world_matrix[5],
            &view->camera_to_world_matrix[6], &view->camera_to_world_matrix[7],
            &view->camera_to_world_matrix[8], &view->camera_to_world_matrix[9],
            &view->camera_to_world_matrix[10], &view->camera_to_world_matrix[11]);
        if (code != 12)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not read matrix in PDF file\n");
            return PRC_ERROR_PARSE;
        }
    }
    else
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find C2W in PDF file\n");
        /* Eat this error -- as it does occur but should not end everything */
        return 0;
    }
    ptr_temp = ptr_in;
    code = pdf_search_for_tag(ctx, ptr_temp, boundary, (uint8_t *) PDF_CO_NAME, PDF_CO_NAME_LEN,
                              (uint8_t *) PDF_ENDOBJ_NAME, PDF_ENDOBJ_NAME_LEN, &found);
    if (found)
    {
        /* Read in a single double value */
        ptr_temp += code;
        ptr_temp += PDF_CO_NAME_LEN;
        code = pdf_eat_white_space(ctx, &ptr_temp, boundary);
        if (code < 0)
        {
            return code;
        }
        code = sscanf((const char *)ptr_temp, "%lf", &view->center_orbit_z);
        if (code != 1)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not read center orbit in PDF file\n");
            return PRC_ERROR_PARSE;
        }
    }
    else
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find CO in PDF file\n");
        return code;
    }

    ptr_temp = ptr_in;
    code = pdf_search_for_tag(ctx, ptr_temp, boundary, (uint8_t *) PDF_XN_NAME, PDF_XN_NAME_LEN,
                              (uint8_t *) PDF_ENDOBJ_NAME, PDF_ENDOBJ_NAME_LEN, &found);
    if (found)
    {
        ptr_temp += code;
        ptr_temp += PDF_XN_NAME_LEN;
        /* Read in a string that is bracketed by parenthesis ( ) */
        code = pdf_eat_white_space(ctx, &ptr_temp, boundary);
        if (code < 0)
        {
            return code;
        }

        /* We can have a literal string or a hexadecimal encoded string */
        if (!(strncmp((const char *)ptr_temp, "(", 1) == 0 ||
              strncmp((const char *)ptr_temp, "<", 1) == 0))
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not read ( or < in PDF file\n");
            return PRC_ERROR_PARSE;
        }

        if (strncmp((const char *)ptr_temp, "(", 1) == 0)
        {
            ptr_temp++;
            str_start = ptr_temp;

            code = pdf_parse_text_prc(ctx, 0, str_start, boundary, &view->external_name);
            if (code < 0)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Did not read externaL name in PDF file\n");
                return code;
            }
        }
        else
        {
            /* String is hex encoded */
            ptr_temp++;
            str_start = ptr_temp;

            code = prc_pdf_get_hexstring(ctx, pdf_state->decrypt_params, obj_num, gen_num,
                                         str_start, boundary, &view->external_name);
            if (code < 0)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Did not read externaL name in PDF file\n");
                return code;
            }
        }
    }
    else
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find XN in PDF file\n");
        return code;
    }

    /* Lets look for some optional content.  First the Background */
    ptr_temp = ptr_in;
    code = pdf_search_for_tag(ctx, ptr_temp, boundary, (uint8_t *)PDF_BG_NAME, PDF_BG_NAME_LEN,
        (uint8_t *)PDF_ENDOBJ_NAME, PDF_ENDOBJ_NAME_LEN, &found);
    if (found)
    {
        ptr_temp += code + PDF_BG_NAME_LEN;
        code = pdf_parse_background_color_dict(ctx, pdf_state, ptr_temp, boundary,
                                               view->background_color);
        if (code < 0)
        {
            view->has_background_color = 0;
        }
        else
        {
            view->has_background_color = 1;
        }
    }
    else
    {
        view->has_background_color = 0;
    }

    /* Now the lighting scheme */
    ptr_temp = ptr_in;
    code = pdf_search_for_tag(ctx, ptr_temp, boundary, (uint8_t *)PDF_LS_NAME, PDF_LS_NAME_LEN,
        (uint8_t *)PDF_ENDOBJ_NAME, PDF_ENDOBJ_NAME_LEN, &found);
    if (found)
    {
        ptr_temp += code + PDF_LS_NAME_LEN;
        code = pdf_parse_lighting_scheme_dict(ctx, pdf_state, ptr_temp, boundary,
            &view->lighting);
        if (code < 0)
        {
            view->has_lighting = 0;
        }
        else
        {
            view->has_lighting = 1;
            code = pdf_create_lighting_scheme(ctx, &view->lighting);
            if (code < 0)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Error creating lighting scheme\n");
                return code;
            }
        }
    }
    else
    {
        view->has_lighting = 0;
    }

    /* Now any Projection */
    ptr_temp = ptr_in;
    code = pdf_search_for_tag(ctx, ptr_temp, boundary, (uint8_t *)PDF_P_NAME, PDF_P_NAME_LEN,
        (uint8_t *)PDF_ENDOBJ_NAME, PDF_ENDOBJ_NAME_LEN, &found);
    if (found)
    {
        ptr_temp += code + PDF_P_NAME_LEN;
        code = pdf_parse_projection_dict(ctx, pdf_state, ptr_temp, boundary,
            &view->projection);
        if (code < 0)
        {
            view->has_projection = 0;
        }
        else
        {
            view->has_projection = 1;
        }
    }
    else
    {
        view->has_projection = 0;
    }

    /* Any rendering mode */
    ptr_temp = ptr_in;
    code = pdf_search_for_tag(ctx, ptr_temp, boundary, (uint8_t *)PDF_RM_NAME, PDF_RM_NAME_LEN,
        (uint8_t *)PDF_ENDOBJ_NAME, PDF_ENDOBJ_NAME_LEN, &found);
    if (found)
    {
        ptr_temp += code + PDF_RM_NAME_LEN;
        code = pdf_parse_render_mode_dict(ctx, pdf_state, ptr_temp, boundary,
            &view->render_mode);
        if (code < 0)
        {
            view->has_render_mode = 0;
        }
        else
        {
            view->has_render_mode = 1;
        }
    }
    else
    {
        view->has_render_mode = 0;
    }

    /* Cross sections */
    view->num_cross_sections = 0;
    ptr_temp = ptr_in;
    code = pdf_search_for_tag(ctx, ptr_temp, boundary, (uint8_t *)PDF_SA_NAME, PDF_SA_NAME_LEN,
        (uint8_t *)PDF_ENDOBJ_NAME, PDF_ENDOBJ_NAME_LEN, &found);
    if (found)
    {
        uint32_t *cross_obj_num = NULL;
        uint32_t *cross_gen_num = NULL;
        uint32_t num_cross_sections = 0;
        uint32_t size_out = 0;
        uint8_t is_object_stream_item = 0;

        ptr_temp += code + PDF_SA_NAME_LEN;

        code = pdf_parse_array_prc(ctx, boundary, ptr_temp, &num_cross_sections,
            &cross_obj_num, &cross_gen_num);
        view->num_cross_sections = num_cross_sections;
        if (code == 0 && num_cross_sections > 0)
        {
            view->cross_sections = (prc_api_cross_section *)prc_calloc(ctx, num_cross_sections,
                sizeof(prc_api_cross_section));
            if (view->cross_sections == NULL)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "Did not allocate cross sections\n");
                prc_free(ctx, cross_obj_num);
                prc_free(ctx, cross_gen_num);
                return PRC_ERROR_MEMORY;
            }
            for (uint32_t i = 0; i < num_cross_sections; i++)
            {
                /* Search for that object using the xref table */
                ptr_temp = prc_pdf_get_ptr_to_obj(ctx, pdf_state,
                    cross_obj_num[i], &size_out, &is_object_stream_item);
                if (ptr_temp == NULL)
                {
                    /* Fallback for direct objects missing from xref index state. */
                    code = pdf_get_ptr_to_obj(ctx, cross_obj_num[i], pdf_state->pdf_buff_in,
                        pdf_state->pdf_buff_in + pdf_state->size_in, &ptr_temp);
                    if (code < 0 || ptr_temp == NULL)
                    {
                        prc_error(ctx, PRC_ERROR_PARSE, "Did not find object in PDF file\n");
                        prc_free(ctx, cross_obj_num);
                        prc_free(ctx, cross_gen_num);
                        prc_free(ctx, view->cross_sections);
                        return PRC_ERROR_PARSE;
                    }
                    is_object_stream_item = 0;
                    size_out = pdf_state->size_in - (uint32_t)(ptr_temp - pdf_state->pdf_buff_in);
                }

                /* And now parse the cross section information */
                code = pdf_parse_cross_section_dict(ctx, pdf_state, ptr_temp,
                    ptr_temp + size_out, &view->cross_sections[i]);
                if (code < 0)
                {
                    prc_error(ctx, PRC_ERROR_PARSE, "Did not parse cross section in PDF file\n");
                    prc_free(ctx, cross_obj_num);
                    prc_free(ctx, cross_gen_num);
                    prc_free(ctx, view->cross_sections);
                    return PRC_ERROR_PARSE;
                }
            }
            prc_free(ctx, cross_obj_num);
            prc_free(ctx, cross_gen_num);
        }
    }

    view->node_array_return = 0;
    /* This is a boolean we need to look for */
    ptr_temp = ptr_in;
    code = pdf_search_for_tag(ctx, ptr_temp, boundary, (uint8_t *)PDF_NR_NAME, PDF_NR_NAME_LEN,
        (uint8_t *)PDF_ENDOBJ_NAME, PDF_ENDOBJ_NAME_LEN, &found);
    if (found)
    {
        ptr_temp += code + PDF_NR_NAME_LEN;
        code = pdf_eat_white_space(ctx, &ptr_temp, boundary);
        if (code < 0)
        {
            return code;
        }
        if (strncmp((const char *)ptr_temp, "true", 4) == 0)
        {
            view->node_array_return = 1;
        }
    }

    /* Node array */
    view->node_array_size = 0;
    ptr_temp = ptr_in;
    code = pdf_search_for_tag(ctx, ptr_temp, boundary, (uint8_t *)PDF_NA_NAME, PDF_NA_NAME_LEN,
        (uint8_t *)PDF_ENDOBJ_NAME, PDF_ENDOBJ_NAME_LEN, &found);
    if (found)
    {
        uint32_t *na_obj_num = NULL;
        uint32_t *na_gen_num = NULL;
        uint32_t num_na_entries = 0;
        uint32_t size_out = 0;
        uint8_t is_object_stream_item = 0;

        ptr_temp += code + PDF_SA_NAME_LEN;

        code = pdf_parse_array_prc(ctx, boundary, ptr_temp, &num_na_entries,
            &na_obj_num, &na_gen_num);
        view->node_array_size = num_na_entries;
        if (code == 0 && num_na_entries > 0)
        {
            view->node_array = (prc_api_node_array *)prc_calloc(ctx, num_na_entries,
                sizeof(prc_api_node_array));
            if (view->node_array == NULL)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "Did not allocate node array\n");
                prc_free(ctx, na_obj_num);
                prc_free(ctx, na_gen_num);
                return PRC_ERROR_MEMORY;
            }
            for (uint32_t i = 0; i < num_na_entries; i++)
            {
                /* Search for that object using the xref table */
                ptr_temp = prc_pdf_get_ptr_to_obj(ctx, pdf_state,
                    na_obj_num[i], &size_out, &is_object_stream_item);
                if (ptr_temp == NULL)
                {
                    /* Fallback for direct objects missing from xref index state. */
                    code = pdf_get_ptr_to_obj(ctx, na_obj_num[i], pdf_state->pdf_buff_in,
                        pdf_state->pdf_buff_in + pdf_state->size_in, &ptr_temp);
                    if (code < 0 || ptr_temp == NULL)
                    {
                        prc_error(ctx, PRC_ERROR_PARSE, "Did not find object in PDF file\n");
                        prc_free(ctx, na_obj_num);
                        prc_free(ctx, na_gen_num);
                        prc_free(ctx, view->node_array);
                        return PRC_ERROR_PARSE;
                    }
                    is_object_stream_item = 0;
                    size_out = pdf_state->size_in - (uint32_t)(ptr_temp - pdf_state->pdf_buff_in);
                }

                /* And now parse the node array information */
                code = pdf_parse_single_node_dict(ctx, pdf_state, na_obj_num[i],
                    na_gen_num[i], ptr_temp, ptr_temp + size_out, &view->node_array[i]);
                if (code < 0)
                {
                    prc_error(ctx, PRC_ERROR_PARSE, "Did not parse node array in PDF file\n");
                    prc_free(ctx, na_obj_num);
                    prc_free(ctx, na_gen_num);
                    prc_free(ctx, view->node_array);
                    return PRC_ERROR_PARSE;
                }
            }
            prc_free(ctx, na_obj_num);
            prc_free(ctx, na_gen_num);
        }
    }

    /* 1, not 0: a view with no C2W returns 0 above, and the caller skips any
       view that returns 0 or less. Returning 0 here as well made it drop every
       good view too. */
    return 1;
}

/* Working from the object where the 3D stream is defined get the dictionary
   that has the views. Those entries could be all there or we could be
   referencing another object that has the entries. Use the xref object to
   search and return them.

   /VA is looked for only up to dict_end, where the stream's data begins: it
   belongs to the 3D stream's dictionary (ISO 32000-1, 13.6.3 "3D Streams",
   Table 300 "Entries in a 3D stream dictionary"). Searching on through the stream found "/VA" in
   the compressed PRC bytes of files whose dictionary has none, and refused
   the file when what followed was not an object reference. */
static int
pdf_get_view_array_prc(prc_context *ctx, prc_pdf_state *pdf_state, uint8_t *ptr,
    const uint8_t *dict_end, uint32_t *num_views, prc_api_view **views)
{
    int code;
    uint32_t object_ref_num = 0;
    uint32_t object_generation_num;
    uint8_t found_array = 0;
    uint8_t found_ref = 0;
    uint32_t *dict_obj_num = NULL;
    uint32_t *dict_gen_num = NULL;
    uint8_t *ptr_temp;
    prc_api_view *cam_views = NULL;
    uint32_t k;
    uint8_t found_object = 0;
    uint32_t size_out;
    uint32_t offset;
    uint8_t is_object_stream_item = 0;
    prc_pdf_decrypt_params *decrypt_params = pdf_state->decrypt_params;
    prc_pdf_head_xref *head_xref = pdf_state->head_xref;
    prc_pdf_uncompressed_object_stream_list *stream_list = pdf_state->stream_list;
    uint8_t *pdf_buff_in = pdf_state->pdf_buff_in;
    uint32_t size_in = pdf_state->size_in;
    uint8_t *array_boundary = pdf_buff_in + size_in;
    uint8_t *object_end = NULL;

    *num_views = 0;

    /* Read until we get /VA, within the dictionary */
    if (dict_end > pdf_buff_in + size_in)
        dict_end = pdf_buff_in + size_in;
    while (ptr + PDF_VA_NAME_LEN <= dict_end)
    {
        if (strncmp((const char *)ptr, PDF_VA_NAME, PDF_VA_NAME_LEN) == 0)
        {
            ptr += PDF_VA_NAME_LEN;
            code = pdf_eat_white_space(ctx, &ptr, pdf_buff_in + size_in);
            if (code < 0)
            {
                return code;
            }

            /* This will either be an array or an object reference */
            if (*ptr == '[')
            {
                /* We have an array */
                found_array = 1;
            }
            else
            {
                /* We have an object reference */
                code = sscanf((const char *)ptr, "%u %u", &object_ref_num, &object_generation_num);
                if (code != 2)
                {
                    prc_error(ctx, PRC_ERROR_PARSE, "Did not read object in PDF file\n");
                    return PRC_ERROR_PARSE;
                }
                found_ref = 1;
            }
            break;
        }
        ptr++;
    }

    if (!found_array && found_ref)
    {
        /* We have not found the array yet. The VA entry referenced a single
           item. I suppose this could be a single view, but that would be weird.
           For now lets just assume this reference will reference an array */
        if (head_xref == NULL)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "No xref table in PDF file\n");
            return PRC_ERROR_PARSE;
        }
        /* Search through the xref table for the object reference */
        ptr_temp = prc_pdf_get_ptr_to_obj(ctx, pdf_state, object_ref_num, &size_out,
            &is_object_stream_item);

        if (ptr_temp == NULL)
        {
            /* Fallback for files where this object is not indexed by current xref data.
               This only finds direct objects (not compressed object stream members). */
            code = pdf_get_ptr_to_obj(ctx, object_ref_num, pdf_buff_in,
                pdf_buff_in + size_in, &ptr_temp);
            if (code < 0 || ptr_temp == NULL)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Did not find object in PDF file\n");
                return PRC_ERROR_PARSE;
            }
            is_object_stream_item = 0;
            size_out = size_in - (uint32_t)(ptr_temp - pdf_buff_in);
        }

        if (!is_object_stream_item)
        {
            /* Get past PDF_OBJECT_NAME */

            offset = pdf_search_for_tag(ctx, ptr_temp, ptr_temp + size_out,
                (uint8_t *) PDF_OBJECT_NAME, PDF_OBJECT_NAME_LEN,
                (uint8_t *) PDF_ENDOBJ_NAME, PDF_ENDOBJ_NAME_LEN, &found_object);
            if (!found_object)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Did not find object in PDF file\n");
                return PRC_ERROR_PARSE;
            }
            ptr_temp += offset + PDF_OBJECT_NAME_LEN;

        }
        /* Eat white space and then check for [ */
        if (is_object_stream_item)
        {
            /* size_out was measured from where the object starts, so the end of the object is
               fixed here, before the white space is skipped. */
            object_end = ptr_temp + size_out;
        }
        code = pdf_eat_white_space(ctx, &ptr_temp, pdf_buff_in + size_in);
        if (code < 0)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not eat white space in PDF file\n");
            return code;
        }
        if (*ptr_temp == '[')
        {
            found_array = 1;
            ptr = ptr_temp;
            if (is_object_stream_item)
            {
                array_boundary = object_end;
            }
            else
            {
                array_boundary = pdf_buff_in + size_in;
            }
        }
    }

    if (found_array)
    {
        code = pdf_parse_array_prc(ctx, array_boundary,
            ptr, num_views, &dict_obj_num, &dict_gen_num);
        if (code < 0)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not parse dictionary in PDF file\n");
            return code;
        }
        if (*num_views > 0)
        {
            uint32_t valid_count = 0;

            cam_views = (prc_api_view *)prc_calloc(ctx, *num_views,
                                                    sizeof(prc_api_view));
            if (cam_views == NULL)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "Did not allocate views\n");
                prc_free(ctx, dict_obj_num);
                prc_free(ctx, dict_gen_num);
                return PRC_ERROR_MEMORY;
            }
            for (k = 0; k < *num_views; k++)
            {
                memset(&cam_views[k], 0, sizeof(cam_views[k]));

                /* Search for that object using the xref table */
                ptr_temp = prc_pdf_get_ptr_to_obj(ctx, pdf_state,
                    dict_obj_num[k], &size_out, &is_object_stream_item);
                if (ptr_temp == NULL)
                {
                    /* Fallback for direct objects missing from xref index state. */
                    code = pdf_get_ptr_to_obj(ctx, dict_obj_num[k], pdf_buff_in,
                        pdf_buff_in + size_in, &ptr_temp);
                    if (code < 0 || ptr_temp == NULL)
                    {
                        prc_error(ctx, PRC_ERROR_PARSE, "Did not find object in PDF file\n");
                        pdf_free_view_array_partial(ctx, cam_views, valid_count);
                        prc_free(ctx, dict_obj_num);
                        prc_free(ctx, dict_gen_num);
                        return PRC_ERROR_PARSE;
                    }
                    is_object_stream_item = 0;
                    size_out = size_in - (uint32_t)(ptr_temp - pdf_buff_in);
                }

                /* And now parse the camera view object, including information
                   that will let us find references in the file for the various
                   parameters */
                code = pdf_parse_view_prc(ctx, pdf_state,
                                          dict_obj_num[k], dict_gen_num[k], ptr_temp,
                                          ptr_temp + size_out, &cam_views[k]);
                if (code < 0 || code == 0)
                {
                    /* This view object is invalid, missing a usable C2W matrix, or
                       otherwise malformed. Ignore it and continue parsing the
                       remaining entries instead of failing the whole document.
                       The names are freed, so the slot is cleared: it can stay
                       inside the count until a later view takes its place. */
                    prc_free(ctx, cam_views[k].external_name);
                    prc_free(ctx, cam_views[k].internal_name);
                    memset(&cam_views[k], 0, sizeof(cam_views[k]));
                    continue;
                }

                /* Keep the valid views together at the start of the array, which is
                   the part the count covers and the release frees. */
                if (k != valid_count)
                {
                    cam_views[valid_count] = cam_views[k];
                    memset(&cam_views[k], 0, sizeof(cam_views[k]));
                }
                valid_count++;
            }
            *num_views = valid_count;
            if (valid_count == 0)
            {
                prc_free(ctx, cam_views);
                cam_views = NULL;
                *num_views = 0;
            }
            prc_free(ctx, dict_obj_num);
            prc_free(ctx, dict_gen_num);
        }
    }
    *views = cam_views;
    return 0;
}

static int
pdf_char_to_lower(uint8_t ch)
{
    if (ch >= 'A' && ch <= 'Z')
    {
        return (uint8_t)(ch - 'A' + 'a');
    }
    return ch;
}

static int
pdf_buffer_contains_ascii_case_insensitive(const uint8_t *buf, uint32_t buf_len,
    const char *needle)
{
    uint32_t i;
    uint32_t j;
    uint32_t needle_len = (uint32_t)strlen(needle);

    if (needle_len == 0 || buf_len < needle_len)
    {
        return 0;
    }

    for (i = 0; i + needle_len <= buf_len; i++)
    {
        for (j = 0; j < needle_len; j++)
        {
            if (pdf_char_to_lower(buf[i + j]) !=
                pdf_char_to_lower((uint8_t)needle[j]))
            {
                break;
            }
        }
        if (j == needle_len)
        {
            return 1;
        }
    }
    return 0;
}

static int
pdf_buffer_looks_like_pdf(const uint8_t *buf, uint32_t buf_len)
{
    uint32_t i;
    uint32_t head_scan_len;
    uint32_t tail_scan_len;
    const uint8_t *tail_ptr;

    if (buf == NULL || buf_len < 16)
    {
        return 0;
    }

    head_scan_len = (buf_len < 1024) ? buf_len : 1024;
    for (i = 0; i + 5 <= head_scan_len; i++)
    {
        if (memcmp(buf + i, "%PDF-", 5) == 0)
        {
            break;
        }
    }
    if (i + 5 > head_scan_len)
    {
        return 0;
    }

    tail_scan_len = (buf_len < 8192) ? buf_len : 8192;
    tail_ptr = buf + (buf_len - tail_scan_len);
    if (!pdf_buffer_contains_ascii_case_insensitive(tail_ptr, tail_scan_len,
        "startxref"))
    {
        return 0;
    }

    return 1;
}

static int
pdf_try_extract_from_embedded_pdfs(prc_context *ctx, uint8_t *pdf_buff_in,
    uint32_t size_in, prc_pdf_head_xref *head_xref,
    prc_pdf_uncompressed_object_stream_list *stream_list,
    uint8_t streams_encrypted, prc_pdf_decrypt_params *decrypt_params,
    uint8_t **buff_out,
    uint32_t *size_out, prc_api_view **views, uint32_t *number_views,
    uint32_t recursive_depth)
{
    uint32_t j;
    uint32_t tried_candidates = 0;
    const uint32_t max_candidates = 64;
    uint8_t *file_end = pdf_buff_in + size_in;

    if (head_xref == NULL || head_xref->xref_objects == NULL)
    {
        return 0;
    }

    for (j = 0; j < head_xref->num_objects; j++)
    {
        uint8_t *filespec_ptr;
        uint8_t *ef_dict_start;
        uint8_t *ef_dict_end;
        uint8_t keyout[PDF_MAX_DICT_VALUE];
        uint32_t actual_keyout_len;
        uint32_t filespec_size;
        uint32_t embedded_obj_num = 0;
        uint32_t embedded_gen_num = 0;
        uint8_t is_object_stream_item = 0;
        prc_pdf_state pdf_state;

        int code;

        if (tried_candidates >= max_candidates)
        {
            break;
        }

        if (head_xref->xref_objects[j].type != PRC_PDF_XREF_USED_TYPE)
        {
            continue;
        }

        filespec_ptr = pdf_buff_in + head_xref->xref_objects[j].byte_offset;

        code = prc_pdf_dict_get_type(ctx, filespec_ptr, file_end,
            PDF_TYPE_NAME, keyout, PDF_MAX_DICT_VALUE, &actual_keyout_len);
        if (code <= 0 || strncmp((const char *)keyout, "/Filespec", actual_keyout_len) != 0)
        {
            continue;
        }

        pdf_state.decrypt_params = decrypt_params;
        pdf_state.head_xref = head_xref;
        pdf_state.stream_list = stream_list;
        pdf_state.pdf_buff_in = pdf_buff_in;
        pdf_state.size_in = size_in;
        filespec_ptr = prc_pdf_get_ptr_to_obj(ctx, &pdf_state,
            head_xref->xref_objects[j].object_number,
            &filespec_size, &is_object_stream_item);
        if (filespec_ptr == NULL)
        {
            continue;
        }

        code = prc_pdf_dict_get_dict(ctx, filespec_ptr, filespec_ptr + filespec_size,
            PDF_EF_NAME, &ef_dict_start, &ef_dict_end);
        if (code <= 0)
        {
            continue;
        }

        code = prc_pdf_dict_get_ref(ctx, ef_dict_start, ef_dict_end, PDF_F_NAME,
            &embedded_obj_num, &embedded_gen_num);
        if (code <= 0 || embedded_obj_num == 0)
        {
            continue;
        }

        prc_error(ctx, PRC_ERROR_PARSE,
            "Embedded Filespec candidate stream ref: %u %u\n",
            embedded_obj_num, embedded_gen_num);

        {
            uint8_t *embedded_ptr;
            uint32_t embedded_size;
            uint8_t embedded_is_stream_item;
            uint8_t *ptr_stream;
            uint32_t stream_length;
            uint32_t stream_obj_num;
            uint32_t stream_gen_num;
            uint8_t *decoded_stream = NULL;
            uint32_t decoded_size = 0;
            prc_pdf_state pdf_state;

            pdf_state.decrypt_params = decrypt_params;
            pdf_state.head_xref = head_xref;
            pdf_state.stream_list = stream_list;
            pdf_state.pdf_buff_in = pdf_buff_in;
            pdf_state.size_in = size_in;
            embedded_ptr = prc_pdf_get_ptr_to_obj(ctx, &pdf_state, embedded_obj_num,
                &embedded_size, &embedded_is_stream_item);
            if (embedded_ptr == NULL)
            {
                continue;
            }

            code = pdf_get_stream_info(ctx, embedded_ptr, file_end, &ptr_stream,
                &stream_length, &stream_obj_num, &stream_gen_num);
            if (code < 0)
            {
                continue;
            }

            if (stream_length == 0 || stream_length > (64U * 1024U * 1024U))
            {
                continue;
            }

            if (streams_encrypted)
            {
                size_t decrypted_size = pdf_decrypt_get_size(ctx, decrypt_params,
                    stream_length);
                uint8_t *decrypted_data;
                uint32_t actual_decrypted_size;

                if (decrypted_size == 0)
                {
                    continue;
                }

                decrypted_data = (uint8_t *)prc_calloc(ctx, decrypted_size,
                    sizeof(uint8_t));
                if (decrypted_data == NULL)
                {
                    continue;
                }

                code = pdf_get_decrypted_stream_data(ctx, ptr_stream, stream_length,
                    decrypt_params, decrypted_data, decrypted_size, stream_obj_num,
                    stream_gen_num, &actual_decrypted_size);
                if (code < 0)
                {
                    prc_free(ctx, decrypted_data);
                    continue;
                }

                code = pdf_get_stream_data(ctx, embedded_ptr, file_end, decrypted_data,
                    actual_decrypted_size, &decoded_stream, &decoded_size);
                prc_free(ctx, decrypted_data);
                if (code < 0)
                {
                    continue;
                }
            }
            else
            {
                code = pdf_get_stream_data(ctx, embedded_ptr, file_end, ptr_stream,
                    stream_length, &decoded_stream, &decoded_size);
                if (code < 0)
                {
                    continue;
                }
            }

            if (decoded_stream == NULL)
            {
                continue;
            }

            if (pdf_buffer_looks_like_pdf(decoded_stream, decoded_size))
            {
                tried_candidates++;
                prc_error(ctx, PRC_ERROR_PARSE,
                    "Trying embedded child PDF (Filespec path), size=%u, attempt=%u\n",
                    decoded_size, tried_candidates);
                code = pdf_extract_prc_internal(ctx, decoded_stream, decoded_size,
                    buff_out, size_out, views, number_views, recursive_depth);
                prc_free(ctx, decoded_stream);
                if (code == 0)
                {
                    prc_error(ctx, PRC_ERROR_PARSE,
                        "Embedded child PDF extraction succeeded (Filespec path)\n");
                    return 1;
                }
                continue;
            }

            prc_free(ctx, decoded_stream);
        }
    }

    for (j = 0; j < head_xref->num_objects; j++)
    {
        uint8_t *obj_ptr;
        uint8_t *ptr_stream;
        uint32_t stream_length;
        uint32_t stream_obj_num;
        uint32_t stream_gen_num;
        uint8_t *decoded_stream = NULL;
        uint32_t decoded_size = 0;
        int code;

        if (tried_candidates >= max_candidates)
        {
            break;
        }

        if (head_xref->xref_objects[j].type != PRC_PDF_XREF_USED_TYPE)
        {
            continue;
        }

        obj_ptr = pdf_buff_in + head_xref->xref_objects[j].byte_offset;
        code = pdf_get_stream_info(ctx, obj_ptr, file_end, &ptr_stream,
            &stream_length, &stream_obj_num, &stream_gen_num);
        if (code < 0)
        {
            continue;
        }

        if (stream_length == 0 || stream_length > (64U * 1024U * 1024U))
        {
            continue;
        }

        if (streams_encrypted)
        {
            size_t decrypted_size = pdf_decrypt_get_size(ctx, decrypt_params,
                stream_length);
            uint8_t *decrypted_data;
            uint32_t actual_decrypted_size;

            if (decrypted_size == 0)
            {
                continue;
            }

            decrypted_data = (uint8_t *)prc_calloc(ctx, decrypted_size,
                sizeof(uint8_t));
            if (decrypted_data == NULL)
            {
                continue;
            }

            code = pdf_get_decrypted_stream_data(ctx, ptr_stream, stream_length,
                decrypt_params, decrypted_data, decrypted_size, stream_obj_num,
                stream_gen_num, &actual_decrypted_size);
            if (code < 0)
            {
                prc_free(ctx, decrypted_data);
                continue;
            }

            code = pdf_get_stream_data(ctx, obj_ptr, file_end, decrypted_data,
                actual_decrypted_size, &decoded_stream, &decoded_size);
            prc_free(ctx, decrypted_data);
            if (code < 0)
            {
                continue;
            }
        }
        else
        {
            code = pdf_get_stream_data(ctx, obj_ptr, file_end, ptr_stream,
                stream_length, &decoded_stream, &decoded_size);
            if (code < 0)
            {
                continue;
            }
        }

        if (decoded_stream == NULL)
        {
            continue;
        }

        if (pdf_buffer_looks_like_pdf(decoded_stream, decoded_size))
        {
            tried_candidates++;
            prc_error(ctx, PRC_ERROR_PARSE,
                "Trying embedded child PDF (stream scan path), size=%u, attempt=%u\n",
                decoded_size, tried_candidates);
            code = pdf_extract_prc_internal(ctx, decoded_stream, decoded_size,
                buff_out, size_out, views, number_views, recursive_depth);
            prc_free(ctx, decoded_stream);
            if (code == 0)
            {
                prc_error(ctx, PRC_ERROR_PARSE,
                    "Embedded child PDF extraction succeeded (stream scan path)\n");
                return 1;
            }
            continue;
        }

        prc_free(ctx, decoded_stream);
    }

    return 0;
}

static int
pdf_name_has_prc_extension(const uint8_t *name_start, const uint8_t *name_end)
{
    uint32_t len;

    if (name_end < name_start)
    {
        return 0;
    }

    len = (uint32_t)(name_end - name_start);
    if (len >= 4)
    {
        if ((pdf_char_to_lower(name_end[-4]) == '.') &&
            (pdf_char_to_lower(name_end[-3]) == 'p') &&
            (pdf_char_to_lower(name_end[-2]) == 'r') &&
            (pdf_char_to_lower(name_end[-1]) == 'c'))
        {
            return 1;
        }
        if ((pdf_char_to_lower(name_end[-4]) == '.') &&
            (pdf_char_to_lower(name_end[-3]) == 'u') &&
            (pdf_char_to_lower(name_end[-2]) == '3') &&
            (pdf_char_to_lower(name_end[-1]) == 'd'))
        {
            return 1;
        }
    }
    return 0;
}

static int
prc_pdf_name_tree_find_prc(prc_context *ctx, uint8_t *ptr_in, uint8_t *ptr_end,
    uint8_t *file_start, uint32_t file_size, prc_pdf_head_xref *head_xref,
    prc_pdf_uncompressed_object_stream_list *stream_list,
    uint32_t *obj_num, uint32_t *gen_num)
{
    int code;
    int found_start = 0;
    uint32_t first_obj_num = 0;
    uint32_t first_gen_num = 0;
    uint32_t ext_obj_num = 0;
    uint32_t ext_gen_num = 0;

    *obj_num = 0;
    *gen_num = 0;

    /* First lets look for [ */
    while (ptr_in < ptr_end)
    {
        if (*ptr_in == '[')
        {
            ptr_in++;
            found_start = 1;
            break;
        }
        ptr_in++;
    }
    if (!found_start)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find name tree array in PDF file\n");
        return PRC_ERROR_PARSE;
    }

    /* Now read the entries */
    while (ptr_in < ptr_end)
    {
        /* Look for the string entry */
        if (*ptr_in == '(')
        {
            uint8_t *str_start = ptr_in + 1;
            uint8_t *str_end = str_start;
            uint8_t *ptr_filespec;
            uint8_t subtype_value[PDF_MAX_DICT_VALUE];
            uint32_t subtype_value_len = 0;
            uint32_t filespec_obj_num = 0;
            uint32_t filespec_gen_num = 0;
            uint32_t filespec_size = 0;
            uint8_t is_object_stream_item = 0;
            int has_prc_extension;
            prc_pdf_state pdf_state;

            /* Find the end of the string */
            while (str_end < ptr_end && *str_end != ')')
            {
                str_end++;
            }
            if (str_end >= ptr_end)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Did not find end of string in PDF file\n");
                return PRC_ERROR_PARSE;
            }

            has_prc_extension = pdf_name_has_prc_extension(str_start, str_end);

            ptr_in = str_end + 1;
            code = sscanf((const char *)ptr_in, "%u %u R", &filespec_obj_num, &filespec_gen_num);
            if (code == 2 && filespec_obj_num != 0)
            {
                if (first_obj_num == 0)
                {
                    first_obj_num = filespec_obj_num;
                    first_gen_num = filespec_gen_num;
                }

                pdf_state.decrypt_params = NULL;
                pdf_state.head_xref = head_xref;
                pdf_state.stream_list = stream_list;
                pdf_state.pdf_buff_in = file_start;
                pdf_state.size_in = file_size;
                ptr_filespec = prc_pdf_get_ptr_to_obj(ctx, &pdf_state,
                    filespec_obj_num, &filespec_size, &is_object_stream_item);
                if (ptr_filespec != NULL)
                {
                    code = prc_pdf_dict_get_type(ctx, ptr_filespec,
                        ptr_filespec + filespec_size, PDF_SUBTYPE_NAME,
                        subtype_value, PDF_MAX_DICT_VALUE, &subtype_value_len);
                    if (code > 0 &&
                        (pdf_buffer_contains_ascii_case_insensitive(subtype_value,
                            subtype_value_len, "prc") ||
                         pdf_buffer_contains_ascii_case_insensitive(subtype_value,
                            subtype_value_len, "u3d")))
                    {
                        *obj_num = filespec_obj_num;
                        *gen_num = filespec_gen_num;
                        return 1;
                    }
                }

                if (has_prc_extension && ext_obj_num == 0)
                {
                    ext_obj_num = filespec_obj_num;
                    ext_gen_num = filespec_gen_num;
                }
            }
        }
        else
        {
            ptr_in++;
        }
    }

    if (ext_obj_num != 0)
    {
        *obj_num = ext_obj_num;
        *gen_num = ext_gen_num;
        return 1;
    }

    if (first_obj_num != 0)
    {
        *obj_num = first_obj_num;
        *gen_num = first_gen_num;
        return 1;
    }

    return 0;
}

/* Look for Annotations that is subtype RichMedia. This is for PDF 2.0 style  */
static int
pdf_object_is_rich_media(prc_context *ctx, prc_pdf_decrypt_params *decrypt_params,
    prc_pdf_uncompressed_object_stream_list *stream_list, prc_pdf_head_xref *head_xref,
    uint8_t *pdf_buff_in, uint32_t size_in, uint32_t byte_offset, uint8_t *file_start,
    uint32_t file_size, uint32_t *prc_offset, uint32_t *rich_media_view_obj_num,
    uint32_t *rich_media_view_gen_num)
{
    uint8_t *ptr = pdf_buff_in + byte_offset;
    int code;
    uint8_t found_obj = 0;
    uint8_t found_dict_start = 0;
    uint8_t keyout[PDF_MAX_DICT_VALUE];
    uint32_t actual_keyout_len;
    uint32_t object_num_media;
    uint32_t gen_num_media;
    uint32_t object_num_media_settings;
    uint32_t gen_num_media_settings;
    uint8_t has_settings = 0;
    uint8_t *ptr_rich_media_assets;
    uint8_t *ptr_rich_media_names;
    uint8_t *ptr_rich_media_settings;
    uint8_t *ptr_activation_settings = NULL;
    uint8_t *dict_end;
    uint32_t size_out;
    uint8_t is_object_stream_item;
    uint32_t prc_file_spec_obj_num;
    uint32_t prc_file_spec_gen_num;
    uint32_t prc_file_obj_num;
    uint32_t prc_file_gen_num;
    prc_pdf_state pdf_state;

    *prc_offset = 0;
    *rich_media_view_obj_num = 0;
    *rich_media_view_gen_num = 0;

    /* Check if this is a dictionary */
    while (ptr < pdf_buff_in + size_in)
    {
        /* Read until we get past obj */
        if (strncmp((const char *)ptr, PDF_OBJECT_NAME, PDF_OBJECT_NAME_LEN) == 0)
        {
            found_obj = 1;
            break;
        }
        ptr++;
    }
    if (!found_obj)
    {
        ptr = pdf_buff_in + byte_offset;
        while (ptr + 1 < pdf_buff_in + size_in)
        {
            if (*ptr == '<' && *(ptr + 1) == '<')
            {
                found_dict_start = 1;
                break;
            }
            ptr++;
        }
        if (!found_dict_start)
        {
            return 0;
        }
    }
    else
    {
        ptr += PDF_OBJECT_NAME_LEN;

        /* Eat any white space */
        code = pdf_eat_white_space(ctx, &ptr, pdf_buff_in + size_in);
        if (code < 0)
        {
            return code;
        }
        /* Is it a dictionary */
        if (strncmp((const char *)ptr, "<<", 2) != 0)
        {
            return 0;
        }
    }

    /* Yes. Lets look for a Annot Type */
    code = prc_pdf_dict_get_type(ctx, ptr, pdf_buff_in + size_in,
        PDF_TYPE_NAME, keyout, PDF_MAX_DICT_VALUE, &actual_keyout_len);
    if (code <= 0)
    {
        return code;
    }
    if (strncmp((const char *)keyout, PDF_TYPE_ANNOT, actual_keyout_len) != 0)
    {
        return 0;
    }

    /* Now look for the Subtype */
    code = prc_pdf_dict_get_type(ctx, ptr, pdf_buff_in + size_in,
        PDF_SUBTYPE_NAME, keyout, PDF_MAX_DICT_VALUE, &actual_keyout_len);
    if (code <= 0)
    {
        return code;
    }
    if (strncmp((const char *)keyout, PDF_RICHMEDIA_NAME, actual_keyout_len) != 0)
    {
        return 0;
    }

    /* OK we have a RichMedia Annotation. It has to have content */
    code = prc_pdf_dict_get_ref(ctx, ptr, pdf_buff_in + size_in,
        PDF_RICHMEDIACONTENT_NAME, &object_num_media,
        &gen_num_media);
    if (code <= 0)
    {
        return code;
    }

    /* If might not have a settings entry. That is optional */
    code = prc_pdf_dict_get_ref(ctx, ptr, pdf_buff_in + size_in,
        PDF_RICHMEDIASETTINGS_NAME, &object_num_media_settings,
        &gen_num_media_settings);
    if (code < 0)
    {
        return code;
    }
    has_settings = code;

    /* Get the dictionary at the rich media content. That should have a list
       of embedded file names, one of which could be a prc file */
    /* The offsets in the cross-reference table count from the start of the file. The caller hands this
       function the object it is looking at, or a decoded stream, as pdf_buff_in, and an offset added to that
       lands somewhere else. Objects are looked up in the file. */
    pdf_state.decrypt_params = decrypt_params;
    pdf_state.head_xref = head_xref;
    pdf_state.stream_list = stream_list;
    pdf_state.pdf_buff_in = file_start;
    pdf_state.size_in = file_size;
    ptr_rich_media_assets = prc_pdf_get_ptr_to_obj(ctx, &pdf_state, object_num_media,
                                            &size_out, &is_object_stream_item);
    if (ptr_rich_media_assets == NULL)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find rich media assets object in PDF file\n");
        return PRC_ERROR_PARSE;
    }
    /* I believe this should be a dictionary of Assets which has a dictionary
       of names. Lets get the dictionary of names */
    code = prc_pdf_dict_get_dict(ctx, ptr_rich_media_assets,
        ptr_rich_media_assets + size_out, PDF_ASSETS_NAME,
        &ptr_rich_media_names, &dict_end);
    if (code < 0)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find rich media assets dictionary in PDF file\n");
        return code;
    }

    /* Now we need to get to the array that contains the name tree. This has
       a string name e.g. (myfile.prc) and value (obj num, gen num) pairs.
       We want to look for a name that has a .prc file name suffix */
    code = prc_pdf_name_tree_find_prc(ctx, ptr_rich_media_names, dict_end,
                                      file_start, file_size, head_xref,
                                      stream_list, &prc_file_spec_obj_num,
                                      &prc_file_spec_gen_num);
    if (code < 0 || prc_file_spec_obj_num == 0)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find prc file spec in rich media assets name tree\n");
        return code;
    }

    /* Get us the pointer to prc_file_spec_obj_num */
    ptr = prc_pdf_get_ptr_to_obj(ctx, &pdf_state, prc_file_spec_obj_num, &size_out,
        &is_object_stream_item);
    if (ptr == NULL)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find prc file spec object in PDF file\n");
        return PRC_ERROR_PARSE;
    }

    /* Get a pointer to the /EF dictionary */
    code = prc_pdf_dict_get_dict(ctx, ptr, ptr + size_out, PDF_EF_NAME, &ptr, &dict_end);
    if (code < 0)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find EF dictionary in PDF file\n");
        return code;
    }

    /* Now get the obj number and gen number associated with the /F entry */
    code = prc_pdf_dict_get_ref(ctx, ptr, dict_end, PDF_F_NAME, &prc_file_obj_num,
                                &prc_file_gen_num);
    if (code < 0 || prc_file_obj_num == 0)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find F entry in EF dictionary in PDF file\n");
        return code;
    }

    /* Finally we are at the actually PRC stream data. */
    ptr = prc_pdf_get_ptr_to_obj(ctx, &pdf_state, prc_file_obj_num, &size_out,
        &is_object_stream_item);
    if (ptr == NULL)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find prc file spec object in PDF file\n");
        return PRC_ERROR_PARSE;
    }

    /* The stream is given to the caller as an offset into the file. An object inside an object stream is in a
       decoded copy of that stream, so there is no offset to give, and a stream may not be one in any case. */
    if (is_object_stream_item || ptr < file_start || ptr >= file_start + file_size)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "The prc file object is not a stream in the PDF file\n");
        return PRC_ERROR_PARSE;
    }
    *prc_offset = (uint32_t)(ptr - file_start);

    if (has_settings)
    {
        ptr_rich_media_settings = prc_pdf_get_ptr_to_obj(ctx, &pdf_state, object_num_media_settings, &size_out, &is_object_stream_item);
        if (ptr_rich_media_settings == NULL)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not find rich media settings object in PDF file\n");
            return PRC_ERROR_PARSE;
        }

        /* Get the /Activation dictionary within this dictionary */
        code = prc_pdf_dict_get_dict(ctx, ptr_rich_media_settings,
            ptr_rich_media_settings + size_out, PDF_ACTIVATION_NAME,
            &ptr_activation_settings, &dict_end);

        /* Now look for the \View object num gen num in this dictionary. Settings with no /Activation
           give no view, and are not an error. The result of the search for it was not looked at, so the
           pointer was used though nothing had set it, and the end was measured from the settings object
           rather than from the dictionary the pointer is in. */
        if (code >= 0)
        {
            code = prc_pdf_dict_get_ref(ctx, ptr_activation_settings,
                dict_end, PDF_VIEW_NAME,
                rich_media_view_obj_num, rich_media_view_gen_num);
        }
        if (code < 0)
        {
            *rich_media_view_obj_num = 0;
            *rich_media_view_gen_num = 0;
        }
    }

    return 0;
 }

static int
pdf_object_is_prc(prc_context *ctx, uint8_t *pdf_buff_in, uint32_t size_in,
    uint32_t byte_offset)
{
    uint8_t *ptr = pdf_buff_in + byte_offset;
    int code;
    uint8_t keyout[PDF_MAX_DICT_VALUE];
    uint32_t actual_keyout_len;

    code = prc_pdf_dict_get_type(ctx, ptr, pdf_buff_in + size_in,
        PDF_SUBTYPE_NAME, keyout, PDF_PRC_NAME_LEN, &actual_keyout_len);

    if (code > 0 && strncmp((const char*) keyout, PDF_PRC_NAME, actual_keyout_len) == 0)
    {
        return 1;
    }
    else
    {
        return 0;
    }
}

/* See prc_pdf_offset_set in prc_pdf.h. Open addressing, linear probing, kept under half full. An
   offset of 0xFFFFFFFF cannot be stored (the slot holds offset + 1) and is always reported as new; it
   lies past the end of any file this code opens. */
void
pdf_offset_set_init(prc_context *ctx, prc_pdf_offset_set *set, uint32_t expected)
{
    uint32_t capacity = 16;

    set->slots = NULL;
    set->capacity = 0;
    while (capacity / 2 < expected)
    {
        if (capacity > (UINT32_MAX >> 2))
            return; /* too many to hold: run without the set */
        capacity *= 2;
    }
    set->slots = (uint32_t *)prc_calloc(ctx, capacity, sizeof(uint32_t));
    if (set->slots != NULL)
        set->capacity = capacity;
}

int
pdf_offset_set_add(prc_pdf_offset_set *set, uint32_t offset)
{
    uint32_t pos;

    if (set->slots == NULL || offset == UINT32_MAX)
        return 1;
    pos = (offset * 2654435761u) & (set->capacity - 1);
    while (set->slots[pos] != 0)
    {
        if (set->slots[pos] == offset + 1)
            return 0;
        pos = (pos + 1) & (set->capacity - 1);
    }
    set->slots[pos] = offset + 1;
    return 1;
}

void
pdf_offset_set_free(prc_context *ctx, prc_pdf_offset_set *set)
{
    if (set->slots != NULL)
        prc_free(ctx, set->slots);
    set->slots = NULL;
    set->capacity = 0;
}

static int
pdf_find_prc_stream_by_used_stream_scan(prc_context *ctx, uint8_t *pdf_buff_in,
    uint32_t size_in, prc_pdf_head_xref *head_xref, uint8_t streams_encrypted,
    prc_pdf_decrypt_params *decrypt_params, uint32_t *prc_offset)
{
    uint32_t j;
    uint8_t *file_end = pdf_buff_in + size_in;
    prc_pdf_offset_set seen;

    *prc_offset = 0;

    if (head_xref == NULL || head_xref->xref_objects == NULL)
    {
        return 0;
    }

    /* Entries that name the same offset name the same object: read it once, not once for each. */
    pdf_offset_set_init(ctx, &seen, head_xref->num_objects);

    for (j = 0; j < head_xref->num_objects; j++)
    {
        uint8_t *obj_ptr;
        uint8_t *ptr_stream;
        uint32_t stream_length;
        uint32_t stream_obj_num;
        uint32_t stream_gen_num;
        uint8_t *decoded_stream = NULL;
        uint32_t decoded_size = 0;
        int code;

        if (head_xref->xref_objects[j].type != PRC_PDF_XREF_USED_TYPE)
        {
            continue;
        }

        if (!pdf_offset_set_add(&seen, head_xref->xref_objects[j].byte_offset))
        {
            continue;
        }

        obj_ptr = pdf_buff_in + head_xref->xref_objects[j].byte_offset;
        code = pdf_get_stream_info(ctx, obj_ptr, file_end, &ptr_stream,
            &stream_length, &stream_obj_num, &stream_gen_num);
        if (code < 0)
        {
            continue;
        }

        if (stream_length >= PDF_PRC_STREAM_HEADER_LEN &&
            strncmp((const char *)ptr_stream, PDF_PRC_STREAM_HEADER,
                PDF_PRC_STREAM_HEADER_LEN) == 0)
        {
            *prc_offset = head_xref->xref_objects[j].byte_offset;
            pdf_offset_set_free(ctx, &seen);
            return 1;
        }

        if (streams_encrypted)
        {
            size_t decrypted_size = pdf_decrypt_get_size(ctx, decrypt_params, stream_length);
            uint8_t *decrypted_data;
            uint32_t actual_decrypted_size;

            if (decrypted_size == 0)
            {
                continue;
            }

            decrypted_data = (uint8_t *)prc_calloc(ctx, decrypted_size, sizeof(uint8_t));
            if (decrypted_data == NULL)
            {
                continue;
            }

            code = pdf_get_decrypted_stream_data(ctx, ptr_stream, stream_length,
                decrypt_params, decrypted_data, decrypted_size,
                stream_obj_num, stream_gen_num, &actual_decrypted_size);
            if (code < 0)
            {
                prc_free(ctx, decrypted_data);
                continue;
            }

            code = pdf_get_stream_data(ctx, obj_ptr, file_end, decrypted_data,
                actual_decrypted_size, &decoded_stream, &decoded_size);
            prc_free(ctx, decrypted_data);
            if (code < 0)
            {
                continue;
            }
        }
        else
        {
            code = pdf_get_stream_data(ctx, obj_ptr, file_end, ptr_stream,
                stream_length, &decoded_stream, &decoded_size);
            if (code < 0)
            {
                continue;
            }
        }

        if (decoded_stream != NULL)
        {
            if (decoded_size >= PDF_PRC_STREAM_HEADER_LEN &&
                strncmp((const char *)decoded_stream, PDF_PRC_STREAM_HEADER,
                    PDF_PRC_STREAM_HEADER_LEN) == 0)
            {
                prc_free(ctx, decoded_stream);
                *prc_offset = head_xref->xref_objects[j].byte_offset;
                pdf_offset_set_free(ctx, &seen);
                return 1;
            }
            prc_free(ctx, decoded_stream);
        }
    }

    pdf_offset_set_free(ctx, &seen);
    return 0;
}

static int32_t
pdf_search_xref_subsection(prc_context *ctx, uint8_t *pdf_buff_in, uint32_t size_in,
    uint32_t num_objects, uint8_t **ptr)
{
    uint32_t k;
    uint32_t object_byte_offset;
    uint32_t object_generation_num;
    int code;

    /* Now we have to step through the objects in the xref table */
    for (k = 0; k < num_objects; k++)
    {
        if (strncmp((const char *)ptr, PDF_TRAILER_NAME, PDF_TRAILER_NAME_LEN) == 0)
        {
            break;
        }
        code = sscanf((const char*) *ptr, "%u %u", &object_byte_offset, &object_generation_num);
        if (code != 2)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not read object byte offset in PDF file\n");
            return PRC_ERROR_PARSE;
        }

        /* Now we have to read the object */
        code = pdf_object_is_prc(ctx, pdf_buff_in, size_in, object_byte_offset);
        if (code == 1)
        {
            /* Found the PRC object */
            return object_byte_offset;
        }
        *ptr += PDF_XREF_ENTRY_LENGTH;
    }
    return 0;
}

int
pdf_get_tag_value_int(prc_context *ctx, uint8_t *ptr, uint8_t *boundary,
    uint8_t *tag_name, uint32_t tag_name_len, uint32_t *tag_value)
{
    int code;

    while (ptr < boundary)
    {
        if (strncmp((const char *)ptr, (const char *)tag_name, tag_name_len) == 0)
        {
            ptr += tag_name_len;
            pdf_eat_white_space(ctx, &ptr, boundary);
            code = sscanf((const char*) ptr, "%u", tag_value);
            if (code != 1)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Did not read tag value in PDF file\n");
                return PRC_ERROR_PARSE;
            }
            return 1;
        }
        ptr++;
    }
    return 0;
}

int
pdf_check_for_dict_int_entry(prc_context *ctx, uint8_t *ptr_in, uint8_t *boundary,
    uint8_t *tag_name, uint32_t tag_name_len, int *value_out)
{
    uint8_t *ptr = ptr_in;
    int code;
    int ret_count;

    /* strncmp reads as far as the first byte that differs, which for a buffer that ends in the first letters
       of the tag is past its end. Look at the length first. */
    if (ptr < boundary && (size_t)(boundary - ptr) >= tag_name_len &&
        strncmp((const char *)ptr, (const char *)tag_name, tag_name_len) == 0)
    {
        ptr += tag_name_len;
        code = pdf_eat_white_space(ctx, &ptr, boundary);
        if (code < 0)
        {
            return code;
        }
        ret_count = sscanf((const char *)ptr, "%d", value_out);
        if (ret_count != 1)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not read dict entry in PDF file\n");
            return PRC_ERROR_PARSE;
        }
        /* Move the pointer to a / or a > */
        while (*ptr != '/' && *ptr != '>')
        {
            ptr++;
            if (ptr >= boundary)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Did not find / or > in PDF file\n");
                return PRC_ERROR_PARSE;
            }
        }
        /* Return the ptr offset */
        return ptr - ptr_in;
    }
    return 0;
}

int
pdf_get_integer_prc(prc_context *ctx, uint8_t *ptr_in, uint8_t *file_end,
    uint8_t *tag_name, uint32_t tag_length, uint8_t *tag_end_name,
    uint32_t tag_end_length, uint32_t *value)
{
    int32_t count;
    uint8_t *ptr = ptr_in;
    int code;
    uint32_t k;
    uint8_t found;

    count = pdf_search_for_tag(ctx, ptr_in, file_end, tag_name, tag_length,
        tag_end_name, tag_end_length, &found);
    if (!found)
    {
        //prc_error(ctx, PRC_ERROR_PARSE, "Did not find tag in PDF\n");
        return PRC_ERROR_PARSE;
    }
    ptr += count + tag_length;

    /* Read the integer */
    code = sscanf((const char *)ptr, "%u", value);
    if (code != 1)
    {
        //prc_error(ctx, PRC_ERROR_PARSE, "Did not read integer in PDF file\n");
        return PRC_ERROR_PARSE;
    }
    return 0;
}

/* If num_elements_in is zero then we read until we get to ] or max_elements */
int
pdf_get_integer_array_prc(prc_context *ctx, uint8_t *ptr_in, uint8_t *file_end,
    uint8_t *tag_name, uint32_t tag_length, uint8_t *tag_end_name,
    uint32_t tag_end_length, int32_t *elements, uint32_t *num_elements_in,
    uint32_t max_elements)
{
    int32_t count;
    uint8_t *ptr = ptr_in;
    int code;
    uint32_t k;
    uint8_t found;
    uint32_t num_elements = *num_elements_in;

    count = pdf_search_for_tag(ctx, ptr_in, file_end, tag_name, tag_length,
        tag_end_name, tag_end_length, &found);
    if (!found)
    {
        //prc_error(ctx, PRC_ERROR_PARSE, "Did not find tag in PDF\n");
        return PRC_ERROR_PARSE;
    }
    ptr += count + tag_length;
    code = pdf_eat_white_space(ctx, &ptr, file_end);
    if (code < 0)
    {
        //prc_error(ctx, PRC_ERROR_PARSE, "Did not eat white space in PDF file\n");
        return code;
    }
    /* Next character should be [ */
    if (*ptr != '[')
    {
        //prc_error(ctx, PRC_ERROR_PARSE, "Did not find [ in PDF\n");
        return PRC_ERROR_PARSE;
    }
    ptr++; /* Move past [ */

    if (num_elements == 0)
    {
        /* Read until ] or max_elements */
        num_elements = 0;
        while (*ptr != ']')
        {
            if (num_elements >= max_elements)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Too many elements in PDF array\n");
                return PRC_ERROR_PARSE;
            }
            code = sscanf((const char *)ptr, "%d", &elements[num_elements]);
            if (code != 1)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Did not read integer in PDF file\n");
                return PRC_ERROR_PARSE;
            }
            num_elements++;
            code = pdf_eat_white_space(ctx, &ptr, file_end);
            if (code < 0)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Did not eat white space in PDF file\n");
                return code;
            }
            /* Move ptr to next integer or ] */
            while (*ptr != ' ' && *ptr != ']')
            {
                ptr++;
                if (ptr >= file_end)
                {
                    prc_error(ctx, PRC_ERROR_PARSE, "Did not read ] in PDF file\n");
                    return PRC_ERROR_PARSE;
                }
            }
        }
        *num_elements_in = num_elements;
    }
    else
    {
        /* Read num_elements into elements */
        for (k = 0; k < num_elements; k++)
        {
            code = sscanf((const char *)ptr, "%d", &elements[k]);
            if (code != 1)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Did not read integer in PDF file\n");
                return PRC_ERROR_PARSE;
            }

            code = pdf_eat_white_space(ctx, &ptr, file_end);
            if (code < 0)
            {
                prc_error(ctx, PRC_ERROR_PARSE, "Did not eat white space in PDF file\n");
                return code;
            }

            /* Move ptr to next integer or ] */
            while (*ptr != ' ' && *ptr != ']')
            {
                ptr++;
                if (ptr >= file_end)
                {
                    prc_error(ctx, PRC_ERROR_PARSE, "Did not read ] in PDF file\n");
                    return PRC_ERROR_PARSE;
                }
            }
        }
    }
    return 0;
}

int
pdf_is_encrypted(prc_context *ctx, uint8_t *pdf_buff_in, uint32_t size_in,
    uint32_t *encrypted_object_num)
{
    uint8_t *ptr = pdf_buff_in + size_in - 1;
    uint8_t *file_end = ptr;
    uint32_t count;
    uint8_t found;
    int code;

    *encrypted_object_num = 0;
    while (ptr > (pdf_buff_in + PDF_TRAILER_NAME_LEN - 1))
    {
        /* Look for startxref */
        if (strncmp((const char *)(ptr - PDF_TRAILER_NAME_LEN + 1), PDF_TRAILER_NAME,
            PDF_TRAILER_NAME_LEN) == 0)
        {
            ptr++;
            break;
        }
        ptr--;
        if (ptr == pdf_buff_in)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not find trailer in PDF file\n");
            return PRC_ERROR_PARSE;
        }
    }

    /* Look for /Encrypt before we hit startxref */
    count = pdf_search_for_tag(ctx, ptr, file_end, (uint8_t *) PDF_ENCRYPT_NAME, PDF_ENCRYPT_NAME_LEN,
                               (uint8_t *) PDF_STARTXREF_NAME, PDF_STARTXREF_NAME_LEN, &found);
    if (!found)
    {
        return 0; /* Not encrypted */
    }
    ptr += count + PDF_ENCRYPT_NAME_LEN;

    code = sscanf((const char*) ptr, "%u", encrypted_object_num);
    if (code != 1)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not read encrypted object number in PDF file\n");
        return PRC_ERROR_PARSE;
    }

    /* Is encrypted */
    return 1;
}

static int
pdf_read_hex_string(prc_context *ctx, uint8_t *ptr_in, uint8_t *file_end, uint8_t *hexstring,
    uint32_t max_value_len, uint32_t *value_len_out)
{
    uint8_t *ptr = ptr_in;
    int code;
    uint32_t value_len = 0;
    uint32_t k = 0;
    uint8_t evennibble = 1;

    if (*ptr != '<')
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find < at start of hex string in PDF file\n");
        return PRC_ERROR_PARSE;
    }
    ptr++; /* Move past < */

    while (ptr < file_end && k < max_value_len)
    {
        if (ptr[0] == '>')
            break;
        if ((ptr[0] >= '0' && ptr[0] <= '9') ||
            (ptr[0] >= 'A' && ptr[0] <= 'F') ||
            (ptr[0] >= 'a' && ptr[0] <= 'f'))
        {
            if (evennibble)
            {
                hexstring[k] = 0;
                if (ptr[0] >= '0' && ptr[0] <= '9')
                    hexstring[k] = (ptr[0] - '0') << 4;
                else if (ptr[0] >= 'A' && ptr[0] <= 'F')
                    hexstring[k] = (ptr[0] - 'A' + 10) << 4;
                else
                    hexstring[k] = (ptr[0] - 'a' + 10) << 4;
                evennibble = 0;
            }
            else
            {
                if (ptr[0] >= '0' && ptr[0] <= '9')
                    hexstring[k] |= (ptr[0] - '0');
                else if (ptr[0] >= 'A' && ptr[0] <= 'F')
                    hexstring[k] |= (ptr[0] - 'A' + 10);
                else
                    hexstring[k] |= (ptr[0] - 'a' + 10);
                evennibble = 1;
                k++;
            }
        }
        ptr++;
    }

    *value_len_out = k;

    return 0;
}

/* Read a literal string ( ... ) as bytes, decoding it as PDF 32000-1:2008
   7.3.4.2 describes: balanced parentheses need no escape, \ddd is one to three
   octal digits, a backslash before an end of line joins the lines, and an
   unescaped end of line reads as a single line feed. */
static int
pdf_read_literal_string(prc_context *ctx, uint8_t *ptr_in, uint8_t *file_end, uint8_t *string,
    uint32_t max_value_len, uint32_t *value_len_out)
{
    uint8_t *ptr = ptr_in;
    uint32_t k = 0;
    uint32_t depth = 0;
    uint32_t value;
    int digits;
    uint8_t c;

    if (ptr >= file_end || *ptr != '(')
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find ( at start of literal string in PDF file\n");
        return PRC_ERROR_PARSE;
    }
    ptr++; /* Move past ( */

    while (ptr < file_end && k < max_value_len)
    {
        c = *ptr++;
        if (c == ')')
        {
            if (depth == 0)
                break;
            depth--;
        }
        else if (c == '(')
        {
            depth++;
        }
        else if (c == '\r')
        {
            if (ptr < file_end && *ptr == '\n')
                ptr++;
            c = '\n';
        }
        else if (c == '\\' && ptr < file_end)
        {
            c = *ptr++;
            switch (c)
            {
            case 'n': c = 0x0A; break;
            case 'r': c = 0x0D; break;
            case 't': c = 0x09; break;
            case 'b': c = 0x08; break;
            case 'f': c = 0x0C; break;
            case '\r':
                if (ptr < file_end && *ptr == '\n')
                    ptr++;
                continue; /* Line continuation, no byte */
            case '\n':
                continue; /* Line continuation, no byte */
            default:
                if (c >= '0' && c <= '7')
                {
                    value = c - '0';
                    digits = 1;
                    while (digits < 3 && ptr < file_end && *ptr >= '0' && *ptr <= '7')
                    {
                        value = (value << 3) + (*ptr++ - '0');
                        digits++;
                    }
                    c = (uint8_t)(value & 0xFF);
                }
                /* Any other escaped character, including ( ) and the
                   backslash, stands for itself */
                break;
            }
        }
        string[k++] = c;
    }

    *value_len_out = k;

    return 0;
}

/* A file ID string may be written in either form, <hex> or (literal) */
static int
pdf_read_id_string(prc_context *ctx, uint8_t *ptr_in, uint8_t *file_end, uint8_t *string,
    uint32_t max_value_len, uint32_t *value_len_out)
{
    if (ptr_in < file_end && *ptr_in == '(')
        return pdf_read_literal_string(ctx, ptr_in, file_end, string, max_value_len, value_len_out);
    return pdf_read_hex_string(ctx, ptr_in, file_end, string, max_value_len, value_len_out);
}

/* In this case we are at the trailer object and we are going to see if /ID
   is present in the dictionary.  If it is then we can deal with the [ < > < > ]
   or [ ( ) ( ) ] delimiters */
int
pdf_get_file_id_from_object(prc_context *ctx, uint8_t *ptr_in, uint8_t *file_end,
    uint8_t *file_id, uint32_t *file_id_length)
{
    int code;

    while (ptr_in < file_end)
    {
        if (strncmp((const char *)ptr_in, PDF_ID_NAME, PDF_ID_NAME_LEN) == 0)
        {
            ptr_in += PDF_ID_NAME_LEN;
            break;
        }

        /* If we see an endobj before we see the ID then there is no ID */
        if (strncmp((const char *)ptr_in, PDF_ENDOBJ_NAME, PDF_ENDOBJ_NAME_LEN) == 0)
                {
                    return 0; /* No ID found */
        }
        ptr_in++;
    }
    if (ptr_in >= file_end)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find ID in PDF file\n");
        return PRC_ERROR_PARSE;
    }

    /* The ID is an array of two strings, each either a hex string <...> or a
       literal string (...). We want the first one. */
    code = pdf_eat_white_space(ctx, &ptr_in, file_end);
    if (code < 0)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not eat white space in PDF file\n");
        return code;
    }
    if (*ptr_in != '[')
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find [ in PDF file\n");
        return PRC_ERROR_PARSE;
    }
    ptr_in++; /* Move past [ */
    code = pdf_eat_white_space(ctx, &ptr_in, file_end);
    if (code < 0)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not eat white space in PDF file\n");
        return code;
    }

    /* The /ID strings are never encrypted */
    code = pdf_read_id_string(ctx, ptr_in, file_end, file_id, PDF_MAX_DICT_VALUE, file_id_length);
    if (code < 0)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not read ID string in PDF file\n");
        return code;
    }

    /* Has ID */
    return 1;
}

int
pdf_get_file_id(prc_context *ctx, uint8_t *pdf_buff_in, uint32_t size_in,
    uint8_t *file_id, uint32_t *file_id_length)
{
    uint8_t *ptr = pdf_buff_in + size_in - 1;
    uint8_t *file_end = ptr;
    uint32_t count;
    uint8_t found;
    int code;

    *file_id_length = 0;

    while (ptr > (pdf_buff_in + PDF_TRAILER_NAME_LEN - 1))
    {
        /* Look for trailer */
        if (strncmp((const char *)(ptr - PDF_TRAILER_NAME_LEN + 1), PDF_TRAILER_NAME,
            PDF_TRAILER_NAME_LEN) == 0)
        {
            ptr++;
            break;
        }
        ptr--;

        /* If we see an endobj before the trailer then there is no trailer */
        if (strncmp((const char *)(ptr - PDF_ENDOBJ_NAME_LEN + 1), PDF_ENDOBJ_NAME,
            PDF_ENDOBJ_NAME_LEN) == 0)
        {
            return 0; /* No ID found */
        }

        if (ptr == pdf_buff_in)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not find trailer in PDF file\n");
            return PRC_ERROR_PARSE;
        }
    }

    /* Look for /ID before we hit startxref */
    count = pdf_search_for_tag(ctx, ptr, file_end, (uint8_t *) PDF_ID_NAME, PDF_ID_NAME_LEN,
                               (uint8_t *) PDF_STARTXREF_NAME, PDF_STARTXREF_NAME_LEN, &found);
    if (!found)
    {
        return 0; /* No ID found */
    }
    ptr += count + PDF_ID_NAME_LEN;

    /* The ID is an array of two strings, each either a hex string <...> or a
       literal string (...). We want the first one. */
    code = pdf_eat_white_space(ctx, &ptr, file_end);
    if (code < 0)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not eat white space in PDF file\n");
        return code;
    }
    if (*ptr != '[')
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find [ in PDF file\n");
        return PRC_ERROR_PARSE;
    }
    ptr++; /* Move past [ */
    code = pdf_eat_white_space(ctx, &ptr, file_end);
    if (code < 0)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not eat white space in PDF file\n");
        return code;
    }

    /* The /ID strings are never encrypted */
    code = pdf_read_id_string(ctx, ptr, file_end, file_id, PDF_MAX_DICT_VALUE, file_id_length);
    if (code < 0)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not read ID string in PDF file\n");
        return code;
    }

    /* Has ID */
    return 1;
}

/* Find the PRC object in the PDF stream. We have to step through the PDF objects
   looking for the PRC tag information. This is NOT robust at this time. TODO
   make this more robust.  I don't handle subsections in the xref table or deal
   with free objects properly */
int
pdf_extract_prc_internal(prc_context *ctx, uint8_t *pdf_buff_in, uint32_t size_in,
                uint8_t **buff_out, uint32_t *size_out, prc_api_view **views,
                uint32_t *number_views, uint32_t recursive_depth)
{
    /* Get us to the trailer in the PDF file */
    uint8_t *ptr = pdf_buff_in;
    uint32_t xref_offset = 0;
    int code;
    int8_t found_prc = 0;
    uint32_t prc_offset = 0;
    uint8_t *ptr_stream;
    uint32_t stream_length;
    uint8_t xref_encoded = 0;
    uint8_t xref_predictor_present = 0;
    uint8_t *file_end = pdf_buff_in + size_in;
    uint8_t *xref_start = NULL;
    prc_api_view *cam_views = NULL;
    prc_pdf_head_xref head_xref = { 0 };
    uint32_t num_content_streams = 0;
    prc_pdf_uncompressed_object_stream_list stream_list = { 0 };
    prc_pdf_offset_set seen_offsets = { NULL, 0 };
    uint32_t k, j;
    uint32_t total_xref_objects = 0;
    uint32_t length;
    uint8_t streams_encrypted = 0;
    prc_pdf_decrypt_params decrypt_params = { 0 };
    size_t decypted_size;
    uint8_t *decrypted_data = NULL;
    uint32_t stream_obj_num;
    uint32_t stream_gen_num;
    uint8_t is_richmedia = 0;
    uint32_t rich_media_view_gen_num = 0;
    uint32_t rich_media_view_obj_num = 0;
    uint8_t is_object_stream_item;
    uint32_t num_xrefs;
    uint32_t *xref_offsets = NULL;
    uint32_t xref_stm_offset = 0;
    uint8_t xref_stm_already_listed = 0;
    prc_pdf_state pdf_state = { 0 };

    /* Get to the startxref line */
    ptr = pdf_buff_in + size_in - 1;
    while (ptr > (pdf_buff_in + PDF_STARTXREF_NAME_LEN - 1))
    {
        /* Look for startxref */
        if (strncmp((const char *)(ptr - PDF_STARTXREF_NAME_LEN + 1), PDF_STARTXREF_NAME,
                             PDF_STARTXREF_NAME_LEN) == 0)
        {
            ptr++;
            break;
        }
        ptr--;
        if (ptr == pdf_buff_in)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not find startxref in PDF file\n");
            return PRC_ERROR_PARSE;
        }
    }

    code = pdf_eat_white_space(ctx, &ptr, file_end);
    if (code < 0)
    {
        return code;
    }

    /* pdf_buff_in is a raw byte buffer with no guaranteed NUL terminator, so
       scanning it directly with sscanf risks reading past the allocation if
       the numeric run isn't followed by a non-digit before EOF (the
       startxref value is frequently the last thing in the file). Copy a
       bounded, NUL-terminated window into a stack buffer first instead --
       more than enough for any real xref byte offset. */
    {
        char numbuf[32];
        size_t avail = (size_t)(file_end - ptr);
        size_t n = avail < sizeof(numbuf) - 1 ? avail : sizeof(numbuf) - 1;
        memcpy(numbuf, ptr, n);
        numbuf[n] = '\0';
        code = sscanf(numbuf, "%u", &xref_offset);
    }
    if (code != 1)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find xref offset in PDF file\n");
        return PRC_ERROR_PARSE;
    }
    if (xref_offset <=0 || xref_offset >= size_in)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not find xref offset in PDF file\n");
        return PRC_ERROR_PARSE;
    }

    /* First lets see how many xrefs there are by starting at the first one and
       going through the prev entries */
    num_xrefs = 1;
    code = pdf_count_xref_sections(ctx, pdf_buff_in, xref_offset,
        size_in, &num_xrefs, &xref_offsets);
    if (code < 0)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not count xref sections in PDF file\n");
        goto fail;
    }

    code = pdf_get_file_id(ctx, pdf_buff_in, size_in, decrypt_params.file_id,
                           &decrypt_params.file_id_length);
    if (code < 0)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not get file ID in PDF file\n");
        goto fail;
    }

    for (k = 0; k < num_xrefs; k++)
    {
        code = pdf_parse_xref(ctx, pdf_buff_in, size_in, &head_xref,
            &stream_list, &xref_offsets[k], &streams_encrypted, &decrypt_params);
        if (code < 0)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not parse xref in PDF file\n");
            goto fail;
        }

        /* Hybrid-reference PDFs can store supplemental xref info in /XRefStm.
           Parse that stream too when present and not already in our xref list. */
        ptr = pdf_buff_in + xref_offsets[k];
        code = pdf_get_integer_prc(ctx, ptr, file_end, (uint8_t*)PDF_XREFSTM_NAME,
            PDF_XREFSTM_NAME_LEN, (uint8_t *)PDF_STREAM_NAME, PDF_STREAM_NAME_LEN,
            &xref_stm_offset);
        if (code >= 0 && xref_stm_offset > 0 && xref_stm_offset < size_in)
        {
            xref_stm_already_listed = 0;
            for (j = 0; j < num_xrefs; j++)
            {
                if (xref_offsets[j] == xref_stm_offset)
                {
                    xref_stm_already_listed = 1;
                    break;
                }
            }

            if (!xref_stm_already_listed)
            {
                uint32_t xref_stm_offset_local = xref_stm_offset;
                code = pdf_parse_xref(ctx, pdf_buff_in, size_in, &head_xref,
                    &stream_list, &xref_stm_offset_local, &streams_encrypted,
                    &decrypt_params);
                if (code < 0)
                {
                    prc_error(ctx, PRC_ERROR_PARSE, "Did not parse XRefStm in PDF file\n");
                    goto fail;
                }
            }
        }
        xref_start = pdf_buff_in + xref_offset;

        /* Keep accumulating xref sections first. We can still search for PRC while
           doing so, but do not stop parsing older sections if already found. */
        if (!found_prc)
        {
            /* We have to search through the xref table for the PRC object. It is
               going to be in an inuse section. It can by deflated and/or encrypted */
            for (j = 0; j < head_xref.num_objects; j++)
            {
                if (head_xref.xref_objects[j].type == PRC_PDF_XREF_USED_TYPE &&
                    head_xref.xref_objects[j].byte_offset < size_in)
                {
                    ptr = pdf_buff_in + head_xref.xref_objects[j].byte_offset;
                    length = file_end - ptr;
                    code = pdf_object_is_prc(ctx, ptr, length, 0);
                    if (code == 1)
                    {
                        /* Found the PRC object */
                        prc_offset = head_xref.xref_objects[j].byte_offset;
                        found_prc = 1;
                        break;
                    }
                }
            }

            if (prc_offset == 0)
            {
                /* Did not find it. However we could be in a PDF 2.0 document which
                   can encode this as an RichMedia annotation type. Why would they do
                   this?  On top of that, I see files that claim to be 1.4 version with
                   2.0 data types... */
                /* We have to search through the xref table for anno object. It is
                   going to be in an inuse section. It can by deflated and/or encrypted.
                   This needs a little more work. */
                /* Entries that name the same offset name the same object: read it once, not
                   once for each. */
                pdf_offset_set_init(ctx, &seen_offsets, head_xref.num_objects);
                for (j = 0; j < head_xref.num_objects; j++)
                {
                    if (head_xref.xref_objects[j].type == PRC_PDF_XREF_USED_TYPE &&
                        head_xref.xref_objects[j].byte_offset < size_in &&
                        pdf_offset_set_add(&seen_offsets, head_xref.xref_objects[j].byte_offset))
                    {
                        uint8_t *ptr_stream_local;
                        uint32_t stream_length_local;
                        uint32_t stream_obj_num_local;
                        uint32_t stream_gen_num_local;
                        uint8_t *decoded_richmedia = NULL;
                        uint32_t decoded_richmedia_size = 0;

                        ptr = pdf_buff_in + head_xref.xref_objects[j].byte_offset;
                        length = file_end - ptr;
                        code = pdf_object_is_rich_media(ctx, &decrypt_params, &stream_list,
                            &head_xref, ptr, length, 0, pdf_buff_in,
                            size_in, &prc_offset,
                            &rich_media_view_obj_num,
                            &rich_media_view_gen_num);
                        if (prc_offset != 0)
                        {
                            /* Found the PRC object as a rich media object */
                            is_richmedia = 1;
                            found_prc = 1;
                            break;
                        }

                        code = pdf_get_stream_info(ctx, ptr, file_end, &ptr_stream_local,
                            &stream_length_local, &stream_obj_num_local, &stream_gen_num_local);
                        if (code < 0)
                        {
                            continue;
                        }

                        if (streams_encrypted)
                        {
                            size_t decrypted_size_local = pdf_decrypt_get_size(ctx,
                                &decrypt_params, stream_length_local);
                            uint8_t *decrypted_local;
                            uint32_t actual_decrypted_size_local;

                            if (decrypted_size_local == 0)
                            {
                                continue;
                            }

                            decrypted_local = (uint8_t *)prc_calloc(ctx,
                                decrypted_size_local, sizeof(uint8_t));
                            if (decrypted_local == NULL)
                            {
                                continue;
                            }

                            code = pdf_get_decrypted_stream_data(ctx, ptr_stream_local,
                                stream_length_local, &decrypt_params, decrypted_local,
                                decrypted_size_local, stream_obj_num_local,
                                stream_gen_num_local, &actual_decrypted_size_local);
                            if (code < 0)
                            {
                                prc_free(ctx, decrypted_local);
                                continue;
                            }

                            code = pdf_get_stream_data(ctx, ptr, file_end, decrypted_local,
                                actual_decrypted_size_local, &decoded_richmedia,
                                &decoded_richmedia_size);
                            prc_free(ctx, decrypted_local);
                            if (code < 0)
                            {
                                continue;
                            }
                        }
                        else
                        {
                            code = pdf_get_stream_data(ctx, ptr, file_end,
                                ptr_stream_local, stream_length_local,
                                &decoded_richmedia, &decoded_richmedia_size);
                            if (code < 0)
                            {
                                continue;
                            }
                        }

                        if (decoded_richmedia != NULL)
                        {
                            code = pdf_object_is_rich_media(ctx, &decrypt_params,
                                &stream_list, &head_xref, decoded_richmedia,
                                decoded_richmedia_size, 0, pdf_buff_in, size_in,
                                &prc_offset, &rich_media_view_obj_num,
                                &rich_media_view_gen_num);
                            prc_free(ctx, decoded_richmedia);

                            if (prc_offset != 0)
                            {
                                is_richmedia = 1;
                                found_prc = 1;
                                break;
                            }
                        }
                    }
                }
                pdf_offset_set_free(ctx, &seen_offsets);
            }
        }
    }

    if (!found_prc)
    {
        /* Fallback for odd files: scan all used stream objects for a raw PRC header. */
        code = pdf_find_prc_stream_by_used_stream_scan(ctx, pdf_buff_in, size_in,
            &head_xref, streams_encrypted, &decrypt_params, &prc_offset);
        if (code == 1)
        {
            found_prc = 1;
        }
        else
        {
            if (recursive_depth < 1)
            {
                code = pdf_try_extract_from_embedded_pdfs(ctx, pdf_buff_in, size_in,
                    &head_xref, &stream_list, streams_encrypted,
                    &decrypt_params, buff_out, size_out, views, number_views,
                    recursive_depth + 1);
                if (code == 1)
                {
                    goto success;
                }
            }
            prc_error(ctx, PRC_ERROR_PARSE, "Did not find PRC object in PDF file\n");
            code = PRC_ERROR_PARSE;
            goto fail;
        }
    }

    /* Now we have the offset to the PRC object, we need to get the buffer from
       stream to endstream */
    ptr = pdf_buff_in + prc_offset;
    code = pdf_get_stream_info(ctx, ptr, file_end, &ptr_stream, &stream_length,
                    &stream_obj_num, &stream_gen_num);
    if (code < 0)
    {
        prc_error(ctx, PRC_ERROR_PARSE, "Did not get stream info in PDF file\n");
        goto fail;
    }

    /* This is an interesting one. I have seen cases there the PRC stream
       is encrypted and cases where it is not. Why bother encrypting the
       thing as already crazy. In any event look for the PRC header in the
       stream code. If present, assume it is not encrypted even if the
       streams are supposedly encrypted. */
    if (stream_length > PDF_PRC_STREAM_HEADER_LEN &&
        strncmp((const char *)ptr_stream, PDF_PRC_STREAM_HEADER, PDF_PRC_STREAM_HEADER_LEN) == 0)
    {
        streams_encrypted = 0;
    }

    /* First check if the stream is encrypted */
    if (streams_encrypted)
    {
        uint32_t actual_decrypted_size;
        decypted_size = pdf_decrypt_get_size(ctx, &decrypt_params, stream_length);
        decrypted_data = (uint8_t *)prc_calloc(ctx, decypted_size, sizeof(uint8_t));
        if (decrypted_data == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Did not allocate decrypted data\n");
            code = PRC_ERROR_MEMORY;
            goto fail;
        }

        code = pdf_get_decrypted_stream_data(ctx, ptr_stream,
                                        stream_length, &decrypt_params,
                                        decrypted_data, decypted_size,
                                        stream_obj_num, stream_gen_num,
                                        &actual_decrypted_size);
        if (code < 0)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not get decrypted stream data in PDF file\n");
            prc_free(ctx, decrypted_data);
            goto fail;
        }

        /* Now we need to deflate the decrypted stream */
        code = pdf_get_stream_data(ctx, ptr, file_end, decrypted_data, actual_decrypted_size,
                                   buff_out, size_out);
        prc_free(ctx, decrypted_data);
        if (code < 0)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not get PRC stream data (encrypted) in PDF file\n");
            goto fail;
        }
    }
    else
    {
        code = pdf_get_stream_data(ctx, ptr, file_end, ptr_stream, stream_length,
                                   buff_out, size_out);
        if (code < 0)
        {
            prc_error(ctx, PRC_ERROR_PARSE, "Did not get PRC stream data in PDF file\n");
            goto fail;
        }
    }

    pdf_state.decrypt_params = &decrypt_params;
    pdf_state.head_xref = &head_xref;
    pdf_state.stream_list = &stream_list;
    pdf_state.pdf_buff_in = pdf_buff_in;
    pdf_state.size_in = size_in;

    if (is_richmedia && rich_media_view_obj_num != 0)
    {
        /* First set ptr to rich_media_view_obj_num */
        ptr = prc_pdf_get_ptr_to_obj(ctx, &pdf_state, rich_media_view_obj_num,
            &stream_length, &is_object_stream_item);

        if (ptr != NULL)
        {
            /* One view for now, until I get a PDF 2.0 file that has multiple
               views */
            cam_views = (prc_api_view *)prc_calloc(ctx, 1, sizeof(prc_api_view));
            if (cam_views == NULL)
            {
                prc_error(ctx, PRC_ERROR_MEMORY, "Did not allocate views\n");
                code = PRC_ERROR_MEMORY;
                goto fail;
            }

            /* And now parse the camera view object */
            /* The view may be in an object stream, a decoded copy that ends well before the file does. Its
               length came back with its address. */
            code = pdf_parse_view_prc(ctx, &pdf_state, rich_media_view_obj_num,
                rich_media_view_gen_num, ptr, ptr + stream_length, &cam_views[0]);
            if (code < 0)
            {
                prc_error(ctx, code, "Did not parse rich media view\n");
                goto fail;
            }
            *number_views = 1;
        }
    }
    else
    {
        /* This ptr is at the main 3D data or the View data of the Richmedia.
           Lets see if we can get any of the view information. The stream's
           data begins at ptr_stream, which ends its dictionary. */
        code = pdf_get_view_array_prc(ctx, &pdf_state, ptr, ptr_stream,
                                      number_views, &cam_views);
        if (code < 0)
        {
            prc_error(ctx, code, "Did not get view array\n");
            goto fail;
        }
    }

    if (*number_views > 0)
    {
        *views = cam_views;
    }
    else
    {
        *views = NULL;
    }

success:
    pdf_cleanup_extract_state(ctx, &head_xref, &stream_list, &xref_offsets);

    return 0;

fail:
    if (cam_views != NULL)
    {
        if (is_richmedia)
        {
            pdf_free_view_array_partial(ctx, cam_views, 1);
        }
        else if (number_views != NULL && *number_views > 0)
        {
            pdf_free_view_array_partial(ctx, cam_views, *number_views);
        }
        else
        {
            prc_free(ctx, cam_views);
        }
    }

    if (*buff_out != NULL)
    {
        prc_free(ctx, *buff_out);
        *buff_out = NULL;
    }
    pdf_cleanup_extract_state(ctx, &head_xref, &stream_list, &xref_offsets);

    return code;
}

int
pdf_extract_prc(prc_context *ctx, uint8_t *pdf_buff_in, uint32_t size_in,
                uint8_t **buff_out, uint32_t *size_out, prc_api_view **views,
                uint32_t *number_views)
{
    return pdf_extract_prc_internal(ctx, pdf_buff_in, size_in, buff_out,
        size_out, views, number_views, 0);
}
