// Standalone test of xrSound/SrmOggFile.cpp (the sound files of the demo player; not part of any vcxproj): files made by
// the encoder of the tree are read in pieces, in any order and damaged. Needs the built libraries in libraries/release.
// From Git Bash at the root of the repository (the batch file cannot pass an include path with a blank, so it goes
// through the environment), and a second time with "/arch:SSE /fp:fast /DSRM_TEST_X87_24":
//
//   R="$(cygpath -w "$PWD/3rd party/Xiph")"; L=../../libraries/release
//   INCLUDE="$R\libvorbis\include;$R\libogg\include" cmd //c "xr_3da\\tests\\build_srm_test.bat srm_ogg_file_test /O2 /MD ../../xrSound/SrmOggFile.cpp $L/vorbisfile_static.lib $L/vorbisenc_static.lib $L/vorbis_static.lib $L/ogg_static.lib legacy_stdio_definitions.lib"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <vector>
#include <vorbis/vorbisenc.h>
#include "../../xrSound/SrmOggFile.h"

typedef std::vector<short> Pcm;
typedef std::vector<unsigned char> Bytes;

static int g_fail = 0, g_checks = 0;
#define CHECK(cond) check((cond), #cond, __LINE__)
static void check(bool ok, const char* what, int line)
{
	++g_checks;
	if (!ok && ++g_fail <= 40) printf("  FAIL line %d: %s\n", line, what);
}

static unsigned g_rng = 0x1234567u;
static unsigned rnd()
{
	g_rng ^= g_rng << 13;
	g_rng ^= g_rng >> 17;
	g_rng ^= g_rng << 5;
	return g_rng;
}

static Bytes encode(int frames, int channels)
{
	vorbis_info vi;
	vorbis_comment vc;
	vorbis_dsp_state vd;
	vorbis_block vb;
	ogg_stream_state os;
	ogg_page og;
	ogg_packet op, h1, h2, h3;
	Bytes out;
	auto page = [&]() {
		out.insert(out.end(), og.header, og.header + og.header_len);
		out.insert(out.end(), og.body, og.body + og.body_len);
	};
	vorbis_info_init(&vi);
	vorbis_encode_init_vbr(&vi, channels, 44100, .5f);
	vorbis_comment_init(&vc);
	vorbis_analysis_init(&vd, &vi);
	vorbis_block_init(&vd, &vb);
	ogg_stream_init(&os, 77);
	vorbis_analysis_headerout(&vd, &vc, &h1, &h2, &h3);
	ogg_stream_packetin(&os, &h1);
	ogg_stream_packetin(&os, &h2);
	ogg_stream_packetin(&os, &h3);
	while (ogg_stream_flush(&os, &og)) page();
	for (int at = 0; at <= frames; at += 1024)
	{
		const int n = std::min(1024, frames - at);
		if (n > 0)
		{
			float** b = vorbis_analysis_buffer(&vd, n);
			for (int c = 0; c < channels; ++c)
				for (int i = 0; i < n; ++i) b[c][i] = (float)(1.1 * sin((at + i) * .03) * cos((at + i) * .0007));
		}
		vorbis_analysis_wrote(&vd, std::max(n, 0));
		if (n == 0) break;
		while (vorbis_analysis_blockout(&vd, &vb) == 1)
		{
			vorbis_analysis(&vb, 0);
			vorbis_bitrate_addblock(&vb);
			while (vorbis_bitrate_flushpacket(&vd, &op))
			{
				ogg_stream_packetin(&os, &op);
				while (ogg_stream_pageout(&os, &og)) page();
			}
		}
		if (n < 1024) at = frames - 1024;
	}
	while (vorbis_analysis_blockout(&vd, &vb) == 1)
	{
		vorbis_analysis(&vb, 0);
		vorbis_bitrate_addblock(&vb);
		while (vorbis_bitrate_flushpacket(&vd, &op)) ogg_stream_packetin(&os, &op);
	}
	while (ogg_stream_flush(&os, &og)) page();
	ogg_stream_clear(&os);
	vorbis_block_clear(&vb);
	vorbis_dsp_clear(&vd);
	vorbis_comment_clear(&vc);
	vorbis_info_clear(&vi);
	return out;
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
	printf("x87 at 24 bits\n");
#endif
	setvbuf(stdout, 0, _IONBF, 0);
	const int frames = 200000;
	const Bytes ogg = encode(frames, 1);
	srmd::CSrmOggFile f;
	CHECK(f.Open(ogg.data(), (unsigned)ogg.size()));
	CHECK(f.Rate() == 44100);
	printf("  %u bytes, %u frames\n", (unsigned)ogg.size(), f.Frames());
	CHECK(f.Frames() == (unsigned)frames);

	Pcm all(frames + 10, 1);
	CHECK(f.Read(0, frames + 10, all.data()) == (unsigned)frames);
	double worst = 0;
	for (int i = 0; i < frames; ++i)
	{
		const double want = std::max(-1., std::min(1., 1.1 * sin(i * .03) * cos(i * .0007)));
		worst = std::max(worst, fabs(all[i] / 32768. - want));
	}
	printf("  largest error of the coding %.3f\n", worst);
	CHECK(worst < .08);

	int off = 0;
	for (int i = 0; i < 400; ++i)
	{
		const unsigned first = rnd() % frames, count = 1 + rnd() % 9000;
		Pcm x(count, 7);
		const unsigned got = f.Read(first, count, x.data());
		CHECK(got == std::min(count, frames - first));
		// next to each other as a window reads them, and anywhere
		for (unsigned k = 0; k < got; ++k) off += x[k] != all[first + k];
		Pcm y(500);
		const unsigned more = first + got < (unsigned)frames ? f.Read(first + got, 500, y.data()) : 0;
		for (unsigned k = 0; k < more; ++k) off += y[k] != all[first + got + k];
	}
	printf("  %d frames differ after a seek\n", off);
	CHECK(off == 0);
	short s;
	CHECK(f.Read(frames, 1, &s) == 0);

	{
		const Bytes two = encode(20000, 2);
		srmd::CSrmOggFile g;
		CHECK(!g.Open(two.data(), (unsigned)two.size()) && g.Frames() == 0 && g.Read(0, 1, &s) == 0);
	}
	CHECK(!srmd::CSrmOggFile().Open("no", 2) && !srmd::CSrmOggFile().Open(0, 0));

	int usable = 0;
	for (int round = 0; round < 400; ++round)
	{
		Bytes bad = ogg;
		if (round % 2) bad.resize(rnd() % bad.size());
		// the headers stay: damaged code books are the library's matter and the files are the player's own
		for (int i = 0; i < round % 40 && bad.size() > 8000; ++i) bad[6000 + rnd() % (bad.size() - 6000)] = (unsigned char)rnd();
		srmd::CSrmOggFile g;
		if (!g.Open(bad.data(), (unsigned)bad.size())) continue;
		++usable;
		Pcm x(3000);
		for (int i = 0; i < 10; ++i) CHECK(g.Read(rnd() % g.Frames(), 3000, x.data()) <= 3000);
	}
	printf("  %d of 400 damaged files still open\n", usable);

	if (g_fail) printf("FAILED: %d of %d checks\n", g_fail, g_checks);
	else printf("all ok, %d checks\n", g_checks);
	return g_fail ? 1 : 0;
}
