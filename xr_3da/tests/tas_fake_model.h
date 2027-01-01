// A complete IEditorModel for the standalone tests and the preview tool of the TAS editor (not
// part of any vcxproj): a real SDocument with edits, undo history and saving to a string, and a
// synthetic path that FakeModelSimulate builds from the document with a simple mover instead of
// the game. CFakeWorld is a level that is a plane at y = 0.
//
// Include the front end's .inl files (core/TasEdDocument.inl, core/TasEdPath.inl and the ones the
// test needs) once in the translation unit, before or after this header.
//
// The mover, 10 ms per tick: the held movement keys give a direction relative to the yaw (W
// forward, S back, A left, D right; yaw 0 looks along +z, positive yaw turns towards +x, as the
// engine's camera); on the ground the horizontal velocity moves towards 6.5 m/s in that direction
// with a constant acceleration of 20 m/s2. Holding jump (or the jump pulse) on the ground starts a
// ballistic jump of 0.9 s; on the plane it lands where it started from. While the strafebot is on
// in the air the speed grows by 6 m/s per second and the direction turns 12 degrees per second to
// the bot's side (auto turns right), and the sample's flags bit 0 is set; the bot starts in the ambient
// state (AmbientStrafebot: on = bit 0, side = the rest; off and auto while it is -1). Waits resolve as the
// replayer's: timers by count from the tick they began, gates by the movement segment of the
// tick, airborne and ground by the actor's state; loading stages at once. The path ends 2 s after
// the last item ran (eHorizonEnd), or when a wait has been pending for 20 s (eHorizonStall).
//
// The session's timing (SetSessionTiming(true), off by default): as the game's session, a seek is a
// request that lands at the next FrameTick() (the shell's driver calls it before every frame), so are
// play and pause (the pause first, and it does not withdraw a play of the same frame), an edit
// stops play, a live run (and Verify) lasts kFakeLiveFrames frames, during which Pause ends it at the
// next frame, the playhead returns to the tick it started from and every other transport request is dropped,
// and a save with verify_on_save set waits kFakeVerifyFrames frames for its verification. Off, every
// request acts at once and a live run is instant, as before.
//
// The session's cut (cut_after_edit, off by default; Task 20 of plan 2): as the game's session, the
// text of an edit is applied at the start of the next frame (FrameTick), and the path is cut there at
// the changed tick (the tick on which the last wait before the first changed item resolved, 0 when
// there is none) until the frame's ticks have run: for that one frame the path has only the samples
// before the cut and the status is SIMULATING. As the session restores the checkpoint at or before the
// changed tick and clears every token tick from it (CkRebuildTokens), every item that resolves from that
// checkpoint on reads -1 and SimulatedTo() is that checkpoint's tick (the fake's checkpoints stand every
// kFakeCheckpointTicks ticks; fix round 1). The frame after, the run has caught up.
//
// The tick length (SetTickLength, 1 step by default; Task 20 of plan 2): a tick is that many physics
// steps of 10 ms. A waitPH(n) resolves ceil(n / steps) ticks after it began, as the replayer counts
// steps, and a waitMS(n) on the first tick whose milliseconds reach n.
#pragma once

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <climits>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>
#include "core/TasEdDocument.h"
#include "core/TasEdModel.h"
#include "core/TasEdPath.h"

namespace tased {

class CFakeWorld : public IWorldQuery {
public:
	virtual bool RayLevel(const float origin[3], const float direction[3], float max_distance, float& out_distance, float out_normal[3])
	{
		if (fabsf(direction[1]) < 1e-6f) return false;
		const float t = -origin[1] / direction[1];
		if (t < 0.f || t > max_distance) return false;
		out_distance = t;
		out_normal[0] = 0.f; out_normal[1] = origin[1] >= 0.f ? 1.f : -1.f; out_normal[2] = 0.f;
		return true;
	}
	// roof: a solid face halfway along every ray of RaySolid (something hides whatever the ray looks
	// at); otherwise RaySolid sees what RayLevel sees.
	bool roof = false;
	virtual bool RaySolid(const float origin[3], const float direction[3], float max_distance, float& out_distance, float out_normal[3])
	{
		if (!roof) return RayLevel(origin, direction, max_distance, out_distance, out_normal);
		out_distance = max_distance * 0.5f;
		out_normal[0] = 0.f; out_normal[1] = 1.f; out_normal[2] = 0.f;
		return true;
	}
};

std::string FakeDemoScript();

class CFakeModel : public IEditorModel {
public:
	CFakeModel() { Init(); Load(FakeDemoScript()); }
	explicit CFakeModel(const std::string& file_bytes) { Init(); Load(file_bytes); }

