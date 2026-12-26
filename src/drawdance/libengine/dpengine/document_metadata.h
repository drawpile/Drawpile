/*
 * Copyright (C) 2022 askmeaboutloom
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * --------------------------------------------------------------------
 *
 * This code is based on Drawpile, using it under the GNU General Public
 * License, version 3. See 3rdparty/licenses/drawpile/COPYING for details.
 */
#ifndef DPENGINE_DOCUMENT_METADATA_H
#define DPENGINE_DOCUMENT_METADATA_H
#include <dpcommon/common.h>


#define DP_DOCUMENT_METADATA_DPIX_DEFAULT               72
#define DP_DOCUMENT_METADATA_DPIY_DEFAULT               72
#define DP_DOCUMENT_METADATA_FRAMERATE_DEFAULT          24
#define DP_DOCUMENT_METADATA_FRAMERATE_FRACTION_DEFAULT 0
#define DP_DOCUMENT_METADATA_FRAME_COUNT_DEFAULT        24
#define DP_DOCUMENT_METADATA_FRAME_RANGE_FIRST_DEFAULT  -1
#define DP_DOCUMENT_METADATA_FRAME_RANGE_LAST_DEFAULT   -1

#define DP_DOCUMENT_METADATA_FRAMERATE_FRACTION_MULTIPLIER 1000000

typedef struct DP_DocumentMetadata DP_DocumentMetadata;

#ifdef DP_NO_STRICT_ALIASING
typedef struct DP_TransientDocumentMetadata DP_TransientDocumentMetadata;
#else
typedef struct DP_DocumentMetadata DP_TransientDocumentMetadata;
#endif


void DP_document_metadata_effective_framerate_split(double effective_framerate,
                                                    int *out_whole,
                                                    int *out_fraction);


DP_DocumentMetadata *DP_document_metadata_new(void);

DP_DocumentMetadata *DP_document_metadata_incref(DP_DocumentMetadata *dm);

DP_DocumentMetadata *
DP_document_metadata_incref_nullable(DP_DocumentMetadata *dm_or_null);

void DP_document_metadata_decref(DP_DocumentMetadata *dm);

void DP_document_metadata_decref_nullable(DP_DocumentMetadata *dm_or_null);

int DP_document_metadata_refcount(DP_DocumentMetadata *dm);

bool DP_document_metadata_transient(DP_DocumentMetadata *dm);

#ifdef DP_PERSISTENCE_DEBUG
void DP_document_metadata_persistent_check(DP_DocumentMetadata *dm);
#endif

bool DP_document_metadata_null(DP_DocumentMetadata *dm);

int DP_document_metadata_dpix(DP_DocumentMetadata *dm);

int DP_document_metadata_dpiy(DP_DocumentMetadata *dm);

int DP_document_metadata_framerate(DP_DocumentMetadata *dm);

int DP_document_metadata_framerate_fraction(DP_DocumentMetadata *dm);

double DP_document_metadata_effective_framerate(DP_DocumentMetadata *dm);

int DP_document_metadata_frame_count(DP_DocumentMetadata *dm);

int DP_document_metadata_frame_range_first(DP_DocumentMetadata *dm);

int DP_document_metadata_frame_range_last(DP_DocumentMetadata *dm);

// Returns true if first and last values are valid.
bool DP_document_metadata_effective_frame_range(DP_DocumentMetadata *dm,
                                                int *out_first, int *out_last);


DP_TransientDocumentMetadata *
DP_transient_document_metadata_new(DP_DocumentMetadata *dm);

DP_TransientDocumentMetadata *DP_transient_document_metadata_new_init(void);

DP_TransientDocumentMetadata *
DP_transient_document_metadata_incref(DP_TransientDocumentMetadata *tdm);

void DP_transient_document_metadata_decref(DP_TransientDocumentMetadata *tdm);

int DP_transient_document_metadata_refcount(DP_TransientDocumentMetadata *tdm);

DP_DocumentMetadata *
DP_transient_document_metadata_persist(DP_TransientDocumentMetadata *tdm);

int DP_transient_document_metadata_dpix(DP_TransientDocumentMetadata *tdm);

int DP_transient_document_metadata_dpiy(DP_TransientDocumentMetadata *tdm);

int DP_transient_document_metadata_framerate(DP_TransientDocumentMetadata *tdm);

int DP_transient_document_metadata_framerate_fraction(
    DP_TransientDocumentMetadata *tdm);

double DP_transient_document_metadata_effective_framerate(
    DP_TransientDocumentMetadata *tdm);

int DP_transient_document_metadata_frame_count(
    DP_TransientDocumentMetadata *tdm);

int DP_transient_document_metadata_frame_range_first(
    DP_TransientDocumentMetadata *tdm);

int DP_transient_document_metadata_frame_range_last(
    DP_TransientDocumentMetadata *tdm);

bool DP_transient_document_metadata_effective_frame_range(
    DP_TransientDocumentMetadata *tdm, int *out_first, int *out_last);

void DP_transient_document_metadata_dpix_set(DP_TransientDocumentMetadata *tdm,
                                             int dpix);

void DP_transient_document_metadata_dpiy_set(DP_TransientDocumentMetadata *tdm,
                                             int dpiy);

void DP_transient_document_metadata_framerate_set(
    DP_TransientDocumentMetadata *tdm, int framerate);

void DP_transient_document_metadata_framerate_fraction_set(
    DP_TransientDocumentMetadata *tdm, int framerate_fraction);

void DP_transient_document_metadata_effective_framerate_set(
    DP_TransientDocumentMetadata *tdm, double effective_framerate);

void DP_transient_document_metadata_frame_count_set(
    DP_TransientDocumentMetadata *tdm, int frame_count);

void DP_transient_document_metadata_frame_range_first_set(
    DP_TransientDocumentMetadata *tdm, int frame_range_first);

void DP_transient_document_metadata_frame_range_last_set(
    DP_TransientDocumentMetadata *tdm, int frame_range_last);


#endif
