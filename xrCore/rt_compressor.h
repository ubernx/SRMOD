#ifndef rt_compressorH
#define rt_compressorH
#pragma once

extern XRCORE_API void	rtc_initialize	();
extern XRCORE_API u32		rtc_compress	(void *dst, u32 dst_len, const void* src, u32 src_len);
extern XRCORE_API u32		rtc_decompress	(void *dst, u32 dst_len, const void* src, u32 src_len);
extern XRCORE_API u32		rtc_csize		(u32 in);
// Checks both ends of both buffers. false: src is not the compressed form of exactly dst_len bytes. Any thread: the
// decompressor of LZO keeps all of its state on the stack (it does not use its work memory).
extern XRCORE_API bool		rtc_decompress_safe	(void *dst, u32 dst_len, const void* src, u32 src_len);

#endif
