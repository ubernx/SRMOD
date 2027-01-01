// TGA files of the srm demo render job (image sequence, spec I.8) and of the harness shots.
//
// Pure code: C runtime only, no engine header, no precompiled header.
#pragma once

namespace srmd
{

// Writes an uncompressed 24 bit TGA (type 2, rows from the bottom up: the form every reader knows). The input is
// BGRA with the top row first, alpha is dropped, stride is in bytes. Sides 1..65535, the limit of the format.
// An existing file is overwritten. On an error the result is false and no partial file stays behind.
bool			WriteTga24	(const wchar_t* path, const unsigned char* bgra, int stride, int w, int h);

// Reads what WriteTga24 writes (and the same format with the rows from the top down), for tests. The result is BGRA
// with the top row first, stride w * 4, alpha 255; NULL when the file is missing, cut short or of another kind.
// Give it back with FreeTga.
unsigned char*	ReadTga24	(const wchar_t* path, int* w, int* h);
void			FreeTga		(unsigned char* bgra);

} // namespace srmd
