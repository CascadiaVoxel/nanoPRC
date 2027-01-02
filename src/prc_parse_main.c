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

#include <stdio.h>
#include <limits.h>
#include <stdlib.h>
#include <memory.h>
#include <string.h>
#include "prc_parse_file_structure.h"
#include "prc_parse_common.h"
#include "prc_parse_extra_geometry.h"
#include "prc_parse_tess.h"

#include "prc_bit.h"
#include "zlib.h"
#include "debug.h"
#include "prc_vector_util.h"
#include "prc_diag_env.h"

#ifndef PRC_ENABLE_UNZIPPED_FUZZ
#define PRC_ENABLE_UNZIPPED_FUZZ 0
#endif

#if PRC_ENABLE_UNZIPPED_FUZZ
#ifndef PRC_FUZZ_DEFAULT_SEED
#define PRC_FUZZ_DEFAULT_SEED 0xC0FFEE01u
#endif

#ifndef PRC_FUZZ_DEFAULT_RATE_DIVISOR
#define PRC_FUZZ_DEFAULT_RATE_DIVISOR 512u
#endif

#ifndef PRC_FUZZ_DEFAULT_MAX_MUTATIONS
#define PRC_FUZZ_DEFAULT_MAX_MUTATIONS 64u
#endif

#define PRC_FUZZ_SECTION_SCHEMA_GLOBALS (1u << 0)
#define PRC_FUZZ_SECTION_TREE (1u << 1)
#define PRC_FUZZ_SECTION_TESSELLATION (1u << 2)
#define PRC_FUZZ_SECTION_GEOMETRY (1u << 3)
#define PRC_FUZZ_SECTION_EXTRA_GEOMETRY (1u << 4)
#define PRC_FUZZ_SECTION_MODEL (1u << 5)
#define PRC_FUZZ_SECTION_ALL (PRC_FUZZ_SECTION_SCHEMA_GLOBALS | PRC_FUZZ_SECTION_TREE | \
                              PRC_FUZZ_SECTION_TESSELLATION | PRC_FUZZ_SECTION_GEOMETRY | \
                              PRC_FUZZ_SECTION_EXTRA_GEOMETRY | PRC_FUZZ_SECTION_MODEL)

static uint32_t
prc_fuzz_xorshift32(uint32_t *state)
{
    if (*state == 0u)
    {
        *state = 0xA341316Cu;
    }
    *state ^= (*state << 13);
    *state ^= (*state >> 17);
    *state ^= (*state << 5);
    return *state;
}

static uint32_t
prc_fuzz_hash_string(const char *str)
{
    uint32_t hash = 2166136261u;
    if (str == NULL)
    {
        return hash;
    }

    while (*str != '\0')
    {
        hash ^= (uint8_t)(*str);
        hash *= 16777619u;
        str++;
    }
    return hash;
}

static uint32_t
prc_fuzz_mix_seed(uint32_t seed, uint32_t hash)
{
    seed ^= hash + 0x9e3779b9u + (seed << 6) + (seed >> 2);
    if (seed == 0u)
    {
        seed = PRC_FUZZ_DEFAULT_SEED;
    }
    return seed;
}

static uint32_t
prc_fuzz_read_env_u32(const char *env_name, uint32_t default_value, uint32_t min_value,
                      uint32_t max_value)
{
    /* Deliberately plain getenv(), not prc_diag_getenv(): this whole function
       only exists when PRC_ENABLE_UNZIPPED_FUZZ is on (see the #if guarding
       this file's fuzz section), which already provides the same
       compiled-out-by-default guarantee prc_diag_getenv exists for.
       Double-gating behind PRC_ENABLE_DIAG_ENV too would silently break
       PRC_FUZZ_SEED/RATE/etc (this README-documented feature) for anyone
       who only sets PRC_ENABLE_UNZIPPED_FUZZ=ON, since it defaults off. */
    const char *text = getenv(env_name);
    unsigned long parsed;
    char *endptr;

    if (text == NULL || *text == '\0')
    {
        return default_value;
    }

    parsed = strtoul(text, &endptr, 0);
    if (endptr == text || *endptr != '\0')
    {
        return default_value;
    }
    if (parsed < (unsigned long)min_value)
    {
        return min_value;
    }
    if (parsed > (unsigned long)max_value)
    {
        return max_value;
    }
    return (uint32_t)parsed;
}

static uint32_t
prc_fuzz_read_seed(void)
{
    return prc_fuzz_read_env_u32("PRC_FUZZ_SEED", PRC_FUZZ_DEFAULT_SEED, 1u, 0xffffffffu);
}

static uint32_t
prc_fuzz_section_bit_from_name(const char *name)
{
    if (name == NULL)
    {
        return 0u;
    }

    if (strcmp(name, "schema") == 0 || strcmp(name, "schema_globals") == 0 ||
        strcmp(name, "schema_globals_unzipped") == 0)
    {
        return PRC_FUZZ_SECTION_SCHEMA_GLOBALS;
    }
    if (strcmp(name, "tree") == 0 || strcmp(name, "tree_unzipped") == 0)
    {
        return PRC_FUZZ_SECTION_TREE;
    }
    if (strcmp(name, "tessellation") == 0 || strcmp(name, "tessellation_unzipped") == 0)
    {
        return PRC_FUZZ_SECTION_TESSELLATION;
    }
    if (strcmp(name, "geometry") == 0 || strcmp(name, "geometry_unzipped") == 0)
    {
        return PRC_FUZZ_SECTION_GEOMETRY;
    }
    if (strcmp(name, "extra") == 0 || strcmp(name, "extra_geometry") == 0 ||
        strcmp(name, "extra_geometry_unzipped") == 0)
    {
        return PRC_FUZZ_SECTION_EXTRA_GEOMETRY;
    }
    if (strcmp(name, "model") == 0 || strcmp(name, "model_unzipped") == 0)
    {
        return PRC_FUZZ_SECTION_MODEL;
    }
    if (strcmp(name, "all") == 0)
    {
        return PRC_FUZZ_SECTION_ALL;
    }

    return 0u;
}

static uint32_t
prc_fuzz_read_section_mask(void)
{
    uint32_t mask_override;
    /* Plain getenv() -- see prc_fuzz_read_env_u32's comment above. */
    const char *text = getenv("PRC_FUZZ_SECTION");
    char buffer[256];
    char *token;
    uint32_t mask = 0u;

    mask_override = prc_fuzz_read_env_u32("PRC_FUZZ_SECTION_MASK", 0u, 0u, PRC_FUZZ_SECTION_ALL);
    if (mask_override != 0u)
    {
        return mask_override;
    }

    if (text == NULL || *text == '\0')
    {
        return PRC_FUZZ_SECTION_ALL;
    }

    strncpy(buffer, text, sizeof(buffer) - 1);
    buffer[sizeof(buffer) - 1] = '\0';

    token = strtok(buffer, ", ");
    while (token != NULL)
    {
        uint32_t bit = prc_fuzz_section_bit_from_name(token);
        if (bit != 0u)
        {
            if (bit == PRC_FUZZ_SECTION_ALL)
            {
                return PRC_FUZZ_SECTION_ALL;
            }
            mask |= bit;
        }
        token = strtok(NULL, ", ");
    }

    if (mask == 0u)
    {
        return PRC_FUZZ_SECTION_ALL;
    }
    return mask;
}

