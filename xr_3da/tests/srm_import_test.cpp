// Standalone test of the import of demos (xrGame/srm_demo/ed/SrmEdImport.h) on a temporary folder of its own. Demos
// are fake here: the import reads them only through the callback that the game fills with its reader, so this test
// gives one that knows a small header of its own ("SRMFAKE1", take id, date, level, run). Names are reduced by
// srmd::ReduceDemoName, which the game reaches through SRMDemoReduceName. From Git Bash at the root of the repository:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_import_test ../xrGame/srm_demo/ed/SrmEdImport.cpp ../srm_demo/rec/SrmTakeFiles.cpp ../srm_demo/rec/SrmTakeMachine.cpp"
//   intermediate/srm_tests_bin/srm_import_test/srm_import_test.exe
//
// and a second time with "/arch:SSE /fp:fast /DSRM_TEST_X87_24" (and SRM_TEST_OUT=srm_import_test_x87).

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <float.h>
#include <string>
#include <vector>
#include "xrGame/srm_demo/ed/SrmEdImport.h"
#include "srm_demo/rec/SrmTakeFiles.h"

using namespace srmd::ed;

static int g_fail = 0, g_checks = 0;
static void check(bool ok, const char* what) { ++g_checks; if (!ok) { printf("  FAIL %s\n", what); ++g_fail; } }

static std::wstring g_root;		// the test's own folder

static std::wstring at(const std::wstring& relative) { return g_root + L"\\" + relative; }

static void make_folder(const std::wstring& path) { CreateDirectoryW(path.c_str(), NULL); }

static bool put(const std::wstring& path, const std::string& bytes)
{
	const HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
	if (h == INVALID_HANDLE_VALUE) return false;
	DWORD n = 0;
	const bool good = WriteFile(h, bytes.data(), DWORD(bytes.size()), &n, NULL) && n == bytes.size();
	CloseHandle(h);
	return good;
}

static std::string get(const std::wstring& path)
{
	std::string out;
	const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
	if (h == INVALID_HANDLE_VALUE) return "<missing>";
	char buffer[65536];
	DWORD n = 0;
	while (ReadFile(h, buffer, sizeof(buffer), &n, NULL) && n) out.append(buffer, n);
	CloseHandle(h);
	return out;
}

static bool exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

static std::vector<std::wstring> files(const std::wstring& folder, const wchar_t* pattern = L"*")
{
	std::vector<std::wstring> out;
	WIN32_FIND_DATAW d;
	const HANDLE find = FindFirstFileW((folder + L"\\" + pattern).c_str(), &d);
	if (find == INVALID_HANDLE_VALUE) return out;
	do if (!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) out.push_back(d.cFileName);
	while (FindNextFileW(find, &d));
	FindClose(find);
	return out;
}

static void remove_tree(const std::wstring& folder)
{
	WIN32_FIND_DATAW d;
	const HANDLE find = FindFirstFileW((folder + L"\\*").c_str(), &d);
	if (find != INVALID_HANDLE_VALUE)
	{
		do
		{
			const std::wstring name = d.cFileName;
			if (name == L"." || name == L"..") continue;
			if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_tree(folder + L"\\" + name);
			else DeleteFileW((folder + L"\\" + name).c_str());
		}
		while (FindNextFileW(find, &d));
		FindClose(find);
	}
	RemoveDirectoryW(folder.c_str());
}

// ---------------------------------------------------------------------------------------------
// Fake demos

#pragma pack(push, 1)
struct SFakeHead { char magic[8]; uint8_t id[16]; char utc[24]; char level[64]; uint32_t run_s; uint8_t run; };
#pragma pack(pop)

static std::string fake_demo(uint8_t id, size_t size, const char* utc = "2026-12-15 20:20:03", const char* level = "l01_escape",
	bool run = true, uint32_t run_s = 367)
{
	SFakeHead h = {};
	memcpy(h.magic, "SRMFAKE1", 8);
	for (int i = 0; i < 16; ++i) h.id[i] = uint8_t(id + i);
	strcpy_s(h.utc, utc);
	strcpy_s(h.level, level);
	h.run = run ? 1 : 0;
	h.run_s = run_s;
	std::string out((const char*)&h, sizeof(h));
	for (size_t i = out.size(); i < size; ++i) out.push_back(char('a' + i % 26));
	return out;
}

static void fake_id(uint8_t id, uint8_t (&out)[16]) { for (int i = 0; i < 16; ++i) out[i] = uint8_t(id + i); }

static int g_reads = 0;

