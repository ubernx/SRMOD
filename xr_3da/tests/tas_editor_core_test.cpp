// Standalone unit test of the TAS editor's core: the path container, the editor model's fake,
// node views and chips (not part of any vcxproj). Build and run from the root of the repository
// (Git Bash):
//   cmd //c "xr_3da\\tests\\build_test.bat tas_editor_core_test" && intermediate/tas_tests_bin/tas_editor_core_test.exe
// The last line of a passing run is "all ok".
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include "../TASScriptGrammar.h"
#include "core/TasEdDocument.inl"
#include "core/TasEdPath.inl"
#include "core/TasEdHorizon.inl"
#include "core/TasEdScriptText.inl"
#include "core/TasEdNodeView.inl"
#include "core/TasEdViewState.inl"
#include "core/TasEdCheckpointPolicy.h"
#include "core/TasEdPhysRule.h"
#include "tas_fake_model.h"
#include "core/TasEdRunCheck.h"

using namespace tased;

static int g_fail = 0;          // failed checks of the whole run
static int g_test_fail = 0;     // failed checks of the running test

static void check(bool ok, const char* what, int line)
{
	if (ok) return;
	printf("  FAIL line %d: %s\n", line, what);
	++g_test_fail;
}
#define CHECK(cond) check((cond), #cond, __LINE__)

static void run(const char* name, void (*test)())
{
	g_test_fail = 0;
	test();
	printf("%s: %s\n", g_test_fail ? "FAIL" : "ok", name);
	g_fail += g_test_fail;
}

static unsigned fnv(const std::string& text)
{
	unsigned h = 2166136261u;
	for (size_t i = 0; i < text.size(); ++i) { h ^= (unsigned char)text[i]; h *= 16777619u; }
	return h;
}

static SSample sample(unsigned long long tick, unsigned long long steps, unsigned time_ms, float x, int airborne)
{
	SSample s;
	memset(&s, 0, sizeof(s));
	s.tick = tick; s.steps = steps; s.time_ms = time_ms;
	s.pos[0] = x; s.pos[1] = 2.f; s.pos[2] = 3.f;
	s.vel[0] = 0.5f; s.vel[1] = 0.f; s.vel[2] = -0.5f;
	s.yaw = 0.25f; s.pitch = -0.5f; s.mstate = 1; s.mstate_wishful = 3; s.airborne = airborne;
	s.health = 1.f; s.power = 0.75f; s.flags = 1;     // not part of the trace line
	return s;
}

static CPath three_samples(unsigned long long tick, unsigned long long steps, unsigned time_ms)
{
	CPath p;
	p.Push(sample(tick, steps, time_ms, 1.f, 0));
	p.Push(sample(tick + 1, steps + 1, time_ms + 10, 1.5f, 1));
	p.Push(sample(tick + 2, steps + 2, time_ms + 20, 2.f, 1));
	return p;
}

static void path_hash()
{
	const CPath p = three_samples(1000, 2000, 50000);
	CHECK(p.Size() == 3 && p.At(1).pos[0] == 1.5f);
	const std::string lines =
		"0 0 0 3F800000 40000000 40400000 3F000000 00000000 BF000000 3E800000 BF000000 1 3 0"
		"1 1 10 3FC00000 40000000 40400000 3F000000 00000000 BF000000 3E800000 BF000000 1 3 1"
		"2 2 20 40000000 40000000 40400000 3F000000 00000000 BF000000 3E800000 BF000000 1 3 1";
	CHECK(p.Hash() == fnv(lines));
	CHECK(three_samples(7, 9, 11).Hash() == p.Hash());       // relative to sample 0
	CPath q = p;
	q.Truncate(2);
	CHECK(q.Size() == 2);
	q.Clear();
	CHECK(q.Size() == 0 && q.Hash() == 2166136261u);
}

// The run check's hashes (plan 2026-12-03-tas-loot-live-vs-true, R): HashPrefix over [0, count) is Hash of the path cut
// there, the block prefixes are the hashes of the first k * block samples, and the same lines through CRunHasher (the
// engine's in-memory hash) give the same values.
static CPath ten_samples(unsigned long long tick, unsigned long long steps, unsigned time_ms);

static void path_hash_prefix()
{
	const CPath p = ten_samples(1000, 2000, 50000);
	std::vector<unsigned> prefix;
	CHECK(p.HashPrefix(p.Size(), 0, prefix) == p.Hash() && prefix.empty());
	CPath cut = p;
	cut.Truncate(7);
	CHECK(p.HashPrefix(7, 3, prefix) == cut.Hash() && prefix.size() == 2);
	CPath three = p, six = p;
	three.Truncate(3);
	six.Truncate(6);
	CHECK(prefix[0] == three.Hash() && prefix[1] == six.Hash());
	CHECK(p.HashPrefix(99, 0, prefix) == p.Hash());           // a count beyond the path is the whole path
	CRunHasher hasher;
	hasher.Begin(3);
	const std::string lines[3] = {
		"0 0 0 3F800000 40000000 40400000 3F000000 00000000 BF000000 3E800000 BF000000 1 3 0",
		"1 1 10 3FC00000 40000000 40400000 3F000000 00000000 BF000000 3E800000 BF000000 1 3 1",
		"2 2 20 40000000 40000000 40400000 3F000000 00000000 BF000000 3E800000 BF000000 1 3 1" };
	for (int i = 0; i < 3; ++i) hasher.Add(lines[i].c_str());
	CHECK(hasher.hash == three_samples(1000, 2000, 50000).Hash() && hasher.records == 3 && hasher.prefix.size() == 1 && hasher.prefix[0] == hasher.hash);
	// The extra fields leave the hash (they are not in the trace line).
	CPath q = three_samples(1000, 2000, 50000), r;
	for (size_t i = 0; i < q.Size(); ++i) { SSample s = q.At(i); s.weight = 3.f; s.items = 9; s.bag = 7; r.Push(s); }
	CHECK(r.HashPrefix(3, 100, prefix) == q.Hash() && prefix.empty());
}

static void path_first_difference()
{
	const CPath a = three_samples(1000, 2000, 50000);
	std::string field = "x";
	CHECK(CPath::FirstDifference(a, a, 3, field) == -1 && field.empty());
	CHECK(CPath::FirstDifference(a, three_samples(5, 6, 7), 3, field) == -1);   // a constant offset in tick, steps and time
	CPath b;
	for (size_t i = 0; i < 3; ++i) {
		SSample s = a.At(i);
		if (i == 1) s.pos[1] = 2.5f;
		b.Push(s);
	}
	CHECK(CPath::FirstDifference(a, b, 3, field) == 1 && field == "pos.y");
	CHECK(CPath::FirstDifference(a, b, 1, field) == -1);
	CPath c;
	for (size_t i = 0; i < 3; ++i) {
		SSample s = a.At(i);
		if (i == 2) s.yaw = 0.3f;
		if (i == 2) s.health = 0.f;      // not compared
		c.Push(s);
	}
	CHECK(CPath::FirstDifference(a, c, 3, field) == 2 && field == "yaw");
	CPath shorter = a;
	shorter.Truncate(2);
	CHECK(CPath::FirstDifference(a, shorter, 3, field) == 2 && field == "length");
	CHECK(CPath::FirstDifference(a, shorter, 2, field) == -1);
}

// Ten samples one tick apart, starting at the given absolute values.
static CPath ten_samples(unsigned long long tick, unsigned long long steps, unsigned time_ms)
{
	CPath p;
	for (int i = 0; i < 10; ++i)
		p.Push(sample(tick + i, steps + i, time_ms + 10 * i, 1.f + 0.5f * i, i & 1));
	return p;
}

// The judges of a live run with the blast tolerance of Verify (N18) the test sets: null is today's call. Every tolerance the
// tests below run with is off (from -1, or a position limit of 0), so each must give today's result and use nothing.
static const SBlastTolerance* g_blast_tol = 0;

static ECompareResult CompareForStatusT(const CPath& predicted, EHorizon horizon, const CPath& live, SCompare& out)
{
	if (!g_blast_tol) return CompareForStatus(predicted, horizon, live, out);
	SBlastSeen seen;
	const ECompareResult r = CompareForStatus(predicted, horizon, live, out, g_blast_tol, &seen);
	CHECK(!seen.used && seen.tick == -1);
	return r;
}

static ELiveVerdict JudgeLiveRunT(const CPath& predicted, EHorizon horizon, const CPath& live, ELiveEnd end, SCompare& out)
{
	if (!g_blast_tol) return JudgeLiveRun(predicted, horizon, live, end, out);
	SBlastSeen seen;
	const ELiveVerdict r = JudgeLiveRun(predicted, horizon, live, end, out, g_blast_tol, &seen);
	CHECK(!seen.used && seen.tick == -1);
	return r;
}

static void compare_for_status()
{
	const CPath predicted = ten_samples(1000, 2000, 50000);
	SCompare out;

	// Identical and the prediction complete: verified, whatever the live run's absolute ticks.
	CHECK(CompareForStatusT(predicted, eHorizonEnd, ten_samples(7, 9, 11), out) == eCompareVerified);
	CHECK(out.status == eCompareVerified && out.tick == -1 && out.field.empty() && out.horizon_tick == -1);

	// Identical up to an item horizon of the prediction; the live run went on beyond it but its sample
	// of the horizon tick ran no further cell than the prediction's: every predicted tick is compared
	// (fix round 2 of plan 3 task 14).
	CPath to_item = predicted;
	to_item.Truncate(6);
	CHECK(CompareForStatusT(to_item, eHorizonItem, predicted, out) == eCompareVerifiedToHorizon);
	CHECK(out.tick == -1 && out.horizon_tick == 5);
	// The live run's sample of the horizon tick ran a cell past the prediction's: it executed the item
	// there, and the ticks before it are compared.
	CPath ran_item;
	for (size_t i = 0; i < predicted.Size(); ++i) {
		SSample s = predicted.At(i);
		if (i == 5) s.cell_end += 1;
		ran_item.Push(s);
	}
	CHECK(CompareForStatusT(to_item, eHorizonItem, ran_item, out) == eCompareVerifiedToHorizon);
	CHECK(out.tick == -1 && out.horizon_tick == 4);

	// The yaw differs at index 7.
	CPath yaw;
	for (size_t i = 0; i < predicted.Size(); ++i) {
		SSample s = predicted.At(i);
		if (i == 7) s.yaw = 0.251f;
		yaw.Push(s);
	}
	CHECK(CompareForStatusT(predicted, eHorizonEnd, yaw, out) == eCompareDiffers);
	CHECK(out.status == eCompareDiffers && out.tick == 7 && out.field == "yaw");

	// The live run is shorter than the prediction: it left the path where it ended.
	CPath shorter = predicted;
	shorter.Truncate(4);
	CHECK(CompareForStatusT(predicted, eHorizonEnd, shorter, out) == eCompareDiffers);
	CHECK(out.tick == 4 && out.field == "length");

	// No live samples at all.
	CHECK(CompareForStatusT(predicted, eHorizonEnd, CPath(), out) == eCompareDiffers && out.tick == 0);
}