static int
prc_fuzz_should_mutate(uint32_t section_mask, uint32_t section_bit)
{
    return (section_mask & section_bit) != 0u;
}

static const char*
prc_fuzz_log_path(void)
{
    /* Plain getenv() -- see prc_fuzz_read_env_u32's comment above. */
    const char *path = getenv("PRC_FUZZ_LOG");
    if (path == NULL || *path == '\0')
    {
        return "prc_unzipped_fuzz.log";
    }
    return path;
}

static void
prc_fuzz_log_start(const char *infile, uint32_t seed, uint32_t section_mask)
{
    FILE *fid = fopen(prc_fuzz_log_path(), "ab");
    if (fid == NULL)
    {
        return;
    }
    fprintf(fid, "START seed=%u sections=0x%02X file=%s\n", seed, section_mask,
            (infile == NULL ? "(null)" : infile));
    fclose(fid);
}

static void
prc_fuzz_log_event(uint32_t file_index, const char *section_name, size_t section_size,
                   uint32_t before_state, size_t mutation_count)
{
    FILE *fid = fopen(prc_fuzz_log_path(), "ab");
    if (fid == NULL)
    {
        return;
    }

    fprintf(fid,
            "MUTATE file=%u section=%s size=%zu mutations=%zu state_before=%u\n",
            file_index,
            (section_name == NULL ? "(null)" : section_name),
            section_size,
            mutation_count,
            before_state);
    fclose(fid);
}

static size_t
prc_fuzz_mutate_buffer(uint8_t *data, size_t size, uint32_t *state, uint32_t rate_divisor,
                       uint32_t max_mutations)
{
    size_t mutation_budget;
    size_t mutation_count;
    size_t i;

    if (data == NULL || state == NULL || size == 0)
    {
        return 0;
    }
    if (rate_divisor == 0)
    {
        rate_divisor = 1;
    }
    if (max_mutations == 0)
    {
        max_mutations = 1;
    }

    mutation_budget = (size / rate_divisor) + 1;
    if (mutation_budget > (size_t)max_mutations)
    {
        mutation_budget = (size_t)max_mutations;
    }

    mutation_count = 1 + (prc_fuzz_xorshift32(state) % mutation_budget);
    for (i = 0; i < mutation_count; i++)
    {
        size_t idx = (size_t)(prc_fuzz_xorshift32(state) % (uint32_t)size);
        uint32_t op = prc_fuzz_xorshift32(state) % 3u;

        if (op == 0u)
        {
            data[idx] ^= (uint8_t)(1u << (prc_fuzz_xorshift32(state) & 7u));
        }
        else if (op == 1u)
        {
            int delta = (int)(prc_fuzz_xorshift32(state) % 17u) - 8;
            data[idx] = (uint8_t)(data[idx] + delta);
        }
        else
        {
            data[idx] = (uint8_t)(prc_fuzz_xorshift32(state) & 0xffu);
        }
    }

    return mutation_count;
}
#endif

static void
debug_prc_character_bitstream(prc_context *ctx, prc_bit_state *bit_state, uint8_t find, size_t byte_length)
{
    prc_bit_state temp;
    prc_bit_state restore;
    uint32_t val_read;
    size_t start_pos = (size_t) bit_state->ptr;
    size_t size = 0;
    size_t bits_read = 0;
    uint8_t bit;

    temp.ptr = bit_state->ptr;
    temp.bitmask = bit_state->bitmask;
    restore = temp;

    while (size < byte_length)
    {
        val_read = prc_bitread_uint8(ctx, bit_state);
        size = (size_t) (bit_state->ptr) - start_pos;
        if (val_read == find)
        {
            printf("Found key\n");
            printf("bytes read = %zd\n", size);
            printf("bits read = %zd\n", bits_read);
            break;
        }

        bit = prc_bitread_bit(ctx, &temp);
        bit_state->bitmask = temp.bitmask;
        bit_state->ptr = temp.ptr;
        bits_read++;
    }

    // bit_state->bitmask = restore.bitmask;
    // bit_state->ptr = restore.ptr;
}

static prc_header*
prc_new_header(prc_context *ctx)
{
    return prc_calloc(ctx, 1, sizeof(prc_header));
}

static prc_file_structure_header*
prc_new_file_struct_header(prc_context *ctx)
{
    return prc_calloc(ctx, 1, sizeof(prc_file_structure_header));
}

static prc_file_struct_desc* prc_create_file_struct_array(prc_context *ctx, size_t num)
{
    return (prc_file_struct_desc*)prc_calloc(ctx, num, sizeof(prc_file_struct_desc));
}

static uint8_t*
prc_read_32bits_unsigned(prc_context *ctx, uint8_t* data, prc_unsigned_int *value)
{
    *value = data[0] + (((uint32_t) data[1]) << 8) +
                     (((uint32_t) data[2]) << 16) +
                     (((uint32_t) data[3]) << 24);
    return data + 4;
}

static uint8_t*
prc_read_uniqueid(prc_context *ctx, uint8_t* data, prc_unique_id* value)
{
    uint8_t* ptr = data;

    ptr = prc_read_32bits_unsigned(ctx, ptr, &value->unique_id0);
    ptr = prc_read_32bits_unsigned(ctx, ptr, &value->unique_id1);
    ptr = prc_read_32bits_unsigned(ctx, ptr, &value->unique_id2);
    ptr = prc_read_32bits_unsigned(ctx, ptr, &value->unique_id3);
    return ptr;
}

/* The most that prc_uncompress will inflate from one stream: 1 GiB.

   A deflate stream can expand to about a thousand times its size, and nothing in the stream
   says how far, so a small stream from a file can ask for gigabytes. The size is also
   returned as an int, which a larger one would not fit.

   This limit is a choice made by this library; ISO 14739-1 and the PDF standard do not state
   one. It comes from a measurement (29 December 2026) of 2803 files, in which 2794 inflate
   at least one stream: the largest single stream inflated to 206,046,460 bytes (the
   Flashlight sample in the prc-db batch). The limit is about five times that. A ratio limit
   would not do: the highest ratio found was 998 to 1, close to deflate's own maximum, in an
   ordinary PDF. A stream that inflates to more than this is refused, not read. Raise it if a
   real file needs more, up to the largest value an int holds. */
#define PRC_MAX_INFLATED_BYTES ((size_t)1 << 30)

int
prc_uncompress(prc_context *ctx, const unsigned char *src, size_t src_len,
               unsigned char **dst)
{
    return prc_uncompress_limited(ctx, src, src_len, dst, PRC_MAX_INFLATED_BYTES);
}

