// The items PARAMS, CODE and CODEFULL of the sealed stream, engine side: shows the values of the running game to CParams in every
// frame, tells CCodeState where the device functions are, and gives what both have made to the encoder at every beat.

#include "stdafx.h"

#include "SrmCodeState.h"
#include "SrmEncSealed.h"
#include "SrmParams.h"
#include "SrmRecorder.h"
#include "SrmSealedPush.h"
#include "SrmSystem.h"
#include "SrmTestCommands.h"
#include "../SRMDemoGame.h"
#include "../SRMFrameHost.h"
#include "../../Xr_input.h"
#include "../../XR_IOConsole.h"
#include "../../xr_ioc_cmd.h"

#include <new>

extern ISrmParamSource* g_srm_param_source;		// SrmHooks.cpp

using namespace srmd;

namespace {

enum { kParamsBytes = 24 << 10 };

// Never destroyed: the writer and the thread may still run while the process ends.
CParams& Params()
{
	alignas(CParams) static char place[sizeof(CParams)];
	static CParams* const params = new (place) CParams();
	return *params;
}

CCodeState& Code()
{
	alignas(CCodeState) static char place[sizeof(CCodeState)];
	static CCodeState* const code = new (place) CCodeState();
	return *code;
}

// The devices of CInput, which keeps them for itself: an explicit instantiation may name a private member.
template <class Tag, typename Tag::type M> struct SRob { friend typename Tag::type Rob(Tag) { return M; } };
struct RKeyboard { typedef LPDIRECTINPUTDEVICE8 CInput::* type; friend type Rob(RKeyboard); };
struct RMouse { typedef LPDIRECTINPUTDEVICE8 CInput::* type; friend type Rob(RMouse); };
template struct SRob<RKeyboard, &CInput::pKeyboard>;
template struct SRob<RMouse, &CInput::pMouse>;

// The function number 'i' of a COM object.
const void* Method(const void* object, u32 i)
{
	return object ? (*(void* const* const*)object)[i] : nullptr;
}

#if SRMD_EVIDENCE_TESTS
// Only with -srm_test, for the measurement of frame times: the pace of the passes, usual, none or loop.
class CCC_SrmTestState : public IConsole_Command
{
public:
	CCC_SrmTestState(LPCSTR name) : IConsole_Command(name) {}
	virtual void Execute(LPCSTR args)
	{
		Code().Pace(!xr_strcmp(args, "none") ? CCodeState::PACE_NONE : !xr_strcmp(args, "loop") ? CCodeState::PACE_WITHOUT_PAUSE : CCodeState::PACE_USUAL);
		SSealedCode v;
		uint64_t qpc;
		Code().Summary(v, qpc);
		Msg("srm_demos_test: passes %s, %u full, %u later", args, v.full, v.later);
	}
	virtual void Save(IWriter*) {}
};
#endif

class CStatePart : public ISrmRecorderPart
{
public:
	CStatePart() : m_count(0), m_frame(0), m_command(false) {}

	void TakeStart() override
	{
		Watch();
		Code().Start();
#if SRMD_EVIDENCE_TESTS
		if (!m_command && SRMTestFlag()) {
			m_command = true;
			CMD1(CCC_SrmTestState, SRMD_TEST_STATE);
		}
#endif
	}
	void TakeEnd() override {}
	void Present(u32) override {}
	void EpochStart() override {}

	void FrameMove() override
	{
		if (!(m_frame++ % 32))
			Watch();
		ISrmParamSource* const source = g_srm_param_source;
		if (!source)
			return;
		static SSrmParam value[kSealedMaxParams];
		static char outfit[64], belt[256];
		const u32 count = source->Values(value, kSealedMaxParams);
		if (!m_count) {
			LPCSTR name[kSealedMaxParams];
			for (u32 i = 0; i < count; ++i)
				name[i] = value[i].name;
			Params().Names(name, count);
			m_count = count;
		}
		if (count != m_count)
			return;
		u32 bits[kSealedMaxParams];
		for (u32 i = 0; i < count; ++i)
			memcpy(&bits[i], &value[i].value, 4);
		source->Texts(outfit, belt);
		Params().Frame(g_srm_take_qpc, RingStamp(), bits, outfit, belt);
	}

