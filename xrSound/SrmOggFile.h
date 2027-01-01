#pragma once

// Reads a sound file of the game from memory, sample exact (the files of the mixer host). Ogg Vorbis, one channel.
// Needs vorbisfile, nothing of the engine. Unlike CSoundRender_Source it does not stop the game at a bad file: a demo
// may name any sound that the player has.

#include <stdint.h>

struct OggVorbis_File;

namespace srmd {

class CSrmOggFile
{
public:
				CSrmOggFile		();
				~CSrmOggFile	();

	// The memory must live as long as the object. False: not a sound that can be used.
	bool		Open			(const void* data, uint32_t bytes);
	uint32_t	Frames			() const { return m_frames; }
	uint32_t	Rate			() const { return m_rate; }
	// Returns the frames written; less than count at the end or at damage.
	uint32_t	Read			(uint32_t first, uint32_t count, short* out);

private:
				CSrmOggFile		(const CSrmOggFile&);
	void		operator=		(const CSrmOggFile&);
	static size_t	OnRead		(void* to, size_t size, size_t count, void* self);
	static int		OnSeek		(void* self, int64_t offset, int from);
	static long		OnTell		(void* self);
	static int		OnClose		(void* self);

	const uint8_t*	m_data;
	uint32_t		m_bytes, m_at;
	OggVorbis_File*	m_ogg;		// null: not open
	uint32_t		m_frames, m_rate;
};

} // namespace srmd