int
prc_uncompress_limited(prc_context *ctx, const unsigned char *src, size_t src_len,
               unsigned char **dst, size_t max_out)
{
    z_stream zInfo = { 0 };
    size_t des_len;
    unsigned char *dest;

    /* The size is returned as an int, with room for the NUL after it. */
    if (max_out > (size_t)INT_MAX - 1)
        max_out = (size_t)INT_MAX - 1;
    des_len = (src_len > max_out / 2) ? max_out : 2 * src_len;

    dest = (unsigned char*)prc_malloc(ctx, des_len);
    *dst = dest;
    if (dest == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_uncompress\n");
        return PRC_ERROR_MEMORY;
    }

    zInfo.total_in = (uLong) src_len;
    zInfo.avail_in = (uInt) src_len;
    zInfo.total_out = (uLong) des_len;
    zInfo.avail_out = (uInt) des_len;
    zInfo.next_out = (Bytef*) dest;
    zInfo.next_in = (Bytef*) src;
    int err, ret = -1;
    err = inflateInit(&zInfo);
    if (err == Z_OK)
    {
        do
        {
            err = inflate(&zInfo, Z_SYNC_FLUSH);
            if (err == Z_OK) {
                unsigned char *new_dest;
                /* Out of room and already at the limit: the stream is longer than max_out. */
                if (zInfo.avail_out == 0 && des_len >= max_out)
                {
                    inflateEnd(&zInfo);
                    prc_free(ctx, dest);
                    *dst = NULL;
                    prc_error(ctx, PRC_ERROR_PARSE, "Inflated data larger than the limit in prc_uncompress\n");
                    return PRC_ERROR_PARSE;
                }
                /* I need a second set of eyes to check this */
                des_len = (des_len > max_out / 2) ? max_out : des_len * 2;
                new_dest = (unsigned char *)prc_realloc(ctx, dest, des_len);
                if (new_dest == NULL)
                {
                    inflateEnd(&zInfo);
                    prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_uncompress realloc\n");
                    prc_free(ctx, dest);
                    dest = NULL;
                    *dst = NULL;
                    return PRC_ERROR_MEMORY;
                }
                dest = new_dest;
                *dst = dest;
                zInfo.next_out = dest + zInfo.total_out;
                zInfo.avail_out = des_len - zInfo.total_out;
            }
            else if (err < 0 || err == Z_NEED_DICT)
            {
                /* Z_NEED_DICT is positive, and inflate returns it again on every call, so
                   without this the loop never ends. A stream that asks for a preset
                   dictionary cannot be read here, as the format gives none. */
                inflateEnd(&zInfo);
                prc_free(ctx, dest);
                dest = NULL;
                *dst = dest;
                return (err == Z_NEED_DICT) ? Z_DATA_ERROR : err;
            }
        } while (err != Z_STREAM_END);
    }
    ret = inflateEnd(&zInfo);   // zlib function
    if (ret == Z_OK)
    {
        /* NUL-terminate: callers of prc_uncompress (e.g. pdf_get_stream_data,
           used for PDF object-stream decompression) hand this buffer to
           sscanf-based text parsing (pdf_parse_array_prc and friends) that
           assumes a NUL-terminated C string. total_out can legitimately
           equal the current allocation's size exactly (the buffer is only
           ever grown in response to inflate() returning Z_OK with the
           output space exhausted), leaving no guaranteed trailing byte --
           confirmed via AddressSanitizer as a real heap-buffer-overread on
           a real-world multi-object-stream PDF (DiscBrakeAssemblySolidWorks
           PRC.pdf), same bug class as the main file-read buffer's own
           missing NUL terminator (prc_parse_main.c's prc_open_contents). */
        if ((size_t)zInfo.total_out >= des_len)
        {
            unsigned char *padded = (unsigned char *)prc_realloc(ctx, dest, (size_t)zInfo.total_out + 1);
            if (padded == NULL)
            {
                prc_free(ctx, dest);
                *dst = NULL;
                prc_error(ctx, PRC_ERROR_MEMORY, "Allocation error in prc_uncompress NUL-pad\n");
                return PRC_ERROR_MEMORY;
            }
            dest = padded;
            *dst = dest;
        }
        dest[zInfo.total_out] = '\0';
        return zInfo.total_out;
    }
    return ret; // -1 or len of output
}

char desc[3];
prc_unsigned_int min_vers_for_read;
prc_unsigned_int auth_vers;
prc_unique_id unique_id_file;
prc_unique_id unique_id_application;
prc_unsigned_int file_count;
prc_uncomp_file* files;

/* Read one length-prefixed block. end is one past the last byte the caller
   owns; the length comes from the file, so it is checked against what is
   left before it sizes an allocation or a copy. Returns NULL on failure. */
static uint8_t*
prc_parse_uncomp_file(prc_context *ctx, uint8_t *ptr, const uint8_t *end,
                      prc_uncomp_block *file)
{
    if ((size_t)(end - ptr) < 4u)
    {
        prc_error(ctx, PRC_ERROR_PARSE,
            "File structure header ends inside an embedded block's length\n");
        return NULL;
    }
    ptr = prc_read_32bits_unsigned(ctx, ptr, &file->block_size);

    if ((size_t)(end - ptr) < (size_t)file->block_size)
    {
        prc_error(ctx, PRC_ERROR_PARSE,
            "Embedded block of %lu bytes runs past the end of the file structure header\n",
            (unsigned long)file->block_size);
        return NULL;
    }

    if (file->block_size > 0)
    {
        file->block = prc_calloc(ctx, file->block_size, sizeof(uint8_t));
        if (file->block == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate file->block\n");
            return NULL;
        }
        memcpy(file->block, ptr, file->block_size);
        ptr += file->block_size;
        /* We don't know the data type until later when we read the PRC_TYPE_GRAPH_Picture data */
    }
    return ptr;
}

/* Everything in a file structure header before its embedded blocks: the
   3-byte signature, two uint32 versions, two 16-byte unique ids and the
   uint32 file_count. */
#define PRC_FILESTRUCT_HEADER_FIXED_BYTES (3u + 4u + 4u + 16u + 16u + 4u)

/* Free a header that was only partly built. blocks_started is how many
   entries of header->files may hold an allocation. */
static void
prc_discard_file_struct_header(prc_context *ctx, prc_file_structure_header *header,
                               uint32_t blocks_started)
{
    uint32_t j;

    for (j = 0; header->files != NULL && j < blocks_started; j++)
    {
        prc_free(ctx, header->files[j].block);
    }
    prc_free(ctx, header->files);
    prc_free(ctx, header);
}

/* avail is the number of bytes from buff to the end of the file. Every read
   is held to it: the offset that led here is checked only to lie inside the
   file, and file_count and each block length are taken from the file. */