	void Ending()
	{
		static u8 body[kParamsBytes];
		const size_t n = Params().End(g_srm_take_qpc, CPU::qpc_freq, body, sizeof(body));
		if (n)
			SealedPush(SI_PARAMS, 1, RingStamp(), body, n);
	}

private:
	static void Watch()
	{
		CCodeState& code = Code();
		code.Watch(0, "d3d9 Present", Method(HW.pDevice, 17));
		code.Watch(1, "dinput8 GetDeviceData, keyboard", Method(pInput ? pInput->*Rob(RKeyboard()) : nullptr, 10));
		code.Watch(2, "dinput8 GetDeviceData, mouse", Method(pInput ? pInput->*Rob(RMouse()) : nullptr, 10));
	}

	u32 m_count, m_frame;
	bool m_command;
};
CStatePart s_part;

// Writer thread. The range of the ring is there for TakeStart only: no fact has it.
class CStateItems : public ISrmStreamEncoder, public ISealedBeat
{
public:
	CStateItems() : m_start(0), m_frequency(1), m_full(0) {}

	void TakeStart(CGroupOut& out) override
	{
		m_start = out.QpcStart();
		m_frequency = out.QpcFrequency() ? out.QpcFrequency() : 1;
		m_full = 0;
		m_look.Choose(0, kSealedBeatUs);
	}
	void Fact(uint16_t, uint64_t, const void*, uint32_t, CGroupOut&) override {}
	void Blob(uint32_t, const void*, uint32_t, bool, CGroupOut&) override {}
	void Key(uint64_t, CGroupOut&) override {}
	void Epoch(uint32_t, CGroupOut&) override {}
	void Idle(uint64_t t_us, CGroupOut&) override
	{
		// The beats come at even distances. One more look at both threads lies somewhere between two of them.
		if (m_look.Due(t_us)) {
			Code().Awake();
			FileScanAwake();
		}
	}
	void TakeEnd(CGroupOut&) override {}

	void Beat(ESealedAsk why, uint64_t t_us, CSealedEncoder& out) override
	{
		if (why == SA_TAKE_START)
			return;
		if (why == SA_BEAT)
			m_look.Choose(t_us, kSealedBeatUs);
		// For an end and a snapshot the main thread has sent the values, all but those that a late beat of the take before has put aside.
		static uint8_t params[kParamsBytes];
		const size_t bytes = why == SA_BEAT ? Params().Beat(m_start, m_frequency, params, sizeof(params)) : Params().Aside(m_start, m_frequency, params, sizeof(params));
		if (bytes)
			out.Item(SI_PARAMS, 1, t_us, params, bytes);
		// One a beat, so that nothing else has to wait for them.
		size_t n = 0;
		while (const uint8_t* const p = Code().Full(m_full, n)) {
			if (!out.Item(SI_CODEFULL, 1, t_us, p, n))
				break;
			++m_full;
			if (why == SA_BEAT)
				break;
		}
		Code().Awake();
		SSealedCode v;
		uint64_t qpc;
		Code().Summary(v, qpc);
		v.last_us = TakeTimeUs(qpc, m_start, m_frequency);
		uint8_t body[kSealedCodeSize];
		out.Item(SI_CODE, 1, t_us, body, Encode(v, body, sizeof(body)));
	}

private:
	uint64_t m_start, m_frequency;		// of the take
	COddMoment m_look;
	uint32_t m_full;					// CODEFULL items that this take has
};

CStateItems& Items()
{
	alignas(CStateItems) static char place[sizeof(CStateItems)];
	static CStateItems* const items = new (place) CStateItems();
	return *items;
}

struct SRegister
{
	SRegister()
	{
		WriterRegister(RT_SEALED_STATE, &Items());
		SealedEncoder().AddBeat(&Items());
		RecorderAddPart(&s_part);
	}
} s_register;

}	// namespace

void srmd::StateEnding() { s_part.Ending(); }

void srmd::StateStop() { Code().Stop(200); }
