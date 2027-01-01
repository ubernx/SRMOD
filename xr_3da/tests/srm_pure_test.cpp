// Test of SrmPureTable.h: the rows, words, texts, refused actions and the queue of srm_pure.
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_pure_test"
//   SRM_TEST_OUT=srm_pure_test_x87 cmd //c "xr_3da\\tests\\build_srm_test.bat srm_pure_test /O2 /arch:SSE /fp:fast /DSRM_TEST_X87_24"

#include <stdio.h>
#include <float.h>
#include "SrmPureTable.h"

using namespace srmpure;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++g_fail; } } while (0)

static int		g_a = 1, g_b = 0, g_helper = 1;
static float	g_f = 0.003f;
static int		g_a_changed = 0, g_b_changed = 0, g_a_at_change = -1, g_b_at_change = -1, g_helper_at_change = -1;
static float	g_f_at_change = -1.f;
static void		a_changed()	{ ++g_a_changed; g_a_at_change = g_a; g_b_at_change = g_b; g_helper_at_change = g_helper; g_f_at_change = g_f; }
static void		b_changed()	{ ++g_b_changed; }

// A setting without a variable: it is read as text and set by a call.
static char		g_step[64] = "50.00000";
static int		g_applied = 0;
static void		step_apply(const char* text)					{ strcpy_s(g_step, sizeof(g_step), text ? text : "100.00000"); ++g_applied; }
static void		read_text(const char* name, char* out, unsigned cap)
{
	CHECK(!strcmp(name, "step"));
	strcpy_s(out, cap, g_step);
}

static unsigned	bits(float f)	{ unsigned u; memcpy(&u, &f, 4); return u; }

static SRow row(const char* name, void* var, unsigned pure, unsigned flags = 0, void (*changed)() = 0, void (*apply)(const char*) = 0)
{
	SRow r;
	memset(&r, 0, sizeof(r));
	r.name = name; r.var = var; r.pure_word = pure; r.flags = flags; r.changed = changed; r.apply_text = apply;
	return r;
}

static void fill(CTable& t)
{
	CHECK(t.AddRow(row("a", &g_a, 0, 0, a_changed)));
	CHECK(t.AddRow(row("b", &g_b, 0, 0, b_changed)));
	CHECK(t.AddRow(row("helper", &g_helper, 0, kHelper)));
	CHECK(t.AddRow(row("f", &g_f, 0, kHelper | kFloat)));
	CHECK(t.AddRow(row("step", 0, bits(100.f), kText, 0, step_apply)));
	t.SetReader(read_text);
}

static void test_switch()
{
	static CTable t;
	fill(t);
	CHECK(t.Rows() == 5 && t.Find("f") == 3 && t.Find("F") < 0 && t.Find("") < 0);
	CHECK(t.Active(0) && !t.Active(1) && !t.Active(2) && !t.Active(3) && t.Active(4));

	t.Engage();
	CHECK(t.On());
	CHECK(g_a == 0 && g_b == 0 && g_helper == 0 && g_f == 0.f && !strcmp(g_step, "100.00000") && g_applied == 1);
	CHECK(t.Row(0).user == 1 && t.Row(1).user == 0 && t.Row(2).user == 1 && t.Row(3).user == bits(0.003f) && !strcmp(t.Row(4).text, "50.00000"));
	// "changed" only where the value moved, and after every row is set: the later rows were not at the stock value
	CHECK(g_a_changed == 1 && g_b_changed == 0 && g_a_at_change == 0 && g_helper_at_change == 0 && g_f_at_change == 0.f);
	for (int i = 0; i < t.Rows(); ++i) CHECK(!t.Active(i));
	CHECK(t.UserDiffers(0) && !t.UserDiffers(1) && t.UserDiffers(2) && t.UserDiffers(4));

	t.Engage();										// a second one changes nothing
	CHECK(t.Row(0).user == 1 && g_a_changed == 1 && g_applied == 1);

	// what the player sets while pure
	t.Row(1).user = 1;
	t.SetText(4, "25");
	CHECK(g_b == 0 && !strcmp(g_step, "100.00000") && t.UserDiffers(4));
	t.SetText(4, "100");
	CHECK(!t.UserDiffers(4));
	t.SetText(4, "25");

	t.Release();
	CHECK(!t.On());
	CHECK(g_a == 1 && g_b == 1 && g_helper == 1 && g_f == 0.003f && !strcmp(g_step, "25") && g_applied == 2);
	CHECK(g_a_changed == 2 && g_b_changed == 1);
	CHECK(g_a_at_change == 1 && g_b_at_change == 1 && g_helper_at_change == 1 && g_f_at_change == 0.003f);
	t.Release();
	CHECK(g_applied == 2 && g_a_changed == 2);

	// the player's value is the stock value: no call in either direction
	g_b = 0;
	t.Engage();
	for (int i = 0; i < t.Rows(); ++i) { CHECK(!t.Row(i).told); t.Row(i).told = true; }
	t.Release();
	CHECK(g_a_changed == 4 && g_b_changed == 1);
	// every switch to 1 tells the player again
	t.Engage();
	for (int i = 0; i < t.Rows(); ++i) CHECK(!t.Row(i).told);
	t.Release();
	CHECK(g_a_changed == 6 && g_b_changed == 1);
	g_b = 1;

	// a text at its stock value is not applied
	strcpy_s(g_step, sizeof(g_step), "100.00000");
	g_applied = 0;
	t.Engage();
	t.Release();
	CHECK(g_applied == 0 && !strcmp(g_step, "100.00000"));

	// fifty times: the same words
	for (int i = 0; i < 50; ++i) { t.Engage(); CHECK(g_a == 0); t.Release(); CHECK(g_a == 1 && g_f == 0.003f); }
}