prc_file_structure_header*
prc_parse_filestruct_header(prc_context *ctx, uint8_t* buff, size_t avail)
{
    prc_file_structure_header* header;
    uint8_t* ptr;
    const uint8_t* end = buff + avail;
    uint32_t k;

    if (avail < PRC_FILESTRUCT_HEADER_FIXED_BYTES)
    {
        prc_error(ctx, PRC_ERROR_PARSE,
            "File structure header is cut short by the end of the file\n");
        return NULL;
    }

    if (buff[0] != 'P' || buff[1] != 'R' || buff[2] != 'C')
    {
        return NULL;
    }

    header = prc_new_file_struct_header(ctx);
    if (header == NULL)
    {
        return NULL;
    }

    memcpy(&header->desc, buff, 3);
    ptr = buff + 3;
    ptr = prc_read_32bits_unsigned(ctx, ptr, &header->min_vers_for_read);
    ptr = prc_read_32bits_unsigned(ctx, ptr, &header->auth_vers);
    ptr = prc_read_uniqueid(ctx, ptr, &header->unique_id_file);
    ptr = prc_read_uniqueid(ctx, ptr, &header->unique_id_application);
    ptr = prc_read_32bits_unsigned(ctx, ptr, &header->file_count);

    /* This is where the texture images are stored! Spec is wrong on the type of these */
    if (header->file_count > 0)
    {
        /* Each block costs at least its 4-byte length, so a count the rest of
           the file cannot hold is refused before it sizes an allocation. */
        if (header->file_count > (size_t)(end - ptr) / 4u)
        {
            prc_error(ctx, PRC_ERROR_PARSE,
                "File structure header declares %lu embedded blocks; the file holds fewer\n",
                (unsigned long)header->file_count);
            prc_free(ctx, header);
            return NULL;
        }
        header->files = prc_calloc(ctx, header->file_count, sizeof(prc_uncomp_block));
        if (header->files == NULL)
        {
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate header->files\n");
            prc_free(ctx, header);
            return NULL;
        }
        for (k = 0; k < header->file_count; k++)
        {
            ptr = prc_parse_uncomp_file(ctx, ptr, end, &header->files[k]);
            if (ptr == NULL)
            {
                /* The callee has reported the cause. Entry k may hold an
                   allocation too, if the failure came after it was made. */
                prc_discard_file_struct_header(ctx, header, k + 1);
                return NULL;
            }
        }
    }
    return header;
}

/* PRC_MAIN_HEADER_FIXED_BYTES is everything before filestructure_count:
   the 3-byte signature, two uint32 versions and two 16-byte unique ids, then
   the count itself. A file shorter than this cannot carry a header, and the
   reads below would run off the end of the buffer. */
#define PRC_MAIN_HEADER_FIXED_BYTES (3u + 4u + 4u + 16u + 16u + 4u)
/* Per file-structure entry: a 16-byte unique id, 4 skipped bytes and a
   section_count, then section_count uint32 offsets. */
#define PRC_FILE_INFO_FIXED_BYTES   (16u + 4u + 4u)

/* The most file structures a file may declare. The most in any file of the test corpus is 312. Each file
   structure keeps its own copies of the blocks it names, and the model section keeps an index array with one
   entry per file structure for each of them, so what a file can make the library hold grows with the square of
   this number. This is a limit of the library, not of the format. */
#define PRC_MAX_FILE_STRUCTURES     4096u

/* Name the 3D format a file actually is, when it is not the one we read.

   PDF can carry several 3D payload formats, and a reader for one of them
   meets the others as honest mix-ups rather than as corruption: U3D
   (ECMA-363), PRC (ISO 14739-1), STEP AP 242 (ISO 10303-242, embedded per
   ISO/TS 24064) and glTF (ISO/IEC 12113, embedded per ISO/TS 32007). Saying
   "not a PRC or PDF file" about any of them sends the caller looking for
   damage that is not there.

   Returns a description, or NULL when the content is not a 3D format we
   recognise, in which case the caller keeps its generic message. size is the
   real byte count, so each test states the length it needs rather than
   trusting the NUL the caller appends. */
static const char *
prc_identify_foreign_3d_format(const uint8_t *buff, size_t size)
{
    /* U3D: the File Header Block type 0x00443355, little-endian on disk.
       Found because a 1.07 MB U3D file sits misfiled in a PRC test corpus,
       where the generic message had it looking like a damaged PRC. */
    if (size >= 4 && buff[0] == 'U' && buff[1] == '3' && buff[2] == 'D' && buff[3] == 0x00)
        return "a Universal 3D (U3D) file, per ECMA-363";

    /* Binary glTF: the GLB container magic. The JSON serialisation has no
       magic of its own and is handled below. */
    if (size >= 4 && buff[0] == 'g' && buff[1] == 'l' && buff[2] == 'T' && buff[3] == 'F')
        return "a binary glTF (GLB) file, per ISO/IEC 12113";

    /* STEP: an ISO 10303-21 exchange file opens with this token. AP 242 is
       the protocol ISO/TS 24064 embeds, but the Part 21 header is common to
       every STEP protocol, so do not claim 242 specifically. */
    if (size >= 13 && memcmp(buff, "ISO-10303-21;", 13) == 0)
        return "a STEP file, per ISO 10303-21";

    /* glTF JSON has no signature; it is ordinary JSON. Requiring the
       mandatory "asset" property as well as a leading brace or BOM keeps this
       from claiming every JSON file that arrives. Bounded to the head of the
       file so a large document costs nothing. */
    if (size >= 2 && (buff[0] == '{' || buff[0] == 0xEF))
    {
        size_t window = size < 4096 ? size : 4096;
        size_t k;

        for (k = 0; k + 7 <= window; k++)
            if (memcmp(buff + k, "\"asset\"", 7) == 0)
                return "a glTF JSON file, per ISO/IEC 12113";
    }

    return NULL;
}