	// Replaces the document (no undo step), forgets the history, simulates. FALSE when the bytes are
	// not an accepted script; the document is then read-only.
	bool Load(const std::string& file_bytes)
	{
		const bool ok = ParseScript(file_bytes, "bar_route_a", m_doc);
		m_history.Clear();
		m_saved_text = file_bytes;
		++m_doc_revision;
		if (m_group_depth > 0) {   // a group open across the load cancels back to the loaded text
			m_group_doc = m_doc; m_group_revision = m_doc_revision;
			for (int i = 0; i < m_group_depth; ++i) m_history.BeginGroup();
		}
		FakeModelSimulate();
		return ok;
	}
	const std::string& SavedText() const { return m_saved_text; }
	int CloseRequest() const { return m_close; }          // -1 until Close
	// The session's timing (see the top of this file); FrameTick runs one frame of it.
	enum { kFakeLiveFrames = 30, kFakeVerifyFrames = 20, kFakeCheckpointTicks = 50 };
	void SetSessionTiming(bool on) { m_timing = on; }
	bool verify_on_save;                  // a save is verified (SaveVerifying) in the session's timing
	bool verified_save;                   // the last save's verification ended with its verdict stored
	void FrameTick()
	{
		// The session's cut: the cut of the last frame is gone (its ticks ran), the text of an edit of the
		// last frame cuts the path for this one.
		if (m_cut >= 0) { m_cut = -1; ++m_path_revision; }
		if (m_cut_next >= 0) { m_cut = m_cut_next; m_cut_from = m_cut - m_cut % kFakeCheckpointTicks; m_cut_next = -1; ++m_path_revision; }
		if (!m_timing) return;
		if (m_seek_pending) { m_seek_pending = false; SeekNow(m_seek_tick); }
		// The session applies a pause before a play, and a pause does not withdraw a play asked in the same frame.
		if (m_pause_pending) { m_pause_pending = false; m_playing = false; }
		if (m_play_pending) { m_play_pending = false; if (m_playhead + 1 < m_path.Size()) { m_playing = true; m_speed = m_play_speed; } }
		if (m_live_stop) { m_live_stop = false; m_live_frames = 0; m_verify_frames = 0; m_playhead = m_live_return; }
		if (m_live_frames > 0 && --m_live_frames == 0)
		{
			EndLive(); m_playhead = m_live_return;
			if (m_verify_frames > 0) { m_verify_frames = 0; verified_save = true; PushToast("Saved and verified", 1); }
		}
	}
	bool Interactive() const { return m_interactive; }
	void PushToast(const std::string& text, int kind) { m_toasts.push_back(std::make_pair(text, kind)); }
	mutable size_t samples_read;          // Sample and LiveSample calls, for tests of what a panel reads per frame
	std::vector<SEdit> applied;           // every edit given to Apply, refused ones too, for tests of what a panel sends
	void SetReadOnly(const std::string& reason) { m_doc.read_only = true; m_doc.read_only_reason = reason; ++m_doc_revision; }
	// Off by default. On: the mover starts at start_pos, and every sample from tick 1 on (sample 0 is
	// the start state, which the frozen world does not test) whose position lies in a shape of
	// LevelChanger(0) has kNoticeLevelChanger, as the frozen world notices a changer. Set both, then
	// Load the script again.
	bool changer_notices; float start_pos[3];
	// Notices the fake's frozen world raises (empty by default): each pair is a tick and the notice bits
	// its sample gets (kNotice* of core/TasEdPath.h). The status then says, as the session's does, from
	// which tick the path is unvouched (the first sample with an unvouching bit) and why
	// (unvouched_reason, NoticeReason). Set them, then Load the script again.
	std::vector<std::pair<unsigned, unsigned> > notice_at;
	// The strafebot never steers (FALSE by default): the samples of a strafed jump get no bot flag, as
	// when no movement key is held on the jump tick. Set it, then Load the script again.
	bool bot_never_steers;
	// The bits of the held keys a sample's mstate_wishful keeps (all by default): 0 records no key held
	// at all, as when the movement keys are released. Set it, then Load the script again.
	unsigned wishful_mask;
	// A live run that met a level changer, set by hand: LiveChangerTick and the status's live_changer_tick
	// both answer it, as the session's two answer its one tick (-1 by default: both answer EndLive's tick).
	int live_changer_tick;
	std::vector<SBotJumpView> bot_jumps;        // what BotJumpCount and BotJump answer (none by default)
	std::vector<SThrowView> throws;             // what ThrowCount and ThrowAt answer (none by default)
	bool info_tail_covered;                     // what Info reports as tail_covered (TRUE by default)
	// The level changers LevelChangerCount and LevelChanger answer when not empty (empty by default: one
	// changer to l06_rostok, a single box 6 x 4 x 1 m at 30, 1, 70).
	std::vector<SLevelChangerView> changer_views;

