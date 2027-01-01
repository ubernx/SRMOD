// The import job (SrmEdImportJob.h): the worker, its rows and its log. Part of SrmGameUnitEd.cpp.

#include "SrmEdImportJob.h"
#include "../play/SrmSession.h"
#include "../play/SrmPlayRender.h"
#include "../../../XR_IOConsole.h"
#include "../../../srm_demo/SRMDemoVerify.h"
#include <process.h>

// xrCore marks the C string and memory functions: the worker must not touch the engine's allocator, so its rows live on
// the C heap.
#pragma warning(push)
#pragma warning(disable : 4995)

// The engine asks for the Windows 2000 interface; the background mode came with Vista and is ignored before it.
#ifndef THREAD_MODE_BACKGROUND_BEGIN
#	define THREAD_MODE_BACKGROUND_BEGIN	0x00010000
#	define THREAD_MODE_BACKGROUND_END	0x00020000
#endif

namespace srmd { namespace ed {

namespace import_job_detail {

const char* const	c_log		= "[srm_editor]";		// the browser's
const char* const	c_own		= "these are this game's demos; use Save";

enum { eOpList = 1, eOpImport = 2 };
enum { eRowAll = -1, eRowSelected = -2 };

// HEAD and the end of the file only (Open and Info), never the whole file: the facts of the list, as the browser's rows
// have them (read_head). The time line is read later, by FactsRead, for the row that is looked at and for a copy that is
// named after its level.
bool read_info(const wchar_t* path, SFacts& facts)
{
	ZeroMemory(&facts, sizeof(facts));
	ISrmDemoReader* reader = SRMDemoReaderCreate();
	facts.open = reader->Open(path);
	if (FactsReadable(facts.open))
		FactsSummary(*reader, facts);
	reader->Release();
	return FactsReadable(facts.open);
}

// FnImpRead of the import: the reader of the exe, HEAD and the end of the file (no level).
bool read_take(void*, const wchar_t* path, SImpTake& out)
{
	SFacts facts;
	const bool good = read_info(path, facts);
	FactsTake(facts, out);
	return good;
}

void narrow(const wchar_t* text, char* out, int cap)
{
	if (!WideCharToMultiByte(CP_ACP, 0, text, -1, out, cap, NULL, NULL))
		strcpy_s(out, cap, "?");
}

bool full_folder(LPCSTR folder, wchar_t (&out)[kImpPath])
{
	string_path path;
	wchar_t wide[kImpPath];
	FS.update_path(path, "$app_data_root$", folder);
	if (!MultiByteToWideChar(CP_ACP, 0, path, -1, wide, kImpPath) || !GetFullPathNameW(wide, kImpPath, out, NULL))
		return false;
	size_t n = wcslen(out);
	while (n > 3 && (out[n - 1] == L'\\' || out[n - 1] == L'/'))
		out[--n] = 0;
	return true;
}

int newer_first(const void* a, const void* b)
{
	const SImportRow& x = *(const SImportRow*)a;
	const SImportRow& y = *(const SImportRow*)b;
	const int order = strcmp(y.date, x.date);
	return order ? order : _stricmp(x.name, y.name);
}

class CImportJob : public pureFrame, public pureAppEnd
{
public:
	// No destructor: the job is never stopped from a static destructor (under the loader lock); pureAppEnd stops it.
	bool			Start			(int ops, const SImpSource* source, int row, u32 list, EImportBy by, string256& why);
	bool			Busy			() const	{ return m_thread != NULL; }
	EImportBy		By				() const	{ return m_thread ? m_by : eImportByNobody; }
	void			Cancel			()			{ InterlockedExchange(&m_cancel, 1); }
	void			Progress		(SImportProgress& out) const;
	const SImportRow* Rows			(int& count) const;
	const SImpSource& Source		() const	{ return m_source; }
	u32				Serial			() const	{ return m_serial; }
	u32				ListId			() const	{ return m_list_id; }
	int				ListResult		() const	{ return m_list_result; }
	LPCSTR			Summary			() const	{ return m_summary; }
	bool			OwnFolders		();