prc_header*
prc_parse_main_header(prc_context *ctx, uint8_t *buff, size_t buff_size)
{
    prc_header* header;
    size_t k, j;
    uint8_t* ptr;

    if (buff_size < PRC_MAIN_HEADER_FIXED_BYTES)
    {
        prc_error(ctx, PRC_ERROR_PARSE,
            "File is too short to hold a PRC main header\n");
        return NULL;
    }
    if (buff[0] != 'P' || buff[1] != 'R' || buff[2] != 'C')
    {
        return NULL;
    }

    header = prc_new_header(ctx);
    if (header == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate main header\n");
        return NULL;
    }

    memcpy(&header->desc, buff, 3);
    ptr = buff + 3;
    ptr = prc_read_32bits_unsigned(ctx, ptr, &header->min_vers_for_read);
    ptr = prc_read_32bits_unsigned(ctx, ptr, &header->auth_vers);
    ptr = prc_read_uniqueid(ctx, ptr, &header->unique_id_file);
    ptr = prc_read_uniqueid(ctx, ptr, &header->unique_id_application);
    ptr = prc_read_32bits_unsigned(ctx, ptr, &header->filestructure_count);

    if (header->filestructure_count > 0)
    {
        /* Every file structure takes at least PRC_FILE_INFO_FIXED_BYTES of the file, so a count that the bytes
           left cannot hold is refused before an array is sized from it. */
        if ((size_t)(ptr - buff) > buff_size ||
            (size_t)header->filestructure_count > (buff_size - (size_t)(ptr - buff)) / PRC_FILE_INFO_FIXED_BYTES)
        {
            prc_error(ctx, PRC_ERROR_PARSE,
                "The header declares %u file structures, more than the file can hold\n",
                (unsigned)header->filestructure_count);
            prc_free(ctx, header);
            return NULL;
        }
        if (header->filestructure_count > PRC_MAX_FILE_STRUCTURES)
        {
            prc_error(ctx, PRC_ERROR_PARSE,
                "The header declares %u file structures, more than the %u this library reads\n",
                (unsigned)header->filestructure_count, (unsigned)PRC_MAX_FILE_STRUCTURES);
            prc_free(ctx, header);
            return NULL;
        }
        header->file_info = prc_create_file_struct_array(ctx, header->filestructure_count);
        if (header->file_info == NULL)
        {
            prc_free(ctx, header);
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate header->file_info\n");
            return NULL;
        }

        for (k = 0; k < header->filestructure_count; k++)
        {
            /* Every read below is bounds-checked against the buffer the caller
               actually has. Without this a truncated file, or one declaring
               more file structures than it carries, walks off the end. */
            if ((size_t)(ptr - buff) + PRC_FILE_INFO_FIXED_BYTES > buff_size)
            {
                prc_error(ctx, PRC_ERROR_PARSE,
                    "File structure %u runs past the end of the file\n", (unsigned)k);
                prc_free(ctx, header->file_info);
                prc_free(ctx, header);
                return NULL;
            }
            ptr = prc_read_uniqueid(ctx, ptr, &header->file_info[k].unique_id);
            ptr += 4;
            ptr = prc_read_32bits_unsigned(ctx, ptr, &header->file_info[k].section_count);

            if (header->file_info[k].section_count > 0 &&
                (size_t)(ptr - buff) + (size_t)header->file_info[k].section_count * 4u > buff_size)
            {
                prc_error(ctx, PRC_ERROR_PARSE,
                    "File structure %u declares more section offsets than the file holds\n",
                    (unsigned)k);
                prc_free(ctx, header->file_info);
                prc_free(ctx, header);
                return NULL;
            }

            if (header->file_info[k].section_count > 0)
            {
                header->file_info[k].section_offset =
                    (prc_unsigned_int*)prc_calloc(ctx, header->file_info[k].section_count,
                    sizeof(prc_unsigned_int));
                if (header->file_info[k].section_offset == NULL)
                {
                    prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate section_offset\n");
                    prc_free(ctx, header->file_info);
                    prc_free(ctx, header);
                    return NULL;
                }
                for (j = 0; j < header->file_info[k].section_count; j++)
                {
                    ptr = prc_read_32bits_unsigned(ctx, ptr, &header->file_info[k].section_offset[j]);
                }
            }
        }
        /* Two file structures that start at the same place would each be read and kept in full. A real file has
           each file structure at its own offset. The count is limited above, so comparing each pair is cheap. */
        for (k = 1; k < header->filestructure_count; k++)
        {
            for (j = 0; j < k; j++)
            {
                if (header->file_info[k].section_count > 0 && header->file_info[j].section_count > 0 &&
                    header->file_info[k].section_offset[0] == header->file_info[j].section_offset[0])
                {
                    prc_error(ctx, PRC_ERROR_PARSE,
                        "File structures %u and %u start at the same offset\n", (unsigned)j, (unsigned)k);
                    for (j = 0; j < header->filestructure_count; j++)
                        prc_free(ctx, header->file_info[j].section_offset);
                    prc_free(ctx, header->file_info);
                    prc_free(ctx, header);
                    return NULL;
                }
            }
        }
        if ((size_t)(ptr - buff) + 12u > buff_size)
        {
            prc_error(ctx, PRC_ERROR_PARSE,
                "File ends before the header's trailing offsets\n");
            prc_free(ctx, header->file_info);
            prc_free(ctx, header);
            return NULL;
        }
        ptr = prc_read_32bits_unsigned(ctx, ptr, &header->start_offset);
        ptr = prc_read_32bits_unsigned(ctx, ptr, &header->end_offset);
        ptr = prc_read_32bits_unsigned(ctx, ptr, &header->file_count);
        if (header->file_count > 0)
        {
            /* We are not going to worry about the multiple file case just yet */
            prc_free(ctx, header->file_info);
            prc_free(ctx, header);
            prc_error(ctx, PRC_ERROR_PARSE, "Multi-file case not supported\n");
            return NULL;
        }
    }
    return header;
}

static void
prc_dump_file(const char* filename, uint8_t* buff, size_t size)
{
    FILE* fid = fopen(filename, "wb");
    if (fid == NULL)
        return;
    fwrite(buff, 1, size, fid);
    fclose(fid);
}