	// The synthetic path of the current document (see the top of this file).
	void FakeModelSimulate()
	{
		const int steps = info_lockstep > 1 ? info_lockstep : 1;          // physics steps of a tick
		const float dt = 0.01f * (float)steps, kMaxSpeed = 6.5f, kAccel = 20.f, kGravity = 9.81f, kJumpSpeed = 0.45f * 9.81f;
		const float kPi = 3.14159265f, kDeg = kPi / 180.f;
		const size_t kTail = 200, kStall = 2000, kLimit = 180000;
		const std::vector<SItem>& items = m_doc.items;
		m_path.Clear();
		m_token_tick.assign(items.size(), -1);
		m_status = SStatusView();
		m_status.unvouched_from = UINT_MAX;
		m_status.verify = eVerifyNever; m_status.verify_tick = UINT_MAX;

		float pos[3] = { 0.f, 0.f, 0.f }, vel[3] = { 0.f, 0.f, 0.f }, prev[3] = { 0.f, 0.f, 0.f };
		if (changer_notices) for (int k = 0; k < 3; ++k) pos[k] = start_pos[k];
		SLevelChangerView changer;
		if (changer_notices && LevelChangerCount()) LevelChanger(0, changer);
		float yaw = 0.f, pitch = 0.f;
		bool airborne = false, jump_pulse = false;
		unsigned holds = 0;
		int strafebot = m_ambient_strafebot >= 0 ? (m_ambient_strafebot & 1) : 0, side = m_ambient_strafebot >= 0 ? m_ambient_strafebot >> 1 : 0;   // the ambient state, as the game's console has it
		size_t pc = 0, wait_began = 0, finished = 0;
		bool waiting = false, done = false;
		EHorizon horizon = eHorizonEnd;
		std::string reason;
		for (size_t t = 0; t < kLimit; ++t) {
			// dispatch
			const size_t cell_begin = pc;
			int wait_kind = 0;
			while (pc < items.size()) {
				const SItem& item = items[pc];
				const tasg::STokenInfo& info = item.info;
				if (item.kind == eItemWait) {
					if (!waiting) { waiting = true; wait_began = t; }
					bool resolved = false;
					const float elapsed = (float)(t - wait_began);
					switch (info.opcode) {
					case tasg::opWaitPH: resolved = elapsed * (float)steps >= ceilf(info.value); break;
					case tasg::opWaitMS: resolved = elapsed * 10.f * (float)steps >= info.value; break;
					case tasg::opWaitAirborne: resolved = airborne; break;
					case tasg::opWaitGround: resolved = !airborne; break;
					case tasg::opWaitZone: {
						tasg::SVec3 a = { prev[0], prev[1], prev[2] }, b = { pos[0], pos[1], pos[2] };
						resolved = tasg::ZoneSegmentIntersects(info.zone, a, b);
						break;
					}
					default: resolved = true; break;
					}
					if (t <= wait_began) resolved = false;          // the replayer tests a wait from the tick after it began: a wait costs a tick at the least
					if (!resolved) { wait_kind = info.opcode; break; }
					waiting = false;
					m_token_tick[pc] = (int)t;
					++pc;
					continue;
				}
				m_token_tick[pc] = (int)t;
				if (item.kind == eItemHold) {
					const unsigned bit = 1u << (info.opcode - 1);
					holds = info.hold_on ? (holds | bit) : (holds & ~bit);
				} else if (item.kind == eItemPulse && info.opcode == tasg::opTriggerJump) {
					jump_pulse = true;
				} else if (item.kind == eItemFunction && info.opcode == tasg::opYawAbsolute) {
					yaw = info.value * kDeg;
				} else if (item.kind == eItemFunction && info.opcode == tasg::opPitchAbsolute) {
					pitch = info.value * kDeg;
				} else if (item.kind == eItemConsole) {
					int which = 0, value = 0;
					if (StrafebotToken(item, which, value) && value >= 0) {
						if (which == 0) strafebot = value;
						else side = value;
					}
				}
				++pc;
			}

			// record
			SSample s;
			memset(&s, 0, sizeof(s));
			s.tick = t; s.steps = t * steps; s.time_ms = (unsigned)(t * 10 * steps);
			for (int k = 0; k < 3; ++k) { s.pos[k] = pos[k]; s.vel[k] = vel[k]; s.body[k] = pos[k]; }
			s.yaw = yaw; s.pitch = pitch;
			s.mstate_wishful = holds & wishful_mask;
			s.mstate = (holds & 0xFu) | (airborne ? 0x100u : 0u);
			s.airborne = airborne ? 1 : 0;
			s.health = 1.f; s.power = 1.f;
			s.flags = airborne && strafebot == 1 && !bot_never_steers ? 1u : 0u;
			s.cell_begin = (unsigned)cell_begin; s.cell_end = (unsigned)pc; s.wait_kind = wait_kind;
			if (changer_notices && t >= 1 && LevelChangerCount()) {
				bool any = false;
				for (size_t n = 0; n < changer.shapes.size(); ++n) {
					const SLevelChangerShape& sh = changer.shapes[n];
					bool inside = true;
					if (sh.sphere) {
						float d2 = 0.f;
						for (int k = 0; k < 3; ++k) d2 += (pos[k] - sh.center[k]) * (pos[k] - sh.center[k]);
						inside = d2 <= sh.radius * sh.radius;
					} else {
						const float* axes[3] = { sh.axis_x, sh.axis_y, sh.axis_z };
						for (int a = 0; a < 3; ++a) {
							float along = 0.f, length2 = 0.f;
							for (int k = 0; k < 3; ++k) { along += (pos[k] - sh.center[k]) * axes[a][k]; length2 += axes[a][k] * axes[a][k]; }
							if (fabsf(along) > length2) inside = false;
						}
					}
					if (inside) any = true;
				}
				if (any) s.notices |= kNoticeLevelChanger;
			}
			for (size_t k = 0; k < notice_at.size(); ++k) if (notice_at[k].first == t) s.notices |= notice_at[k].second;
			if ((s.notices & kNoticesUnvouching) && m_status.unvouched_from == UINT_MAX) {
				m_status.unvouched_from = (unsigned)t;
				m_status.unvouched_reason = NoticeReasonItem(s.notices, (unsigned)t, 0, s.item);
			}
			m_path.Push(s);

			// horizon
			if (pc >= items.size()) {
				if (!done) { done = true; finished = t; }
				if (t - finished >= kTail) { horizon = eHorizonEnd; break; }
			} else if (waiting && t - wait_began >= kStall) {
				horizon = eHorizonStall;
				reason = "wait '" + CanonicalToken(items[pc].info.text) + "' did not resolve";
				break;
			}
			if (t + 1 == kLimit) horizon = eHorizonLimit;

			// move
			for (int k = 0; k < 3; ++k) prev[k] = pos[k];
			const float f = (holds & (1u << (tasg::opHoldForward - 1)) ? 1.f : 0.f) - (holds & (1u << (tasg::opHoldBack - 1)) ? 1.f : 0.f);
			const float r = (holds & (1u << (tasg::opHoldMoveRight - 1)) ? 1.f : 0.f) - (holds & (1u << (tasg::opHoldMoveLeft - 1)) ? 1.f : 0.f);
			float wish[2] = { f * sinf(yaw) + r * cosf(yaw), f * cosf(yaw) - r * sinf(yaw) };
			const float wish_length = sqrtf(wish[0] * wish[0] + wish[1] * wish[1]);
			if (wish_length > 0.f) { wish[0] /= wish_length; wish[1] /= wish_length; }
			if (!airborne) {
				float dv[2] = { wish[0] * kMaxSpeed - vel[0], wish[1] * kMaxSpeed - vel[2] };
				const float dv_length = sqrtf(dv[0] * dv[0] + dv[1] * dv[1]);
				const float step = kAccel * dt;
				if (dv_length > step) { dv[0] *= step / dv_length; dv[1] *= step / dv_length; }
				vel[0] += dv[0]; vel[2] += dv[1];
				if ((holds & (1u << (tasg::opHoldJump - 1))) || jump_pulse) { vel[1] = kJumpSpeed; airborne = true; }
			} else {
				vel[1] -= kGravity * dt;
				if (strafebot == 1) {
					const float speed = sqrtf(vel[0] * vel[0] + vel[2] * vel[2]);
					if (speed > 0.f) {
						const float turn = (side == 1 ? -12.f : 12.f) * kDeg * dt;
						const float heading = atan2f(vel[0], vel[2]) + turn;
						const float faster = speed + 6.f * dt;
						vel[0] = faster * sinf(heading); vel[2] = faster * cosf(heading);
					}
				}
			}
			jump_pulse = false;
			for (int k = 0; k < 3; ++k) pos[k] += vel[k] * dt;
			if (airborne && pos[1] <= 0.f && vel[1] < 0.f) { pos[1] = 0.f; vel[1] = 0.f; airborne = false; }
		}

		m_status.status = horizon == eHorizonEnd ? eStatusPredicted : eStatusPredictedTo;
		m_status.horizon = horizon;
		m_status.tick = m_path.Size() ? (unsigned)(m_path.Size() - 1) : 0;
		m_status.reason = reason;
		m_finish = done ? (int)finished : -1;
		m_status.simulated_percent = 100;
		m_status.verify_reason.clear();
		if (m_playhead >= m_path.Size()) m_playhead = m_path.Size() ? (unsigned)(m_path.Size() - 1) : 0;
		++m_path_revision;
	}