// A live run that ended early is compared over the ticks it covered (fix round 1 of Task 9).
static void judge_live_run()
{
	const CPath predicted = ten_samples(1000, 2000, 50000);
	SCompare out;
	CPath shorter = predicted;
	shorter.Truncate(4);

	// Stopped by request, agreeing so far: the verification stays as it was.
	CHECK(JudgeLiveRunT(predicted, eHorizonEnd, shorter, eLiveEndRequest, out) == eVerdictUnchanged);
	CHECK(out.tick == 3 && out.field.empty());

	// At a level changer, agreeing so far: verified.
	CHECK(JudgeLiveRunT(predicted, eHorizonEnd, shorter, eLiveEndChanger, out) == eVerdictVerified);
	CHECK(out.tick == 3 && out.field.empty());

	// A live Yes where the prediction answers No later (a rejected mark at or after the last live sample)
	// differs in "level change"; a rejected mark before it does not matter.
	{
		CPath rejected = predicted;
		SSample r = rejected.At(6);
		r.notices |= kNoticeLevelChangeRejected;
		rejected.Truncate(6);
		rejected.Push(r);
		for (size_t i = 7; i < predicted.Size(); ++i) rejected.Push(predicted.At(i));
		CHECK(JudgeLiveRunT(rejected, eHorizonEnd, shorter, eLiveEndChanger, out) == eVerdictDiffers && out.tick == 6 && out.field == "level change");
		CPath early = predicted;
		SSample e = early.At(1);
		e.notices |= kNoticeLevelChangeRejected;
		early.Truncate(1);
		early.Push(e);
		for (size_t i = 2; i < predicted.Size(); ++i) early.Push(predicted.At(i));
		CHECK(JudgeLiveRunT(early, eHorizonEnd, shorter, eLiveEndChanger, out) == eVerdictVerified);
	}

	// A difference within the covered ticks is a difference, however the run ended.
	CPath yaw;
	for (size_t i = 0; i < 4; ++i) {
		SSample s = predicted.At(i);
		if (i == 2) s.yaw = 0.251f;
		yaw.Push(s);
	}
	CHECK(JudgeLiveRunT(predicted, eHorizonEnd, yaw, eLiveEndRequest, out) == eVerdictDiffers && out.tick == 2 && out.field == "yaw");
	CHECK(JudgeLiveRunT(predicted, eHorizonEnd, yaw, eLiveEndChanger, out) == eVerdictDiffers && out.tick == 2 && out.field == "yaw");

	// A run that ended with its script is judged as before: shorter differs at its end.
	CHECK(JudgeLiveRunT(predicted, eHorizonEnd, shorter, eLiveEndScript, out) == eVerdictDiffers && out.tick == 4 && out.field == "length");
	CHECK(JudgeLiveRunT(predicted, eHorizonEnd, predicted, eLiveEndScript, out) == eVerdictVerified);

	// A run stopped by request after the prediction ended covers all of it: judged as a complete run.
	CHECK(JudgeLiveRunT(predicted, eHorizonEnd, predicted, eLiveEndRequest, out) == eVerdictVerified);

	// The actor died (fix round 2 of Task 10): judged like a run stopped by request; a death the
	// prediction has at the same tick covers all of it.
	CHECK(JudgeLiveRunT(predicted, eHorizonEnd, shorter, eLiveEndDeath, out) == eVerdictUnchanged && out.tick == 3);
	CHECK(JudgeLiveRunT(predicted, eHorizonEnd, yaw, eLiveEndDeath, out) == eVerdictDiffers && out.tick == 2 && out.field == "yaw");
	CHECK(JudgeLiveRunT(predicted, eHorizonDeath, predicted, eLiveEndDeath, out) == eVerdictVerifiedToHorizon && out.horizon_tick == 9);

	// Ran past the prediction: longer than a prediction that ends with the script, it differs in length
	// at the first tick past it; a difference within the prediction is reported first; a prediction
	// that ends at another horizon is verified to it.
	CPath longer = predicted;
	for (int i = 10; i < 13; ++i)
		longer.Push(sample(1000 + i, 2000 + i, 50000 + 10 * i, 1.f + 0.5f * i, i & 1));
	CHECK(JudgeLiveRunT(predicted, eHorizonEnd, longer, eLiveEndPast, out) == eVerdictDiffers && out.tick == 10 && out.field == "length");
	CPath longer_yaw;
	for (size_t i = 0; i < longer.Size(); ++i) {
		SSample s = longer.At(i);
		if (i == 5) s.yaw = 0.251f;
		longer_yaw.Push(s);
	}
	CHECK(JudgeLiveRunT(predicted, eHorizonEnd, longer_yaw, eLiveEndPast, out) == eVerdictDiffers && out.tick == 5 && out.field == "yaw");
	CHECK(JudgeLiveRunT(predicted, eHorizonStall, longer, eLiveEndPast, out) == eVerdictVerifiedToHorizon && out.horizon_tick == 9);
	// A longer run that ended with its script stays verified, as before.
	CHECK(JudgeLiveRunT(predicted, eHorizonEnd, longer, eLiveEndScript, out) == eVerdictVerified);

	// An item horizon (fix rounds 1 and 2 of plan 3 task 14): the live run executed the item on the
	// horizon tick when its sample of that tick ran a cell past the prediction's (the frozen run stands
	// at its break cell there); that tick is then not compared, whatever the lengths. A difference
	// before it still differs. A live run whose sample of the horizon tick ran no further cell did not
	// execute the item, and every predicted tick is compared.
	CPath longer_item = longer;
	SSample item_tick = longer_item.At(9);
	item_tick.mstate_wishful ^= 1u;
	item_tick.cell_end += 1;
	longer_item.Truncate(9);
	longer_item.Push(item_tick);
	for (size_t i = 10; i < longer.Size(); ++i)
		longer_item.Push(longer.At(i));
	CHECK(JudgeLiveRunT(predicted, eHorizonItem, longer_item, eLiveEndPast, out) == eVerdictVerifiedToHorizon && out.horizon_tick == 8);
	CHECK(JudgeLiveRunT(predicted, eHorizonItem, longer_yaw, eLiveEndPast, out) == eVerdictDiffers && out.tick == 5 && out.field == "yaw");
	CHECK(JudgeLiveRunT(predicted, eHorizonItem, predicted, eLiveEndScript, out) == eVerdictVerifiedToHorizon && out.horizon_tick == 9);
	CHECK(JudgeLiveRunT(predicted, eHorizonStall, longer_item, eLiveEndPast, out) == eVerdictDiffers && out.tick == 9 && out.field == "mstate_wishful");
	// A stall horizon (design 2026-11-25-tas-pulses-keep-prediction, 10): a live run that stopped by request or with
	// its script over the whole path is verified to the horizon tick; a shorter one leaves the verification as it was.
	CHECK(JudgeLiveRunT(predicted, eHorizonStall, predicted, eLiveEndRequest, out) == eVerdictVerifiedToHorizon && out.horizon_tick == (int)predicted.Size() - 1);
	CHECK(JudgeLiveRunT(predicted, eHorizonStall, shorter, eLiveEndRequest, out) == eVerdictUnchanged && out.tick == (int)shorter.Size() - 1);
	CHECK(JudgeLiveRunT(predicted, eHorizonStall, predicted, eLiveEndScript, out) == eVerdictVerifiedToHorizon);
	// (a) An item both runs stop before, reached one tick late by a longer live run: its sample of the
	// horizon tick differs and ran no further cell. Tick 9 is compared and differs.
	CPath late_item = longer_item;
	late_item.Truncate(9);
	item_tick.cell_end -= 1;
	late_item.Push(item_tick);
	for (size_t i = 10; i < longer.Size(); ++i)
		late_item.Push(longer.At(i));
	CHECK(JudgeLiveRunT(predicted, eHorizonItem, late_item, eLiveEndPast, out) == eVerdictDiffers && out.tick == 9 && out.field == "mstate_wishful");
	// (b) The live run executed the item and was stopped on that tick: equal lengths, tick 9 not compared.
	CPath equal_item = longer_item;
	equal_item.Truncate(10);
	CHECK(JudgeLiveRunT(predicted, eHorizonItem, equal_item, eLiveEndRequest, out) == eVerdictVerifiedToHorizon && out.horizon_tick == 8);
	CHECK(JudgeLiveRunT(predicted, eHorizonItem, equal_item, eLiveEndScript, out) == eVerdictVerifiedToHorizon && out.horizon_tick == 8);
	// (c) The item is on tick 0 and the live run executed it there: no tick is compared, which proves
	// nothing, so the verification stays as it was (out.tick -1: no tick was compared).
	CPath at_zero = predicted;
	at_zero.Truncate(1);
	CPath ran_zero;
	SSample zero = predicted.At(0);
	zero.mstate_wishful ^= 1u;
	zero.cell_end += 1;
	ran_zero.Push(zero);
	for (size_t i = 1; i < longer.Size(); ++i)
		ran_zero.Push(longer.At(i));
	CHECK(JudgeLiveRunT(at_zero, eHorizonItem, ran_zero, eLiveEndPast, out) == eVerdictUnchanged && out.tick == -1 && out.horizon_tick == -1 && out.field.empty());
	// The same tick 0 without the item run there is compared and differs.
	zero.cell_end -= 1;
	CPath late_zero;
	late_zero.Push(zero);
	for (size_t i = 1; i < longer.Size(); ++i)
		late_zero.Push(longer.At(i));
	CHECK(JudgeLiveRunT(at_zero, eHorizonItem, late_zero, eLiveEndPast, out) == eVerdictDiffers && out.tick == 0 && out.field == "mstate_wishful");
}

// A live run that stopped at its break cell (eLiveEndBreak) while the prediction goes on past it.
static void judge_live_break()
{
	const CPath predicted = ten_samples(1000, 2000, 50000);
	SCompare out;
	CPath live = predicted;
	live.Truncate(4);
	// Agreeing, the prediction far past the break: unchanged, the last agreeing tick, at_break.
	CHECK(JudgeLiveRunT(predicted, eHorizonEnd, live, eLiveEndBreak, out) == eVerdictUnchanged && out.tick == 3 && out.at_break
		&& out.horizon_tick == -1 && out.field.empty());
	// A difference before the break: differs there.
	CPath yaw;
	for (size_t i = 0; i < live.Size(); ++i) { SSample s = live.At(i); if (i == 2) s.yaw = 0.251f; yaw.Push(s); }
	CHECK(JudgeLiveRunT(predicted, eHorizonEnd, yaw, eLiveEndBreak, out) == eVerdictDiffers && out.tick == 2 && out.field == "yaw" && out.at_break);
	// The prediction ends one tick past the break: verified to the last compared tick.
	CPath nine = predicted;
	nine.Truncate(9);
	CHECK(JudgeLiveRunT(predicted, eHorizonEnd, nine, eLiveEndBreak, out) == eVerdictVerifiedToHorizon && out.horizon_tick == 8 && out.at_break);
	// A break on tick 0: nothing compared.
	CPath none;
	none.Push(predicted.At(0));
	CPath ran_zero = predicted;
	{ CPath p; SSample s = predicted.At(0); s.cell_end += 3; p.Push(s); for (size_t i = 1; i < predicted.Size(); ++i) p.Push(predicted.At(i)); ran_zero = p; }
	CHECK(JudgeLiveRunT(ran_zero, eHorizonEnd, none, eLiveEndBreak, out) == eVerdictUnchanged && out.tick == -1 && out.at_break);
	// The prediction ran a cell past the break in the break tick: that tick is left out of the comparison.
	CPath ran_past = predicted;
	{ CPath p; for (size_t i = 0; i < predicted.Size(); ++i) { SSample s = predicted.At(i); if (i == 3) s.cell_end += 1; p.Push(s); } ran_past = p; }
	CPath live4;
	for (size_t i = 0; i < 4; ++i) { SSample s = ran_past.At(i); if (i == 3) { s.cell_end -= 1; s.mstate_wishful ^= 1u; } live4.Push(s); }
	CHECK(JudgeLiveRunT(ran_past, eHorizonEnd, live4, eLiveEndBreak, out) == eVerdictUnchanged && out.tick == 2 && out.at_break);
	// The prediction stops first (a frozen item horizon in the break tick), and both stopping at one cell: judged as eLiveEndScript.
	CPath item_pred = predicted;
	item_pred.Truncate(4);
	CPath live_item = predicted;
	live_item.Truncate(4);
	{ SSample s = live_item.At(3); s.cell_end += 1; CPath p; for (size_t i = 0; i < 3; ++i) p.Push(live_item.At(i)); p.Push(s); live_item = p; }
	SCompare want;
	CHECK(JudgeLiveRunT(item_pred, eHorizonItem, live_item, eLiveEndBreak, out) == JudgeLiveRunT(item_pred, eHorizonItem, live_item, eLiveEndScript, want)
		&& out.status == want.status && out.tick == want.tick && out.horizon_tick == want.horizon_tick && !out.at_break);
	CHECK(JudgeLiveRunT(item_pred, eHorizonEnd, item_pred, eLiveEndBreak, out) == eVerdictVerified && !out.at_break);
	// A live run longer than the prediction, at its break: the prediction stops first.
	CPath longer = predicted;
	for (int i = 10; i < 13; ++i) longer.Push(sample(1000 + i, 2000 + i, 50000 + 10 * i, 1.f + 0.5f * i, i & 1));
	CHECK(JudgeLiveRunT(predicted, eHorizonEnd, longer, eLiveEndBreak, out) == JudgeLiveRunT(predicted, eHorizonEnd, longer, eLiveEndScript, want)
		&& out.tick == want.tick && !out.at_break);
}

// The ticks of all wait items of the model's document.
static std::vector<int> wait_ticks(const CFakeModel& m)
{
	std::vector<int> out;
	for (size_t i = 0; i < m.Document().items.size(); ++i)
		if (m.Document().items[i].kind == eItemWait) out.push_back(m.TokenTick((int)i));
	return out;
}

static void fake_model_edit_moves_nodes()
{
	CFakeModel m;
	CHECK(!m.Document().read_only && !m.Dirty() && !m.CanUndo());
	SStatusView st;
	m.Status(st);
	CHECK(st.status == eStatusPredicted && st.horizon == eHorizonEnd && st.verify == eVerifyNever && st.unvouched_from == UINT_MAX);
	CHECK(st.tick + 1 == m.SampleCount() && m.SimulatedTo() == m.SampleCount());

	std::vector<SNodeView> views;
	BuildNodeViews(m, views);
	int strafe2 = -1, seen = 0;
	for (size_t i = 0; i < views.size(); ++i)
		if (views[i].strafed && ++seen == 2) strafe2 = views[i].takeoff_node;
	CHECK(strafe2 > 0);
	if (strafe2 <= 0) return;
	std::vector<SNode> nodes;
	BuildNodes(m.Document(), nodes);
	const int timer = nodes[strafe2].wait_item;
	CHECK(m.Document().items[timer].info.opcode == tasg::opWaitPH);

	const std::vector<int> before = wait_ticks(m);
	const unsigned doc_rev = m.DocumentRevision(), path_rev = m.PathRevision();
	CHECK(m.Apply(MakeEdit(eEditSetValue, timer, 0, 0, m.Document().items[timer].info.value + 10.f)));
	CHECK(m.DocumentRevision() != doc_rev && m.PathRevision() != path_rev && m.Dirty() && m.CanUndo());
	const std::vector<int> after = wait_ticks(m);
	CHECK(before.size() == after.size());
	int timer_ordinal = 0;
	for (int i = 0; i < timer; ++i) if (m.Document().items[i].kind == eItemWait) ++timer_ordinal;
	for (size_t i = 0; i < before.size() && i < after.size(); ++i) {
		if ((int)i < timer_ordinal) CHECK(after[i] == before[i]);
		else CHECK(before[i] >= 0 && after[i] == before[i] + 10);
	}
	CHECK(m.SampleCount() > 0);

	CHECK(m.Undo() && !m.Dirty() && wait_ticks(m) == before && m.CanRedo());
	CHECK(m.Redo() && wait_ticks(m) == after);
	CHECK(m.Save() && !m.Dirty() && m.SavedText() == WriteScript(m.Document()));
	std::string text; int kind = -1;
	CHECK(m.TakeToast(text, kind) && text == "Saved" && kind == 0 && !m.TakeToast(text, kind));

	// a drag is one undo step
	m.BeginEditGroup();
	CHECK(m.Apply(MakeEdit(eEditSetValue, timer, 0, 0, 3.f)));
	CHECK(m.Apply(MakeEdit(eEditSetValue, timer, 0, 0, 4.f)));
	m.EndEditGroup();
	CHECK(m.Undo() && !m.Dirty());
	std::string error;
	CHECK(!m.Apply(MakeEdit(eEditDeleteNode, 0), &error) && !error.empty());

	m.Verify();
	m.Status(st);
	CHECK(st.verify == eVerifyVerified && m.LiveSampleCount() == m.SampleCount());
	CHECK(m.Apply(MakeEdit(eEditSetValue, timer, 0, 0, 5.f)));
	m.Status(st);
	CHECK(st.verify == eVerifyNever);       // X3: a text change returns verification to NOT VERIFIED

	m.Seek(100000);
	CHECK(m.Playhead() + 1 == m.SampleCount());
	m.Step(-5);
	CHECK(m.Playhead() + 6 == m.SampleCount());
	m.Seek(3); m.Step(-10);
	CHECK(m.Playhead() == 0);

	// a gate that is never crossed stalls
	CFakeModel stall("[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\n+forward; zone(0, 0, -50 | 1, 1, 1, 0, 0); use\r\n");
	stall.Status(st);
	CHECK(st.status == eStatusPredictedTo && st.horizon == eHorizonStall && st.reason == "wait 'zone(0, 0, -50 | 1, 1, 1, 0, 0)' did not resolve");
	CHECK(stall.TokenTick(1) == -1 && stall.TokenTick(0) == 0);

	CFakeWorld world;
	const float o[3] = { 0.f, 2.f, 0.f }, d[3] = { 0.f, -1.f, 0.f };
	float dist = 0.f, n[3];
	CHECK(world.RayLevel(o, d, 10.f, dist, n) && dist == 2.f && n[1] == 1.f);
	CHECK(!world.RayLevel(o, d, 1.f, dist, n));
}

static const char* const kExtended = "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\n";

static std::vector<std::string> row_titles(const IEditorModel& m)
{
	std::vector<SNodeView> v;
	BuildNodeViews(m, v);
	std::vector<std::string> out;
	for (size_t i = 0; i < v.size(); ++i) out.push_back(v[i].title);
	return out;
}

static bool titles_are(const IEditorModel& m, const char* const* want, size_t count)
{
	const std::vector<std::string> got = row_titles(m);
	bool same = got.size() == count;
	for (size_t i = 0; same && i < count; ++i) same = got[i] == want[i];
	if (!same) {
		printf("  rows:");
		for (size_t i = 0; i < got.size(); ++i) printf(" '%s'", got[i].c_str());
		printf("\n");
	}
	return same;
}

static bool nodes_unique(const std::vector<SNodeView>& v)
{
	for (size_t i = 0; i < v.size(); ++i)
		for (size_t k = i + 1; k < v.size(); ++k)
			if (v[i].node == v[k].node) return false;
	return true;
}

static void print_rows(const std::vector<SNodeView>& v)
{
	for (size_t i = 0; i < v.size(); ++i)
		printf("  %d %-16s %-28s tick %d\n", v[i].node, v[i].title.c_str(), v[i].detail.c_str(), v[i].tick);
}