	virtual void	OnFrame			();
	virtual void	OnAppEnd		();

	wchar_t			m_demos[kImpPath], m_unsaved[kImpPath];

private:
	static unsigned __stdcall Entry	(void* self);
	static bool		AddFile			(void* self, const SImpFile& file);
	static void		CopyProgress	(void* self, uint64_t done, uint64_t total);
	static bool		ReadFacts		(void* self, const wchar_t* path, SImpTake& out);
	void			List			();
	void			Import			();
	bool			Chosen			(int i) const;
	void			Copy			(SImportRow& r);
	void			LogRow			(SImportRow& r);
	void			Finish			();

	// Set by the main thread before the worker starts, read by both.
	SImpSource		m_source;
	u64				m_min_free;
	int				m_ops, m_row;
	EImportBy		m_by;
	HANDLE			m_thread;
	bool			m_on;					// registered as pureFrame and pureAppEnd
	// The worker's; the main thread reads the rows once m_listed is 1.
	SImportRow*		m_rows;
	int				m_count, m_room;
	volatile long	m_listed, m_list_failed, m_cancel;
	volatile long	m_file, m_files, m_row_now, m_done_kb, m_total_kb;
	SImpCounts		m_counts;				// read by the main thread after the worker ended
	long			m_cleaned;
	// The main thread's.
	u32				m_serial;
	u32				m_list_id;				// +1 for each list that starts
	int				m_list_result;			// of the last list: its files, -1: cannot be read, -2: stopped
	char			m_summary[1024];
};

CImportJob s_job;

bool CImportJob::OwnFolders()
{
	return full_folder("demos", m_demos) && full_folder("demos\\_unsaved", m_unsaved);
}

bool CImportJob::Start(int ops, const SImpSource* source, int row, u32 list, EImportBy by, string256& why)
{
	if (LPCSTR refused = ImportRefused())
	{
		strcpy_s(why, refused);
		return false;
	}
	if (!OwnFolders())
	{
		strcpy_s(why, "the demos folder of this game has no path");
		return false;
	}
	if (source && ImpOwnFolder(source->folder, m_demos, m_unsaved))
	{
		strcpy_s(why, c_own);
		return false;
	}
	if (!source && (!m_listed || !m_rows || row >= m_count))
	{
		strcpy_s(why, !m_listed || !m_rows ? "nothing is listed" : "there is no such row");
		return false;
	}
	if (!source && list != m_list_id)
	{
		strcpy_s(why, "another folder was listed meanwhile");
		return false;
	}
	// Suspended: nothing changes when it cannot start; it runs once its data is set.
	m_thread = HANDLE(_beginthreadex(NULL, 0, Entry, this, CREATE_SUSPENDED, NULL));
	if (!m_thread)
	{
		strcpy_s(why, "the worker thread could not start");
		return false;
	}
	if (source)
	{
		free(m_rows);
		m_rows = NULL;
		m_count = m_room = 0;
		m_source = *source;
		++m_list_id;
		m_list_result = 0;
		InterlockedExchange(&m_listed, 0);
		InterlockedExchange(&m_list_failed, 0);
	}
	for (int i = 0; i < m_count; ++i)
	{
		m_rows[i].done = 0;
		m_rows[i].logged = false;
	}
	int mb = 1024, low = 0, high = 0;
	Console->GetInteger("srm_demos_min_free_mb", mb, low, high);
	m_min_free = u64(u32(_max(mb, 0))) << 20;
	m_ops = ops;
	m_row = row;
	m_by = by;
	m_cancel = m_file = m_files = m_done_kb = m_total_kb = m_cleaned = 0;
	m_row_now = -1;
	m_summary[0] = 0;
	ZeroMemory(&m_counts, sizeof(m_counts));
	ResumeThread(m_thread);
	if (!m_on)
	{
		m_on = true;
		Device.seqFrame.Add(this, REG_PRIORITY_LOW);
		Device.seqAppEnd.Add(this);
	}
	string_path folder;
	narrow(m_source.folder, folder, sizeof(folder));
	if (ops & eOpList)
		Msg("%s import: reading %s%s", c_log, folder, m_source.through_demos ? " (its subfolder demos)" : "");
	return true;
}

unsigned __stdcall CImportJob::Entry(void* self)
{
	CImportJob& job = *(CImportJob*)self;
	// Below the game and the recorder, for the processor and the disk.
	SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
	if (job.m_ops & eOpList)
		job.List();
	if ((job.m_ops & eOpImport) && job.m_listed && !job.m_cancel)
		job.Import();
	SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
	return 0;
}

// ---------------------------------------------------------------------------------------------
// The worker

bool CImportJob::AddFile(void* self, const SImpFile& file)
{
	CImportJob& job = *(CImportJob*)self;
	if (job.m_cancel)
		return false;
	if (job.m_count == job.m_room)
	{
		const int room = job.m_room ? job.m_room * 2 : 16;
		SImportRow* rows = (SImportRow*)realloc(job.m_rows, room * sizeof(SImportRow));
		if (!rows)
			return false;
		job.m_rows = rows;
		job.m_room = room;
	}
	SImportRow& r = job.m_rows[job.m_count];
	ZeroMemory(&r, sizeof(r));
	if (_snwprintf_s(r.path, _TRUNCATE, L"%s%s%s", job.m_source.folder, wcslen(job.m_source.folder) > 3 ? L"\\" : L"", file.name) < 0)
		return true;
	++job.m_count;
	wchar_t stem[kImpName];
	wcscpy_s(stem, file.name);
	stem[EdStemLength(stem)] = 0;
	narrow(stem, r.name, sizeof(r.name));
	r.size = file.size;
	r.mtime = file.mtime;
	r.selected = job.m_source.file[0] && !_wcsicmp(file.name, job.m_source.file);
	if (wcslen(r.path) >= MAX_PATH)
	{
		// The exe is not long-path aware: such a file cannot be opened. The import tries it and fails with this error.
		r.state = eRowFailed;
		r.error = ERROR_FILENAME_EXCED_RANGE;
		r.facts.open = SRM_OPEN_IO;				// not read: the zeroed value would say "readable" (SRM_OPEN_OK is 0)
	}
	else if (file.in_use)
	{
		r.state = eRowBeingWritten;
		r.facts.open = SRM_OPEN_IO;				// a take that another program writes is never read
	}
	else if (read_info(r.path, r.facts))
	{
		ImpFileBase(FactsReduceName, file.name, r.base);
		r.state = ImpHereAlready(job.m_demos, job.m_unsaved, r.facts.info.take_id, r.size, read_take, NULL) ? eRowHere : eRowNew;
	}
	else
		r.state = eRowNotDemo;
	if (r.facts.info.recorded_utc[0])
		strncpy_s(r.date, r.facts.info.recorded_utc, 19);
	else
	{
		const FILETIME ft = { DWORD(r.mtime), DWORD(r.mtime >> 32) };
		SYSTEMTIME st;
		if (FileTimeToSystemTime(&ft, &st))
			sprintf_s(r.date, "%04u-%02u-%02u %02u:%02u:%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
	}
	return true;
}

void CImportJob::List()
{
	const int found = ImpListFolder(m_source.folder, AddFile, this);
	if (found < 0)
		InterlockedExchange(&m_list_failed, 1);
	if (m_count > 1)
		qsort(m_rows, m_count, sizeof(SImportRow), newer_first);
	InterlockedExchange(&m_listed, 1);
}

bool CImportJob::Chosen(int i) const
{
	return m_row == eRowAll || (m_row == eRowSelected && m_rows[i].selected) || m_row == i;
}

void CImportJob::CopyProgress(void* self, uint64_t done, uint64_t total)
{
	CImportJob& job = *(CImportJob*)self;
	InterlockedExchange(&job.m_done_kb, long(done >> 10));
	InterlockedExchange(&job.m_total_kb, long(total >> 10));
}

// FnImpRead of the name of a copy: the facts of the browser's time line (FactsRead), so that the first level and the run
// that name it are those that the Saved list shows. A copy whose time line cannot be read gives false.
bool CImportJob::ReadFacts(void* self, const wchar_t* path, SImpTake& out)
{
	CImportJob& job = *(CImportJob*)self;
	SFacts facts;
	ZeroMemory(&facts, sizeof(facts));
	ISrmDemoReader* reader = SRMDemoReaderCreate();
	facts.open = reader->Open(path);
	volatile long percent = 0;
	if (FactsReadable(facts.open))
		FactsRead(*reader, &job.m_cancel, &percent, facts);
	reader->Release();
	FactsTake(facts, out);
	return FactsReadable(facts.open) && !facts.index_failed;
}

void CImportJob::Copy(SImportRow& r)
{
	InterlockedIncrement(&m_file);
	InterlockedExchange(&m_row_now, long(&r - m_rows));
	InterlockedExchange(&m_done_kb, 0);
	InterlockedExchange(&m_total_kb, long(r.size >> 10));
	SImpCopy c;
	c.demos		= m_demos;
	c.min_free	= m_min_free;
	c.cancel	= &m_cancel;
	c.progress	= CopyProgress;
	c.check		= read_take;
	c.facts		= ReadFacts;
	c.reduce	= FactsReduceName;
	c.context	= this;
	wchar_t to[kImpPath];
	SImpTake taken;
	u32 error = 0;
	switch (ImpCopyDemo(r.path, NULL, c, to, taken, error))
	{
	case eImpCopied:
	{
		wchar_t* name = wcsrchr(to, L'\\') + 1;
		name[EdStemLength(name)] = 0;
		narrow(name, r.imported_as, sizeof(r.imported_as));
		++m_counts.imported;
		r.state = eRowImported;
		break;
	}
	case eImpCopyCancelled:
		m_counts.cancelled = true;
		r.state = eRowNew;
		break;
	case eImpCopyNotDemo:
		++m_counts.not_demo;
		r.state = eRowNotDemo;
		break;
	case eImpCopyNoSpace:
		error = 0;
		// fall through
	default:
		++m_counts.failed;
		r.error = error;
		r.state = eRowFailed;
		break;
	}
}

void CImportJob::Import()
{
	m_cleaned = ImpCleanLeftovers(m_demos);
	int files = 0;
	for (int i = 0; i < m_count; ++i)
		files += Chosen(i) && m_rows[i].state != eRowNotDemo && m_rows[i].state != eRowBeingWritten && m_rows[i].state != eRowHere ? 1 : 0;
	InterlockedExchange(&m_files, files);
	for (int i = 0; i < m_count && !m_cancel; ++i)
	{
		SImportRow& r = m_rows[i];
		if (!Chosen(i))
			continue;
		if (r.state == eRowNotDemo)
			++m_counts.not_demo;
		else if (r.state == eRowBeingWritten)
			++m_counts.being_written;
		else
		{
			// Also a row that an earlier import of this list brought, or a second file of the same take.
			if (ImpHereAlready(m_demos, m_unsaved, r.facts.info.take_id, r.size, read_take, NULL))
			{
				if (r.state != eRowHere)
					InterlockedIncrement(&m_file);
				r.state = eRowHere;
			}
			else
				Copy(r);
			if (r.state == eRowNew)
				break;							// the copy was stopped: nothing to say of this row
			if (r.state == eRowHere)
				++m_counts.here;
			if (!m_cancel && (r.state == eRowHere || r.state == eRowImported))
			{
				SImpProjects p;
				ImpCopyProjects(m_source.folder, m_demos, r.facts.info.take_id, p);
				r.projects = p.copied;
				m_counts.projects += p.copied;
			}
		}
		InterlockedExchange(&r.done, 1);
	}
	m_counts.cancelled = m_counts.cancelled || m_cancel != 0;
}

// ---------------------------------------------------------------------------------------------
// The main thread

void CImportJob::LogRow(SImportRow& r)
{
	r.logged = true;
	string256 projects = "";
	if (r.projects)
		sprintf_s(projects, ", %d project%s", r.projects, r.projects == 1 ? "" : "s");
	switch (r.state)
	{
	case eRowImported:		Msg("%s import %s.srdm: imported as %s%s", c_log, r.name, r.imported_as, projects);			break;
	case eRowHere:			Msg("%s import %s.srdm: here already%s", c_log, r.name, projects);								break;
	case eRowNotDemo:		Msg("%s import %s.srdm: not a demo", c_log, r.name);											break;
	case eRowBeingWritten:	Msg("%s import %s.srdm: being written by another program", c_log, r.name);					break;
	case eRowFailed:
		if (r.error)
			Msg("%s import %s.srdm: could not be copied: Windows error %u", c_log, r.name, r.error);
		else
			Msg("%s import %s.srdm: not enough free space (%u MB must stay free)", c_log, r.name, u32(m_min_free >> 20));
		break;
	default:				Msg("%s import %s.srdm: not imported", c_log, r.name);										break;
	}
}

void CImportJob::OnFrame()
{
	if (!m_thread)
		return;
	if (m_listed && (m_ops & eOpImport))
		for (int i = 0; i < m_count; ++i)
			if (m_rows[i].done && !m_rows[i].logged)
				LogRow(m_rows[i]);
	if (WaitForSingleObject(m_thread, 0) == WAIT_OBJECT_0)
		Finish();
}

void CImportJob::Finish()
{
	CloseHandle(m_thread);
	m_thread = NULL;
	string_path folder;
	narrow(m_source.folder, folder, sizeof(folder));
	if (m_ops & eOpList)
		m_list_result = m_list_failed ? -1 : m_cancel && !(m_ops & eOpImport) ? -2 : m_count;
	if (m_list_failed)
	{
		_snprintf_s(m_summary, _TRUNCATE, "%s cannot be read.", folder);
		Msg("%s import: %s", c_log, m_summary);
	}
	else if (m_ops & eOpImport)
	{
		// Also when it was stopped while it listed, before Import() ran.
		m_counts.cancelled = m_counts.cancelled || m_cancel != 0;
		for (int i = 0; i < m_count; ++i)
			if (m_rows[i].done && !m_rows[i].logged)
				LogRow(m_rows[i]);
		if (m_cleaned)
			Msg("%s import: %d temporary file%s of an earlier import deleted", c_log, int(m_cleaned), m_cleaned == 1 ? "" : "s");
		ImpSummary(m_counts, folder, m_summary, sizeof(m_summary));
		Msg("%s %s", c_log, m_summary);
		if ((m_counts.imported || m_counts.projects) && !ImpWriteLastFolder(m_demos, m_source.folder))
			Msg("%s import: demos\\import_from.txt could not be written", c_log);
	}
	else
	{
		if (m_cancel)
			_snprintf_s(m_summary, _TRUNCATE, "The listing of %s was stopped.", folder);
		else if (!m_count)
			_snprintf_s(m_summary, _TRUNCATE, "There are no demos in %s.", folder);
		else
			_snprintf_s(m_summary, _TRUNCATE, "%d file%s in %s.", m_count, m_count == 1 ? "" : "s", folder);
		Msg("%s import: %s", c_log, m_summary);
	}
	++m_serial;
	if (m_on)
	{
		m_on = false;
		Device.seqFrame.Remove(this);
		Device.seqAppEnd.Remove(this);
	}
}

// The process ends: the worker stops after its current block and deletes its temporary file.
void CImportJob::OnAppEnd()
{
	if (!m_thread)
		return;
	Cancel();
	WaitForSingleObject(m_thread, INFINITE);
	CloseHandle(m_thread);
	m_thread = NULL;
}

void CImportJob::Progress(SImportProgress& out) const
{
	ZeroMemory(&out, sizeof(out));
	out.listing		= m_thread && (m_ops & eOpList) && !m_listed;
	out.importing	= m_thread && (m_ops & eOpImport) && !out.listing;
	out.file		= m_file;
	out.files		= m_files;
	out.row			= out.importing ? m_row_now : -1;
	out.done		= u64(u32(m_done_kb)) << 10;
	out.total		= u64(u32(m_total_kb)) << 10;
}

const SImportRow* CImportJob::Rows(int& count) const
{
	const bool ready = m_listed && m_rows;
	count = ready ? m_count : 0;
	return ready ? m_rows : NULL;
}

}	// namespace import_job_detail

// ---------------------------------------------------------------------------------------------

bool ImportList(const SImpSource& source, EImportBy by, string256& why)
{
	return import_job_detail::s_job.Start(import_job_detail::eOpList, &source, import_job_detail::eRowAll, 0, by, why);
}

bool ImportRows(int row, u32 list, EImportBy by, string256& why)
{
	using namespace import_job_detail;
	return s_job.Start(eOpImport, NULL, row < 0 ? eRowAll : row, list, by, why);
}

bool ImportListAndImport(const SImpSource& source, EImportBy by, string256& why)
{
	using namespace import_job_detail;
	return s_job.Start(eOpList | eOpImport, &source, source.file[0] ? eRowSelected : eRowAll, 0, by, why);
}

void ImportConsole(LPCSTR args)
{
	using namespace import_job_detail;
	LPCSTR const usage = "srm_demos_import <file or folder>";
	wchar_t text[kImpPath + 8];
	SImpSource source;
	int parsed = eImpSourceTooLong;
	if (args && MultiByteToWideChar(CP_ACP, 0, args, -1, text, kImpPath + 8))
		parsed = ImpParseSource(text, source);
	string256 why;
	switch (parsed)
	{
	case eImpSourceOk:
		if (!ImportListAndImport(source, eImportByConsole, why))
			Msg("%s srm_demos_import: %s", c_log, why);
		return;
	case eImpSourceEmpty:		Msg("%s srm_demos_import: no file or folder given: %s", c_log, usage);				return;
	case eImpSourceTooLong:		Msg("%s srm_demos_import: the path is too long", c_log);								return;
	case eImpSourceNotDemo:		Msg("%s srm_demos_import: %s is not a demo (*.srdm)", c_log, args);					return;
	default:					Msg("%s srm_demos_import: %s does not exist", c_log, args);							return;
	}
}

LPCSTR ImportRefused()
{
	using namespace import_job_detail;
	if (s_job.Busy())
		return "an import or a listing runs";
	if (play::RenderRunning())
		return "a render job runs";
	if (play::Session().Active())
		return "a demo is open in the player";
	return NULL;
}

bool ImportBusy()							{ return import_job_detail::s_job.Busy(); }
EImportBy ImportStartedBy()					{ return import_job_detail::s_job.By(); }
void ImportCancel()							{ import_job_detail::s_job.Cancel(); }
void ImportProgress(SImportProgress& out)	{ import_job_detail::s_job.Progress(out); }
const SImportRow* ImportRowList(int& count)	{ return import_job_detail::s_job.Rows(count); }
const SImpSource& ImportSource()			{ return import_job_detail::s_job.Source(); }
u32 ImportSerial()							{ return import_job_detail::s_job.Serial(); }
u32 ImportListId()							{ return import_job_detail::s_job.ListId(); }
int ImportListResult()						{ return import_job_detail::s_job.ListResult(); }
LPCSTR ImportSummary()						{ return import_job_detail::s_job.Summary(); }

void ImportViewGone()
{
	using namespace import_job_detail;
	if (s_job.Busy() && s_job.By() == eImportByView)
		s_job.Cancel();
}

void ImportOwnFolders(wchar_t (&demos)[kImpPath], wchar_t (&unsaved)[kImpPath])
{
	using namespace import_job_detail;
	if (!s_job.Busy())							// the worker reads them
		s_job.OwnFolders();
	wcscpy_s(demos, s_job.m_demos);
	wcscpy_s(unsaved, s_job.m_unsaved);
}

bool ImportLastFolder(wchar_t (&out)[kImpPath])
{
	using namespace import_job_detail;
	out[0] = 0;
	return (s_job.Busy() || s_job.OwnFolders()) && ImpReadLastFolder(s_job.m_demos, out, kImpPath);
}

}}

#pragma warning(pop)
