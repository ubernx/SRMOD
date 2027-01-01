// srm_demo_verify.exe, the front of the offline verifier (design
// F.8). The work is done by srmd::VerifyFile, which the game calls as well, so both give the same report.
//
//   srm_demo_verify <file> [--policy dir] [--json out] [--links dir]
//   srm_demo_verify info <file>
//   srm_demo_verify codes <file>
//   srm_demo_verify policy make --game <dir> --gamedata <dir> --out files_<id>.txt [--keep-hidden]
//
// "codes" prints the chain code of every seal (F.7): demo time, code, number of the seal. The game shows the code of
// the newest seal beside the timer (srm_demos_chain_code 1) and renews it every 10 s, so a video or stream of the run is
// compared with the line of that code.
//
// Exit code: 0 the file was read to the end (whatever the report says), 1 it cannot be read, 3 wrong arguments; for
// policy make 0 the list was written, 1 it was not. The policy folder defaults to "srm_demo_policy" beside the
// program, else "policy" beside it; the links folder to the folder of the file.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "rules/SrmRule.h"
#include "../../xr_3da/srm_demo/rec/SrmIndicator.h"

namespace srmd {
// SrmPolicyMake.cpp. 0: the list was written; 1: it was not (the reason went to 'log').
int PolicyMake(const wchar_t* game, const wchar_t* gamedata, const wchar_t* out_path, bool keep_hidden, FILE* log);
}

using namespace srmd;

namespace {

int Usage()
{
	fputs("usage: srm_demo_verify <file.srdm> [--policy dir] [--json out] [--links dir]\n"
		"       srm_demo_verify info <file.srdm>\n"
		"       srm_demo_verify codes <file.srdm>\n"
		"       srm_demo_verify policy make --game <dir> --gamedata <dir> --out files_<id>.txt [--keep-hidden]\n", stderr);
	return 3;
}

const char* ResultName(int r)
{
	switch (r) {
	case VR_PASS: return "pass";
	case VR_UNKNOWN: return "unknown";
	case VR_FINDING: return "finding";
	default: return "listed";
	}
}

void JsonString(FILE* f, const char* s)
{
	fputc('"', f);
	for (; *s; ++s) {
		const unsigned char c = (unsigned char)*s;
		if (c == '"' || c == '\\')
			fprintf(f, "\\%c", c);
		else if (c == '\n')
			fputs("\\n", f);
		else if (c < 32 || c > 126)
			fprintf(f, "\\u%04x", c);
		else
			fputc(c, f);
	}
	fputc('"', f);
}

class CConsoleOut : public IVerifyOut
{
public:
	CConsoleOut() : m_report(0) {}
	~CConsoleOut() { free(m_report); }
	CConsoleOut(const CConsoleOut&) = delete;
	CConsoleOut& operator=(const CConsoleOut&) = delete;

	void Line(const SVerifyLine& l) override { m_lines.Push(l); }
	void Report(const char* text) override
	{
		fputs(text, stdout);
		free(m_report);
		m_report = _strdup(text);
	}

	bool Json(const wchar_t* path, const wchar_t* file, int result) const
	{
		FILE* f = 0;
		if (_wfopen_s(&f, path, L"wb") != 0 || !f)
			return false;
		// The bare file name only: the folders of the moderator's machine are none of the file's business.
		const wchar_t* name = file;
		for (const wchar_t* p = file; *p; ++p)
			if (*p == L'\\' || *p == L'/')
				name = p + 1;
		char ascii[260];
		size_t i = 0;
		for (; name[i] && i + 1 < sizeof(ascii); ++i)
			ascii[i] = (name[i] >= 32 && name[i] < 127) ? char(name[i]) : '?';
		ascii[i] = 0;
		fputs("{\n  \"file\": ", f);
		JsonString(f, ascii);
		fprintf(f, ",\n  \"result\": %d,\n  \"lines\": [", result);
		for (uint32_t k = 0; k < m_lines.Count(); ++k) {
			const SVerifyLine& l = m_lines[k];
			fprintf(f, "%s\n    { \"rule\": ", k ? "," : "");
			JsonString(f, l.rule);
			fprintf(f, ", \"result\": \"%s\", \"t_us\": %llu, \"text\": ", ResultName(l.result), (unsigned long long)l.t_us);
			JsonString(f, l.text);
			fputs(" }", f);
		}
		fputs("\n  ],\n  \"report\": ", f);
		JsonString(f, m_report ? m_report : "");
		fputs("\n}\n", f);
		return fclose(f) == 0;
	}

private:
	CVerifyArray<SVerifyLine> m_lines;
	char* m_report;
};

// The info text of srmd::InfoFile, line by line: the game prints the same lines (srm_demos_info).
class CInfoOut : public IVerifyOut
{
public:
	void Line(const SVerifyLine& l) override { puts(l.text); }
	void Report(const char*) override {}
};

// The seals that the structure check found good, in file order.
class CCodes : public IStructureOut
{
public:
	explicit CCodes(CVerifyFile& in) : m_in(in), m_open(false)
	{
		SPrologue p;
		m_open = m_scanner.Open(m_in, p);
	}
	CCodes(const CCodes&) = delete;
	CCodes& operator=(const CCodes&) = delete;