static void node_views_titles()
{
	CFakeModel m;
	std::vector<SNodeView> v;
	BuildNodeViews(m, v);
	const size_t kRows = 10;
	CHECK(v.size() == kRows);
	if (v.size() != kRows) { print_rows(v); return; }
	const char* const titles[kRows] = { "Start", "Gate", "Timer 13 steps", "Jump", "Gate", "Timer 16 steps", "Strafe jump", "Timer 142 steps", "Strafe jump", "Timer 100 steps" };
	for (size_t i = 0; i < kRows; ++i) {
		CHECK(v[i].title == titles[i] && v[i].reached);
		if (i) CHECK(v[i].tick >= v[i - 1].tick && v[i].node > v[i - 1].node);
	}
	CHECK(v[0].category == eCatStart && v[0].color == ui::kStart && v[0].tick == 0 && v[0].node == 0);
	CHECK(v[0].detail == "yaw -44 \xC2\xB7 W \xC2\xB7 autosprint");
	CHECK(v[1].category == eCatTrigger && v[1].color == ui::kCatTrigger && v[1].detail.empty());
	CHECK(v[1].tick >= 113 && v[1].tick <= 123);
	CHECK(v[2].tick == v[3].tick && v[2].detail.empty());
	CHECK(v[3].is_jump && !v[3].strafed && v[3].category == eCatMacro && v[3].color == ui::kCatMacro);
	CHECK(v[3].detail.size() > 2 && v[3].detail.compare(v[3].detail.size() - 2, 2, " m") == 0 && v[3].detail.find('\xB7') == std::string::npos);
	CHECK(v[3].detail.size() > 6 && v[3].detail[v[3].detail.size() - 6] == '.' && isdigit((unsigned char)v[3].detail[v[3].detail.size() - 5]) && isdigit((unsigned char)v[3].detail[v[3].detail.size() - 4]) && isdigit((unsigned char)v[3].detail[v[3].detail.size() - 3]));      // exactly three digits after the point, then " m"
	CHECK(v[4].detail == "yaw -35 \xC2\xB7 W D" && v[4].tick >= 397 && v[4].tick <= 407);
	CHECK(v[6].is_jump && v[6].strafed && v[6].jump_side == 2 && v[6].detail.compare(0, 9, "right \xC2\xB7 ") == 0 && v[6].tick == v[5].tick);
	CHECK(v[7].tick == 655 && v[8].tick == 655);
	CHECK(v[8].is_jump && v[8].strafed && v[8].jump_side == 2 && v[8].detail.compare(0, 9, "right \xC2\xB7 ") == 0);
	CHECK(v[9].detail == "release W" && !v[9].is_jump);
	CHECK(nodes_unique(v));

	// the strafed jumps gain speed in the air and set flags bit 0; the plain one does not
	std::vector<SNode> nodes;
	BuildNodes(m.Document(), nodes);
	const int air_plain = m.TokenTick(nodes[v[3].node].wait_item), air_strafed = m.TokenTick(nodes[v[6].node].wait_item);
	CHECK(air_plain > 0 && air_strafed > 0);
	if (air_plain > 0 && air_strafed > 0) {
		CHECK(m.Sample(air_plain).airborne == 1 && (m.Sample(air_plain + 10).flags & 1u) == 0);
		CHECK((m.Sample(air_strafed + 10).flags & 1u) == 1u);
		const SSample& s = m.Sample(air_strafed + 80);
		CHECK(sqrtf(s.vel[0] * s.vel[0] + s.vel[2] * s.vel[2]) > 7.f);
	}
	CHECK(v[3].tick_landing - air_plain >= 88 && v[3].tick_landing - air_plain <= 92);   // 0.9 s
	if (g_test_fail) print_rows(v);
}

// Task 16 (the play test's P6): a jump that no strafebot token decides runs with the ambient state,
// and its row says so; a token of the script decides without the ambient note.
static void node_views_ambient_strafebot()
{
	const std::string text = std::string(kExtended) + "+jump; airborne(); -jump; ground(); waitPH(4)\r\n";
	CFakeModel on(text);
	std::vector<SNodeView> v;
	BuildNodeViews(on, v);
	CHECK(v.size() == 2 && v[1].is_jump && v[1].strafed && v[1].strafe_ambient && v[1].jump_side == 0 && v[1].title == "Strafe jump");
	CHECK(v.size() == 2 && v[1].detail.find("ambient: on") != std::string::npos && AmbientStrafeText(on) == "ambient: on");
	CFakeModel off(text);
	off.SetAmbientStrafebot(0);
	BuildNodeViews(off, v);
	CHECK(v.size() == 2 && !v[1].strafed && v[1].strafe_ambient && v[1].title == "Jump" && v[1].detail.find("ambient: off") != std::string::npos);
	CFakeModel unknown(text);
	unknown.SetAmbientStrafebot(-1);
	BuildNodeViews(unknown, v);
	CHECK(v.size() == 2 && !v[1].strafed && AmbientStrafeText(unknown) == "ambient" && v[1].detail.find("ambient") != std::string::npos);
	CFakeModel left(text);
	left.SetAmbientStrafebot(1 + 2 * 1);
	BuildNodeViews(left, v);
	CHECK(v.size() == 2 && v[1].strafed && v[1].jump_side == 1 && v[1].detail.find("left") != std::string::npos);
	CFakeModel decided(std::string(kExtended) + "tas_strafebot 0; +jump; airborne(); -jump; ground(); waitPH(4)\r\n");
	BuildNodeViews(decided, v);
	CHECK(v.size() == 2 && !v[1].strafed && !v[1].strafe_ambient && v[1].detail.find("ambient") == std::string::npos);
	// The fake model flies the jump as its rows say (fix round 1): the bot steers in the air (flags bit 0)
	// with the ambient state on, not with it off.
	bool steered_on = false, steered_off = false;
	for (size_t i = 0; i < on.SampleCount(); ++i) steered_on = steered_on || (on.Sample(i).flags & 1u) != 0;
	for (size_t i = 0; i < off.SampleCount(); ++i) steered_off = steered_off || (off.Sample(i).flags & 1u) != 0;
	CHECK(steered_on && !steered_off);
	SNodeState st; st.strafebot = 1; st.strafebot_side = 2;
	bool run = false, ambient = true; int side = -1;
	JumpRunState(off, st, run, side, ambient);
	CHECK(run && side == 2 && !ambient);
}

static void node_views_rows()
{
	// a script that starts with +jump
	CFakeModel a(std::string(kExtended) + "+jump; airborne(); -jump; ground()\r\n");
	// Task 16: no token decides the bot, the fake model's ambient state is on: the rows say so
	const char* const ta[] = { "Start", "Strafe jump" };
	CHECK(titles_are(a, ta, 2));

	// the chain form, five times
	std::string chain = kExtended;
	for (int i = 0; i < 5; ++i) chain += "+jump;airborne();-jump;ground();waitPH(4);\r\n";
	CFakeModel b(chain);
	const char* const tb[] = { "Start", "Strafe jump", "Strafe jump", "Strafe jump", "Strafe jump", "Strafe jump" };
	CHECK(titles_are(b, tb, 6));
	std::vector<SNodeView> v;
	BuildNodeViews(b, v);
	std::vector<SNode> nodes;
	std::vector<SJump> jumps;
	BuildNodes(b.Document(), nodes);
	FindJumps(b.Document(), nodes, jumps);
	CHECK(v.size() == 6 && jumps.size() == 5 && nodes_unique(v));
	CHECK(v.size() == 6 && v[0].jump == -1 && v[0].takeoff_node == -1 && v[0].tick_landing == -1 && v[0].tick_end == 0);
	for (int j = 0; j < 5 && v.size() == 6 && jumps.size() == 5; ++j) {
		const SNodeView& r = v[j + 1];
		const SJump& J = jumps[j];
		CHECK(r.is_jump && r.jump == j && r.node == J.node + 1 && r.takeoff_node == J.node && r.reached);
		CHECK(r.tick == (J.node == 0 ? 0 : b.TokenTick(nodes[J.node].wait_item)));
		CHECK(r.tick_landing == b.TokenTick(J.item_ground) && r.tick_end == b.TokenTick(J.item_wait_after));
		CHECK(r.tick_landing - r.tick >= 85 && r.tick_landing - r.tick <= 95 && r.tick_end == r.tick_landing + 4);
		if (j) CHECK(r.tick == v[j].tick_end);
	}

	// a timer of its own after the landing
	CFakeModel c(std::string(kExtended) + "+forward; +jump; airborne(); -jump; ground(); waitPH(4); -forward\r\n");
	const char* const tc[] = { "Start", "Strafe jump", "Timer 4 steps" };
	CHECK(titles_are(c, tc, 3));
	BuildNodeViews(c, v);
	// W is not released at the landing: it holds from the take-off node on, so the start row shows it, not the jump row (task 7, fix round 2)
	CHECK(v.size() == 3 && v[0].detail == "W" && v[1].detail.find('W') == std::string::npos && v[1].tick_end == v[1].tick_landing && v[2].detail == "release W");

	// a gate with a jump: two rows on one tick
	CFakeModel g(std::string(kExtended) + "+forward\r\nzone(0, 0.9, 2 | 0.5, 1, 0.3, 0, 0); +jump; airborne(); -jump; ground(); waitPH(4)\r\nwaitPH(10); -forward\r\n");
	const char* const tg[] = { "Start", "Gate", "Strafe jump", "Timer 10 steps" };
	CHECK(titles_are(g, tg, 4));
	BuildNodeViews(g, v);
	CHECK(v.size() == 4 && v[1].reached && v[1].tick > 0 && v[1].tick == v[2].tick && v[2].takeoff_node == v[1].node && v[2].node == v[1].node + 1 && nodes_unique(v));

	// a jump that takes off on the previous jump's landing tick, from its ground node
	CFakeModel h(std::string(kExtended) + "+forward; +jump; airborne(); -jump; ground(); +jump; airborne(); -jump; ground(); waitPH(10); -forward\r\n");
	const char* const th[] = { "Start", "Strafe jump", "Strafe jump", "Timer 10 steps" };
	CHECK(titles_are(h, th, 4));
	BuildNodeViews(h, v);
	BuildNodes(h.Document(), nodes);
	FindJumps(h.Document(), nodes, jumps);
	CHECK(v.size() == 4 && jumps.size() == 2 && nodes_unique(v));
	if (v.size() == 4 && jumps.size() == 2) {
		CHECK(nodes[jumps[1].node].wait_item == jumps[0].item_ground);         // the second take-off node is the first jump's ground node
		CHECK(v[2].is_jump && v[2].takeoff_node == jumps[1].node && v[2].reached);
		CHECK(v[2].tick == v[1].tick_landing && v[2].tick > v[1].tick);
	}
	if (g_test_fail) print_rows(v);
}

static const char* const kWrapBase = "tas_strafebot 0; +forward\r\nwaitPH(50)\r\nwaitPH(100); -forward\r\n";

static void node_views_wrapped_strafe_jump()
{
	const char* const want[] = { "Start", "Timer 50 steps", "Strafe jump", "Timer 100 steps" };
	CFakeModel m(std::string(kExtended) + kWrapBase);
	std::string error;
	CHECK(m.Apply(MakeEdit(eEditInsertJump, 1, 1, 2, 4.f, "", 0), &error));
	CHECK(titles_are(m, want, 4));
	std::vector<SNodeView> v;
	BuildNodeViews(m, v);
	CHECK(v.size() == 4 && v[2].strafed && v[2].jump_side == 2 && v[2].takeoff_node == 1 && v[2].detail.compare(0, 9, "right \xC2\xB7 ") == 0);

	CFakeModel p(std::string(kExtended) + kWrapBase);
	CHECK(p.Apply(MakeEdit(eEditInsertJump, 1, 0, 0, 4.f, "", 0), &error));
	CHECK(p.Apply(MakeEdit(eEditSetJumpStrafed, 1, 1, 2, 0.f, "", 0), &error));
	CHECK(titles_are(p, want, 4));
	CHECK(WriteScript(p.Document()) == WriteScript(m.Document()));
	if (g_test_fail) printf("  text: %s\n", WriteScript(m.Document()).c_str());

	// a plain jump inserted at the strafed jump's airborne node: one more row, none spurious
	CFakeModel q(std::string(kExtended) + kWrapBase);
	CHECK(q.Apply(MakeEdit(eEditInsertJump, 1, 1, 2, 4.f, "", 0), &error));
	std::vector<SNodeView> w;
	BuildNodeViews(q, w);
	CHECK(w.size() == 4 && w[2].strafed);
	if (w.size() != 4) return;
	const int airborne = w[2].node;
	CHECK(q.Apply(MakeEdit(eEditInsertJump, airborne, 0, 0, 4.f, "", 0), &error));
	const char* const want2[] = { "Start", "Timer 50 steps", "Strafe jump", "Jump", "Timer 100 steps" };
	CHECK(titles_are(q, want2, 5));
	BuildNodeViews(q, w);
	CHECK(w.size() == 5 && nodes_unique(w) && w[2].strafed && w[3].is_jump && !w[3].strafed && w[3].tick > w[2].tick);       // node numbers move with the insert
	if (g_test_fail) { print_rows(w); printf("  error: %s\n  text: %s\n", error.c_str(), WriteScript(q.Document()).c_str()); }
}

static void view_items()
{
	CFakeModel m(std::string(kExtended) +
		"use; +forward; yaw(10); tas_strafebot 1; +jump; airborne(); -jump; ground(); -forward; tas_strafebot 0; use; +moveright; +jump; airborne(); -jump; ground()\r\n");
	std::vector<SNodeView> v;
	BuildNodeViews(m, v);
	CHECK(v.size() == 3);
	if (v.size() != 3) return;
	std::vector<int> items;
	int first = -1;
	ViewItems(m, v[0], items, &first);
	CHECK(items.size() == 1 && items[0] == 0 && first == 1);       // use
	ViewItems(m, v[1], items, &first);
	const int want1[] = { 1, 2, 8, 10 };                            // +forward, yaw(10) | -forward, use
	CHECK(items == std::vector<int>(want1, want1 + 4) && first == 2);
	ViewItems(m, v[2], items, &first);
	CHECK(items.size() == 1 && items[0] == 11 && first == 1);      // +moveright
	if (g_test_fail) { for (size_t i = 0; i < items.size(); ++i) printf("  %d", items[i]); printf("  first %d\n", first); }
}

static int row_of(const std::vector<SNodeView>& v, int node)
{
	for (size_t i = 0; i < v.size(); ++i) if (v[i].node == node) return (int)i;
	return -1;
}