// As the game's reader does after Open and Info: the first level is known only after Index (SSrmDemoInfo::first_level,
// "after Index"), and the run's time of a lockstep take is corrected only there too. So this read has no level.
static bool fake_read(void*, const wchar_t* path, SImpTake& out)
{
	++g_reads;
	memset(&out, 0, sizeof(out));
	const std::string bytes = get(path);
	if (bytes.size() < sizeof(SFakeHead) || bytes.compare(0, 8, "SRMFAKE1")) return false;
	SFakeHead h;
	memcpy(&h, bytes.data(), sizeof(h));
	memcpy(out.id, h.id, 16);
	memcpy(out.recorded_utc, h.utc, sizeof(out.recorded_utc));
	out.run = h.run != 0;
	out.run_s = h.run_s;
	return true;
}

static int g_facts_reads = 0;

// What the game reads with Index too (FactsRead): the level.
static bool fake_facts(void* context, const wchar_t* path, SImpTake& out)
{
	++g_facts_reads;
	if (!fake_read(context, path, out)) return false;
	const std::string bytes = get(path);
	SFakeHead h;
	memcpy(&h, bytes.data(), sizeof(h));
	memcpy(out.first_level, h.level, sizeof(out.first_level));
	return true;
}

static bool reduce(const char* text, char* out, uint32_t cap)
{
	srmd::SDemoBaseName name;
	const bool ok = srmd::ReduceDemoName(text, name);
	strncpy_s(out, cap, name.s, _TRUNCATE);
	return ok;
}

static std::wstring clean(const wchar_t* text, int expect = eImpSourceOk)
{
	wchar_t out[kImpPath];
	out[0] = 0;
	const int r = ImpCleanText(text, out, kImpPath);
	if (r != expect) return L"<result " + std::to_wstring(r) + L">";
	return out;
}

static std::wstring full(const std::wstring& path)
{
	wchar_t out[kImpPath];
	GetFullPathNameW(path.c_str(), kImpPath, out, NULL);
	return out;
}

// The local date that ImpBaseName must put into a name for this UTC text.
static std::string local_name(int y, int mo, int d, int h, int mi, int s)
{
	SYSTEMTIME utc = {}, local = {};
	utc.wYear = WORD(y); utc.wMonth = WORD(mo); utc.wDay = WORD(d); utc.wHour = WORD(h); utc.wMinute = WORD(mi); utc.wSecond = WORD(s);
	SystemTimeToTzSpecificLocalTime(NULL, &utc, &local);
	char out[64];
	sprintf_s(out, "srm_%04u-%02u-%02u_%02u-%02u-%02u", local.wYear, local.wMonth, local.wDay, local.wHour, local.wMinute, local.wSecond);
	return out;
}

struct SCancelAt { volatile long cancel; int calls; };

static void cancel_on_first(void* context, uint64_t, uint64_t)
{
	SCancelAt* c = (SCancelAt*)context;
	if (++c->calls == 1) c->cancel = 1;
}

static bool cancel_read(void* context, const wchar_t* path, SImpTake& out)
{
	return fake_read(context, path, out);
}

static std::wstring g_demos, g_unsaved;

static SImpCopy copy_setup(volatile long* cancel = NULL)
{
	SImpCopy c = {};
	c.demos = g_demos.c_str();
	c.min_free = 1 << 20;
	c.cancel = cancel;
	c.check = fake_read;
	c.facts = fake_facts;
	c.reduce = reduce;
	return c;
}

static std::vector<std::wstring> demos_files() { return files(g_demos); }

static bool no_temporary() { return files(g_demos, L"~srm_import_*").empty(); }

// ---------------------------------------------------------------------------------------------

static void test_names()
{
	check(EdStemLength(L"a.srdm") == 1 && EdStemLength(L"My Run.SRDM") == 6 && EdStemLength(L"x.srdm.part") == 1, "stem of a demo");
	check(EdStemLength(L"a.txt") == 0 && EdStemLength(L".srdm") == 0 && EdStemLength(L"a.srdmx") == 0, "no stem of another file");

	check(clean(L"C:\\a\\b") == L"C:\\a\\b", "a plain path");
	check(clean(L"  \"C:\\a b\\c\"  ") == L"C:\\a b\\c", "blanks and quotes");
	check(clean(L"C:\\a\\b\\") == L"C:\\a\\b" && clean(L"C:/a/b//") == L"C:/a/b", "a separator at the end");
	check(clean(L"C:\\") == L"C:\\" && clean(L"\"C:\\\"") == L"C:\\", "a drive keeps its separator");
	check(clean(L"\r\n\t\"C:\\x\\y.srdm\" and more\r\nsecond line") == L"C:\\x\\y.srdm", "the first line, up to the closing quote");
	check(clean(L"\"C:\\open quote") == L"C:\\open quote", "a quote that is not closed");
	check(clean(L"   \t ", eImpSourceEmpty) == L"" && clean(L"\"\"", eImpSourceEmpty) == L"" && clean(L"", eImpSourceEmpty) == L"" &&
		clean(L"\r\n \r\n", eImpSourceEmpty) == L"", "nothing in it");
	std::wstring longer(kImpPath + 10, L'a');
	check(clean(longer.c_str(), eImpSourceTooLong) == L"", "too long");
}