	// IEditorModel
	virtual const SDocument& Document() const { return m_doc; }
	virtual unsigned DocumentRevision() const { return m_doc_revision; }
	virtual bool Apply(const SEdit& edit, std::string* out_error = 0)
	{
		applied.push_back(edit);
		if (m_doc.read_only) { if (out_error) *out_error = "the script is read-only"; return false; }
		const SDocument before = m_doc;
		if (!ApplyEdit(m_doc, edit, out_error)) return false;
		m_history.Record(before);
		if (cut_after_edit) {
			// The changed tick: where the last wait before the first item that differs resolved.
			size_t i = 0;
			while (i < before.items.size() && i < m_doc.items.size() && before.items[i].info.text == m_doc.items[i].info.text) ++i;
			int cut = 0;
			for (size_t k = i; k-- > 0; )
				if (before.items[k].kind == eItemWait) { cut = k < m_token_tick.size() ? m_token_tick[k] : -1; break; }
			if (cut >= 0 && (m_cut_next < 0 || cut < m_cut_next)) m_cut_next = cut;
		}
		Changed();
		return true;
	}
	bool cut_after_edit;                  // the session's cut (see the top of this file)
	// The tick length in physics steps (see the top of this file): Info reports it, and the path is
	// simulated again with it.
	void SetTickLength(int steps) { info_lockstep = steps < 1 ? 1 : steps; FakeModelSimulate(); }
	virtual bool LiveRunning() const { return m_live_frames > 0; }
	virtual void BeginEditGroup()
	{
		if (m_group_depth++ == 0) { m_group_doc = m_doc; m_group_revision = m_doc_revision; }
		m_history.BeginGroup();
	}
	virtual void EndEditGroup() { if (m_group_depth > 0) --m_group_depth; m_history.EndGroup(); }
	// The cancelled changes enter neither the undo nor the redo history (CHistory::CancelGroup, as in
	// the game's model): the document is again what it was at the group's BeginEditGroup.
	virtual void CancelGroup()
	{
		if (m_group_depth == 0) return;
		m_group_depth = 0;
		m_history.CancelGroup();
		m_doc = m_group_doc;
		if (m_doc_revision != m_group_revision) Changed();
	}
	virtual bool Undo() { if (!m_history.Undo(m_doc)) return false; Changed(); return true; }
	virtual bool Redo() { if (!m_history.Redo(m_doc)) return false; Changed(); return true; }
	virtual bool CanUndo() const { return m_history.CanUndo(); }
	virtual bool CanRedo() const { return m_history.CanRedo(); }
	virtual bool Dirty() const { return WriteScript(m_doc) != m_saved_text; }
	virtual bool Save(std::string* out_error = 0)
	{
		if (m_doc.read_only) { if (out_error) *out_error = "the script is read-only"; return false; }
		m_saved_text = WriteScript(m_doc);
		PushToast("Saved", 0);
		verified_save = false;
		if (m_timing && verify_on_save && !LiveRunning()) { StartLive(); m_verify_frames = kFakeLiveFrames; }
		return true;
	}
	virtual size_t SampleCount() const { return m_cut >= 0 && (size_t)m_cut < m_path.Size() ? (size_t)m_cut : m_path.Size(); }
	virtual const SSample& Sample(size_t tick) const { ++samples_read; return m_path.At(tick); }
	virtual size_t SimulatedTo() const { const size_t n = m_cut >= 0 ? (size_t)m_cut_from : SampleCount(); return n < simulated_to ? n : simulated_to; }
	size_t simulated_to;                  // the part of the path that belongs to the current text (a re-simulation under way); all of it by default
	virtual size_t LiveSampleCount() const { return m_live.Size(); }
	virtual const SSample& LiveSample(size_t tick) const { ++samples_read; return m_live.At(tick); }
	virtual unsigned PathRevision() const { return m_path_revision; }
	virtual void Status(SStatusView& out) const { out = m_status; if (live_changer_tick >= 0) out.live_changer_tick = live_changer_tick; if (m_cut >= 0) out.status = eStatusSimulating; }
	virtual void Info(SInfoView& out) const
	{
		out.script_key = "bar_route_a";
		out.level_name = m_doc.header.level_name;
		out.save_name = m_doc.header.save_name;
		const std::string& type = m_doc.header.script_type;
		out.script_type = type == "level" ? tasg::eScriptLevel : type == "default" ? tasg::eScriptDefault : type == "extended" ? tasg::eScriptExtended : tasg::eScriptInvalid;
		out.early_start = info_early_start;
		out.lockstep = info_lockstep;
		out.tick_seconds = 0.01f * (float)info_lockstep;
		out.read_only = m_doc.read_only;
		out.warnings = info_warnings;
		out.tail_covered = info_tail_covered;
	}
	virtual int TokenTick(int item) const
	{
		const int t = item >= 0 && item < (int)m_token_tick.size() ? m_token_tick[item] : -1;
		return m_cut >= 0 && t >= m_cut_from ? -1 : t;
	}
	virtual unsigned Playhead() const { return m_seek_pending ? m_seek_tick : m_playhead; }
	virtual bool Playing() const { return m_playing; }
	virtual float PlaySpeed() const { return m_speed; }
	virtual void Seek(unsigned tick)
	{
		if (LiveRunning()) return;
		if (m_timing) { m_seek_pending = true; m_seek_tick = tick; m_playing = false; return; }
		SeekNow(tick);
	}
	virtual void Step(int ticks) { if (LiveRunning()) return; const long long t = (long long)Playhead() + ticks; Seek(t < 0 ? 0u : (unsigned)t); }
	virtual void Play(float speed)
	{
		if (LiveRunning()) return;
		if (m_timing) { m_play_pending = true; m_play_speed = speed; return; }
		m_playing = true; m_speed = speed;
	}
	virtual void SetPlaySpeed(float speed) { if (!LiveRunning()) { m_speed = speed; if (m_play_pending) m_play_speed = speed; } }
	virtual void Pause()
	{
		if (m_timing && !LiveRunning()) { m_pause_pending = true; return; }
		m_playing = false;
		if (LiveRunning()) m_live_stop = true;      // the run ends at the next frame, stopped by request (it proves nothing)
	}
	void AdvancePlay(unsigned ticks) { if (m_playing && m_path.Size()) { m_playhead += ticks; if (m_playhead >= m_path.Size()) { m_playhead = (unsigned)(m_path.Size() - 1); m_playing = false; } } }     // play moves on (the fake model does not run by itself)
	virtual void LiveRun(int pace)
	{
		(void)pace;
		if (LiveRunning()) return;
		if (m_timing) { StartLive(); return; }
		EndLive();
	}
	virtual void Verify()
	{
		if (LiveRunning()) return;
		if (m_timing) { StartLive(); return; }
		EndLive(); PushToast("Path verified", 1);
	}
	virtual void ResetByReload() { if (LiveRunning()) return; m_playhead = 0; m_playing = false; }
	virtual bool ActorAtPlayhead() const { return true; }
	virtual bool SaveVerifying() const { return m_verify_frames > 0; }
	virtual void SetInteractive(bool on) { m_interactive = on; }
	virtual void SetWorkEnd(unsigned tick) { m_work_end = tick; }
	virtual unsigned WorkEnd() const { return m_work_end; }
	virtual size_t LevelChangerCount() const { return changer_views.empty() ? 1 : changer_views.size(); }
	virtual void LevelChanger(size_t index, SLevelChangerView& out) const
	{
		if (!changer_views.empty()) { out = index < changer_views.size() ? changer_views[index] : SLevelChangerView(); return; }
		out.name = "level_changer_to_rostok"; out.destination = "l06_rostok";
		const float c[3] = { 30.f, 1.f, 70.f }, x[3] = { 3.f, 0.f, 0.f }, y[3] = { 0.f, 2.f, 0.f }, z[3] = { 0.f, 0.f, 0.5f };
		SLevelChangerShape sh;
		sh.sphere = false; sh.radius = 0.f;
		for (int k = 0; k < 3; ++k) { sh.center[k] = c[k]; sh.axis_x[k] = x[k]; sh.axis_y[k] = y[k]; sh.axis_z[k] = z[k]; }
		out.shapes.assign(1, sh);
	}
	virtual bool TakeToast(std::string& out_text, int& out_kind)
	{
		if (m_toasts.empty()) return false;
		out_text = m_toasts.front().first; out_kind = m_toasts.front().second;
		m_toasts.pop_front();
		return true;
	}
	virtual void Close(int how) { m_close = how; }
	virtual int AmbientStrafebot() const { return m_ambient_strafebot; }
	// The comparison: the projects are this one and "bar_route_b" (same start) and "bar_route_c"
	// (another start). Loading one makes a second synthetic path from the current one, compare_factor
	// times as fast (5 % faster, as in the statistics tests): its sample j is the current path at
	// time j * compare_factor, positions interpolated, velocities scaled. Fixed until the next load.
	virtual bool CompareLoad(const char* script_key, std::string* out_error)
	{
		const std::string key = script_key ? script_key : "";
		if (key != "bar_route_b" && key != "bar_route_c") { CompareClear(); if (out_error) *out_error = "'" + key + "' has no cached path"; return false; }
		m_compare.Clear();
		const size_t n = m_path.Size();
		for (size_t j = 0; n && (float)j * compare_factor <= (float)(n - 1); ++j) {
			const float t = (float)j * compare_factor;
			size_t i0 = (size_t)t; if (i0 >= n) i0 = n - 1;
			const size_t i1 = i0 + 1 < n ? i0 + 1 : i0;
			const float u = t - (float)i0;
			SSample s = m_path.At(i0);
			const SSample& q = m_path.At(i1);
			for (int k = 0; k < 3; ++k) { s.pos[k] = s.pos[k] + (q.pos[k] - s.pos[k]) * u; s.body[k] = s.pos[k]; s.vel[k] *= compare_factor; }
			s.tick = j; s.steps = j; s.time_ms = (unsigned)(j * 10);
			m_compare.Push(s);
		}
		m_compare_name = key;
		m_compare_hash = key == "bar_route_c" ? 0xC0FFEE02u : StartHash();
		// Its finish is the current one's at the same time, as a cache stores it.
		const int finish = FinishTick();
		m_compare_finish = -1;
		if (finish >= 0 && m_compare.Size()) {
			m_compare_finish = (int)floorf((float)finish / compare_factor + 0.5f);
			if (m_compare_finish >= (int)m_compare.Size()) m_compare_finish = (int)m_compare.Size() - 1;
		}
		return true;
	}
	virtual void CompareClear() { m_compare.Clear(); m_compare_name.clear(); m_compare_hash = 0; m_compare_finish = -1; }
	virtual int CompareFinishTick() const { return m_compare_finish; }
	virtual size_t CompareSampleCount() const { return m_compare.Size(); }
	virtual const SSample& CompareSample(size_t tick) const { return m_compare.At(tick); }
	virtual const char* CompareName() const { return m_compare_name.c_str(); }
	virtual unsigned StartHash() const { return 0x5EED0001u; }
	virtual unsigned CompareStartHash() const { return m_compare_hash; }
	virtual size_t ProjectCount() const { return 3; }
	virtual const char* ProjectKey(size_t index) const { static const char* const keys[3] = { "bar_route_a", "bar_route_b", "bar_route_c" }; return index < 3 ? keys[index] : ""; }
	float compare_factor;                  // how much faster the compared path is (1.05; below 1 slower)
	void SetAmbientStrafebot(int value) { m_ambient_strafebot = value; FakeModelSimulate(); }    // default 1: on, side auto, as the user's game has it; the path is simulated again with it
	// The settings of the session model (TasEdSessionModel.cpp), kept here: grid step 0.5 m, angle step
	// 5 degrees, verify on save on, verify pace real time.
	virtual int SettingCount() const { return 4; }
	virtual void SettingGet(int index, SSettingView& out) const
	{
		static const char* const ids[4] = { "grid_step", "angle_step", "verify_on_save", "verify_pace" };
		static const char* const labels[4] = { "Grid step", "Angle step", "Verify on save", "Verify pace" };
		static const char* const choices[4][4] = { { "0.1 m", "0.25 m", "0.5 m", "1 m" }, { "1\xC2\xB0", "5\xC2\xB0", "15\xC2\xB0", 0 }, { "on", "off", 0, 0 }, { "real time", "fast", 0, 0 } };
		out.id.clear(); out.label.clear(); out.choices.clear(); out.current = -1;
		if (index < 0 || index >= 4) return;
		out.id = ids[index]; out.label = labels[index];
		for (int k = 0; k < 4 && choices[index][k]; ++k) out.choices.push_back(choices[index][k]);
		out.current = setting_choice[index];
	}
	virtual void SettingSet(int index, int choice)
	{
		SSettingView v; SettingGet(index, v);
		if (choice >= 0 && choice < (int)v.choices.size()) setting_choice[index] = choice;
	}
	virtual int FinishTick() const { return m_finish; }      // the tick on which the synthetic program finished, -1 at a horizon before
	// Past the horizon: the fake records the request and the mode; a test sets epoch_tick to what an advance would leave.
	virtual void Advance(int node, unsigned tick) { if (!LiveRunning()) { advance_node = node; advance_tick = tick; ++advances; } }
	virtual unsigned WorldEpochTick() const { return epoch_tick; }
	virtual void SetLivePrediction(bool on) { live_prediction = on; }
	virtual bool LivePrediction() const { return live_prediction; }
	int advance_node; unsigned advance_tick; int advances;   // the last Advance and how many there were
	unsigned epoch_tick;                        // what WorldEpochTick answers (0 by default)
	bool live_prediction;                       // the prediction mode (frozen by default)
	bool outside_changed = false;                           // OutsideChanged: a test sets it (the menu's "Save over the outside change")
	virtual bool OutsideChanged() const { return outside_changed; }
	int save_overs = 0;                                     // SaveOver calls; the save over a change outside saves as Save does and ends the state
	virtual bool SaveOver(std::string* out_error = 0) { ++save_overs; if (!Save(out_error)) return false; outside_changed = false; return true; }
	virtual int LiveChangerTick() const { return live_changer_tick >= 0 ? live_changer_tick : m_status.live_changer_tick; }
	virtual size_t BotJumpCount() const { return bot_jumps.size(); }
	virtual bool BotJump(size_t index, SBotJumpView& out) const { if (index >= bot_jumps.size()) return false; out = bot_jumps[index]; return true; }
	virtual size_t ThrowCount() const { return throws.size(); }
	virtual bool ThrowAt(size_t i, SThrowView& out) const { if (i >= throws.size()) return false; out = throws[i]; return true; }
	// As the session's: the document changes without an undo step and without a new run.
	virtual bool ChangeQuietly(const SEdit& edit, std::string* out_error = 0) { if (!ApplyEdit(m_doc, edit, out_error)) return false; ++m_doc_revision; return true; }
	// A quiet change that is a step of its own (a camera bookmark): the document before it is recorded; no new run.
	virtual bool ChangeQuietlyAsStep(const SEdit& edit, std::string* out_error = 0)
	{
		const SDocument before = m_doc;
		if (!ApplyEdit(m_doc, edit, out_error)) return false;
		if (m_group_depth == 0 && WriteScript(m_doc) != WriteScript(before)) m_history.Record(before);
		++m_doc_revision;
		return true;
	}
	// The script text window's Save, as the session does it: the same bytes are no step; a read-only
	// document, an open group or bytes that are no editable script refuse; else one undo step.
	// script_text_calls counts the calls; script_text_refuse makes every call refuse.
	int script_text_calls; bool script_text_refuse;
	virtual bool ReplaceScriptText(const std::string& bytes, std::string* out_error = 0)
	{
		++script_text_calls;
		std::string error;
		if (script_text_refuse) error = "refused by the test";
		else if (m_doc.read_only) error = "the document is read-only: " + m_doc.read_only_reason;
		else if (m_group_depth > 0) error = "an edit is in progress";
		else if (bytes == WriteScript(m_doc)) return true;
		else {
			SDocument replaced;
			if (!ParseScript(bytes, "bar_route_a", replaced) || replaced.read_only) error = replaced.read_only_reason.empty() ? std::string("not a script") : replaced.read_only_reason;
			else { m_history.Record(m_doc); m_doc = replaced; Changed(); return true; }
		}
		if (out_error) *out_error = error;
		return false;
	}
	// The fake export folder "C:\fake\tas_exports\": its files by lower-cased file name with their text;
	// exports counts the files Export wrote.
	std::map<std::string, std::string> export_files; int exports;
	bool export_refuse;                         // TRUE: Export fails as if the file could not be written
	virtual bool ExportLookup(const std::string& name, SExportView& out) const
	{
		out = SExportView();
		out.folder = "C:\\fake\\tas_exports\\";
		if (!ExportFileName(name, out.file, out.error)) return false;
		out.path = out.folder + out.file;
		out.exists = export_files.count(lower_name(out.file)) != 0;
		return true;
	}
	virtual bool Export(const std::string& name, bool overwrite, std::string* out_error = 0)
	{
		SExportView view;
		if (!ExportLookup(name, view)) { if (out_error) *out_error = view.error; return false; }
		if (view.exists && !overwrite) { if (out_error) *out_error = view.file + " exists already in " + view.folder; return false; }
		if (export_refuse) { if (out_error) *out_error = "cannot write C:\\fake\\tas_exports\\x.tmp"; return false; }
		export_files[lower_name(view.file)] = ExportScriptText(Document(), !Dirty(), "");
		++exports;
		return true;
	}
	static std::string lower_name(std::string s) { for (size_t i = 0; i < s.size(); ++i) s[i] = (char)tolower((unsigned char)s[i]); return s; }
	// The marker zone file of the level (none by default): a test sets its text and its name.
	std::string marker_zones_text, marker_zones_path; bool marker_zones = false;
	virtual bool MarkerZonesText(std::string& out_text, std::string& out_path) const { out_text = marker_zones_text; out_path = marker_zones_path; return marker_zones; }
	int setting_choice[4];                      // the current choice of each setting
	std::vector<std::string> info_warnings;     // what Info reports as the model's warnings (none by default)
	int info_lockstep;                          // the tick length in steps Info reports (1 by default); the tick is 10 ms times it
	bool info_early_start;                      // the start mode Info reports (TRUE, the early start, by default)

private:
	void Init()
	{
		m_ambient_strafebot = 1;
		exports = 0; script_text_calls = 0; script_text_refuse = false;
		export_refuse = false;
		advance_node = -1; advance_tick = UINT_MAX; advances = 0; epoch_tick = 0; live_prediction = false;
		info_lockstep = 1;
		info_early_start = true;
		setting_choice[0] = 2; setting_choice[1] = 1; setting_choice[2] = 0; setting_choice[3] = 0;
		m_doc_revision = 0; m_path_revision = 0; m_playhead = 0; m_playing = false; m_speed = 1.f;
		m_work_end = UINT_MAX; m_interactive = false; m_close = -1; samples_read = 0;
		m_timing = false; m_seek_pending = false; m_seek_tick = 0; m_live_frames = 0; m_live_return = 0; m_verify_frames = 0; m_live_stop = false;
		m_play_pending = false; m_pause_pending = false; m_play_speed = 1.f;
		verify_on_save = false; verified_save = false; simulated_to = (size_t)-1;
		compare_factor = 1.05f; m_compare_hash = 0; m_compare_finish = -1;
		m_group_depth = 0; m_group_revision = 0; m_finish = -1;
		changer_notices = false; start_pos[0] = start_pos[1] = start_pos[2] = 0.f;
		cut_after_edit = false; m_cut = -1; m_cut_from = -1; m_cut_next = -1;
		bot_never_steers = false; wishful_mask = ~0u; live_changer_tick = -1; info_tail_covered = true;
	}
	void Changed()      // a text change: new revision, verification back to NOT VERIFIED (X3), new path
	{
		++m_doc_revision;
		if (m_timing) m_playing = false;          // the session's re-simulation stops play
		FakeModelSimulate();
	}
	void SeekNow(unsigned tick) { m_playhead = m_path.Size() == 0 ? 0 : tick >= m_path.Size() ? (unsigned)(m_path.Size() - 1) : tick; m_playing = false; }
	// A live run that ended, verified: it follows the predicted path without the frozen world's notice of a
	// level changer (the game's live samples carry none) and ends on the first tick the predicted path met
	// a changer, as the game's changer ends it; the status then names that tick (live_changer_tick, fix
	// round 1 of Task 20 of plan 2) in the reason the session gives.
	void EndLive()
	{
		m_live.Clear();
		int changer = -1;
		for (size_t i = 0; i < m_path.Size() && changer < 0; ++i)
		{
			SSample s = m_path.At(i);
			if (s.notices & kNoticeLevelChanger) changer = (int)i;
			s.notices &= ~kNoticeLevelChanger;
			m_live.Push(s);
		}
		m_status.verify = eVerifyVerified; m_status.verify_tick = UINT_MAX; m_status.live_changer_tick = changer;
		if (changer >= 0)
		{
			SLevelChangerView lc; LevelChanger(0, lc);
			char text[160]; snprintf(text, sizeof(text), "level changer '%s' at tick %d", lc.name.c_str(), changer);
			m_status.verify_tick = (unsigned)changer; m_status.verify_reason = text;
		}
	}
	void StartLive() { m_playing = false; m_play_pending = false; m_live_return = Playhead(); m_seek_pending = false; m_playhead = m_live_return; m_live_frames = kFakeLiveFrames; }