static void row_edits()
{
	// deleting a jump row's node removes that row and no other
	{
		CFakeModel m;
		std::vector<SNodeView> v;
		BuildNodeViews(m, v);
		int r = -1;
		for (size_t i = 0; i < v.size() && r < 0; ++i) if (v[i].is_jump && !v[i].strafed) r = (int)i;
		CHECK(r > 0);
		if (r <= 0) return;
		std::vector<std::string> want = row_titles(m);
		want.erase(want.begin() + r);
		std::string error;
		CHECK(m.Apply(MakeEdit(eEditDeleteNode, v[r].node), &error));
		CHECK(row_titles(m) == want);
	}
	// inserting after a jump row's node puts the new row directly after it
	{
		CFakeModel m;
		std::vector<SNodeView> v;
		BuildNodeViews(m, v);
		int r = -1;
		for (size_t i = 0; i < v.size() && r < 0; ++i) if (v[i].strafed) r = (int)i;
		CHECK(r > 0);
		if (r <= 0) return;
		std::vector<std::string> want = row_titles(m);
		want.insert(want.begin() + r + 1, "Timer 7 steps");
		std::string error;
		CHECK(m.Apply(MakeEdit(eEditInsertNode, v[r].node, 0, 0, 0.f, "waitPH(7)"), &error));
		CHECK(row_titles(m) == want);
	}
	// inserting after a gate with a jump puts the new row between the gate and its jump
	{
		CFakeModel g(std::string(kExtended) + "+forward\r\nzone(0, 0.9, 2 | 0.5, 1, 0.3, 0, 0); +jump; airborne(); -jump; ground(); waitPH(4)\r\nwaitPH(10); -forward\r\n");
		std::vector<SNodeView> v;
		BuildNodeViews(g, v);
		const int gate = row_of(v, 1);
		CHECK(gate == 1);
		std::string error;
		CHECK(g.Apply(MakeEdit(eEditInsertNode, 1, 0, 0, 0.f, "waitPH(7)"), &error));
		const char* const want[] = { "Start", "Gate", "Timer 7 steps", "Strafe jump", "Timer 10 steps" };
		CHECK(titles_are(g, want, 5));
	}
}

static SDocument parse_ok(const std::string& bytes)
{
	SDocument doc;
	CHECK(ParseScript(bytes, "test", doc));
	return doc;
}

static void item_chip_texts()
{
	const SDocument doc = parse_ok("[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\n"
		"+forward; -forward; yaw(-35); use; +moveright; tas_strafebot_side 2; tas_strafebot 1; waitPH(100); pitch(25); +crouch; waitMS(250); g_god on; tas_strafebot_side 7; tas_strafebot true\r\n");
	const char* const want[] = { "hold W", "release W", "yaw -35.000", "use", "hold D", "strafebot right", "strafebot on", "wait 100 steps", "pitch 25.000", "hold crouch", "wait 250 ms", "g_god on",
		"tas_strafebot_side 7", "strafebot off" };   // atoi("true") is 0: the console turns it off
	const size_t count = sizeof(want) / sizeof(want[0]);
	CHECK(doc.items.size() == count);
	for (size_t i = 0; i < count && i < doc.items.size(); ++i) {
		const std::string got = ItemChipText(doc.items[i]);
		if (got != want[i]) printf("  chip %d: got '%s', want '%s'\n", (int)i, got.c_str(), want[i]);
		CHECK(got == want[i]);
	}
	if (doc.items.size() != count) return;
	CHECK(ItemColor(doc.items[0]) == ui::kCatKeys && ItemColor(doc.items[2]) == ui::kCatLook && ItemColor(doc.items[3]) == ui::kCatPulse);
	CHECK(ItemColor(doc.items[5]) == ui::kCatConsole && ItemColor(doc.items[7]) == ui::kCatTrigger);
}

static void chip_texts_keep_three_decimals()
{
	const SDocument doc = parse_ok("[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\n"
		"yaw(12.345); pitch(-7.5); yawspeed(0.35); pitchspeed(100)\r\n");
	const char* const want[] = { "yaw 12.345", "pitch -7.500", "yaw speed 0.350", "pitch speed 100.000" };
	CHECK(doc.items.size() == 4);
	for (size_t i = 0; i < 4 && i < doc.items.size(); ++i) {
		const std::string got = ItemChipText(doc.items[i]);
		if (got != want[i]) printf("  chip %d: got '%s', want '%s'\n", (int)i, got.c_str(), want[i]);
		CHECK(got == want[i]);
	}
}

static void row_yaw_short_number()
{
	const char* const yaws[] = { "12.345", "-35.5", "-34.9996", "12.0005" };
	const char* const want[] = { "yaw 12.345", "yaw -35.5", "yaw -35", "yaw 12" };
	for (int i = 0; i < 4; ++i) {
		CFakeModel m(std::string(kExtended) + "yaw(" + yaws[i] + "); +forward\r\nwaitPH(10); -forward\r\n");
		std::vector<SNodeView> v;
		BuildNodeViews(m, v);
		CHECK(!v.empty());
		if (v.empty()) continue;
		if (v[0].detail.compare(0, strlen(want[i]), want[i]) != 0) printf("  row %d: got '%s', want '%s'\n", i, v[0].detail.c_str(), want[i]);
		CHECK(v[0].detail.compare(0, strlen(want[i]), want[i]) == 0);
		CHECK(v[0].detail.size() == strlen(want[i]) || v[0].detail.compare(strlen(want[i]), 1, " ") == 0);   // "yaw 12", not "yaw 12.0"
	}
}

static void wait_counts_short_number()
{
	const SDocument doc = parse_ok("[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\n"
		"waitPH(100); waitMS(12.25)\r\n");
	CHECK(doc.items.size() == 2);
	if (doc.items.size() != 2) return;
	CHECK(ItemChipText(doc.items[0]) == "wait 100 steps");
	CHECK(ItemChipText(doc.items[1]) == "wait 12.25 ms");
}

static void view_state_defaults()
{
	SViewState s;
	s.selected_nodes.push_back(3);
	DefaultViewState(s);
	CHECK(s.selected_nodes.empty() && s.hot_node == -1 && s.armed_element == -1 && s.camera == eCameraFree && s.snap == eSnapPath);
	CHECK(s.show_outline && s.show_inspector && s.show_palette && !s.show_stats && !s.panels_hidden && !s.menu_open);
}

static tasg::SProgram compile(const char* source)
{
	tasg::SProgram program;
	tasg::CompileTokens(source, "test", 0, program, 0, 0, 0);
	return program;
}

static void stop_cells()
{
	struct SCase { const char* source; int frozen; const char* frozen_reason; int live; const char* live_reason; };
	const SCase cases[] = {
		{ "+forward;waitPH(5);use", -1, "", -1, "" },       // no pulse ends a frozen run (design 2026-11-25-tas-pulses-keep-prediction, 2)
		{ "+forward;waitPH(5);+fire;-fire", -1, "", -1, "" },   // fire and zoom run (design 2026-11-27-tas-fire-zoom-prediction, 2)
		{ "+zoom;waitPH(5);-zoom;+fire;firemode;-fire", -1, "", -1, "" },
		{ "+forward;loadingStage(2)", 1, "loadingStage", -1, "" },
		{ "pistol;knife;escape;quickload;quicksave;reload;firemode;pause", -1, "", 2, "escape" },
		{ "+forward;g_god on", 1, "console: g_god on", -1, "" },
		{ "tas_strafebot 1;+jump", -1, "", -1, "" },
		{ "quicksave", -1, "", 0, "quicksave" },
		{ "+forward;timeaccel;waitPH(15);timedeccel", -1, "", -1, "" },
	};
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
		const tasg::SProgram program = compile(cases[i].source);
		std::string reason = "x";
		const int frozen = FirstStopCell(program, false, reason);
		if (frozen != cases[i].frozen || reason != cases[i].frozen_reason)
			printf("  frozen '%s': %d '%s'\n", cases[i].source, frozen, reason.c_str());
		CHECK(frozen == cases[i].frozen && reason == cases[i].frozen_reason);
		const int live = FirstStopCell(program, true, reason);
		if (live != cases[i].live || reason != cases[i].live_reason)
			printf("  live '%s': %d '%s'\n", cases[i].source, live, reason.c_str());
		CHECK(live == cases[i].live && reason == cases[i].live_reason);
	}
	CHECK(IsHarmlessConsole("TAS_Strafebot_Side 2") && IsHarmlessConsole("+trail") && IsHarmlessConsole("hud_crosshair 0") && !IsHarmlessConsole("g_god on"));
	CHECK(IsHarmlessConsole("tas_highlight_elevator_zone on") && IsHarmlessConsole("TAS_Highlight_Elevator_Zone 0"));
	// tas_ignore_item_collision: the exact name does not end the prediction (it decides only whether a predicted drop is vouched); no prefix.
	CHECK(IsHarmlessConsole("tas_ignore_item_collision 1") && IsHarmlessConsole("TAS_Ignore_Item_Collision 0"));
	CHECK(!IsHarmlessConsole("tas_ignore_item_collisionx 1") && !IsLiveStopConsole("tas_ignore_item_collision 1"));
	// tas_grenade_stable is a gameplay switch (design 2026-12-09-tas-grenade-stable, S1): a cell of it ends the prediction.
	CHECK(!IsHarmlessConsole("tas_grenade_stable 1") && !IsHarmlessConsole("tas_grenade_stable 0"));
	// tas_ghost_bullets (design 2026-12-10-tas-ghost-bullets, D6): the frozen world flies no bullet, so the exact name does not
	// end the prediction; no prefix.
	CHECK(IsHarmlessConsole("tas_ghost_bullets 1") && IsHarmlessConsole("tas_ghost_bullets 0") && IsHarmlessConsole("TAS_Ghost_Bullets 1"));
	CHECK(!IsHarmlessConsole("tas_ghost_bulletsx 1") && !IsHarmlessConsole("tas_ghost 1") && !IsLiveStopConsole("tas_ghost_bullets 1"));
	{
		std::string iic;
		CHECK(FirstStopCell(compile("+forward;tas_ignore_item_collision 1;jump;tas_ignore_item_collision 0;use"), false, iic) == -1 && iic.empty());
		CHECK(FirstStopCell(compile("+forward;tas_ignore_item_collision 1;jump"), true, iic) == -1 && iic.empty());
		CHECK(FirstStopCell(compile("+forward;tas_ignore_item_collisionx 1;jump"), false, iic) == 1 && iic == "console: tas_ignore_item_collisionx 1");
		std::string gb;
		CHECK(FirstStopCell(compile("+forward;tas_ghost_bullets 1;jump;tas_ghost_bullets 0;use"), false, gb) == -1 && gb.empty());
		CHECK(FirstStopCell(compile("+forward;tas_ghost_bullets 1;jump"), true, gb) == -1 && gb.empty());
		CHECK(FirstStopCell(compile("+forward;tas_ghost_bulletsx 1;jump"), false, gb) == 1 && gb == "console: tas_ghost_bulletsx 1");
	}
	CHECK(IsLiveStopConsole("load x") && IsLiveStopConsole("tas_lockstep 0") && !IsLiveStopConsole("loadx") && !IsLiveStopConsole("g_god on"));
	CHECK(IsLiveStopConsole("quickhardload") && IsLiveStopConsole("quickhardload radarraw") && IsLiveStopConsole("quickhardload\tradarraw"));
	CHECK(!IsLiveStopConsole("quickhardloadx") && !IsHarmlessConsole("quickhardload"));
	{
		std::string hard;
		CHECK(FirstStopCell(compile("+forward;quickhardload tas_x;jump"), true, hard) == 1 && hard == "console: quickhardload tas_x");
		CHECK(FirstStopCell(compile("+forward;quickhardload tas_x;jump"), false, hard) == 1 && hard == "console: quickhardload tas_x");
	}
	std::string reason;
	CHECK(FirstStopCell(compile("timeaccel;timedeccel;use"), false, reason) == -1 && reason.empty());
	CHECK(FirstStopCell(compile("+forward;+fire;-fire"), false, reason) == -1 && reason.empty());
	CHECK(FirstStopCell(compile("+zoom;-zoom;+fire;loadingStage(2)"), false, reason) == 3 && reason == "loadingStage");
	CHECK(FirstStopCell(compile("waitPH(1);cursorX(10)"), false, reason) == -1 && reason.empty());
	CHECK(FirstStopCell(compile("cursorX(10);cursorY(20);use"), false, reason) == -1 && reason.empty());
	// No pulse ends a frozen run.
	for (int op = tasg::opTriggerInventory; op <= tasg::opTriggerMouse2Click; ++op) {
		CHECK(FirstStopCell(compile((std::string("+forward;") + PulseKeyword(op)).c_str()), false, reason) == -1 && reason.empty());
	}
	CHECK(FirstStopCell(compile("jump;sprint;escape"), false, reason) == -1 && reason.empty());
	CHECK(FirstStopCell(compile("jump;sprint;escape"), true, reason) == 2 && reason == "escape");
	CHECK(FirstStopCell(compile("hud_draw 0;tas_trace x;tas_replayer_stop"), true, reason) == 2 && reason == "console: tas_replayer_stop");
	// An advanced world (plan 3 Task 9): the first stop cell from the cell its epoch stands at; the items
	// before it ran in the live world.
	CHECK(FirstStopCell(compile("+forward;snd_volume_music 0;jump;+fire;loadingStage(2)"), false, reason, 2) == 4 && reason == "loadingStage");
	CHECK(FirstStopCell(compile("+forward;snd_volume_music 0;jump"), false, reason, 2) == -1 && reason.empty());
	CHECK(FirstStopCell(compile("+forward;snd_volume_music 0;jump"), false, reason, 1) == 1 && reason == "console: snd_volume_music 0");
}

