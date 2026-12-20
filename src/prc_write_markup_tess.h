/* Copyright (C) 2023-2026 CascadiaVoxel LLC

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

#ifndef PRC_WRITE_MARKUP_TESS_H
#define PRC_WRITE_MARKUP_TESS_H

#include "prc_write_common.h"
#include "prc_write_global.h"
#include "prc_data.h"
#include "prc_bit.h"

/* prc_write_markup_element is an alias of the public prc_api_write_markup_
   element (include/prc_api.h) -- see that type's doc comment for field
   semantics. Aliased rather than redefined so the internal encoder and the
   public API can never drift apart. */
typedef prc_api_write_markup_element prc_write_markup_element;

/* Registers every distinct colour used (has_color == 1) by every
   PRC_API_WRITE_TESS_KIND_MARKUP entry's elements into `tables`, via
   prc_write_color_add -- so they are all present before the globals section
   is serialized (prc_write_schema_and_globals_to_stream), which must happen
   before the tessellation section is encoded. It also sets
   tables->has_markup_text when any element is TEXT, so the globals section
   holds the font that text selects. Non-MARKUP entries are
   ignored. Safe to call with num_entries == 0. */
int prc_write_collect_markup_colors(prc_context *ctx, prc_write_global_tables *tables,
    const prc_api_write_tessellation *entries, uint32_t num_entries);

/* Encodes one PRC_TYPE_TESS_Markup entity's body (Table 148: tessellation_
   coordinates, number_of_codes/code_numbers, number_of_text_strings/
   text_strings, tessellation_label, behavior) -- the tag itself is written
   by the caller, matching prc_write_tess_3d_ex/prc_write_compress_tess_
   entry/prc_write_wire_tess_ex's own convention.

   `tables` must already hold every colour this call's elements reference
   (see prc_write_collect_markup_colors above) -- prc_write_color_add is
   called again here only to look its biased index back up, by value; were
   a colour missing, it would be appended here instead, which would corrupt
   the file (the globals section listing colours is serialized before the
   tessellation section that would reference the newly-appended one). */
int prc_write_markup_tess_ex(prc_context *ctx, prc_bit_write_state *s,
    prc_write_global_tables *tables, const prc_write_markup_element *elements,
    uint32_t num_elements, const char *label, uint8_t behavior);

#endif