static void test_sources()
{
	const std::wstring src = at(L"src"), pc = at(L"pc2"), both = at(L"both");
	make_folder(src);
	put(src + L"\\x.srdm", fake_demo(1, 300));
	put(src + L"\\notes.txt", "text");
	make_folder(pc);
	make_folder(pc + L"\\demos");
	put(pc + L"\\demos\\a.srdm", fake_demo(2, 300));
	make_folder(both);
	make_folder(both + L"\\demos");
	put(both + L"\\own.srdm", fake_demo(3, 300));
	put(both + L"\\demos\\a.srdm", fake_demo(4, 300));

	SImpSource s;
	check(ImpParseSource(src.c_str(), s) == eImpSourceOk && full(src) == s.folder && !s.file[0] && !s.through_demos, "a folder");
	check(ImpParseSource((L"  \"" + src + L"\\\"  ").c_str(), s) == eImpSourceOk && full(src) == s.folder && !s.file[0], "a pasted folder with quotes and a separator");
	check(ImpParseSource((L"\"" + src + L"\\x.srdm\"").c_str(), s) == eImpSourceOk && full(src) == s.folder && !wcscmp(s.file, L"x.srdm"),
		"a file: its folder with the file selected");
	check(ImpParseSource((src + L"\\notes.txt").c_str(), s) == eImpSourceNotDemo, "a file that is not *.srdm");
	check(ImpParseSource((src + L"\\nothing.srdm").c_str(), s) == eImpSourceMissing, "a file that is not there");
	check(ImpParseSource(L"<>|?*", s) != eImpSourceOk && ImpParseSource(L"Q:\\no\\such\\folder\\anywhere", s) == eImpSourceMissing,
		"garbage and a missing folder");
	check(ImpParseSource(L" \"\" ", s) == eImpSourceEmpty, "an empty text");
	check(ImpParseSource(pc.c_str(), s) == eImpSourceOk && full(pc + L"\\demos") == s.folder && s.through_demos, "a folder without demos is read through demos\\");
	check(ImpParseSource(both.c_str(), s) == eImpSourceOk && full(both) == s.folder && !s.through_demos, "a folder with demos is read itself");
	check(ImpHasDemos(src.c_str()) && !ImpHasDemos(pc.c_str()) && ImpHasDemos((pc + L"\\demos").c_str()), "has demos");

	// This game's own folders.
	std::wstring upper = g_demos;
	for (size_t i = 0; i < upper.size(); ++i) upper[i] = towupper(upper[i]);
	check(ImpOwnFolder((upper + L"\\").c_str(), g_demos.c_str(), g_unsaved.c_str()), "the own demos folder, other letters, a separator");
	check(ImpOwnFolder((g_demos + L"\\_unsaved").c_str(), g_demos.c_str(), g_unsaved.c_str()), "the own unsaved folder");
	check(ImpOwnFolder((g_demos + L"\\projects\\..").c_str(), g_demos.c_str(), g_unsaved.c_str()), "the own folder by another way");
	check(!ImpOwnFolder(src.c_str(), g_demos.c_str(), g_unsaved.c_str()), "another folder");
}

struct SListed { std::vector<std::wstring> names; std::vector<uint64_t> sizes; };

static bool listed(void* context, const SImpFile& f)
{
	SListed* l = (SListed*)context;
	l->names.push_back(f.name);
	l->sizes.push_back(f.size);
	return true;
}