// The decision of design 3, one row at a time, for every trigger opcode.
static void frozen_pulse_rule()
{
	const SFrozenPulseContext plain = { false, false, false, false };
	SFrozenPulseContext menu = plain; menu.menu_open = true;
	SFrozenPulseContext box = plain; box.box_pending = true;
	SFrozenPulseContext paused = plain; paused.paused = true;
	SFrozenPulseContext holder = plain; holder.holder = true;
	// Outside the trigger range every cell runs.
	CHECK(FrozenPulseRule(0, menu) == eFrozenPulseRun && FrozenPulseRule(tasg::opHoldFire, menu) == eFrozenPulseRun
		&& FrozenPulseRule(tasg::opTriggerMouse2Click + 1, paused) == eFrozenPulseRun && FrozenPulseRule(tasg::opTriggerInventory - 1, holder) == eFrozenPulseRun);
	for (int op = tasg::opTriggerInventory; op <= tasg::opTriggerMouse2Click; ++op) {
		const bool escape = op == tasg::opTriggerEscape;
		// Row 1: the menu mirror is open.
		CHECK(FrozenPulseRule(op, menu) == (escape ? eFrozenPulseMenuClose : eFrozenPulseSwallow));
		// Row 2: the box waits; only escape is special, the rest falls through to the plain row.
		CHECK(FrozenPulseRule(op, box) == (escape ? eFrozenPulseUnvouch : FrozenPulseRule(op, plain)));
		// Row 3: the script's pause.
		EFrozenPulse want = eFrozenPulseRun;
		if (escape) want = eFrozenPulseMenuOpen;
		else if (op == tasg::opTriggerQuicksave) want = eFrozenPulseNoEffect;
		else if (op == tasg::opTriggerQuickload || op == tasg::opTriggerDrop) want = eFrozenPulseUnvouch;
		CHECK(FrozenPulseRule(op, paused) == want);
		// Row 4: the holder; the slots are left out, the rest is the plain row.
		const bool slot = op == tasg::opTriggerKnife || op == tasg::opTriggerPistol || op == tasg::opTriggerRifle
			|| op == tasg::opTriggerNade || op == tasg::opTriggerBinoc || op == tasg::opTriggerBolt;
		CHECK(FrozenPulseRule(op, holder) == (slot ? eFrozenPulseUnvouch : FrozenPulseRule(op, plain)));
		// The row of a menu beats every other row; the pause beats the holder.
		SFrozenPulseContext all = { true, true, true, true };
		CHECK(FrozenPulseRule(op, all) == (escape ? eFrozenPulseMenuClose : eFrozenPulseSwallow));
		SFrozenPulseContext pause_holder = { false, false, true, true };
		CHECK(FrozenPulseRule(op, pause_holder) == FrozenPulseRule(op, paused));
	}
	// The box and the holder together: escape is row 2; the rest falls through rows 3 to 5, so a slot is unvouched by row 4 instead of run by row 5.
	SFrozenPulseContext box_holder = { false, true, false, true };
	CHECK(FrozenPulseRule(tasg::opTriggerEscape, box_holder) == eFrozenPulseUnvouch && FrozenPulseRule(tasg::opTriggerPistol, box_holder) == eFrozenPulseUnvouch
		&& FrozenPulseRule(tasg::opTriggerJump, box_holder) == eFrozenPulseRun && FrozenPulseRule(tasg::opTriggerUse, box_holder) == eFrozenPulseUnvouch);
	// The spent last grenade in its slot (design 2026-11-27-tas-fire-zoom-prediction, 3.3): live's slot is empty, so the
	// grenade key has no effect in row 5; without it the key runs. Every other key is as plain, and the pause and the
	// holder rows come first and do not change.
	SFrozenPulseContext spent = plain; spent.grenade_spent = true;
	CHECK(FrozenPulseRule(tasg::opTriggerNade, spent) == eFrozenPulseNoEffect && FrozenPulseRule(tasg::opTriggerNade, plain) == eFrozenPulseRun);
	for (int op = tasg::opTriggerInventory; op <= tasg::opTriggerMouse2Click; ++op)
		if (op != tasg::opTriggerNade) CHECK(FrozenPulseRule(op, spent) == FrozenPulseRule(op, plain));
	SFrozenPulseContext spent_paused = paused; spent_paused.grenade_spent = true;
	SFrozenPulseContext spent_holder = holder; spent_holder.grenade_spent = true;
	SFrozenPulseContext spent_menu = menu; spent_menu.grenade_spent = true;
	CHECK(FrozenPulseRule(tasg::opTriggerNade, spent_paused) == eFrozenPulseRun && FrozenPulseRule(tasg::opTriggerNade, spent_holder) == eFrozenPulseUnvouch
		&& FrozenPulseRule(tasg::opTriggerNade, spent_menu) == eFrozenPulseSwallow);
	// Row 5: unpaused, on foot.
	const int run[] = { tasg::opTriggerJump, tasg::opTriggerSprint, tasg::opTriggerTimeAccel, tasg::opTriggerTimeDecel, tasg::opTriggerKnife,
		tasg::opTriggerPistol, tasg::opTriggerRifle, tasg::opTriggerNade, tasg::opTriggerBinoc, tasg::opTriggerBolt, tasg::opTriggerPause,
		tasg::opTriggerFiremode };   // firemode runs (design 2026-11-27-tas-fire-zoom-prediction, 2)
	for (size_t i = 0; i < sizeof(run) / sizeof(run[0]); ++i) CHECK(FrozenPulseRule(run[i], plain) == eFrozenPulseRun);
	const int unvouch[] = { tasg::opTriggerUse, tasg::opTriggerDrop, tasg::opTriggerInventory, tasg::opTriggerMedkit, tasg::opTriggerBandage,
		tasg::opTriggerReload, tasg::opTriggerAmmoType, tasg::opTriggerLauncher, tasg::opTriggerMouse1Click, tasg::opTriggerMouse2Click, tasg::opTriggerQuickload };
	for (size_t i = 0; i < sizeof(unvouch) / sizeof(unvouch[0]); ++i) CHECK(FrozenPulseRule(unvouch[i], plain) == eFrozenPulseUnvouch);
	CHECK(FrozenPulseRule(tasg::opTriggerQuicksave, plain) == eFrozenPulseNoEffect && FrozenPulseRule(tasg::opTriggerFiremode, plain) == eFrozenPulseRun);
	CHECK(FrozenPulseRule(tasg::opTriggerEscape, plain) == eFrozenPulseMenuOpen);
	// Paused: use, knife, pause and the time keys run (the paused level drops them or acts on them as live).
	CHECK(FrozenPulseRule(tasg::opTriggerUse, paused) == eFrozenPulseRun && FrozenPulseRule(tasg::opTriggerKnife, paused) == eFrozenPulseRun
		&& FrozenPulseRule(tasg::opTriggerPause, paused) == eFrozenPulseRun && FrozenPulseRule(tasg::opTriggerTimeAccel, paused) == eFrozenPulseRun);
	// Holder: jump still runs, and a slot is left out.
	CHECK(FrozenPulseRule(tasg::opTriggerJump, holder) == eFrozenPulseRun && FrozenPulseRule(tasg::opTriggerKnife, holder) == eFrozenPulseUnvouch);
	// The loot window (design 2026-12-01-tas-corpse-use-prediction, 3). Row 5: a use that would open a corpse's loot window
	// opens the mirror; without that target the use stays unvouched; every other key ignores the target.
	SFrozenPulseContext target = plain; target.loot_target = true;
	CHECK(FrozenPulseRule(tasg::opTriggerUse, target) == eFrozenPulseLootOpen && FrozenPulseRule(tasg::opTriggerUse, plain) == eFrozenPulseUnvouch);
	for (int op = tasg::opTriggerInventory; op <= tasg::opTriggerMouse2Click; ++op)
		if (op != tasg::opTriggerUse) CHECK(FrozenPulseRule(op, target) == FrozenPulseRule(op, plain));
	// The target does not change rows 1 to 4: the menu swallows the use, the pause runs it, a holder is not on foot
	// (the predicate says false there anyway; the rule falls through to row 5 for a use).
	SFrozenPulseContext target_menu = target; target_menu.menu_open = true;
	SFrozenPulseContext target_paused = target; target_paused.paused = true;
	CHECK(FrozenPulseRule(tasg::opTriggerUse, target_menu) == eFrozenPulseSwallow && FrozenPulseRule(tasg::opTriggerUse, target_paused) == eFrozenPulseRun);
	// Row 2a: the loot mirror is open, for every trigger opcode.
	SFrozenPulseContext loot = plain; loot.loot_open = true;
	for (int op = tasg::opTriggerInventory; op <= tasg::opTriggerMouse2Click; ++op) {
		EFrozenPulse want = eFrozenPulseSwallow;
		if (op == tasg::opTriggerEscape) want = eFrozenPulseLootClose;
		else if (op == tasg::opTriggerUse) want = eFrozenPulseRun;
		else if (op == tasg::opTriggerQuicksave) want = eFrozenPulseNoEffect;
		else if (op == tasg::opTriggerQuickload || op == tasg::opTriggerDrop) want = eFrozenPulseUnvouch;
		else if (op == tasg::opTriggerPause || op == tasg::opTriggerTimeAccel || op == tasg::opTriggerTimeDecel) want = eFrozenPulseRun;
		else if (op == tasg::opTriggerMouse1Click || op == tasg::opTriggerMouse2Click) want = eFrozenPulseLootClick;
		CHECK(FrozenPulseRule(op, loot) == want);
		// It comes before the pause and the holder rows, and after the menu (row 1).
		SFrozenPulseContext loot_paused = loot; loot_paused.paused = true;
		SFrozenPulseContext loot_holder = loot; loot_holder.holder = true;
		SFrozenPulseContext loot_target = loot; loot_target.loot_target = true;
		SFrozenPulseContext loot_menu = loot; loot_menu.menu_open = true;
		CHECK(FrozenPulseRule(op, loot_paused) == want && FrozenPulseRule(op, loot_holder) == want && FrozenPulseRule(op, loot_target) == want);
		CHECK(FrozenPulseRule(op, loot_menu) == (op == tasg::opTriggerEscape ? eFrozenPulseMenuClose : eFrozenPulseSwallow));
	}
	// Row 2 still decides escape before row 2a.
	SFrozenPulseContext loot_box = loot; loot_box.box_pending = true;
	CHECK(FrozenPulseRule(tasg::opTriggerEscape, loot_box) == eFrozenPulseUnvouch && FrozenPulseRule(tasg::opTriggerJump, loot_box) == eFrozenPulseSwallow);
	// Outside the trigger range every cell runs, the loot mirror open or not.
	CHECK(FrozenPulseRule(tasg::opHoldForward, loot) == eFrozenPulseRun && FrozenPulseRule(tasg::opWaitPH, loot) == eFrozenPulseRun);
	// Drops (tas_editor_predict_drops, design 2026-12-05-tas-drop-prediction, D2): row 5 runs the drop key on foot; without
	// the flag it stays unvouched. Rows 1, 2a and 3 do not change (the menu swallows it, the loot window and the pause
	// leave it unvouched); a holder falls through to row 5 as before. Every other key ignores the flag.
	SFrozenPulseContext drops = plain; drops.drops = true;
	CHECK(FrozenPulseRule(tasg::opTriggerDrop, drops) == eFrozenPulseRun && FrozenPulseRule(tasg::opTriggerDrop, plain) == eFrozenPulseUnvouch);
	for (int op = tasg::opTriggerInventory; op <= tasg::opTriggerMouse2Click; ++op)
		if (op != tasg::opTriggerDrop) CHECK(FrozenPulseRule(op, drops) == FrozenPulseRule(op, plain));
	SFrozenPulseContext drops_menu = drops; drops_menu.menu_open = true;
	SFrozenPulseContext drops_loot = drops; drops_loot.loot_open = true;
	SFrozenPulseContext drops_paused = drops; drops_paused.paused = true;
	SFrozenPulseContext drops_holder = drops; drops_holder.holder = true;
	SFrozenPulseContext drops_box = drops; drops_box.box_pending = true;
	for (int op = tasg::opTriggerInventory; op <= tasg::opTriggerMouse2Click; ++op) {
		CHECK(FrozenPulseRule(op, drops_menu) == FrozenPulseRule(op, menu) && FrozenPulseRule(op, drops_loot) == FrozenPulseRule(op, loot)
			&& FrozenPulseRule(op, drops_paused) == FrozenPulseRule(op, paused));
		if (op != tasg::opTriggerDrop)
			CHECK(FrozenPulseRule(op, drops_holder) == FrozenPulseRule(op, holder) && FrozenPulseRule(op, drops_box) == FrozenPulseRule(op, box));
	}
	CHECK(FrozenPulseRule(tasg::opTriggerDrop, drops_menu) == eFrozenPulseSwallow && FrozenPulseRule(tasg::opTriggerDrop, drops_loot) == eFrozenPulseUnvouch
		&& FrozenPulseRule(tasg::opTriggerDrop, drops_paused) == eFrozenPulseUnvouch && FrozenPulseRule(tasg::opTriggerDrop, drops_holder) == eFrozenPulseRun
		&& FrozenPulseRule(tasg::opTriggerDrop, drops_box) == eFrozenPulseRun);
	// An aggregate initialisation with fewer values leaves drops false.
	CHECK(!plain.drops);
	// Reloads (tas_editor_predict_reload, design 2026-12-05-tas-reload-prediction, R2): row 5 runs the reload key on foot;
	// without the flag it stays unvouched. Rows 1, 2a and 3 do not change (the menu and the loot window swallow it, the
	// pause runs it as before); a holder and the box fall through to row 5. Every other key ignores the flag, ammotype
	// included; drops alone does not run the reload.
	SFrozenPulseContext reload = plain; reload.reload = true;
	CHECK(FrozenPulseRule(tasg::opTriggerReload, reload) == eFrozenPulseRun && FrozenPulseRule(tasg::opTriggerReload, plain) == eFrozenPulseUnvouch
		&& FrozenPulseRule(tasg::opTriggerReload, drops) == eFrozenPulseUnvouch && FrozenPulseRule(tasg::opTriggerAmmoType, reload) == eFrozenPulseUnvouch);
	for (int op = tasg::opTriggerInventory; op <= tasg::opTriggerMouse2Click; ++op)
		if (op != tasg::opTriggerReload) CHECK(FrozenPulseRule(op, reload) == FrozenPulseRule(op, plain));
	SFrozenPulseContext reload_menu = reload; reload_menu.menu_open = true;
	SFrozenPulseContext reload_loot = reload; reload_loot.loot_open = true;
	SFrozenPulseContext reload_paused = reload; reload_paused.paused = true;
	SFrozenPulseContext reload_holder = reload; reload_holder.holder = true;
	SFrozenPulseContext reload_box = reload; reload_box.box_pending = true;
	for (int op = tasg::opTriggerInventory; op <= tasg::opTriggerMouse2Click; ++op) {
		CHECK(FrozenPulseRule(op, reload_menu) == FrozenPulseRule(op, menu) && FrozenPulseRule(op, reload_loot) == FrozenPulseRule(op, loot)
			&& FrozenPulseRule(op, reload_paused) == FrozenPulseRule(op, paused));
		if (op != tasg::opTriggerReload)
			CHECK(FrozenPulseRule(op, reload_holder) == FrozenPulseRule(op, holder) && FrozenPulseRule(op, reload_box) == FrozenPulseRule(op, box));
	}
	CHECK(FrozenPulseRule(tasg::opTriggerReload, reload_menu) == eFrozenPulseSwallow && FrozenPulseRule(tasg::opTriggerReload, reload_loot) == eFrozenPulseSwallow
		&& FrozenPulseRule(tasg::opTriggerReload, reload_paused) == eFrozenPulseRun && FrozenPulseRule(tasg::opTriggerReload, reload_holder) == eFrozenPulseRun
		&& FrozenPulseRule(tasg::opTriggerReload, reload_box) == eFrozenPulseRun);
	// An aggregate initialisation with fewer values leaves reload false, also one that sets drops.
	const SFrozenPulseContext eight = { false, false, false, false, false, false, false, true };
	CHECK(!plain.reload && !eight.reload && eight.drops);
	// Eats (tas_editor_predict_eat, design 2026-12-07-tas-eat-prediction, M2): row 5 runs medkit and bandage on foot; without
	// the flag they stay unvouched. Rows 1, 2a and 3 do not change (the menu and the loot window swallow them, the pause
	// runs them as before); a holder and the box fall through to row 5. Every other key ignores the flag; drops and reload
	// alone do not run them.
	SFrozenPulseContext eat = plain; eat.eat = true;
	CHECK(FrozenPulseRule(tasg::opTriggerMedkit, eat) == eFrozenPulseRun && FrozenPulseRule(tasg::opTriggerBandage, eat) == eFrozenPulseRun
		&& FrozenPulseRule(tasg::opTriggerMedkit, plain) == eFrozenPulseUnvouch && FrozenPulseRule(tasg::opTriggerBandage, plain) == eFrozenPulseUnvouch
		&& FrozenPulseRule(tasg::opTriggerMedkit, drops) == eFrozenPulseUnvouch && FrozenPulseRule(tasg::opTriggerBandage, reload) == eFrozenPulseUnvouch);
	for (int op = tasg::opTriggerInventory; op <= tasg::opTriggerMouse2Click; ++op)
		if (op != tasg::opTriggerMedkit && op != tasg::opTriggerBandage) CHECK(FrozenPulseRule(op, eat) == FrozenPulseRule(op, plain));
	SFrozenPulseContext eat_menu = eat; eat_menu.menu_open = true;
	SFrozenPulseContext eat_loot = eat; eat_loot.loot_open = true;
	SFrozenPulseContext eat_paused = eat; eat_paused.paused = true;
	SFrozenPulseContext eat_holder = eat; eat_holder.holder = true;
	SFrozenPulseContext eat_box = eat; eat_box.box_pending = true;
	for (int op = tasg::opTriggerInventory; op <= tasg::opTriggerMouse2Click; ++op) {
		CHECK(FrozenPulseRule(op, eat_menu) == FrozenPulseRule(op, menu) && FrozenPulseRule(op, eat_loot) == FrozenPulseRule(op, loot)
			&& FrozenPulseRule(op, eat_paused) == FrozenPulseRule(op, paused));
		if (op != tasg::opTriggerMedkit && op != tasg::opTriggerBandage)
			CHECK(FrozenPulseRule(op, eat_holder) == FrozenPulseRule(op, holder) && FrozenPulseRule(op, eat_box) == FrozenPulseRule(op, box));
	}
	CHECK(FrozenPulseRule(tasg::opTriggerMedkit, eat_menu) == eFrozenPulseSwallow && FrozenPulseRule(tasg::opTriggerBandage, eat_loot) == eFrozenPulseSwallow
		&& FrozenPulseRule(tasg::opTriggerMedkit, eat_paused) == eFrozenPulseRun && FrozenPulseRule(tasg::opTriggerBandage, eat_holder) == eFrozenPulseRun
		&& FrozenPulseRule(tasg::opTriggerMedkit, eat_box) == eFrozenPulseRun);
	// An aggregate initialisation with fewer values leaves eat false, also one that sets reload.
	const SFrozenPulseContext nine = { false, false, false, false, false, false, false, true, true };
	CHECK(!plain.eat && !nine.eat && nine.reload);
	// The grenade type switch (tas_editor_predict_grenades, design 2026-12-08-tas-grenade-prediction, N2): with a grenade in
	// hand row 5 runs the ammo type key; without the flag it stays unvouched (it is in the unvouch list above). Rows 1, 2a and
	// 3 do not change; a holder and the box fall through to row 5. Every other key ignores the flag, and drops, reload and eat
	// alone do not run it. The launcher stays unvouched.
	SFrozenPulseContext nade = plain; nade.nade_type = true;
	CHECK(FrozenPulseRule(tasg::opTriggerAmmoType, nade) == eFrozenPulseRun && FrozenPulseRule(tasg::opTriggerAmmoType, plain) == eFrozenPulseUnvouch
		&& FrozenPulseRule(tasg::opTriggerAmmoType, drops) == eFrozenPulseUnvouch && FrozenPulseRule(tasg::opTriggerAmmoType, reload) == eFrozenPulseUnvouch
		&& FrozenPulseRule(tasg::opTriggerAmmoType, eat) == eFrozenPulseUnvouch && FrozenPulseRule(tasg::opTriggerLauncher, nade) == eFrozenPulseUnvouch);
	for (int op = tasg::opTriggerInventory; op <= tasg::opTriggerMouse2Click; ++op)
		if (op != tasg::opTriggerAmmoType) CHECK(FrozenPulseRule(op, nade) == FrozenPulseRule(op, plain));
	SFrozenPulseContext nade_menu = nade; nade_menu.menu_open = true;
	SFrozenPulseContext nade_loot = nade; nade_loot.loot_open = true;
	SFrozenPulseContext nade_paused = nade; nade_paused.paused = true;
	SFrozenPulseContext nade_holder = nade; nade_holder.holder = true;
	SFrozenPulseContext nade_box = nade; nade_box.box_pending = true;
	for (int op = tasg::opTriggerInventory; op <= tasg::opTriggerMouse2Click; ++op) {
		CHECK(FrozenPulseRule(op, nade_menu) == FrozenPulseRule(op, menu) && FrozenPulseRule(op, nade_loot) == FrozenPulseRule(op, loot)
			&& FrozenPulseRule(op, nade_paused) == FrozenPulseRule(op, paused));
		if (op != tasg::opTriggerAmmoType)
			CHECK(FrozenPulseRule(op, nade_holder) == FrozenPulseRule(op, holder) && FrozenPulseRule(op, nade_box) == FrozenPulseRule(op, box));
	}
	CHECK(FrozenPulseRule(tasg::opTriggerAmmoType, nade_menu) == eFrozenPulseSwallow && FrozenPulseRule(tasg::opTriggerAmmoType, nade_loot) == eFrozenPulseSwallow
		&& FrozenPulseRule(tasg::opTriggerAmmoType, nade_paused) == eFrozenPulseRun && FrozenPulseRule(tasg::opTriggerAmmoType, nade_holder) == eFrozenPulseRun
		&& FrozenPulseRule(tasg::opTriggerAmmoType, nade_box) == eFrozenPulseRun);
	// An aggregate initialisation with fewer values leaves nade_type false, also one that sets eat.
	const SFrozenPulseContext ten = { false, false, false, false, false, false, false, true, true, true };
	CHECK(!plain.nade_type && !ten.nade_type && ten.eat);
}

