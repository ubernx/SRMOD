#pragma once

// The render job of a demo, the side of the exe (design I.3 to I.10): the
// virtual back buffer, the sum of the sub-frames, the read-back and the file. It knows nothing of a demo. What every
// sub-frame shows, its camera and its sound come from the scene (xrGame/srm_demo/play/SrmPlayRender.cpp).
// Engine header: include it after the engine's stdafx.h. Main thread only. Nothing is allocated before Start and after End.
//
// The scene is the frame host. In its PlanFrame, in this order:
//   Poll()           RENDER: a sub-frame may come. WAIT: render nothing in this iteration. DONE, FAILED: call End.
//   Taken()          how many planned pictures were really rendered: the plan of one that did not come is made again
//   Plan(...)        what the next picture is
// and the picture arrives by itself at the end of the render (ISrmVbbClient).

struct SSrmJobSetup
{
	u32			width, height, fps_num, fps_den;
	u32			frames;							// output frames
	u32			most;							// sub-frames of one output frame, at most
	float		gamma, brightness, contrast;	// as Device.Gamma takes them; 1, 1, 1 is neutral
	BOOL		log_table;						// the gamma table goes into the log once (srm_demos_test_gamma)
	BOOL		pictures;						// TGA files, else an mp4
	u32			codec, encoder, profile;		// 1 H.264, 2 HEVC; 0 auto, 1 software, 2 hardware; 77 or 100
	u32			fragmented, quality, bitrate_kbps, gop_frames;	// quality: the QP, 0: the mean bit rate counts
	u32			sound_rate, sound_kbps;			// 0: no sound
	BOOL		wav;							// the sound goes into a WAV file beside it, else into the mp4
	LPCSTR		mark;							// small text in the corner of every picture, or NULL
	string64	title;							// of the progress line
	wchar_t		path[512];						// full path without an extension; nothing of that name is there
};

struct ISrmJobScene
{
	// Over the finished picture of an output frame, inside the scene; the target and the device have the size of the job.
	virtual void JobOverlay	() = 0;
	// The next samples of the film, stereo. Outside of a render.
	virtual void JobSound	(float* out, u32 frames) = 0;
protected: ~ISrmJobScene() {}
};

struct SSrmJobPlan
{
	u32			k, n;							// sub-frame k of n; n 0: a picture that is not written
	u64			film_us;
	u32			seed;
	float		jitter_x, jitter_y;
	BOOL		cut;							// nothing before it belongs to the same shot
	BOOL		overlay;						// JobOverlay is called for this output frame
};

struct SSrmJobState { u32 frame, frames; float fps; u64 bytes; string256 message; };		// frame: pictures written

enum { SRM_JOB_RENDER, SRM_JOB_WAIT, SRM_JOB_DONE, SRM_JOB_FAILED };

struct ISrmRenderJob
{
	// At a frame start. FALSE: nothing has changed and error says why.
	virtual BOOL	Start	(const SSrmJobSetup& setup, ISrmJobScene* scene, string256& error) = 0;
	virtual u32		Poll	() = 0;
	virtual u32		Taken	() const = 0;
	virtual void	Plan	(const SSrmJobPlan& plan) = 0;
	// No more pictures: the file is closed with what it has. Poll goes on to DONE. why: for the message, NULL for none.
	virtual void	Stop	(LPCSTR why) = 0;
	// After DONE or FAILED, or at any time when the scene has to go; at a frame start. The window is as before the job.
	virtual void	End		() = 0;
	virtual BOOL	Running	() const = 0;
	virtual void	State	(SSrmJobState& out) const = 0;
	// Another text in place of "Esc = cancel" in the progress line; NULL: that one again.
	virtual void	Hint	(LPCSTR text) = 0;
protected: ~ISrmRenderJob() {}
};
ENGINE_API ISrmRenderJob& SRMRenderJob();