static void test_list()
{
	const std::wstring folder = at(L"list");
	make_folder(folder);
	put(folder + L"\\a.srdm", fake_demo(5, 400));
	put(folder + L"\\B.SRDM", fake_demo(6, 500));
	put(folder + L"\\c.srdm.part", fake_demo(7, 400));
	put(folder + L"\\e.txt", "text");
	make_folder(folder + L"\\d.srdm");
	SListed l;
	const int n = ImpListFolder(folder.c_str(), listed, &l);
	check(n == 2 && l.names.size() == 2, "two demos listed");
	bool a = false, b = false;
	for (size_t i = 0; i < l.names.size(); ++i)
	{
		a = a || (l.names[i] == L"a.srdm" && l.sizes[i] == 400);
		b = b || (l.names[i] == L"B.SRDM" && l.sizes[i] == 500);
	}
	check(a && b, "with names and sizes; no .srdm.part, no folder, no other file");
	check(ImpListFolder(at(L"no_such_folder").c_str(), listed, &l) == -1, "a folder that is not there");

	const HANDLE h = CreateFileW((folder + L"\\a.srdm").c_str(), GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	check(ImpInUse((folder + L"\\a.srdm").c_str()) && !ImpInUse((folder + L"\\B.SRDM").c_str()), "a file that is written is in use");
	CloseHandle(h);
	check(!ImpInUse((folder + L"\\a.srdm").c_str()), "and no longer after");
}

static void test_base_names()
{
	SImpTake take = {};
	strcpy_s(take.recorded_utc, "2026-12-15 20:20:03");
	strcpy_s(take.first_level, "l01_escape");
	take.run = true;
	take.run_s = 367;
	char out[kImpBase];
	ImpBaseName(reduce, L"My Run (2).srdm", take, out);
	check(!strcmp(out, "my_run_2"), "the file name, reduced");
	check(ImpFileBase(reduce, L"My Run (2).srdm", out) && !strcmp(out, "my_run_2"), "ImpFileBase: the same name");
	check(!ImpFileBase(reduce, L"___.srdm", out) && !out[0] && !ImpFileBase(reduce, L".srdm", out), "ImpFileBase: nothing is left of it");
	ImpBaseName(reduce, L"srm_2026-12-15_20-20-03_l12_stancia_2_100-07.srdm", take, out);
	check(!strcmp(out, "srm_2026-12-15_20-20-03_l12_stancia_2_100-07"), "a name of the recorder stays");
	const std::string composed = local_name(2026, 12, 15, 20, 20, 3) + "_l01_escape_6-07";
	ImpBaseName(reduce, L"___.srdm", take, out);
	check(composed == out, "only _: date, level, run");
	ImpBaseName(reduce, L"\x043c\x043e\x0451_\x0434\x0435\x043c\x043e.srdm", take, out);
	check(composed == out, "only letters that are not kept: date, level, run");
	ImpBaseName(reduce, L".srdm", take, out);
	check(composed == out, "an empty name");
	take.run = false;
	take.first_level[0] = 0;
	ImpBaseName(reduce, L"---.srdm", take, out);
	check(local_name(2026, 12, 15, 20, 20, 3) + "_menu_norun" == out, "no level, no run");
	take.recorded_utc[0] = 0;
	ImpBaseName(reduce, L"_.srdm", take, out);
	check(!strcmp(out, "imported"), "no date: imported");
}

static void test_copies()
{
	const std::wstring src = at(L"copy_src");
	make_folder(src);
	const std::string demo = fake_demo(10, 5000), other = fake_demo(11, 5000);
	put(src + L"\\My Run.srdm", demo);
	put(src + L"\\Other Run.srdm", other);
	put(src + L"\\junk.srdm", std::string(3000, 'j'));
	put(src + L"\\big.srdm", fake_demo(12, 3 << 20));

	uint8_t id[16];
	fake_id(10, id);
	check(!ImpHereAlready(g_demos.c_str(), g_unsaved.c_str(), id, demo.size(), fake_read, NULL), "not here before");

	wchar_t to[kImpPath];
	SImpTake taken;
	uint32_t error = 0;
	SImpCopy c = copy_setup();
	int r = ImpCopyDemo((src + L"\\My Run.srdm").c_str(), "my_run", c, to, taken, error);
	check(r == eImpCopied && g_demos + L"\\my_run.srdm" == to && get(to) == demo && !memcmp(taken.id, id, 16), "a copy under the reduced name");
	check(no_temporary() && get(src + L"\\My Run.srdm") == demo, "no temporary file; the source unchanged");

	check(ImpHereAlready(g_demos.c_str(), g_unsaved.c_str(), id, demo.size(), fake_read, NULL), "a second import of the same file: here already");
	check(!ImpHereAlready(g_demos.c_str(), g_unsaved.c_str(), id, demo.size() + 1, fake_read, NULL), "another size is not");
	uint8_t other_id[16];
	fake_id(11, other_id);
	check(!ImpHereAlready(g_demos.c_str(), g_unsaved.c_str(), other_id, other.size(), fake_read, NULL), "another take of the same size is not");
	put(g_unsaved + L"\\srm_2026-01-01_00-00-00.srdm.part", fake_demo(30, 700));
	uint8_t unsaved_id[16];
	fake_id(30, unsaved_id);
	g_reads = 0;
	check(ImpHereAlready(g_demos.c_str(), g_unsaved.c_str(), unsaved_id, 700, fake_read, NULL), "a take in demos\\_unsaved\\ is here");
	check(g_reads == 1, "only files of the same size are read");

	r = ImpCopyDemo((src + L"\\Other Run.srdm").c_str(), "my_run", c, to, taken, error);
	check(r == eImpCopied && g_demos + L"\\my_run_2.srdm" == to && get(to) == other, "a name that is taken gets _2");
	check(get(g_demos + L"\\my_run.srdm") == demo, "and the first one is not replaced");

	std::vector<std::wstring> before = demos_files();
	r = ImpCopyDemo((src + L"\\junk.srdm").c_str(), "junk", c, to, taken, error);
	check(r == eImpCopyNotDemo && demos_files() == before && no_temporary(), "a file that is not a demo is refused and leaves nothing");

	SCancelAt cancel = {};
	SImpCopy cc = copy_setup(&cancel.cancel);
	cc.progress = cancel_on_first;
	cc.check = cancel_read;
	cc.context = &cancel;
	r = ImpCopyDemo((src + L"\\big.srdm").c_str(), "big", cc, to, taken, error);
	check(r == eImpCopyCancelled && cancel.calls >= 1 && demos_files() == before && no_temporary(), "a cancelled copy leaves nothing");

	SImpCopy full_disk = copy_setup();
	full_disk.min_free = uint64_t(1) << 62;
	r = ImpCopyDemo((src + L"\\big.srdm").c_str(), "big", full_disk, to, taken, error);
	check(r == eImpCopyNoSpace && demos_files() == before && no_temporary(), "too little free space: nothing is copied");

	r = ImpCopyDemo((src + L"\\not_there.srdm").c_str(), "x", c, to, taken, error);
	check(r == eImpCopyFailed && error != 0 && demos_files() == before && no_temporary(), "a source that is gone fails with its error");

	// A source that another program holds open for writing is read all the same: it is opened with full sharing.
	const HANDLE w = CreateFileW((src + L"\\Other Run.srdm").c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		NULL, OPEN_EXISTING, 0, NULL);
	r = ImpCopyDemo((src + L"\\Other Run.srdm").c_str(), "shared", c, to, taken, error);
	check(r == eImpCopied && g_demos + L"\\shared.srdm" == to, "a source that is open for writing with sharing");
	CloseHandle(w);
	DeleteFileW(to);

	// A demos folder that does not exist yet is made.
	const std::wstring fresh = at(L"fresh\\demos");
	make_folder(at(L"fresh"));
	SImpCopy cf = copy_setup();
	cf.demos = fresh.c_str();
	r = ImpCopyDemo((src + L"\\My Run.srdm").c_str(), "my_run", cf, to, taken, error);
	check(r == eImpCopied && fresh + L"\\my_run.srdm" == to, "a missing demos folder is made");
}

static std::wstring wide(const std::string& text) { return std::wstring(text.begin(), text.end()); }

// The name of a copy whose file name is no use: its date, level and run (ImpBaseName), the level and the run from the
// copy's time line. The plain read (Open and Info) has no level, so a name made of it would say "menu" (the defect of
// the first import view, which named every such copy srm_<date>_menu_<run>).
static void test_fallback_names()
{
	const std::wstring src = at(L"fallback_src");
	make_folder(src);
	const std::string in_level = fake_demo(40, 4000, "2026-12-15 20:20:03", "l01_escape", true, 367);
	put(src + L"\\___.srdm", in_level);
	put(src + L"\\---.srdm", fake_demo(41, 4000, "2026-12-16 09:05:30", "", false));
	put(src + L"\\\x043c\x043e\x0451.srdm", fake_demo(42, 4000, "2026-12-17 21:00:00", "l12_stancia", true, 3601));
	put(src + L"\\Good Name.srdm", fake_demo(43, 4000, "2026-12-18 10:00:00", "l05_bar", true, 100));
	put(src + L"\\_.srdm", fake_demo(44, 4000, "2026-12-19 08:00:00", "l07_military", true, 59));

	wchar_t to[kImpPath];
	SImpTake taken;
	uint32_t error = 0;
	const SImpCopy c = copy_setup();

	SImpTake plain;
	fake_read(NULL, (src + L"\\___.srdm").c_str(), plain);
	check(!plain.first_level[0], "the plain read gives no level");

	int r = ImpCopyDemo((src + L"\\___.srdm").c_str(), NULL, c, to, taken, error);		// JOB
	check(r == eImpCopied && g_demos + L"\\" + wide(local_name(2026, 12, 15, 20, 20, 3)) + L"_l01_escape_6-07.srdm" == to,
		"a name of only _: date, the level of the time line, run");
	check(!strcmp(taken.first_level, "l01_escape") && taken.run_s == 367, "and taken is what the time line read");

	r = ImpCopyDemo((src + L"\\---.srdm").c_str(), NULL, c, to, taken, error);			// JOB
	check(r == eImpCopied && g_demos + L"\\" + wide(local_name(2026, 12, 16, 9, 5, 30)) + L"_menu_norun.srdm" == to,
		"a demo that starts in the menu says menu, only then");

	r = ImpCopyDemo((src + L"\\\x043c\x043e\x0451.srdm").c_str(), NULL, c, to, taken, error);	// JOB
	check(r == eImpCopied && g_demos + L"\\" + wide(local_name(2026, 12, 17, 21, 0, 0)) + L"_l12_stancia_60-01.srdm" == to,
		"only letters that are not kept: the same");

	// A good file name stays the name, and the copy is not read through for it (a lockstep take is read whole for that).
	g_facts_reads = 0;
	r = ImpCopyDemo((src + L"\\Good Name.srdm").c_str(), NULL, c, to, taken, error);	// JOB
	check(r == eImpCopied && g_demos + L"\\good_name.srdm" == to, "a good file name stays the name");
	check(g_facts_reads == 0, "and its copy is not read through");

	// No time line (the copy's facts cannot be read): the plain take names it, the copy is made all the same.
	SImpCopy no_facts = copy_setup();
	no_facts.facts = NULL;
	r = ImpCopyDemo((src + L"\\_.srdm").c_str(), NULL, no_facts, to, taken, error);		// JOB
	check(r == eImpCopied && g_demos + L"\\" + wide(local_name(2026, 12, 19, 8, 0, 0)) + L"_menu_0-59.srdm" == to,
		"without the time line the plain take names it");
	check(no_temporary() && get(src + L"\\___.srdm") == in_level, "no temporary file; the source unchanged");
}
static void test_leftovers()
{
	put(g_demos + L"\\~srm_import_999_1.tmp", "left");
	put(g_demos + L"\\~srm_import_999_2.tmp", "held");
	put(g_demos + L"\\other.tmp", "other");
	const HANDLE h = CreateFileW((g_demos + L"\\~srm_import_999_2.tmp").c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL,
		OPEN_EXISTING, 0, NULL);
	check(h != INVALID_HANDLE_VALUE, "a temporary file is held");
	check(ImpCleanLeftovers(g_demos.c_str()) == 1, "one leftover is cleaned");
	check(!exists(g_demos + L"\\~srm_import_999_1.tmp") && exists(g_demos + L"\\~srm_import_999_2.tmp") && exists(g_demos + L"\\other.tmp"),
		"the one that is held open and other files stay");
	CloseHandle(h);
	check(ImpCleanLeftovers(g_demos.c_str()) == 1 && !exists(g_demos + L"\\~srm_import_999_2.tmp"), "once it is closed it goes too");
	DeleteFileW((g_demos + L"\\other.tmp").c_str());
}

static FILETIME write_time(const std::wstring& path)
{
	WIN32_FILE_ATTRIBUTE_DATA d = {};
	GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d);
	return d.ftLastWriteTime;
}