// How a run in the script's pause ends (design 2026-11-25-tas-pulses-keep-prediction, 4 and 10).
static void paused_span_end()
{
	CHECK(PausedStallFrames(20, 10) == 2000 && PausedStallFrames(2, 10) == 200 && PausedStallFrames(2, 0) == 200 && PausedStallFrames(1, 16) == 62);
	// A finish on the last sample's tick (live_finish = samples - 1) or on a paused frame after it (= samples).
	CHECK(!LiveFinishedInPause(-1, 5) && LiveFinishedInPause(4, 5) && LiveFinishedInPause(5, 5) && !LiveFinishedInPause(3, 5) && LiveFinishedInPause(0, 0));
	CHECK(LivePausedEnd(false, false, 0, 200) == eLivePausedGoesOn && LivePausedEnd(false, false, 199, 200) == eLivePausedGoesOn);
	CHECK(LivePausedEnd(false, false, 200, 200) == eLivePausedStall);
	CHECK(LivePausedEnd(false, true, 1, 200) == eLivePausedBreak && LivePausedEnd(true, false, 1, 200) == eLivePausedScriptEnds);
	// The order: the finish, then the break cell, then the stall.
	CHECK(LivePausedEnd(true, true, 500, 200) == eLivePausedScriptEnds && LivePausedEnd(false, true, 500, 200) == eLivePausedBreak);
}

static void pulse_keywords()
{
	CHECK(!strcmp(PulseKeyword(tasg::opTriggerUse), "use") && !strcmp(PulseKeyword(tasg::opTriggerQuickload), "quickload"));
	CHECK(!strcmp(PulseKeyword(tasg::opTriggerTimeDecel), "timedeccel") && !strcmp(PulseKeyword(tasg::opTriggerMouse1Click), "mouse1click"));
	CHECK(!strcmp(PulseKeyword(tasg::opTriggerAmmoType), "type") && !strcmp(PulseKeyword(tasg::opTriggerInventory), "inventory"));
	CHECK(!strcmp(PulseKeyword(tasg::opHoldFire), "") && !strcmp(PulseKeyword(0), "") && !strcmp(PulseKeyword(kItemLootClick2 + 1), ""));
	// The loot click pseudo items just past the trigger range (design 2026-12-01-tas-corpse-use-prediction, 7) read as the clicks.
	CHECK(kItemLootClick1 == tasg::opTriggerMouse2Click + 1 && kItemLootClick2 == tasg::opTriggerMouse2Click + 2);
	CHECK(!strcmp(PulseKeyword(kItemLootClick1), "mouse1click") && !strcmp(PulseKeyword(kItemLootClick2), "mouse2click"));
	// Every keyword is the grammar's own spelling.
	for (int op = tasg::opTriggerInventory; op <= tasg::opTriggerMouse2Click; ++op) {
		const char* k = PulseKeyword(op);
		CHECK(k && *k && tasg::detail::trigger_opcode(k) == op);
	}
}

static bool read_corpus(const char* name, std::string& out)
{
	const char* const roots[] = { "tools/tas_tests/corpus/", "../../tools/tas_tests/corpus/", "../../../tools/tas_tests/corpus/" };
	for (size_t i = 0; i < sizeof(roots) / sizeof(roots[0]); ++i) {
		FILE* f = fopen((std::string(roots[i]) + name).c_str(), "rb");
		if (!f) continue;
		out.clear();
		char buffer[4096];
		size_t got;
		while ((got = fread(buffer, 1, sizeof(buffer), f)) > 0) out.append(buffer, got);
		fclose(f);
		return true;
	}
	printf("  corpus file %s not found\n", name);
	return false;
}

static void stats_values()
{
	std::string bytes, value;
	CHECK(read_corpus("tasc_stats.ltx", bytes));
	CHECK(FindStatsValue(bytes, "script_type", value) && value == "level");
	CHECK(FindStatsValue(bytes, "level_name", value) && value == "L01_Escape");          // the last one wins
	CHECK(FindStatsValue(bytes, "start_zone", value) && value == "zone(4,5,6|1,1,1,0,0)");
	CHECK(FindStatsValue(bytes, "LEVEL_NAME", value) && value == "L01_Escape");
	CHECK(!FindStatsValue(bytes, "save_name", value) && value.empty());
	CHECK(read_corpus("tasc_comments.ltx", bytes));
	CHECK(FindStatsValue(bytes, "save_name", value) && value == "x");
	CHECK(!FindStatsValue(bytes, "key1", value));                                          // in [editor], not in [script_stats]
	CHECK(FindStatsValue("[script_stats]\r\nsave_name = \"my save\" // c\r\n\x1Asave_name = y\r\n", "save_name", value) && value == "my save");
}

// The checkpoint policy of the session (Task 12): the tick a text change takes effect, and the
// checkpoint a run restores. A 100-sample run: cells 0 to 2 on tick 0, the wait cell 3 armed on tick
// 40 and pending until it ran cell 4 on tick 60, cell 5 (the last) on tick 70, where the program ends.
static std::vector<SSample> policy_samples()
{
	std::vector<SSample> samples(100);
	for (size_t i = 0; i < samples.size(); ++i) {
		memset(&samples[i], 0, sizeof(samples[i]));
		samples[i].tick = 1000 + i;
		samples[i].cell_begin = samples[i].cell_end = (i < 40) ? 3u : (i < 60 ? 4u : 6u);
	}
	samples[0].cell_begin = 0; samples[0].cell_end = 3;
	samples[40].cell_begin = 3; samples[40].cell_end = 4;     // the wait is armed: its cell ran on tick 40
	samples[60].cell_begin = 4; samples[60].cell_end = 5;
	samples[70].cell_begin = 5; samples[70].cell_end = 6;     // the last cell: the program finished on tick 70
	return samples;
}

static void checkpoint_policy()
{
	const std::vector<SSample> samples = policy_samples();
	CHECK(ChangedTick(samples, 6, 3) == 40);                  // cell 3 ran on tick 40 (a changed wait: the tick it was armed)
	CHECK(ChangedTick(samples, 6, 0) == 0);
	CHECK(ChangedTick(samples, 6, 4) == 60);
	CHECK(ChangedTick(samples, 6, 6) == 70);                  // the program's size: the tick it finished
	CHECK(ChangedTick(samples, 9, 7) == UINT_MAX);            // never reached
	CHECK(ChangedTick(samples, 9, 9) == UINT_MAX);            // a program that never finished
	CHECK(ChangedTick(samples, 6, -1) == UINT_MAX);           // no different cell
	std::vector<unsigned> ticks;
	CHECK(PickCheckpoint(ticks, 60) == -1);
	ticks.push_back(0); ticks.push_back(25); ticks.push_back(50); ticks.push_back(75);
	CHECK(PickCheckpoint(ticks, 60) == 1);                    // the checkpoint at 25: 50 lies between it and the target
	CHECK(PickCheckpoint(ticks, 30) == 0);
	CHECK(PickCheckpoint(ticks, 10) == 0);
	CHECK(PickCheckpoint(ticks, 50) == 1);                    // a checkpoint at the target proves the one before it
	std::vector<unsigned> late(1, 25);
	CHECK(PickCheckpoint(late, 10) == -1);                    // none at or before the target
	// M9 (fix round 2): a checkpoint other than the start capture needs a stored state after it up to the target.
	CHECK(PickCheckpoint(late, 40) == -1);                    // 25 alone: nothing between it and 40 would be compared
	std::vector<unsigned> early;
	early.push_back(28); early.push_back(41); early.push_back(50);
	CHECK(PickCheckpoint(early, 40) == -1);                   // the early start mode: no start capture, nothing in (28, 40]
	CHECK(PickCheckpoint(early, 41) == 0);                    // 41 lies in (28, 41]
	CHECK(PickCheckpoint(early, 60) == 1);
	CHECK(PickCheckpoint(ticks, 0) == 0);                     // the start capture needs no overlap
}

// The epoch rule (plan 2026-12-03-tas-loot-live-vs-true, A3a): a restore is direct only when the world's epoch equals the
// checkpoint's; a lower world epoch restores the last checkpoint of its own epoch and simulates forward; a higher one reboots.
static void checkpoint_epoch_rule()
{
	// radmain2's checkpoints: 0..1350 before the Take All (epoch 0), 1375 after its 12 transfers (2 operations each: 24),
	// 1400.. after the belt move (25).
	std::vector<unsigned> epochs;
	epochs.push_back(0); epochs.push_back(0); epochs.push_back(0); epochs.push_back(24); epochs.push_back(25); epochs.push_back(25);
	SEpochDecision d = EpochRestoreDecision(epochs, -1, 25, false);
	CHECK(d.kind == eEpochNone && d.index == -1 && d.target_epoch == 25);    // nothing picked: not this rule's
	d = EpochRestoreDecision(epochs, 5, 25, false);
	CHECK(d.kind == eEpochDirect && d.index == 5 && d.target_epoch == 25);   // same epoch after the loot
	d = EpochRestoreDecision(epochs, 1, 0, false);
	CHECK(d.kind == eEpochDirect && d.index == 1 && d.target_epoch == 0);    // same epoch before the loot
	d = EpochRestoreDecision(epochs, 1, 25, false);
	CHECK(d.kind == eEpochReboot && d.index == -1 && d.target_epoch == 0);   // a seek back across the loot
	d = EpochRestoreDecision(epochs, 3, 25, false);
	CHECK(d.kind == eEpochReboot && d.target_epoch == 24);                   // between the transfer and the belt move
	d = EpochRestoreDecision(epochs, 4, 0, false);
	CHECK(d.kind == eEpochForward && d.index == 2 && d.target_epoch == 25);  // a seek forward across the loot
	d = EpochRestoreDecision(epochs, 3, 24, false);
	CHECK(d.kind == eEpochDirect && d.index == 3);
	d = EpochRestoreDecision(epochs, 5, 24, false);
	CHECK(d.kind == eEpochForward && d.index == 3 && d.target_epoch == 25);
	std::vector<unsigned> later(2, 7);                                          // no checkpoint of the world's epoch
	d = EpochRestoreDecision(later, 1, 3, false);
	CHECK(d.kind == eEpochReboot && d.target_epoch == 7);
	d = EpochRestoreDecision(epochs, 9, 0, false);
	CHECK(d.kind == eEpochNone);                                              // an index outside the list
	// The strict form: a world with epoch > 0 never restores.
	d = EpochRestoreDecision(epochs, 5, 25, true);
	CHECK(d.kind == eEpochReboot && d.target_epoch == 25);
	d = EpochRestoreDecision(epochs, 1, 0, true);
	CHECK(d.kind == eEpochDirect && d.index == 1);
	d = EpochRestoreDecision(epochs, 4, 0, true);
	CHECK(d.kind == eEpochForward && d.index == 2);
}