	void Block(const SBlockRef& b, bool sealed) override
	{
		uint8_t payload[kSealSize];
		SSealPayload s;
		if (!m_open || !sealed || b.h.type != BT_SEAL || b.h.stored != kSealSize || !m_scanner.Stored(b, payload, sizeof(payload))
			|| !Decode(payload, kSealSize, s))
			return;
		char at[32], code[kChainCodeLength + 1];
		FormatDemoTime(s.t_us, true, at, sizeof(at));
		ChainCode(s.chain, code);
		printf("%s  %s  seal %u\n", at, code, s.index);
	}

private:
	CVerifyFile& m_in;
	CBlockScanner m_scanner;
	bool m_open;
};

int Codes(const wchar_t* path)
{
	CVerifyFile in;
	uint32_t state = ST_IO;
	if (in.Open(path)) {
		CCodes out(in);
		SStructure st;
		state = CheckStructure(in, st, &out, 0);
		if (state == ST_NOT_CLOSED)
			puts("the file is not closed: the codes end at its last seal");
		else if (state != ST_CLOSED && state != ST_NOT_SRDM && state != ST_IO)
			printf("the file is altered at block %u: the codes end before it\n", st.altered_seq);
	}
	if (state == ST_NOT_SRDM || state == ST_IO) {
		fputs("srm_demo_verify: not a demo, or cannot be read\n", stderr);
		return 1;
	}
	return 0;
}

// The policy folder: --policy, else srm_demo_policy beside the program (the folder that ships with the mod, F.8), else
// policy beside the program (the repository layout). The game looks only for srm_demo_policy beside XR_3DA.exe.
const wchar_t* DefaultPolicy(wchar_t* out, size_t cap)
{
	wchar_t* prog = 0;
	if (_get_wpgmptr(&prog) != 0 || !prog || wcslen(prog) >= 260)
		return 0;
	wchar_t exe[260];
	wcscpy_s(exe, prog);
	wchar_t* slash = wcsrchr(exe, L'\\');
	if (!slash)
		return 0;
	*slash = 0;
	static const wchar_t* const kNames[] = { L"srm_demo_policy", L"policy" };
	for (const wchar_t* name : kNames) {
		swprintf_s(out, cap, L"%s\\%s", exe, name);
		const DWORD a = GetFileAttributesW(out);
		if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY))
			return out;
	}
	// Neither exists: the repository name, which loads as an empty policy.
	return out;
}

// policy make --game <dir> --gamedata <dir> --out <file> [--keep-hidden], in any order.
int PolicyMakeArgs(int argc, wchar_t** argv)
{
	const wchar_t* game = 0;
	const wchar_t* gamedata = 0;
	const wchar_t* out = 0;
	bool keep_hidden = false;
	for (int i = 3; i < argc; i += 2) {
		if (wcscmp(argv[i], L"--keep-hidden") == 0) {
			keep_hidden = true;
			--i;		// it has no value
			continue;
		}
		if (i + 1 >= argc)
			return Usage();
		if (wcscmp(argv[i], L"--game") == 0)
			game = argv[i + 1];
		else if (wcscmp(argv[i], L"--gamedata") == 0)
			gamedata = argv[i + 1];
		else if (wcscmp(argv[i], L"--out") == 0)
			out = argv[i + 1];
		else
			return Usage();
	}
	if (!game || !gamedata || !out)
		return Usage();
	return PolicyMake(game, gamedata, out, keep_hidden, stdout);
}

}	// namespace

int wmain(int argc, wchar_t** argv)
{
	if (argc == 3 && wcscmp(argv[1], L"info") == 0) {
		CInfoOut out;
		return InfoFile(argv[2], out);
	}
	if (argc == 3 && wcscmp(argv[1], L"codes") == 0)
		return Codes(argv[2]);
	if (argc >= 3 && wcscmp(argv[1], L"policy") == 0 && wcscmp(argv[2], L"make") == 0)
		return PolicyMakeArgs(argc, argv);
	if (argc < 2 || argv[1][0] == L'-')
		return Usage();

	const wchar_t* file = argv[1];
	const wchar_t* policy = 0;
	const wchar_t* json = 0;
	const wchar_t* links = 0;
	for (int i = 2; i < argc; i += 2) {
		if (i + 1 >= argc)
			return Usage();
		if (wcscmp(argv[i], L"--policy") == 0)
			policy = argv[i + 1];
		else if (wcscmp(argv[i], L"--json") == 0)
			json = argv[i + 1];
		else if (wcscmp(argv[i], L"--links") == 0)
			links = argv[i + 1];
		else
			return Usage();
	}

	wchar_t beside[300];
	if (!policy)
		policy = DefaultPolicy(beside, sizeof(beside) / sizeof(beside[0]));

	SVerifyOptions options = { policy, links, 0, 0 };
	CConsoleOut out;
	const int result = VerifyFile(file, options, out);
	if (json && result != 2 && !out.Json(json, file, result)) {
		fputs("srm_demo_verify: cannot write the json file\n", stderr);
		return 1;
	}
	return result;
}