static void test_projects()
{
	const std::wstring src = at(L"proj_src"), projects = src + L"\\projects", mine = g_demos + L"\\projects";
	make_folder(src);
	make_folder(projects);
	make_folder(projects + L"\\_recovery");
	uint8_t id[16];
	fake_id(0xa0, id);
	const std::wstring id8 = L"a0a1a2a3";
	put(projects + L"\\" + id8 + L"_one.srproj", "srproj 1\none\n");
	put(projects + L"\\" + id8 + L"_kept.srproj", "srproj 1\ntheirs\n");
	put(projects + L"\\" + id8 + L"_two_old1.srproj", "aside");
	put(projects + L"\\" + id8 + L"_Bad Name.srproj", "bad name");
	put(projects + L"\\b0b1b2b3_x.srproj", "another take");
	put(projects + L"\\_recovery\\" + id8 + L"_rec.srproj", "recovery");
	put(projects + L"\\" + id8 + L"_three.srproj.txt", "not a project");
	FILETIME old = { 0x12345678, 0x01d00000 };
	{
		const HANDLE h = CreateFileW((projects + L"\\" + id8 + L"_one.srproj").c_str(), FILE_WRITE_ATTRIBUTES, 0, NULL, OPEN_EXISTING, 0, NULL);
		SetFileTime(h, NULL, NULL, &old);
		CloseHandle(h);
	}
	make_folder(mine);
	put(mine + L"\\" + id8 + L"_kept.srproj", "srproj 1\nmine\n");

	SImpProjects p = {};
	ImpCopyProjects(src.c_str(), g_demos.c_str(), id, p);
	check(p.copied == 1 && p.kept == 1 && p.failed == 0, "one project copied, one kept");
	check(get(mine + L"\\" + id8 + L"_one.srproj") == "srproj 1\none\n", "under the same name");
	const FILETIME t = write_time(mine + L"\\" + id8 + L"_one.srproj");
	check(t.dwLowDateTime == old.dwLowDateTime && t.dwHighDateTime == old.dwHighDateTime, "with the source's file time");
	check(get(mine + L"\\" + id8 + L"_kept.srproj") == "srproj 1\nmine\n", "a project of that name is never replaced");
	check(!exists(mine + L"\\" + id8 + L"_two_old1.srproj") && !exists(mine + L"\\" + id8 + L"_Bad Name.srproj") &&
		!exists(mine + L"\\b0b1b2b3_x.srproj") && !exists(mine + L"\\" + id8 + L"_rec.srproj") && !exists(mine + L"\\_recovery"),
		"no aside name, no bad name, no other take, no recovery copy");
	check(no_temporary(), "no temporary file");
	p = SImpProjects();
	ImpCopyProjects(src.c_str(), g_demos.c_str(), id, p);
	check(p.copied == 0 && p.kept == 2, "a second time: copied once, never again");
	p = SImpProjects();
	ImpCopyProjects(at(L"src").c_str(), g_demos.c_str(), id, p);
	check(p.copied == 0 && p.kept == 0 && p.failed == 0, "a source without projects");

	// A read-only project arrives writable: the editor saves over it.
	uint8_t ro_id[16];
	fake_id(0xc0, ro_id);
	const std::wstring ro = L"\\c0c1c2c3_ro.srproj";
	put(projects + ro, "srproj 1\nread only\n");
	SetFileAttributesW((projects + ro).c_str(), FILE_ATTRIBUTE_READONLY);
	p = SImpProjects();
	ImpCopyProjects(src.c_str(), g_demos.c_str(), ro_id, p);
	const DWORD a = GetFileAttributesW((mine + ro).c_str());
	check(p.copied == 1 && a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_READONLY) && get(mine + ro) == "srproj 1\nread only\n",
		"a read-only project arrives writable");
	check(no_temporary(), "no temporary file after it");
	SetFileAttributesW((projects + ro).c_str(), FILE_ATTRIBUTE_NORMAL);
}