// The thinning of the store: every second one of those that may go, in passes, never the first and never
// the two nearest to the playhead.
static void checkpoint_thinning()
{
	std::vector<unsigned> ticks, sizes;
	for (unsigned i = 0; i < 10; ++i) {
		ticks.push_back(i * 25);
		sizes.push_back(10);
	}
	CHECK(ThinCheckpoints(ticks, sizes, 100, 225).empty());   // at the bound: nothing goes
	std::vector<size_t> d = ThinCheckpoints(ticks, sizes, 95, 225);
	// The playhead at the last: 8 and 9 stay; of 1..7 every second goes (2, 4, 6), one pass is enough.
	CHECK(d.size() == 3 && d[0] == 2 && d[1] == 4 && d[2] == 6);
	d = ThinCheckpoints(ticks, sizes, 45, 0);
	// The playhead at 0: 0 and 1 stay; passes over 2..9 drop 3, 5, 7, 9, then 4, 8: 40 bytes left.
	CHECK(d.size() == 6 && d[0] == 3 && d[1] == 4 && d[5] == 9);
	for (size_t i = 0; i < d.size(); ++i)
		CHECK(d[i] != 0 && d[i] != 1);
	std::vector<unsigned> two(2, 10), two_ticks;
	two_ticks.push_back(0);
	two_ticks.push_back(25);
	CHECK(ThinCheckpoints(two_ticks, two, 5, 25).empty());   // nothing may go
}

// ExportFileName and ExportDefaultName: the name rule of the menu's "Export script".
static void export_file_names()
{
	std::string file, err;
	const char* ok_in[] = { "run", "  Run.LTX ", "a-b.c_d" };
	const char* ok_out[] = { "run.ltx", "Run.LTX", "a-b.c_d.ltx" };
	for (int i = 0; i < 3; ++i)
		CHECK(ExportFileName(ok_in[i], file, err) && file == ok_out[i] && err.empty());
	const std::string stem60(60, 'a'), stem61(61, 'a');
	const std::string bad_form = "the name must have 1 to 60 characters of A-Z, a-z, 0-9, _, - and . before .ltx";
	CHECK(ExportFileName(stem60, file, err) && file == stem60 + ".ltx");
	const char* bad_in[] = { "", "   ", ".ltx", "a/b", "a b", "a:b", ".hidden", "name.", "con", "CON.ltx", "com1.x", "lpt9" };
	const std::string bad_err[] = {
		"the name is empty", "the name is empty", bad_form, bad_form, bad_form, bad_form,
		"the name must not begin or end with a dot", "the name must not begin or end with a dot",
		"'con' is a name Windows keeps for a device", "'con' is a name Windows keeps for a device",
		"'com1' is a name Windows keeps for a device", "'lpt9' is a name Windows keeps for a device" };
	for (int i = 0; i < 12; ++i)
	{
		CHECK(!ExportFileName(bad_in[i], file, err));
		CHECK(err == bad_err[i]);
	}
	CHECK(!ExportFileName(stem61, file, err) && err == bad_form);
	CHECK(ExportDefaultName("l05_bar") == "l05_bar-export.ltx");
	CHECK(ExportDefaultName("L05 Bar") == "l05_bar-export.ltx");
	CHECK(ExportDefaultName("") == "script-export.ltx");
}

// The notice rule of the joined objects (core/TasEdPhysRule.h, design 2026-12-01-tas-corpse-ragdoll-prediction, 6).
static void phys_join_flags()
{
	// The freeze: a ragdoll (awake, or asleep with its last update pending) has neither flag; a non-ragdoll is legacy.
	SJoinFlags f = JoinFlags(eJoinFreeze, false, false, true, false);
	CHECK(!f.influenced && !f.legacy);
	f = JoinFlags(eJoinFreezeAsleep, false, false, true, false);
	CHECK(!f.influenced && !f.legacy);
	f = JoinFlags(eJoinFreeze, false, false, false, false);
	CHECK(!f.influenced && f.legacy);
	// A contact join takes the joiner's flags; a ragdoll is never legacy; the joiner's flags are ignored on other paths.
	f = JoinFlags(eJoinContact, true, false, false, false);
	CHECK(f.influenced && !f.legacy);
	f = JoinFlags(eJoinContact, true, false, true, false);
	CHECK(f.influenced && !f.legacy);
	f = JoinFlags(eJoinContact, false, true, false, false);
	CHECK(!f.influenced && f.legacy);
	f = JoinFlags(eJoinContact, false, true, true, false);
	CHECK(!f.influenced && !f.legacy);
	f = JoinFlags(eJoinContact, false, false, false, false);
	CHECK(!f.influenced && !f.legacy);
	f = JoinFlags(eJoinContact, true, true, false, false);
	CHECK(f.influenced && f.legacy);
	// The actor-caused paths and a live projectile are influenced.
	f = JoinFlags(eJoinActivated, false, false, true, false);
	CHECK(f.influenced && !f.legacy);
	f = JoinFlags(eJoinDoor, false, false, false, false);
	CHECK(f.influenced && !f.legacy);
	f = JoinFlags(eJoinFreeze, false, false, false, true);
	CHECK(f.influenced && f.legacy);
	f = JoinFlags(eJoinContact, false, false, false, true);
	CHECK(f.influenced && !f.legacy);
}

static void phys_touch_rule()
{
	// Every combination of the touched side's ragdoll / influenced / legacy / awake / scripted and the other's influence.
	for (int bits = 0; bits < 64; ++bits)
	{
		const bool ragdoll = (bits & 1) != 0, influenced = (bits & 2) != 0, legacy = (bits & 4) != 0, awake = (bits & 8) != 0, scripted = (bits & 16) != 0, other = (bits & 32) != 0;
		const STouchResult r = PhysTouchRule(ragdoll, influenced, legacy, awake, scripted, other);
		const bool passes = other && !influenced;
		CHECK(r.become_influenced == passes);
		CHECK(r.take_touch_xforms == (passes && !legacy));
		CHECK(r.raise_settling == (passes && ragdoll && awake));
		CHECK(r.raise_scripted == (passes && !ragdoll && scripted && !legacy));
	}
	// Influence never passes from a legacy-only side: the caller passes other_influenced = false for it.
	const STouchResult none = PhysTouchRule(true, false, false, true, false, false);
	CHECK(!none.become_influenced && !none.raise_settling);
	// The settling corpse the actor touches: influenced, its transforms now, bit 24.
	const STouchResult corpse = PhysTouchRule(true, false, false, true, false, true);
	CHECK(corpse.become_influenced && corpse.take_touch_xforms && corpse.raise_settling && !corpse.raise_scripted);
	// An asleep corpse a bolt wakes: influenced, no bit 24 (bit 23 measures from the touch).
	const STouchResult asleep = PhysTouchRule(true, false, false, false, false, true);
	CHECK(asleep.become_influenced && asleep.take_touch_xforms && !asleep.raise_settling);
}

static void phys_moved_and_foreign()
{
	CHECK(!MovedEligible(false, false, false));
	CHECK(MovedEligible(true, false, false) && MovedEligible(false, true, false) && MovedEligible(true, true, false));
	CHECK(!MovedEligible(true, false, true) && !MovedEligible(false, true, true));
	CHECK(ForeignNotice(true, 1u) == 1u && ForeignNotice(true, 2u) == 2u && ForeignNotice(true, 4u) == 4u);
	CHECK(ForeignNotice(false, 1u) == 0u && ForeignNotice(false, 2u) == 0u && ForeignNotice(false, 4u) == 0u);
}

// E1 (plan 2026-12-03-tas-loot-live-vs-true): the judge of a live run on the fields that are not in the trace record.
static CPath with_extras(const CPath& p)
{
	CPath out;
	for (size_t i = 0; i < p.Size(); ++i) {
		SSample s = p.At(i);
		s.weight = 4.3f; s.items = 6; s.belt = 0; s.inv_hash = 0x1234u; s.bag = 0x5678u;
		out.Push(s);
	}
	return out;
}

static CPath edited(const CPath& p, size_t at, void (*edit)(SSample&), size_t from_on = 0)
{
	CPath out;
	for (size_t i = 0; i < p.Size(); ++i) {
		SSample s = p.At(i);
		if (i == at || (from_on && i >= at)) edit(s);
		out.Push(s);
	}
	return out;
}

static void more_weight_small(SSample& s) { s.weight += 5e-4f; }
static void more_weight(SSample& s) { s.weight += 2e-3f; }
static void more_items(SSample& s) { s.items += 1; }
static void other_belt(SSample& s) { s.belt += 1; }
static void other_inventory(SSample& s) { s.inv_hash ^= 1u; }
static void other_bag(SSample& s) { s.bag ^= 1u; }
static void less_health(SSample& s) { s.health -= 0.1f; }
static void less_power(SSample& s) { s.power -= 0.01f; }
static void unvouching(SSample& s) { s.notices |= kNoticeNotPredicted; }
static void point_notice(SSample& s) { s.notices |= kNoticeObjectMoved; }
static void yaw_off(SSample& s) { s.yaw += 0.001f; }

static void judge_live_run();
static void judge_live_break();

// N18: every existing CompareForStatus and JudgeLiveRun case gives today's result with a tolerance that is off: from -1, and a
// blast hit (from at the start or inside the paths) with the position limit 0 or below.
static void blast_tolerance_off()
{
	const SBlastTolerance offs[] = { { -1, 0.3f, 7.5f, 1 }, { 0, 0.f, 7.5f, 1 }, { 3, 0.f, 50.f, 5 }, { 0, -1.f, 7.5f, 1 }, { -1, 10.f, 50.f, 5 } };
	for (size_t k = 0; k < sizeof(offs) / sizeof(offs[0]); ++k) {
		g_blast_tol = &offs[k];
		compare_for_status();
		judge_live_run();
		judge_live_break();
	}
	g_blast_tol = 0;
}

// A path of n samples, 0.1 m apart along x, falling at 10 m/s until the landing on sample land (airborne before it).
static CPath blast_path(size_t n, size_t land)
{
	CPath p;
	for (size_t i = 0; i < n; ++i) {
		SSample s = sample(1000 + i, 2000 + i, 50000 + 10 * (unsigned)i, 1.f + 0.1f * i, i < land ? 1 : 0);
		s.vel[1] = i < land ? -10.f : 0.f;
		p.Push(s);
	}
	return p;
}

static CPath with_sample(const CPath& p, size_t index, const SSample& s)
{
	CPath q;
	for (size_t i = 0; i < p.Size(); ++i) q.Push(i == index ? s : p.At(i));
	return q;
}

static bool near_value(float a, float b) { return a - b < 1e-4f && b - a < 1e-4f; }

// N18: the tolerant compare after a blast hit (bit 31 at sample 5).
static void blast_tolerance()
{
	CPath predicted = blast_path(12, 9);
	{ SSample s = predicted.At(5); s.notices |= kNoticeBlastHit; predicted = with_sample(predicted, 5, s); }
	CHECK(FirstBlastHit(predicted) == 5 && FirstBlastHit(blast_path(12, 9)) == -1 && FirstBlastHit(CPath()) == -1);
	const SBlastTolerance tol = { FirstBlastHit(predicted), 0.3f, 7.5f, 1 };
	SCompare out, want;
	SBlastSeen seen;
	std::string field;
	// The live run equal: verified, nothing used (bit for bit).
	CHECK(JudgeLiveRun(predicted, eHorizonEnd, predicted, eLiveEndScript, out, &tol, &seen) == eVerdictVerified && !seen.used && seen.tick == -1);
	// 0.01 m off at sample 6: verified within blast spread, the largest values at 6.
	SSample off = predicted.At(6);
	off.pos[0] += 0.01f;
	const CPath near_live = with_sample(predicted, 6, off);
	CHECK(JudgeLiveRun(predicted, eHorizonEnd, near_live, eLiveEndScript, out, &tol, &seen) == eVerdictVerified);
	CHECK(seen.used && near_value(seen.pos, 0.01f) && seen.vel == 0.f && seen.tick == 6);
	CHECK(CompareForStatus(predicted, eHorizonEnd, near_live, out, &tol, &seen) == eCompareVerified && seen.used && seen.tick == 6);
	CHECK(JudgeLiveRun(predicted, eHorizonStall, near_live, eLiveEndScript, out, &tol, &seen) == eVerdictVerifiedToHorizon && seen.used);
	// Without the tolerance, with the position limit 0, and for the same paths without bit 31: today's DIFFERS in pos.x.
	CHECK(JudgeLiveRun(predicted, eHorizonEnd, near_live, eLiveEndScript, out) == eVerdictDiffers && out.tick == 6 && out.field == "pos.x");
	const SBlastTolerance zero = { 5, 0.f, 7.5f, 1 };
	CHECK(JudgeLiveRun(predicted, eHorizonEnd, near_live, eLiveEndScript, out, &zero, &seen) == eVerdictDiffers && out.tick == 6 && out.field == "pos.x" && !seen.used);
	const CPath plain = blast_path(12, 9);
	const CPath plain_live = with_sample(plain, 6, off);
	const SBlastTolerance none = { FirstBlastHit(plain), 0.3f, 7.5f, 1 };
	CHECK(JudgeLiveRun(plain, eHorizonEnd, plain_live, eLiveEndScript, out, &none, &seen) == eVerdictDiffers && out.tick == 6 && out.field == "pos.x" && !seen.used);
	// Beyond the position limit (0.5 m up, no sample within +-1 that close): differs at 6, "pos (blast spread)".
	SSample far = predicted.At(6);
	far.pos[1] += 0.5f;
	CHECK(JudgeLiveRun(predicted, eHorizonEnd, with_sample(predicted, 6, far), eLiveEndScript, out, &tol, &seen) == eVerdictDiffers);
	CHECK(out.tick == 6 && out.field == "pos (blast spread)" && out.field == kFieldBlastPos && near_value(seen.diff_pos, 0.5f) && seen.diff_vel < 0.f);
	// Beyond the velocity limit (10 m/s sideways, the position equal): "vel (blast spread)".
	SSample fast = predicted.At(6);
	fast.vel[2] += 10.f;
	CHECK(JudgeLiveRun(predicted, eHorizonEnd, with_sample(predicted, 6, fast), eLiveEndScript, out, &tol, &seen) == eVerdictDiffers);
	CHECK(out.tick == 6 && out.field == "vel (blast spread)" && out.field == kFieldBlastVel && near_value(seen.diff_vel, 10.f) && near_value(seen.diff_pos, 0.f));
	// A difference before the hit (sample 4) differs exactly as today.
	SSample early = predicted.At(4);
	early.pos[0] += 0.01f;
	const CPath early_live = with_sample(predicted, 4, early);
	CHECK(JudgeLiveRun(predicted, eHorizonEnd, early_live, eLiveEndScript, out, &tol, &seen) == eVerdictDiffers && out.tick == 4 && out.field == "pos.x" && !seen.used);
	CHECK(JudgeLiveRun(predicted, eHorizonEnd, early_live, eLiveEndScript, want) == eVerdictDiffers && want.tick == out.tick && want.field == out.field);
	// A landing one tick later in the live run (velocity and airborne shifted by one sample): verified with 1 tick of slack,
	// differs with none (10 m/s at the predicted landing's sample).
	{
		CPath live = blast_path(12, 10);
		SSample s = live.At(5); s.notices |= kNoticeBlastHit; live = with_sample(live, 5, s);
		CHECK(JudgeLiveRun(predicted, eHorizonEnd, live, eLiveEndScript, out, &tol, &seen) == eVerdictVerified);
		CHECK(seen.used && near_value(seen.pos, 0.1f) && seen.vel == 0.f && seen.tick == 9);
		const SBlastTolerance strict = { 5, 0.3f, 7.5f, 0 };
		CHECK(JudgeLiveRun(predicted, eHorizonEnd, live, eLiveEndScript, out, &strict, &seen) == eVerdictDiffers && out.tick == 9 && out.field == "vel (blast spread)");
	}
	// A yaw difference at 7 is not compared after the hit; a steps difference at 7 still differs.
	SSample yaw = predicted.At(7);
	yaw.yaw += 0.5f; yaw.pitch += 0.1f; yaw.mstate ^= 4u; yaw.airborne = !yaw.airborne;
	CHECK(JudgeLiveRun(predicted, eHorizonEnd, with_sample(predicted, 7, yaw), eLiveEndScript, out, &tol, &seen) == eVerdictVerified);
	CHECK(seen.used && seen.pos == 0.f && seen.vel == 0.f && seen.tick == 7);
	SSample steps = predicted.At(7);
	steps.steps += 1;
	CHECK(JudgeLiveRun(predicted, eHorizonEnd, with_sample(predicted, 7, steps), eLiveEndScript, out, &tol, &seen) == eVerdictDiffers && out.tick == 7 && out.field == "steps");
	SSample clock = predicted.At(7);
	clock.time_ms += 1;
	CHECK(FirstDifferenceBlast(predicted, with_sample(predicted, 7, clock), 12, tol, &seen, field) == 7 && field == "time_ms");
	// The length rule is FirstDifference's: a live run shorter than the prediction that ended with its script.
	CPath shorter = near_live;
	shorter.Truncate(9);
	CHECK(JudgeLiveRun(predicted, eHorizonEnd, shorter, eLiveEndScript, out, &tol, &seen) == eVerdictDiffers && out.tick == 9 && out.field == "length" && seen.used);
	CHECK(FirstDifferenceBlast(predicted, shorter, 12, tol, 0, field) == 9 && field == "length");
	CHECK(FirstDifferenceBlast(predicted, shorter, 9, tol, 0, field) == -1 && CPath::FirstDifference(predicted, shorter, 9, field) == 6);
	// The hit on the last sample of a shorter count, the slack at the path's ends.
	const SBlastTolerance late = { 11, 0.3f, 7.5f, 5 };
	SSample last = predicted.At(11);
	last.pos[2] += 0.2f;
	CHECK(FirstDifferenceBlast(predicted, with_sample(predicted, 11, last), 12, late, &seen, field) == -1 && seen.used && seen.tick == 11);
	CHECK(FirstDifferenceBlast(predicted, with_sample(predicted, 11, last), 11, late, &seen, field) == -1 && !seen.used);
}

