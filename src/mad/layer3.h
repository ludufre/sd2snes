/*
 * libmad - MPEG audio decoder library
 * Copyright (C) 2000-2004 Underbit Technologies, Inc.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 */

# ifndef LIBMAD_LAYER3_H
# define LIBMAD_LAYER3_H

# include "bit.h"
# include "mp3.h"

/* widest scalefactor band of short blocks */
# define MAX_SHORT_WIDTH 66

int mp3_layer3_sideinfo(struct mp3_sideinfo *si, unsigned char const *data,
			unsigned int nch, int lsf);
int mp3_layer3_lines(struct mad_bitptr *ptr, unsigned char const *end,
		     struct mp3_header *header, struct mp3_sideinfo *si,
		     unsigned int gr, mp3_work_t *work);
void mp3_layer3_hybrid(struct mp3_header const *header,
		       struct mp3_granule const *granule, mp3_work_t *work);

# endif