// A source that grows while it is copied: only the size it had when it was opened comes.
struct SGrow { std::wstring path; int calls; };

static void grow_on_first(void* context, uint64_t, uint64_t)
{
	SGrow* g = (SGrow*)context;
	if (++g->calls != 1) return;
	const HANDLE h = CreateFileW(g->path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
	const std::string more(1 << 20, 'z');
	DWORD n = 0;
	WriteFile(h, more.data(), DWORD(more.size()), &n, NULL);
	CloseHandle(h);
}

static bool grow_read(void* context, const wchar_t* path, SImpTake& out) { return fake_read(context, path, out); }

static void test_growing_and_long()
{
	const std::wstring src = at(L"grow_src");
	make_folder(src);
	const std::string demo = fake_demo(0x50, 2 << 20);
	SGrow g = { src + L"\\grows.srdm", 0 };
	put(g.path, demo);
	SImpCopy c = copy_setup();
	c.progress = grow_on_first;
	c.check = grow_read;
	c.context = &g;
	wchar_t to[kImpPath];
	SImpTake taken;
	uint32_t error = 0;
	const int r = ImpCopyDemo(g.path.c_str(), "grows", c, to, taken, error);
	check(r == eImpCopied && g.calls >= 1 && get(to) == demo, "a source that grows: only the size it had is copied");
	DeleteFileW(to);

	// A path of MAX_PATH characters and more: the exe finds nothing there, so it is called too long, not missing.
	std::wstring deep = g_root;
	while (deep.size() < MAX_PATH + 20)
		deep += L"\\deep_folder_name";
	SImpSource s;
	check(ImpParseSource(deep.c_str(), s) == eImpSourceTooLong, "a path longer than MAX_PATH is too long");
	std::wstring edge = g_root + L"\\";
	edge += std::wstring(MAX_PATH - 1 - edge.size(), L'x');
	check(ImpParseSource(edge.c_str(), s) == eImpSourceMissing, "259 characters are still a path");
}

static std::string summary(int imported, int projects, int here, int not_demo, int written, int failed, bool cancelled = false)
{
	SImpCounts c = { imported, projects, here, not_demo, written, failed, cancelled };
	char out[512];
	ImpSummary(c, "C:\\Other PC\\demos", out, sizeof(out));
	return out;
}

static void test_summary()
{
	check(summary(3, 1, 1, 1, 0, 0) == "Imported 3 demos and 1 project from C:\\Other PC\\demos; 1 was here already, 1 is not a demo.", "the example");
	check(summary(1, 0, 0, 0, 0, 0) == "Imported 1 demo from C:\\Other PC\\demos.", "one demo");
	check(summary(0, 2, 2, 0, 0, 0) == "Imported 2 projects from C:\\Other PC\\demos; 2 were here already.", "projects of takes that were here");
	check(summary(0, 0, 0, 2, 0, 0) == "Nothing was imported from C:\\Other PC\\demos; 2 are not demos.", "nothing imported");
	check(summary(0, 0, 1, 0, 0, 0) == "Nothing was imported from C:\\Other PC\\demos; 1 was here already.", "all here already");
	check(summary(2, 0, 0, 0, 1, 2) == "Imported 2 demos from C:\\Other PC\\demos; 1 is being written, 2 could not be copied.", "written and failed");
	check(summary(0, 0, 0, 0, 2, 1) == "Nothing was imported from C:\\Other PC\\demos; 2 are being written, 1 could not be copied.", "plural of written");
	check(summary(0, 0, 0, 0, 0, 0) == "There are no demos in C:\\Other PC\\demos.", "an empty folder");
	check(summary(1, 0, 0, 0, 0, 0, true) == "Imported 1 demo from C:\\Other PC\\demos. The import was stopped.", "stopped");
	check(summary(0, 0, 0, 0, 0, 0, true) == "Nothing was imported from C:\\Other PC\\demos. The import was stopped.", "stopped before anything");
	char small[16];
	SImpCounts c = { 3, 1, 1, 1, 0, 0, false };
	ImpSummary(c, "C:\\Other PC\\demos", small, sizeof(small));
	check(strlen(small) == 15, "a short buffer is filled and ended");
}

static void test_last_folder()
{
	const std::wstring last = g_demos + L"\\import_from.txt";
	wchar_t out[kImpPath];
	DeleteFileW(last.c_str());
	check(!ImpReadLastFolder(g_demos.c_str(), out, kImpPath), "no file: nothing");
	const std::wstring folder = L"D:\\\x0414\x0435\x043c\x043e\\demos";
	check(ImpWriteLastFolder(g_demos.c_str(), folder.c_str()) && ImpReadLastFolder(g_demos.c_str(), out, kImpPath) && folder == out,
		"written and read again, letters of any language");
	check(get(last) == "D:\\\xd0\x94\xd0\xb5\xd0\xbc\xd0\xbe\\demos\r\n", "one line of UTF-8");
	check(ImpWriteLastFolder(g_demos.c_str(), L"\\\\server\\share") && ImpReadLastFolder(g_demos.c_str(), out, kImpPath) &&
		!wcscmp(out, L"\\\\server\\share"), "a network folder");
	const char* const bad[] = { "C:\\a\r\nC:\\b\r\n", "relative\\folder\r\n", "C:\\a\xff\xfe\r\n", "", "\r\n", "C:\\a\tb\r\n" };
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
	{
		put(last, bad[i]);
		check(!ImpReadLastFolder(g_demos.c_str(), out, kImpPath), "a bad file is ignored");
	}
	put(last, "C:\\no newline");
	check(ImpReadLastFolder(g_demos.c_str(), out, kImpPath) && !wcscmp(out, L"C:\\no newline"), "a line without its end");
	put(last, std::string(4000, 'C'));
	check(!ImpReadLastFolder(g_demos.c_str(), out, kImpPath), "too long");
	DeleteFileW(last.c_str());
}

static void test_move_to_free()
{
	const std::wstring a = g_demos + L"\\move_me.srdm";
	put(a, "x");
	wchar_t to[kImpPath];
	check(EdMoveToFree(a.c_str(), g_demos.c_str(), "move_me", to, kImpPath) == 0 && a == to && exists(a), "the name it has already");
	const std::wstring b = g_unsaved + L"\\held.srdm";
	put(b, "y");
	check(EdMoveToFree(b.c_str(), g_demos.c_str(), "move_me", to, kImpPath) == 0 && g_demos + L"\\move_me_2.srdm" == to && get(to) == "y" &&
		get(a) == "x", "a taken name gets the next number");
	DeleteFileW(a.c_str());
	DeleteFileW(to);
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	wchar_t temp[MAX_PATH];
	GetTempPathW(MAX_PATH, temp);
	g_root = std::wstring(temp) + L"srm_import_test_" + std::to_wstring(GetCurrentProcessId());
	remove_tree(g_root);
	make_folder(g_root);
	make_folder(at(L"game"));
	g_demos = at(L"game\\demos");
	g_unsaved = g_demos + L"\\_unsaved";
	make_folder(g_demos);
	make_folder(g_unsaved);

	test_names();
	test_sources();
	test_list();
	test_base_names();
	test_copies();
	test_fallback_names();
	test_leftovers();
	test_projects();
	test_growing_and_long();
	test_summary();
	test_last_folder();
	test_move_to_free();

	remove_tree(g_root);
	if (g_fail) printf("FAILED: %d of %d checks\n", g_fail, g_checks);
	else printf("all ok, %d checks\n", g_checks);
	return g_fail ? 1 : 0;
}