static void judge_live_extras()
{
	const CPath predicted = with_extras(ten_samples(1000, 2000, 50000));
	const std::vector<SJudgeHit> none;
	SCompare io;
	SExtraJudge out;

	// The new fields are not in the trace line: hash and first difference do not see them.
	CHECK(predicted.Hash() == ten_samples(1000, 2000, 50000).Hash());
	CPath all_other = edited(predicted, 0, more_items, 1);
	all_other = edited(all_other, 0, more_weight, 1);
	all_other = edited(all_other, 0, other_bag, 1);
	all_other = edited(all_other, 0, other_inventory, 1);
	CHECK(all_other.Hash() == predicted.Hash());
	std::string field;
	CHECK(CPath::FirstDifference(predicted, all_other, 10, field) == -1);

	// Equal: the verdict stands, nothing raw.
	ELiveVerdict v = JudgeLiveRun(predicted, eHorizonEnd, predicted, eLiveEndScript, io);
	CHECK(v == eVerdictVerified);
	CHECK(JudgeLiveExtras(predicted, predicted, v, io, none, out) == eVerdictVerified);
	CHECK(out.tick == -1 && out.raw_tick == -1 && out.cut_tick == -1 && out.compared == 10 && out.warn_tick == -1);

	// Weight within 1e-3 kg is equal; 2e-3 kg differs at its tick and field.
	CPath live = edited(predicted, 4, more_weight_small, 1);
	v = JudgeLiveRun(predicted, eHorizonEnd, live, eLiveEndScript, io);
	CHECK(JudgeLiveExtras(predicted, live, v, io, none, out) == eVerdictVerified && out.raw_tick == -1);
	live = edited(predicted, 4, more_weight, 1);
	v = JudgeLiveRun(predicted, eHorizonEnd, live, eLiveEndScript, io);
	CHECK(JudgeLiveExtras(predicted, live, v, io, none, out) == eVerdictDiffers);
	CHECK(out.tick == 4 && out.field == "weight" && io.status == eCompareDiffers && io.tick == 4 && io.field == "weight");

	// Each inventory field by name, in the order weight, items, belt, inventory, bag.
	live = edited(predicted, 3, more_items, 1);
	v = JudgeLiveRun(predicted, eHorizonEnd, live, eLiveEndScript, io);
	CHECK(JudgeLiveExtras(predicted, live, v, io, none, out) == eVerdictDiffers && out.tick == 3 && out.field == "items");
	live = edited(predicted, 3, other_belt);
	v = JudgeLiveRun(predicted, eHorizonEnd, live, eLiveEndScript, io);
	CHECK(JudgeLiveExtras(predicted, live, v, io, none, out) == eVerdictDiffers && out.tick == 3 && out.field == "belt");
	live = edited(predicted, 3, other_inventory);
	v = JudgeLiveRun(predicted, eHorizonEnd, live, eLiveEndScript, io);
	CHECK(JudgeLiveExtras(predicted, live, v, io, none, out) == eVerdictDiffers && out.field == "inventory");
	live = edited(predicted, 3, other_bag);
	v = JudgeLiveRun(predicted, eHorizonEnd, live, eLiveEndScript, io);
	CHECK(JudgeLiveExtras(predicted, live, v, io, none, out) == eVerdictDiffers && out.field == "bag");
	live = edited(edited(predicted, 3, other_bag), 3, more_items);
	v = JudgeLiveRun(predicted, eHorizonEnd, live, eLiveEndScript, io);
	CHECK(JudgeLiveExtras(predicted, live, v, io, none, out) == eVerdictDiffers && out.field == "items");

	// The notice cut: an unvouching notice of the prediction at tick 2 ends the judging; a difference from 3 on is only
	// raw. A point notice does not cut. A difference before the cut differs.
	const CPath cut2 = edited(predicted, 2, unvouching);
	live = edited(cut2, 3, more_items, 1);
	v = JudgeLiveRun(cut2, eHorizonEnd, live, eLiveEndScript, io);
	CHECK(v == eVerdictVerified);
	CHECK(JudgeLiveExtras(cut2, live, v, io, none, out) == eVerdictVerified);
	CHECK(out.cut_tick == 2 && out.compared == 10 && out.tick == -1 && out.raw_tick == 3 && out.raw_field == "items");
	live = edited(cut2, 2, more_items, 1);      // at the notice tick itself: not judged
	CHECK(JudgeLiveExtras(cut2, live, v, io, none, out) == eVerdictVerified && out.raw_tick == 2);
	live = edited(cut2, 1, more_items, 1);
	CHECK(JudgeLiveExtras(cut2, live, v, io, none, out) == eVerdictDiffers && out.tick == 1);
	const CPath point2 = edited(predicted, 2, point_notice);
	live = edited(point2, 3, more_items, 1);
	v = JudgeLiveRun(point2, eHorizonEnd, live, eLiveEndScript, io);
	CHECK(JudgeLiveExtras(point2, live, v, io, none, out) == eVerdictDiffers && out.cut_tick == -1 && out.tick == 3);

	// Health or power: a warning when a hit on the actor lies at or before the tick, else a difference.
	std::vector<SJudgeHit> hits;
	SJudgeHit hit; hit.tick = 5; hit.who = "rad_killer_0005";
	hits.push_back(hit);
	live = edited(predicted, 6, less_health, 1);
	v = JudgeLiveRun(predicted, eHorizonEnd, live, eLiveEndScript, io);
	CHECK(JudgeLiveExtras(predicted, live, v, io, hits, out) == eVerdictVerified);
	CHECK(out.tick == -1 && out.warn_tick == 6 && out.warn_field == "health" && out.hit_who == "rad_killer_0005" && out.hit_tick == 5);
	live = edited(predicted, 5, less_power, 1);
	CHECK(JudgeLiveExtras(predicted, live, v, io, hits, out) == eVerdictVerified && out.warn_tick == 5 && out.warn_field == "power");
	live = edited(predicted, 4, less_health, 1);  // the hit comes after the difference: no explanation
	CHECK(JudgeLiveExtras(predicted, live, v, io, hits, out) == eVerdictDiffers && out.tick == 4 && out.field == "health");
	live = edited(predicted, 4, less_power, 1);
	CHECK(JudgeLiveExtras(predicted, live, v, io, none, out) == eVerdictDiffers && out.tick == 4 && out.field == "power");
	// After a warning health and power are no longer compared; an inventory difference later still differs.
	live = edited(edited(predicted, 6, less_health, 1), 8, more_items, 1);
	CHECK(JudgeLiveExtras(predicted, live, v, io, hits, out) == eVerdictDiffers && out.warn_tick == 6 && out.tick == 8 && out.field == "items");
	// The notice cut ends the inventory fields only (plan E1): health and power are judged past it. A hit after the cut
	// gives its warning; a health difference after the cut without a hit differs; an inventory difference there does not.
	live = edited(edited(cut2, 6, less_health, 1), 3, more_items, 1);
	v = JudgeLiveRun(cut2, eHorizonEnd, live, eLiveEndScript, io);
	CHECK(JudgeLiveExtras(cut2, live, v, io, hits, out) == eVerdictVerified);
	CHECK(out.cut_tick == 2 && out.compared == 10 && out.tick == -1 && out.warn_tick == 6 && out.warn_field == "health"
		&& out.hit_who == "rad_killer_0005" && out.hit_tick == 5 && out.raw_tick == 3);
	live = edited(cut2, 6, less_health, 1);
	CHECK(JudgeLiveExtras(cut2, live, v, io, none, out) == eVerdictDiffers && out.tick == 6 && out.field == "health" && io.tick == 6);
	live = edited(cut2, 7, less_power, 1);
	v = JudgeLiveRun(cut2, eHorizonEnd, live, eLiveEndScript, io);
	CHECK(JudgeLiveExtras(cut2, live, v, io, none, out) == eVerdictDiffers && out.tick == 7 && out.field == "power");

	// A path difference: the extra fields are judged before it; an earlier extra difference names the earlier tick.
	live = edited(edited(predicted, 7, yaw_off), 2, other_belt);
	v = JudgeLiveRun(predicted, eHorizonEnd, live, eLiveEndScript, io);
	CHECK(v == eVerdictDiffers && io.tick == 7);
	CHECK(JudgeLiveExtras(predicted, live, v, io, none, out) == eVerdictDiffers && io.tick == 2 && io.field == "belt");
	live = edited(edited(predicted, 7, yaw_off), 8, other_belt);
	v = JudgeLiveRun(predicted, eHorizonEnd, live, eLiveEndScript, io);
	CHECK(JudgeLiveExtras(predicted, live, v, io, none, out) == eVerdictDiffers && io.tick == 7 && io.field == "yaw" && out.tick == -1 && out.raw_tick == 8);

	// A run stopped by request proves nothing: unchanged, whatever the extras.
	CPath stopped = edited(predicted, 1, more_items, 1);
	stopped.Truncate(4);
	v = JudgeLiveRun(predicted, eHorizonEnd, stopped, eLiveEndRequest, io);
	CHECK(v == eVerdictUnchanged);
	CHECK(JudgeLiveExtras(predicted, stopped, v, io, none, out) == eVerdictUnchanged && out.raw_tick == 1);

	// Verified to the horizon: judged over the ticks compared.
	CPath to_item = predicted;
	to_item.Truncate(6);
	live = edited(predicted, 7, more_items, 1);
	v = JudgeLiveRun(to_item, eHorizonItem, live, eLiveEndScript, io);
	CHECK(v == eVerdictVerifiedToHorizon);
	CHECK(JudgeLiveExtras(to_item, live, v, io, none, out) == eVerdictVerifiedToHorizon && out.compared == 6);
	CHECK(ExtraFieldDifference(predicted.At(0), live.At(9), false)[0] != 0);
	CHECK(ExtraFieldDifference(predicted.At(0), edited(predicted, 0, less_health).At(0), false)[0] == 0);
}

int main()
{
	run("phys_join_flags", phys_join_flags);
	run("phys_touch_rule", phys_touch_rule);
	run("phys_moved_and_foreign", phys_moved_and_foreign);
	run("checkpoint_policy", checkpoint_policy);
	run("checkpoint_epoch_rule", checkpoint_epoch_rule);
	run("checkpoint_thinning", checkpoint_thinning);
	run("export_file_names", export_file_names);
	run("stop_cells", stop_cells);
	run("frozen_pulse_rule", frozen_pulse_rule);
	run("paused_span_end", paused_span_end);
	run("pulse_keywords", pulse_keywords);
	run("stats_values", stats_values);
	run("path_hash", path_hash);
	run("path_first_difference", path_first_difference);
	run("compare_for_status", compare_for_status);
	run("judge_live_run", judge_live_run);
	run("judge_live_break", judge_live_break);
	run("blast_tolerance_off", blast_tolerance_off);
	run("blast_tolerance", blast_tolerance);
	run("judge_live_extras", judge_live_extras);
	run("path_hash_prefix", path_hash_prefix);
	run("fake_model_edit_moves_nodes", fake_model_edit_moves_nodes);
	run("node_views_titles", node_views_titles);
	run("node_views_rows", node_views_rows);
	run("node_views_ambient_strafebot", node_views_ambient_strafebot);
	run("node_views_wrapped_strafe_jump", node_views_wrapped_strafe_jump);
	run("view_items", view_items);
	run("row_edits", row_edits);
	run("item_chip_texts", item_chip_texts);
	run("chip_texts_keep_three_decimals", chip_texts_keep_three_decimals);
	run("row_yaw_short_number", row_yaw_short_number);
	run("wait_counts_short_number", wait_counts_short_number);
	run("view_state_defaults", view_state_defaults);
	if (g_fail) {
		printf("%d check(s) failed\n", g_fail);
		return 1;
	}
	printf("all ok\n");
	return 0;
}
