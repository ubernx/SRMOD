// The shared memory between the game and srm_encode.exe (spec I.8a). Both sides include this file: the game is a
// 32 bit process, the helper a 64 bit one, so there are only types of fixed size here, no pointer and no handle.
//
// Neither side trusts the other: whoever reads a value from the mapping copies it once, checks the copy and works
// with the copy.
//
// Order of a job
//   game:    parameters and path, cmd, cmd_seq + 1, event "command"
//   helper:  result, hresult, error, encoder, then reply_seq = cmd_seq, event "reply"
//   game:    the sound of picture n into the audio ring, then picture n into slot n % 3, state 1, event "data"
//   helper:  state 2, copies the picture, state 0, event "room"; takes the sound up to the end of the picture, "room"
// A helper that fails while it writes fills in error and hresult, sets result to ENC_FAILED and signals "room".
#pragma once

#include <stddef.h>

namespace srmd
{

typedef unsigned int		enc_u32;
typedef unsigned __int64	enc_u64;

const enc_u32	kEncMagic			= 0x454D5253;		// "SRME"
const enc_u32	kEncVersion			= 1;
const enc_u32	kEncBlockSize		= 4096;
const enc_u32	kEncSlots			= 3;
const enc_u32	kEncPathChars		= 520;				// with the terminating zero
const enc_u32	kEncErrorChars		= 512;
const enc_u32	kEncEncoderChars	= 128;
const enc_u32	kEncAudioSeconds	= 2;
const enc_u32	kEncAudioFrameBytes	= 4;				// stereo, 16 bit

enum EEncCommand	{ ENC_CMD_NONE = 0, ENC_CMD_PROBE = 1, ENC_CMD_OPEN = 2, ENC_CMD_FINISH = 3, ENC_CMD_ABORT = 4, ENC_CMD_QUIT = 5 };
enum EEncResult		{ ENC_OK = 0, ENC_FAILED = -1 };
enum EEncSlotState	{ ENC_SLOT_FREE = 0, ENC_SLOT_FILLED = 1, ENC_SLOT_TAKEN = 2 };
enum EEncCodec		{ ENC_H264 = 1, ENC_HEVC = 2 };
enum EEncContainer	{ ENC_MP4 = 1, ENC_FRAGMENTED_MP4 = 2 };
enum EEncRateMode	{ ENC_MEAN_BITRATE = 2, ENC_QUALITY = 3 };

struct SEncSettings
{
	enc_u32		width, height;
	enc_u32		fps_num, fps_den;
	enc_u32		codec;				// EEncCodec
	enc_u32		hardware;			// 0: the software encoder, 1: a hardware encoder or an error, never a silent fallback
	enc_u32		container;			// EEncContainer
	enc_u32		rate_mode;			// EEncRateMode
	enc_u32		qp;					// 14..40, only for ENC_QUALITY
	enc_u32		bitrate_kbps;		// only for ENC_MEAN_BITRATE
	enc_u32		gop_frames;
	enc_u32		profile;			// H.264: 77 main, 100 high; HEVC: not used
	enc_u32		audio_rate;			// 0: no sound track, 44100, 48000
	enc_u32		audio_kbps;			// 96, 128, 160, 192
};

struct SEncBlock
{
	enc_u32				magic, version, size;
	enc_u32				cmd;
	volatile long		cmd_seq, reply_seq;
	volatile long		result;							// EEncResult
	enc_u32				hresult;
	SEncSettings		settings;
	wchar_t				path[kEncPathChars];
	char				error[kEncErrorChars];			// UTF-8
	char				encoder[kEncEncoderChars];		// UTF-8
	volatile __int64	frames_written, bytes_written;
};

struct SEncSlot											// the picture follows
{
	volatile long		state;							// EEncSlotState
	enc_u32				zero;
	enc_u64				index;
};

struct SEncAudio										// the samples follow
{
	volatile __int64	written, read;					// frames (one left and one right sample), never reset in a job
};

static_assert(offsetof(SEncBlock, cmd) == 12 && offsetof(SEncBlock, cmd_seq) == 16 && offsetof(SEncBlock, hresult) == 28 &&
			  offsetof(SEncBlock, settings) == 32 && offsetof(SEncBlock, path) == 88 && offsetof(SEncBlock, error) == 1128 &&
			  offsetof(SEncBlock, encoder) == 1640 && offsetof(SEncBlock, frames_written) == 1768 && sizeof(SEncBlock) == 1784,
			  "the layout must be the same in both processes");
static_assert(sizeof(SEncSlot) == 16 && sizeof(SEncAudio) == 16 && sizeof(wchar_t) == 2 && sizeof(long) == 4, "fixed sizes");

// NULL when the settings are in range, else the reason. The sizes and rates an encoder takes inside this range
// are found out by the probe. Every size function below may be called only after this one returned NULL.
inline const char* EncSettingsError(const SEncSettings& s)
{
	if (s.width < 320 || s.width > 4096 || (s.width & 3) || s.height < 240 || s.height > 4096 || (s.height & 1))
		return "the picture size is out of range (width 320 to 4096 in steps of 4, height 240 to 4096 in steps of 2)";
	// Below 4 pictures per second the sound would run too far from the picture: Media Foundation then blocks for ever.
	if (!s.fps_num || !s.fps_den || s.fps_num > 1000000 || s.fps_den > 1000000 || s.fps_num < s.fps_den * 4 || s.fps_num > s.fps_den * 240)
		return "the frame rate is out of range (4 to 240)";
	if (s.codec != ENC_H264 && s.codec != ENC_HEVC)
		return "unknown video codec";
	if (s.hardware > 1)
		return "unknown encoder choice";
	if (s.codec == ENC_HEVC && !s.hardware)
		return "HEVC is available with hardware encoders only";
	if (s.container != ENC_MP4 && s.container != ENC_FRAGMENTED_MP4)
		return "unknown container";
	if (s.rate_mode != ENC_MEAN_BITRATE && s.rate_mode != ENC_QUALITY)
		return "unknown rate control mode";
	if (s.rate_mode == ENC_QUALITY && (s.qp < 14 || s.qp > 40))
		return "the quality value is out of range (QP 14 to 40)";
	if (s.rate_mode == ENC_MEAN_BITRATE && (s.bitrate_kbps < 500 || s.bitrate_kbps > 400000))
		return "the bit rate is out of range (500 to 400000 kbit/s)";
	if (!s.gop_frames || s.gop_frames > 2400)
		return "the key frame distance is out of range (1 to 2400 frames)";
	if (s.codec == ENC_H264 && s.profile != 77 && s.profile != 100)
		return "unknown H.264 profile";
	if (s.audio_rate && s.audio_rate != 44100 && s.audio_rate != 48000)
		return "the sound rate must be 44100 or 48000";
	if (s.audio_rate && s.audio_kbps != 96 && s.audio_kbps != 128 && s.audio_kbps != 160 && s.audio_kbps != 192)
		return "the sound bit rate must be 96, 128, 160 or 192 kbit/s";
	return NULL;
}

inline enc_u32 EncFrameBytes(const SEncSettings& s)		{ return s.width * s.height / 2 * 3; }
// Slots start at multiples of 64, so that the counters in them are aligned at every picture size.
inline enc_u32 EncSlotStride(const SEncSettings& s)		{ return ((enc_u32)sizeof(SEncSlot) + EncFrameBytes(s) + 63) & ~63u; }
inline enc_u32 EncSlotOffset(const SEncSettings& s, enc_u32 slot)	{ return kEncBlockSize + slot * EncSlotStride(s); }
inline enc_u32 EncAudioOffset(const SEncSettings& s)	{ return EncSlotOffset(s, kEncSlots); }
inline enc_u32 EncAudioCapacity(const SEncSettings& s)	{ return s.audio_rate * kEncAudioSeconds; }
inline enc_u32 EncMappingSize(const SEncSettings& s)
{
	return EncAudioOffset(s) + (enc_u32)sizeof(SEncAudio) + EncAudioCapacity(s) * kEncAudioFrameBytes;
}

// Sound samples that belong to the first n pictures, rounded down: the rule of srmd::MixSamplesUpTo.
inline enc_u64 EncSamplesUpTo(const SEncSettings& s, enc_u64 n)
{
	const enc_u64 per = (enc_u64)s.audio_rate * s.fps_den;
	return n / s.fps_num * per + n % s.fps_num * per / s.fps_num;
}

// Start of picture n in units of 100 ns, rounded to the nearest. In two parts, so that no length can overflow.
inline enc_u64 EncPictureTime(const SEncSettings& s, enc_u64 n)
{
	const enc_u64 per = (enc_u64)10000000 * s.fps_den;
	return n / s.fps_num * per + (n % s.fps_num * per + s.fps_num / 2) / s.fps_num;
}

} // namespace srmd