static prc_data*
prc_open_from_owned_buffer(prc_context *ctx, uint8_t *buff, size_t size,
    const char *fuzz_label)
{
    uint8_t *buff2 = NULL;
    prc_header *header;
    uint32_t k, j;
    uint8_t *ptr;
    prc_filestructure *file_struct = NULL;
    int code;
    uint8_t *ptr_raw, *ptr_raw2;
    prc_bit_state bit_state;
    uint32_t type;
    prc_data *output;
    uint32_t prc_size;
    prc_api_view *views = NULL;
    uint32_t number_views = 0;
#if PRC_ENABLE_UNZIPPED_FUZZ
    uint32_t fuzz_seed = 0;
    uint32_t fuzz_state = 0;
    uint32_t fuzz_rate_divisor = PRC_FUZZ_DEFAULT_RATE_DIVISOR;
    uint32_t fuzz_max_mutations = PRC_FUZZ_DEFAULT_MAX_MUTATIONS;
    uint32_t fuzz_section_mask = PRC_FUZZ_SECTION_ALL;
#endif

    output = (prc_data *)prc_calloc(ctx, 1, sizeof(prc_data));
    if (output == NULL)
    {
        prc_free(ctx, buff);
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate prc_data\n");
        return NULL;
    }

    if (size < 4)
    {
        prc_free(ctx, buff);
        prc_free(ctx, output);
        prc_error(ctx, PRC_ERROR_PARSE, "File is too short to be a PRC or PDF file\n");
        return NULL;
    }

    if (buff[0] != 'P' || buff[1] != 'R' || buff[2] != 'C')
    {
        if (buff[0] != 0x25 || buff[1] != 0x50 || buff[2] != 0x44 || buff[3] != 0x46)
        {
            const char *other = prc_identify_foreign_3d_format(buff, size);

            if (other != NULL)
            {
                prc_free(ctx, buff);
                prc_free(ctx, output);
                prc_error(ctx, PRC_ERROR_PARSE,
                    "This is %s, not a PRC file. PDF can carry several 3D payload "
                    "formats; this reader handles PRC only\n", other);
                return NULL;
            }

            prc_free(ctx, buff);
            prc_free(ctx, output);
            prc_error(ctx, PRC_ERROR_PARSE, "Not a PRC or PDF file\n");
            return NULL;
        }

        code = pdf_extract_prc(ctx, buff, size, &buff2, &prc_size, &views,
            &number_views);
        if (code < 0)
        {
            prc_free(ctx, buff);
            prc_free(ctx, output);
            prc_error(ctx, code, "Failed in prc_extract_prc\n");
            return NULL;
        }
        prc_free(ctx, buff);
        buff = buff2;
        size = prc_size;

        if (views != NULL)
        {
            output->views = views;
            output->view_count = number_views;
        }
    }

#if PRC_ENABLE_UNZIPPED_FUZZ
    fuzz_seed = prc_fuzz_read_seed();
    fuzz_state = prc_fuzz_mix_seed(fuzz_seed, prc_fuzz_hash_string(fuzz_label));
    fuzz_rate_divisor = prc_fuzz_read_env_u32("PRC_FUZZ_RATE", PRC_FUZZ_DEFAULT_RATE_DIVISOR,
        1u, 1000000u);
    fuzz_max_mutations = prc_fuzz_read_env_u32("PRC_FUZZ_MAX_MUTATIONS",
        PRC_FUZZ_DEFAULT_MAX_MUTATIONS,
        1u,
        1000000u);
    fuzz_section_mask = prc_fuzz_read_section_mask();
    prc_fuzz_log_start(fuzz_label, fuzz_seed, fuzz_section_mask);
#else
    (void)fuzz_label;
#endif

    /* The reference bases of the file being read are listed on the context, and the
       entity references of the product tree are matched against that list (see
       prc_api_helper_apply_entity_references in prc_api.c). The list holds pointers into
       the data of the file, which are freed with it, so a list left from an earlier
       file on this context would be read through freed pointers. Start a new one.
       A context reads one file at a time: the list is indexed by the file structure
       numbers of that file. */
    ctx->graphics_content.ref_base_count = 0;

    /* The header */
    header = prc_parse_main_header(ctx, buff, size);
    if (header == NULL)
    {
        prc_free(ctx, buff);
        prc_release_data(ctx, output);
        prc_error(ctx, PRC_ERROR_PARSE, "Failed in prc_parse_main_header\n");
        return NULL;
    }

    ctx->source_file_version = header->auth_vers;

    /* Table 6 Filestructure */
    if (header->filestructure_count > 0)
    {
        file_struct = (prc_filestructure*)prc_calloc(ctx, header->filestructure_count,
                                                     sizeof(prc_filestructure));
        if (file_struct == NULL)
        {
            prc_free(ctx, buff);
            output->header = header;
            prc_release_data(ctx, output);
            prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate prc_filestructure\n");
            return NULL;
        }

        /* Parse the file structure details */
        for (k = 0; k < header->filestructure_count; k++)
        {
            ctx->current_file_index = k;
            if (header->file_info[k].section_count > 0)
            {
                /* First the header which is not deflated (required) */

                /* Every offset used below is read from the file, and each one
                   indexes buff[] directly. An offset past the end of the buffer
                   forms an out-of-bounds pointer before anything is read from
                   it, and where a length is computed by subtracting the offset
                   from the size, the subtraction wraps to an enormous value
                   rather than going negative.

                   That is not theoretical. A file in a private corpus declares
                   a section offset of 16,056,388 against a 720,650-byte buffer.
                   Today it is caught only because the wrapped length makes the
                   allocation fail, which is luck and not a check: a smaller
                   overshoot allocates successfully and then reads past the end. */
                if ((size_t)header->file_info[k].section_offset[0] >= size)
                {
                    prc_error(ctx, PRC_ERROR_PARSE,
                        "File structure %u header offset %llu is past the end of the "
                        "%llu-byte file\n", (unsigned)k,
                        (unsigned long long)header->file_info[k].section_offset[0],
                        (unsigned long long)size);
                    prc_free(ctx, buff);
                    output->header = header;
                    output->file_struct = file_struct;
                    output->file_structure_count = k + 1;
                    prc_release_data(ctx, output);
                    return NULL;
                }
                ptr = &buff[header->file_info[k].section_offset[0]];
                file_struct[k].header = prc_parse_filestruct_header(ctx, ptr,
                    size - (size_t)header->file_info[k].section_offset[0]);

                /* The parser returns NULL for a header that does not start
                   with the "PRC" signature, and for one it cannot allocate or
                   read. The offset above is only known to lie inside the file,
                   not to point at a header, so a corrupt offset reaches here
                   with no header and the version test below would dereference
                   NULL. */
                if (file_struct[k].header == NULL)
                {
                    prc_error(ctx, PRC_ERROR_PARSE,
                        "File structure %u has no valid header at offset %llu\n",
                        (unsigned)k,
                        (unsigned long long)header->file_info[k].section_offset[0]);
                    prc_free(ctx, buff);
                    output->header = header;
                    output->file_struct = file_struct;
                    output->file_structure_count = k + 1;
                    prc_release_data(ctx, output);
                    return NULL;
                }

                if (file_struct[k].header->min_vers_for_read > ctx->internal.reader_version)
                {
                    prc_error(ctx, PRC_FILE_VERS, "File version not supported\n");
                    prc_free(ctx, buff);
                    output->header = header;
                    output->file_struct = file_struct;
                    output->file_structure_count = k + 1;
                    prc_release_data(ctx, output);
                    return NULL;
                }

                /* The model file is defined special. Checked in both directions:
                   end before start would wrap the length just as an over-large
                   offset would. */
                if ((size_t)header->start_offset >= size ||
                    (size_t)header->end_offset > size ||
                    header->end_offset < header->start_offset)
                {
                    prc_error(ctx, PRC_ERROR_PARSE,
                        "Model file span %llu..%llu is not within the %llu-byte file\n",
                        (unsigned long long)header->start_offset,
                        (unsigned long long)header->end_offset,
                        (unsigned long long)size);
                    prc_free(ctx, buff);
                    output->header = header;
                    output->file_struct = file_struct;
                    output->file_structure_count = k + 1;
                    prc_release_data(ctx, output);
                    return NULL;
                }
                ptr = &buff[header->start_offset];
                code = prc_uncompress(ctx, ptr, header->end_offset - header->start_offset, &ptr_raw);
                if (code < 0)
                {
                    prc_error(ctx, code, "Failed in prc_uncompress\n");
                    prc_free(ctx, buff);
                    output->header = header;
                    output->file_struct = file_struct;
                    output->file_structure_count = k + 1;
                    prc_release_data(ctx, output);
                    return NULL;
                }
                ptr_raw2 = (uint8_t*)prc_malloc(ctx, code);
                if (ptr_raw2 == NULL)
                {
                    prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate ptr_raw2\n");
                    prc_free(ctx, ptr_raw);
                    prc_free(ctx, buff);
                    output->header = header;
                    output->file_struct = file_struct;
                    output->file_structure_count = k + 1;
                    prc_release_data(ctx, output);
                    return NULL;
                }

                memcpy(ptr_raw2, ptr_raw, code);
                prc_free(ctx, ptr_raw);
                file_struct[k].model_unzipped = ptr_raw2;
                file_struct[k].model_size = code;

                if (prc_diag_getenv("PRC_DIAG_DUMP_SECTIONS") != NULL)
                    fprintf(stderr, "PRC_DIAG_DUMP_SECTIONS: fs=%u section=MODEL size=%zu\n", k, (size_t)code);

#if PRC_ENABLE_UNZIPPED_FUZZ
                if (prc_fuzz_should_mutate(fuzz_section_mask, PRC_FUZZ_SECTION_MODEL))
                {
                    uint32_t before_state = fuzz_state;
                    size_t mutations = prc_fuzz_mutate_buffer(file_struct[k].model_unzipped,
                                                              file_struct[k].model_size,
                                                              &fuzz_state,
                                                              fuzz_rate_divisor,
                                                              fuzz_max_mutations);
                    prc_fuzz_log_event(k, "model_unzipped", file_struct[k].model_size,
                                       before_state, mutations);
                }
#endif

                code = prc_parse_model_file(ctx, &file_struct[k], header->filestructure_count, k);
                if (code < 0)
                {
                    prc_error(ctx, code, "Failed in prc_parse_model_file\n");
                    prc_free(ctx, buff);
                    output->header = header;
                    output->file_struct = file_struct;
                    output->file_structure_count = k + 1;
                    prc_release_data(ctx, output);
                    return NULL;
                }

                /* All other sections are deflated but can be independently read from the offset */
                for (j = 1; j < header->file_info[k].section_count; j++)
                {
                    if ((size_t)header->file_info[k].section_offset[j] >= size)
                    {
                        prc_error(ctx, PRC_ERROR_PARSE,
                            "File structure %u section %u offset %llu is past the end "
                            "of the %llu-byte file\n", (unsigned)k, (unsigned)j,
                            (unsigned long long)header->file_info[k].section_offset[j],
                            (unsigned long long)size);
                        prc_free(ctx, buff);
                        output->header = header;
                        output->file_struct = file_struct;
                        output->file_structure_count = k + 1;
                        prc_release_data(ctx, output);
                        return NULL;
                    }
                    ptr = &buff[header->file_info[k].section_offset[j]];
                    code = prc_uncompress(ctx, ptr, size - header->file_info[k].section_offset[j], &ptr_raw);
                    if (code < 0)
                    {
                        prc_error(ctx, code, "Failed in prc_uncompress\n");
                        prc_free(ctx, buff);
                        output->header = header;
                        output->file_struct = file_struct;
                        output->file_structure_count = k + 1;
                        prc_release_data(ctx, output);
                        return NULL;
                    }
                    ptr_raw2 = (uint8_t*)prc_malloc(ctx, code);
                    if (ptr_raw2 == NULL)
                    {
                        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate ptr_raw2\n");
                        prc_free(ctx, ptr_raw);
                        prc_free(ctx, buff);
                        output->header = header;
                        output->file_struct = file_struct;
                        output->file_structure_count = k + 1;
                        prc_release_data(ctx, output);
                        return NULL;
                    }

                    memcpy(ptr_raw2, ptr_raw, code);
                    prc_free(ctx, ptr_raw);

                    /* Section has been inflated. Now initialize the bit state */
                    prc_init_bit_state(ctx, &bit_state, ptr_raw2, code);

                    /* Note that schema is the first one and does NOT have a type.
                       This I feel is just one of many issues in this spec */
                    if (j == 1)
                    {
                        /* Schema case (required) */
                        file_struct[k].schema_globals_unzipped = ptr_raw2;
                        file_struct[k].schema_globals_size = code;

                        if (prc_diag_getenv("PRC_DIAG_DUMP_SECTIONS") != NULL)
                            fprintf(stderr, "PRC_DIAG_DUMP_SECTIONS: fs=%u section=SCHEMA_GLOBALS size=%zu\n", k, (size_t)code);
                    }
                    else
                    {
                        /* The items are supposed to be in the order that they
                           are given in Table 6. I have a table that has a tag
                           type encoded as 30651 Very odd
                           as 306 is PRC_TYPE_ASM_FileStructureGeometry and that
                           is the position that this section is.  Does one
                           throw an error or move on. */
                        type = prc_bitread_uint32(ctx, &bit_state);

                        if (prc_diag_getenv("PRC_DIAG_DUMP_SECTIONS") != NULL)
                            fprintf(stderr, "PRC_DIAG_DUMP_SECTIONS: fs=%u section_index=%u type=%u size=%zu\n", k, j, type, (size_t)code);

                        switch (type)
                        {
                        case PRC_TYPE_ASM:
                        case PRC_TYPE_ASM_ProductOccurrence:
                        case PRC_TYPE_ASM_PartDefinition:
                        case PRC_TYPE_ASM_Filter:
                        case PRC_TYPE_ASM_ModelFile:
                        case PRC_TYPE_ASM_FileStructure:
                            fprintf(stderr, "Unimplemented assembly type\n");
                            prc_free(ctx, ptr_raw2);    /* not kept, so not leaked */
                            break;

                        /* A second section of the same type replaces the first, which is freed */
                        case PRC_TYPE_ASM_FileStructureTree:
                            prc_free(ctx, file_struct[k].tree_unzipped);
                            file_struct[k].tree_unzipped = ptr_raw2;
                            file_struct[k].tree_size = code;
                            break;
                        case PRC_TYPE_ASM_FileStructureTessellation:
                            prc_free(ctx, file_struct[k].tessellation_unzipped);
                            file_struct[k].tessellation_unzipped = ptr_raw2;
                            file_struct[k].tessellation_size = code;
                            break;
                        case PRC_TYPE_ASM_FileStructureGeometry:
                            prc_free(ctx, file_struct[k].geometry_unzipped);
                            file_struct[k].geometry_unzipped = ptr_raw2;
                            file_struct[k].geometry_size = code;
                            break;
                        case PRC_TYPE_ASM_FileStructureExtraGeometry:
                            prc_free(ctx, file_struct[k].extra_geometry_unzipped);
                            file_struct[k].extra_geometry_unzipped = ptr_raw2;
                            file_struct[k].extra_geometry_size = code;
                            break;
                        case PRC_TYPE_ROOTBaseNoReference:
                            fprintf(stderr, "PRC_TYPE_ROOT_PRCBaseNoReference type\n");
                            prc_free(ctx, ptr_raw2);
                            break;
                        default:
                            fprintf(stderr, "Unknown assembly type\n");
                            prc_free(ctx, ptr_raw2);
                            break;
                        }
                    }
                }
            }

            /* Now parse the unzipped sections */
            if (file_struct[k].schema_globals_unzipped != NULL)
            {
#if PRC_ENABLE_UNZIPPED_FUZZ
                if (prc_fuzz_should_mutate(fuzz_section_mask, PRC_FUZZ_SECTION_SCHEMA_GLOBALS))
                {
                    uint32_t before_state = fuzz_state;
                    size_t mutations = prc_fuzz_mutate_buffer(file_struct[k].schema_globals_unzipped,
                                                              file_struct[k].schema_globals_size,
                                                              &fuzz_state,
                                                              fuzz_rate_divisor,
                                                              fuzz_max_mutations);
                    prc_fuzz_log_event(k, "schema_globals_unzipped",
                                       file_struct[k].schema_globals_size,
                                       before_state, mutations);
                }
#endif
                code = prc_parse_file_schema_and_global(ctx, &file_struct[k]);
                if (code < 0)
                {
                    prc_error(ctx, code, "Error in prc_parse_file_schema_and_global\n");
                    prc_free(ctx, buff);
                    output->header = header;
                    output->file_struct = file_struct;
                    output->file_structure_count = k + 1;
                    prc_release_data(ctx, output);
                    return NULL;
                }
            }
            if (file_struct[k].tessellation_unzipped != NULL)
            {
#if PRC_ENABLE_UNZIPPED_FUZZ
                if (prc_fuzz_should_mutate(fuzz_section_mask, PRC_FUZZ_SECTION_TESSELLATION))
                {
                    uint32_t before_state = fuzz_state;
                    size_t mutations = prc_fuzz_mutate_buffer(file_struct[k].tessellation_unzipped,
                                                              file_struct[k].tessellation_size,
                                                              &fuzz_state,
                                                              fuzz_rate_divisor,
                                                              fuzz_max_mutations);
                    prc_fuzz_log_event(k, "tessellation_unzipped",
                                       file_struct[k].tessellation_size,
                                       before_state, mutations);
                }
#endif
                uint8_t debug_tess = 0;
                code = prc_parse_file_tessellation(ctx, &file_struct[k], k, debug_tess);
                if (code < 0)
                {
                    prc_error(ctx, code, "Error in prc_parse_file_tessellation\n");
                    prc_free(ctx, buff);
                    output->header = header;
                    output->file_struct = file_struct;
                    output->file_structure_count = k + 1;
                    prc_release_data(ctx, output);
                    return NULL;
                }
            }
            if (file_struct[k].tree_unzipped != NULL)
            {
#if PRC_ENABLE_UNZIPPED_FUZZ
                if (prc_fuzz_should_mutate(fuzz_section_mask, PRC_FUZZ_SECTION_TREE))
                {
                    uint32_t before_state = fuzz_state;
                    size_t mutations = prc_fuzz_mutate_buffer(file_struct[k].tree_unzipped,
                                                              file_struct[k].tree_size,
                                                              &fuzz_state,
                                                              fuzz_rate_divisor,
                                                              fuzz_max_mutations);
                    prc_fuzz_log_event(k, "tree_unzipped", file_struct[k].tree_size,
                                       before_state, mutations);
                }
#endif
                code = prc_parse_file_tree(ctx, &file_struct[k]);
                if (code < 0)
                {
                    prc_error(ctx, code, "Error in prc_parse_file_tree\n");
                    prc_free(ctx, buff);
                    output->header = header;
                    output->file_struct = file_struct;
                    output->file_structure_count = k + 1;
                    prc_release_data(ctx, output);
                    return NULL;
                }
            }
            if (file_struct[k].geometry_unzipped != NULL)
            {
#if PRC_ENABLE_UNZIPPED_FUZZ
                if (prc_fuzz_should_mutate(fuzz_section_mask, PRC_FUZZ_SECTION_GEOMETRY))
                {
                    uint32_t before_state = fuzz_state;
                    size_t mutations = prc_fuzz_mutate_buffer(file_struct[k].geometry_unzipped,
                                                              file_struct[k].geometry_size,
                                                              &fuzz_state,
                                                              fuzz_rate_divisor,
                                                              fuzz_max_mutations);
                    prc_fuzz_log_event(k, "geometry_unzipped", file_struct[k].geometry_size,
                                       before_state, mutations);
                }
#endif
                /* This is the exact geometry data */
                if (prc_diag_getenv("PRC_DIAG_CET_OFFSETS") != NULL)
                    fprintf(stderr, "[cet] === file structure %u ===\n", k);
                code = prc_parse_file_geometry(ctx, &file_struct[k]);
                if (code < 0)
                {
                    prc_error(ctx, code, "Error in prc_parse_file_geometry\n");

                    prc_free(ctx, buff);
                    output->header = header;
                    output->file_struct = file_struct;
                    output->file_structure_count = k + 1;
                    prc_release_data(ctx, output);
                    return NULL;
                }
            }
            if (file_struct[k].extra_geometry_unzipped != NULL)
            {
#if PRC_ENABLE_UNZIPPED_FUZZ
                if (prc_fuzz_should_mutate(fuzz_section_mask, PRC_FUZZ_SECTION_EXTRA_GEOMETRY))
                {
                    uint32_t before_state = fuzz_state;
                    size_t mutations = prc_fuzz_mutate_buffer(file_struct[k].extra_geometry_unzipped,
                                                              file_struct[k].extra_geometry_size,
                                                              &fuzz_state,
                                                              fuzz_rate_divisor,
                                                              fuzz_max_mutations);
                    prc_fuzz_log_event(k, "extra_geometry_unzipped",
                                       file_struct[k].extra_geometry_size,
                                       before_state, mutations);
                }
#endif
                code = prc_parse_file_extra_geometry(ctx, &file_struct[k]);
                if (code < 0)
                {
                    prc_error(ctx, code, "Error in prc_parse_file_extra_geometry\n");
                    prc_free(ctx, buff);

                    prc_release_data(ctx, output);
                    return NULL;
                }
            }
        } /* Done with all the files */
    }

    prc_free(ctx, buff);
    output->header = header;
    output->file_struct = file_struct;
    output->file_structure_count = header->filestructure_count;

    return output;
}

