// The rules of F.6 that the verifier runs, in the order of their numbers. The order is the order of the lines in the
// report. Rule numbers are stable; X13 and X15 have no code (withdrawn, by eye).

#include "SrmRule.h"

namespace srmd {

namespace {

const SRuleEntry kRules[] = {
	{ "X1", MakeRuleX01 },
	{ "X2", MakeRuleX02 },
	{ "X3", MakeRuleX03 },
	{ "X4", MakeRuleX04 },
	{ "X5", MakeRuleX05 },
	{ "X6", MakeRuleX06 },
	{ "X7", MakeRuleX07 },
	{ "X8", MakeRuleX08 },
	{ "X9", MakeRuleX09 },
	{ "X10", MakeRuleX10 },
	{ "X11", MakeRuleX11 },
	{ "X12", MakeRuleX12 },
	{ "X14", MakeRuleX14 },
	{ "X16", MakeRuleX16 },
	{ "X17", MakeRuleX17 },
	{ "X18", MakeRuleX18 },
};

}	// namespace

const SRuleEntry* RuleTable(size_t& count)
{
	count = sizeof(kRules) / sizeof(kRules[0]);
	return kRules;
}

}	// namespace srmd