	SDocument m_doc;
	CHistory m_history;
	int m_group_depth; SDocument m_group_doc; unsigned m_group_revision;   // the open group and the document at its begin
	std::string m_saved_text;
	unsigned m_doc_revision, m_path_revision;
	CPath m_path, m_live;
	std::vector<int> m_token_tick;
	SStatusView m_status;
	int m_finish;
	unsigned m_playhead; bool m_playing; float m_speed;
	unsigned m_work_end; bool m_interactive; int m_close;
	bool m_timing, m_seek_pending; unsigned m_seek_tick;      // the session's timing: a seek that lands at the next FrameTick
	int m_live_frames; unsigned m_live_return; int m_verify_frames;   // a live run's frames left, the tick it returns to; a save's verification
	bool m_live_stop;                                         // Pause asked during a live run: it ends at the next frame
	bool m_play_pending, m_pause_pending; float m_play_speed;  // play and pause asked, applied at the next FrameTick (pause first)
	int m_ambient_strafebot;
	std::deque<std::pair<std::string, int> > m_toasts;
	CPath m_compare; std::string m_compare_name; unsigned m_compare_hash; int m_compare_finish;
	int m_cut, m_cut_next;                // the session's cut: of this frame, of the next (-1 none)
	int m_cut_from;                       // the checkpoint the cut of this frame restored: token ticks from it on read -1
};

namespace fake_detail {

// Every later preview and test starts from the demo: a step of its construction that fails stops
// the program with the reason.
inline void demo_require(bool ok, const char* what, const std::string& error = std::string())
{
	if (ok) return;
	printf("FakeDemoScript: %s %s\n", what, error.c_str());
	fflush(stdout);
	abort();
}

inline void demo_apply(CFakeModel& m, const SEdit& edit, const char* what)
{
	std::string error;
	demo_require(m.Apply(edit, &error), what, error);
}

// Sets the timer item so that it resolves on the given tick: its count from the tick the wait before it resolved.
inline void time_timer(CFakeModel& m, int item, int tick)
{
	demo_require(item >= 0 && item < (int)m.Document().items.size(), "time_timer: no such item");
	int before = 0;
	for (int i = item - 1; i >= 0; --i) {
		if (m.Document().items[i].kind == eItemWait) { before = m.TokenTick(i); break; }
	}
	demo_require(before >= 0 && tick - before > 0, "time_timer: the wait before is not reached in time");
	char text[32];
	snprintf(text, sizeof(text), "waitPH(%d)", tick - before);
	demo_apply(m, MakeEdit(eEditSetItem, item, 0, 0, 0.f, text), "time_timer:");
	demo_require(m.TokenTick(item) == tick, "time_timer: the timer does not resolve on its tick");
}

// Turns the timer item into a gate across the path where the actor is on the timer's tick: a box
// of 0.6 by 2 by 0.6 m whose near face is about there.
inline void timer_to_gate(CFakeModel& m, int item)
{
	demo_require(item >= 0 && item < (int)m.Document().items.size(), "timer_to_gate: no such item");
	const int t = m.TokenTick(item);
	demo_require(t >= 0 && (size_t)t < m.SampleCount(), "timer_to_gate: the timer is never reached");
	const SSample& s = m.Sample((size_t)t);
	const float speed = sqrtf(s.vel[0] * s.vel[0] + s.vel[2] * s.vel[2]);
	const float ahead = speed > 0.f ? 0.3f / speed : 0.f;
	char text[160];
	snprintf(text, sizeof(text), "zone(%.3f, %.3f, %.3f | 0.3, 1, 0.3, 0, 0)",
		s.pos[0] + s.vel[0] * ahead, s.pos[1] + 0.9f, s.pos[2] + s.vel[2] * ahead);
	demo_apply(m, MakeEdit(eEditSetItem, item, 0, 0, 0.f, text), "timer_to_gate:");
	demo_require(m.TokenTick(item) >= 0, "timer_to_gate: the gate is never crossed");
}

inline int item_of_line(const SDocument& doc, const char* token)
{
	for (size_t i = 0; i < doc.items.size(); ++i) {
		const SItem& it = doc.items[i];
		if (doc.lines[it.line].raw.substr(it.begin, it.end - it.begin) == token) return (int)i;
	}
	return -1;
}

}

// The demo of the mockup (Main.dc.html): a start that looks yaw -44 and runs forward with
// autosprint, a gate on tick 118, a jump 13 steps later, a gate on tick 402 that turns to yaw -35
// and adds D, two strafed jumps to the right (16 steps after the gate, and on tick 655) and a
// timer of 100 steps that releases W. The strafed jumps are made with the document's own edits
// (eEditInsertJump, eEditSetJumpStrafed), so the demo holds the tokens a real session writes. The
// gates are placed where the mover passes them, so the text depends on the mover.
inline std::string FakeDemoScript()
{
	static std::string s_text;
	if (!s_text.empty()) return s_text;
	using namespace fake_detail;
	const std::string base =
		"[script_stats]\r\n"
		"script_type = level\r\n"
		"level_name = l05_bar\r\n"
		"start_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\n"
		"save_name = tas_bar_route_a\r\n"
		"\r\n"
		"[script_event]\r\n"
		"tas_strafebot 0; yaw(-44); pitch(25); +autosprint; +forward\r\n"
		"waitPH(118)\r\n"
		"waitPH(13); +jump; airborne(); -jump; ground(); waitPH(4)\r\n"
		"waitPH(1); yaw(-35); +moveright\r\n"
		"waitPH(16)\r\n"
		"waitPH(2); +jump; airborne(); -jump; ground(); waitPH(4)\r\n"
		"waitPH(100); -forward\r\n";
	CFakeModel m(base);
	demo_require(!m.Document().read_only, "the base text is not accepted");
	std::vector<SNode> nodes;
	BuildNodes(m.Document(), nodes);
	const int timer16 = item_of_line(m.Document(), "waitPH(16)");
	int node16 = -1;
	for (size_t k = 0; k < nodes.size(); ++k) if (nodes[k].wait_item == timer16) node16 = (int)k;
	demo_require(timer16 >= 0 && node16 > 0, "no node waitPH(16)");
	demo_apply(m, MakeEdit(eEditInsertJump, node16, 1, 2, 4.f, "", 0), "insert the strafed jump:");
	std::vector<SJump> jumps;
	BuildNodes(m.Document(), nodes);
	FindJumps(m.Document(), nodes, jumps);
	demo_require(jumps.size() == 3 && jumps[1].node == node16 && jumps[1].strafed, "the inserted jump is not the second, strafed jump");
	demo_apply(m, MakeEdit(eEditSetJumpStrafed, jumps[2].node, 1, 2, 0.f, "", 0), "strafe the third jump:");
	timer_to_gate(m, item_of_line(m.Document(), "waitPH(118)"));
	const int gate3 = item_of_line(m.Document(), "waitPH(1)");
	time_timer(m, gate3, 402);
	timer_to_gate(m, gate3);
	time_timer(m, item_of_line(m.Document(), "waitPH(2)"), 655);
	s_text = WriteScript(m.Document());
	return s_text;
}

}