prc_data *
prc_open_buffer(prc_context *ctx, const uint8_t *buf, size_t size)
{
    uint8_t *buff;

    if (ctx == NULL)
        return NULL;

    ctx->stream_state_tag = (ctx->stream_state_tag ^ 0x4361736361646961ULL) * 0xC4CEB9FE1A85EC53ULL;
    if (ctx->stream_state_tag == 0x1ULL)
        return NULL;

    if (buf == NULL || size == 0)
    {
        prc_error(ctx, PRC_API_ERROR_PARAMETER, "NULL or empty buffer in prc_open_buffer\n");
        return NULL;
    }

    buff = (uint8_t *)prc_malloc(ctx, size + 1);
    if (buff == NULL)
    {
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate main buffer\n");
        return NULL;
    }
    memcpy(buff, buf, size);
    buff[size] = '\0';

    return prc_open_from_owned_buffer(ctx, buff, size, "(buffer)");
}

prc_data *
prc_open_contents(prc_context *ctx, const char *infile)
{
    FILE *fid;
    uint8_t *buff = NULL;
    size_t size;
    size_t size_read;

    if (ctx == NULL)
        return NULL;

    ctx->stream_state_tag = (ctx->stream_state_tag ^ 0x4361736361646961ULL) * 0xC4CEB9FE1A85EC53ULL;
    if (ctx->stream_state_tag == 0x1ULL)
        return NULL;

    if (infile == NULL)
    {
        prc_error(ctx, PRC_API_ERROR_PARAMETER, "infile is NULL in prc_open_contents\n");
        return NULL;
    }

    fid = fopen(infile, "rb");
    if (fid == NULL)
    {
        prc_error(ctx, PRC_ERROR_IO, "Failed to open file\n");
        return NULL;
    }

#if defined(_WIN32)
    _fseeki64(fid, 0, SEEK_END);
    size = (size_t)_ftelli64(fid);
    _fseeki64(fid, 0, SEEK_SET);
#else
    fseeko(fid, 0, SEEK_END);
    size = (size_t)ftello(fid);
    fseeko(fid, 0, SEEK_SET);
#endif

    buff = (uint8_t *)prc_malloc(ctx, size + 1);
    if (buff == NULL)
    {
        fclose(fid);
        prc_error(ctx, PRC_ERROR_MEMORY, "Failed to allocate main buffer\n");
        return NULL;
    }

    size_read = fread(buff, 1, size, fid);
    fclose(fid);
    if (size_read != size)
    {
        prc_free(ctx, buff);
        prc_error(ctx, PRC_ERROR_IO, "Short read in prc_open_contents\n");
        return NULL;
    }
    buff[size] = '\0';

    return prc_open_from_owned_buffer(ctx, buff, size, infile);
}

