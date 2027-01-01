#include "SrmTakeMachine.h"

#include <string.h>
#include <wchar.h>

namespace srmd {

CTakeMachine::CTakeMachine()
	: m_recording(false), m_off(false), m_quit(false), m_editor(false), m_tas_session(false), m_plugin(false), m_run(),
	  m_finish_seen(false), m_finish_unsaved(false)
{
}

// Every event refreshes what the running take holds of the run, so a reset in mode 0 loses nothing.
void CTakeMachine::Note(const STakeMachineFacts& f)
{
	if (f.timer_finished && !m_finish_seen) m_finish_unsaved = true;
	m_finish_seen = f.timer_finished;
	if (!f.timer_running && !f.timer_finished) return;
	m_run.has_run = true;
	if (f.timer_finished) m_run.finished = true;
	if (f.run_rta_us > m_run.rta_us) m_run.rta_us = f.run_rta_us;
}

void CTakeMachine::End(STakeDecision& d, uint8_t reason, const STakeSettings& s)
{
	d.actions |= TA_END;
	d.end_reason = reason;
	d.run = m_run;
	// After a full disk or an error the file may be incomplete, and moving it helps nobody.
	const bool sound = reason != TER_DISK && reason != TER_WRITE_ERROR;
	if (s.termination == 2 && sound && m_run.has_run && m_run.rta_us >= (uint64_t)s.autosave_min_s * 1000000u)
		d.actions |= TA_SAVE_ENDED;
	m_recording = false;
	m_run = STakeRun();
	m_finish_unsaved = false;
}

// False: no take, because of a plug-in.
bool CTakeMachine::Start(STakeDecision& d)
{
	if (m_plugin) {
		d.actions |= TA_RESTART_FIRST;
		return false;
	}
	d.actions |= TA_START;
	m_recording = true;
	m_finish_seen = true;	// a run that is finished already was finished in an earlier take or in none
	return true;
}

STakeDecision CTakeMachine::On(ETakeEvent e, const STakeSettings& s, const STakeMachineFacts& f)
{
	STakeDecision d = STakeDecision();
	if (m_recording) Note(f);
	switch (e)
	{
	case TE_PROCESS_START:
	case TE_EDITOR_CLOSED:
	case TE_TAS_SESSION_CLOSED:
		if ((e == TE_EDITOR_CLOSED && !m_editor) || (e == TE_TAS_SESSION_CLOSED && !m_tas_session)) break;
		if (e == TE_EDITOR_CLOSED) m_editor = false;
		if (e == TE_TAS_SESSION_CLOSED) m_tas_session = false;
		if (m_recording || m_off || m_quit || m_editor || m_tas_session || !s.autorecord) break;
		if (Start(d)) Note(f);
		break;

	case TE_RECORD_ON:
		// With a plug-in the answer is the same inside an editor.
		if (m_recording || m_quit || (!m_plugin && (m_editor || m_tas_session))) break;
		m_off = false;
		if (Start(d)) Note(f);
		break;

	case TE_RECORD_OFF:
		if (m_recording) End(d, TER_STOP, s);
		m_off = true;
		break;

	case TE_TIMER_START:
		if (m_recording) m_run.has_run = true;
		break;

	case TE_TIMER_RESET:
		// A reset in a take without a run does nothing: no empty takes from repeated resets.
		if (!m_recording || !m_run.has_run || s.termination == 0) break;
		End(d, TER_TIMER, s);
		// No Note: the facts still show the run that this reset throws away.
		if (s.autorecord) Start(d);
		break;

	case TE_QUIT:
		if (m_recording) End(d, TER_QUIT, s);
		m_quit = true;
		break;

	case TE_EDITOR_OPEN:
		if (m_recording) End(d, TER_EDITOR, s);
		m_editor = true;
		break;

	case TE_TAS_SESSION:
		if (m_recording) End(d, TER_TAS_SESSION, s);
		m_tas_session = true;
		break;

	case TE_DISK_LOW:
	case TE_WRITE_ERROR:
		// The writer thread reports these, so the take they are about may have ended meanwhile. They count all the same.
		if (m_off || m_quit) break;
		if (m_recording) End(d, (uint8_t)(e == TE_DISK_LOW ? TER_DISK : TER_WRITE_ERROR), s);
		m_off = true;
		d.actions |= TA_RECORDING_OFF;
		break;

	case TE_SIZE_LIMIT:
		// One recording in two files, so autorecord does not matter.
		if (!m_recording) break;
		End(d, TER_SIZE, s);
		Start(d);
		Note(f);
		break;

	case TE_SAVECURRENT:
		// A run just finished is what the player means, not an older attempt. Saved once, it makes room for the others.
		if (f.held_take_exists && !m_finish_unsaved) d.actions = TA_MOVE_HELD;
		else if (m_recording)
		{
			d.actions = TA_SNAPSHOT;
			d.end_reason = TER_SNAPSHOT;
			d.run = m_run;
			m_finish_unsaved = false;
		}
		else d.actions = f.old_file_exists ? TA_MOVE_OLD : TA_NOTHING_TO_SAVE;
		break;

	case TE_DISCARD:
		// While a take runs it is the current demo, so an old file must not be deleted in its place.
		if (f.held_take_exists && !m_finish_unsaved) d.actions = TA_DELETE_HELD;
		else d.actions = f.old_file_exists && !m_recording ? TA_DELETE_OLD : TA_NOTHING_TO_SAVE;
		break;

	case TE_PLUGIN:
		// It is loaded inside the editor, where no take runs; one that does ends as for the editor.
		if (m_recording) End(d, TER_EDITOR, s);
		m_plugin = true;
		break;
	}
	return d;
}

// ---------------------------------------------------------------------------------------------

EOwnerChange OwnerChange(const char* from, const char* to, ETakeEvent& e)
{
	static const char kBrowser[] = "srm_demos_browser", kEditor[] = "srm_demos_editor";
	if (from == to || (from && to && !strcmp(from, to))) return OC_QUIET;
	const bool from_browser = from && !strcmp(from, kBrowser);
	if (to) {
		const bool editor = !strcmp(to, kEditor);
		if (from && !(from_browser && editor)) return OC_REFUSED;
		if (!strcmp(to, kBrowser)) return OC_QUIET;
		e = editor ? TE_EDITOR_OPEN : TE_TAS_SESSION;
		return OC_EVENT;
	}
	if (from_browser) return OC_QUIET;
	e = !strcmp(from, kEditor) ? TE_EDITOR_CLOSED : TE_TAS_SESSION_CLOSED;
	return OC_EVENT;
}

// ---------------------------------------------------------------------------------------------
// Retention
// ---------------------------------------------------------------------------------------------

static bool Older(const SHeldFile& a, const SHeldFile& b)
{
	return a.mtime != b.mtime ? a.mtime < b.mtime : wcscmp(a.path, b.path) < 0;
}

void Retention(const SHeldFile* files, int count, int keep_short, uint64_t max_bytes, uint32_t min_s, bool* remove)
{
	// With min_s 0 every run counts, but a take without a run still does not.
	const auto valuable = [=](int i) { return files[i].run_finished || (files[i].run_s > 0 && files[i].run_s >= min_s); };

	for (int i = 0; i < count; ++i)
	{
		int newer = 0;
		for (int k = 0; k < count; ++k)
			if (k != i && !valuable(k) && Older(files[i], files[k])) ++newer;
		remove[i] = !files[i].is_current && !valuable(i) && newer >= keep_short;
	}

	for (;;)
	{
		uint64_t total = 0;
		int victim = -1;
		for (int i = 0; i < count; ++i)
		{
			if (remove[i]) continue;
			total = total + files[i].bytes < total ? UINT64_MAX : total + files[i].bytes;
			if (files[i].is_current) continue;
			if (victim < 0 || (valuable(i) != valuable(victim) ? valuable(victim) : Older(files[i], files[victim]))) victim = i;
		}
		if (total <= max_bytes || victim < 0) return;
		remove[victim] = true;
	}
}

}