static void test_add()
{
	static CTable t;
	int one = 5, other = 6, late = 7;
	CHECK(t.AddRow(row("x", &one, 0)));
	CHECK(t.AddRow(row("x", &other, 1)));			// the same name: the second replaces the first
	CHECK(t.Rows() == 1 && t.Row(0).var == &other);
	t.Engage();
	CHECK(one == 5 && other == 1);
	CHECK(t.AddRow(row("late", &late, 0)));			// a row that comes while pure is pure at once
	CHECK(late == 0 && t.Row(1).user == 7);
	t.Release();
	CHECK(other == 6 && late == 7);
	static int many[kRows + 1];
	static char names[kRows + 1][8];
	int added = t.Rows();
	for (int i = 0; i <= kRows; ++i)
	{
		sprintf_s(names[i], sizeof(names[i]), "n%d", i);
		if (t.AddRow(row(names[i], &many[i], 0))) ++added;
	}
	CHECK(added == kRows && t.Rows() == kRows);
}

static int g_exempt = 0;
static int exempt()	{ return g_exempt; }

static void test_refused()
{
	static CTable t;
	CHECK(t.AddRefused("tool_run", 0) && t.AddRefused("ed*", 0) && t.AddRefused("test_*", exempt) && t.AddRefused("ed_shot", exempt) && t.AddRefused("+trail", 0));
	CHECK(t.Refuses("tool_run", false) && !t.Refuses("tool_runs", false) && !t.Refuses("tool_ru", false) && t.Refuses("+trail", false));
	CHECK(t.Refuses("ed", false) && t.Refuses("ed_open", false) && !t.Refuses("e", false) && !t.Refuses("", false));
	// a command that writes a line into the configuration is never refused
	CHECK(!t.Refuses("ed_scale", true) && !t.Refuses("tool_run", true));
	CHECK(t.Refuses("test_input", false) && t.Refuses("ed_shot", false));
	g_exempt = 1;
	CHECK(!t.Refuses("test_input", false) && t.Refuses("ed_open", false));
	CHECK(!t.Refuses("ed_shot", false));			// the full name goes before the prefix
	int added = 5;
	for (int i = 0; i < kRefused + 3; ++i) if (t.AddRefused("z", 0)) ++added;
	CHECK(added == kRefused);
}

static void test_hash()
{
	static CTable t;
	g_a = 1; g_b = 0; strcpy_s(g_step, sizeof(g_step), "50.00000");
	fill(t);
	const unsigned long long h0 = t.Hash();
	CHECK(h0 == t.Hash());
	g_b = 1;	const unsigned long long h1 = t.Hash();	CHECK(h1 != h0);
	g_b = 0;	CHECK(t.Hash() == h0);
	step_apply("60");	CHECK(t.Hash() != h0);
	step_apply("50.00000");	CHECK(t.Hash() == h0);
	t.Engage();
	const unsigned long long p0 = t.Hash();	CHECK(p0 != h0);
	t.Row(1).user = 1;	CHECK(t.Hash() != p0);
	t.Row(1).user = 0;	CHECK(t.Hash() == p0);
	t.SetText(4, "33");	CHECK(t.Hash() != p0);
	t.Release();
}

static void test_text()
{
	static CTable t;
	fill(t);
	t.Engage();
	char big[300];
	memset(big, '7', sizeof(big)); big[299] = 0;
	t.SetText(4, big);
	CHECK(strlen(t.Row(4).text) == kTextCap - 1);
	t.SetText(4, "100.0");
	t.Release();
}

static void test_queue()
{
	static CTextQueue q;
	char out[CTextQueue::kLength];
	CHECK(!q.Pop(out));
	for (int round = 0; round < 3; ++round)
	{
		for (int i = 0; i < CTextQueue::kTexts; ++i) { char s[16]; sprintf_s(s, sizeof(s), "c %d", i); CHECK(q.Push(s, "")); }
		CHECK(!q.Push("full", ""));
		for (int i = 0; i < CTextQueue::kTexts; ++i) { char s[16]; sprintf_s(s, sizeof(s), "c %d", i); CHECK(q.Pop(out) && !strcmp(out, s)); }
		CHECK(!q.Pop(out));
	}
	CHECK(q.Push("name", "1 2") && q.Pop(out) && !strcmp(out, "name 1 2"));
	static char big[CTextQueue::kLength + 10];
	memset(big, 'x', sizeof(big) - 1);
	CHECK(!q.Push("name", big) && !q.Pop(out));		// a text that does not fit is not cut
}

int main()
{
#ifdef SRM_TEST_X87_24
	unsigned word;
	_controlfp_s(&word, _PC_24, _MCW_PC);
#endif
	test_switch(); test_add(); test_refused(); test_hash(); test_text(); test_queue();
	if (g_fail) { printf("FAILED: %d\n", g_fail); return 1; }
	printf("ALL PASSED\n");
	return 0;
}
