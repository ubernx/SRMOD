#pragma once

// The two status chips of an editing session (spec 11.6, amendment X3), shared by the game's session
// (TasEdSession.h) and the front end's model (TasEdModel.h), so that a file can include both. This
// is their only definition.

namespace tased {

enum EPathStatus { eStatusNone = 0, eStatusSimulating, eStatusPredicted, eStatusPredictedTo, eStatusStale };                   // prediction
enum EVerifyStatus { eVerifyNever = 0, eVerifyVerified, eVerifyVerifiedAlone, eVerifyVerifiedStored, eVerifyDiffers,        // verification
                     eVerifyVerifiedLockstepOnly,       // verified, but outside the editor the script replays without lockstep (tas_lockstep 0, tas_lockstep_auto 0)
                     eVerifyVerifiedStoredLockstepOnly };   // a stored verification recognised, outside the editor without lockstep (shown as VERIFIED (lockstep only))

// TRUE while the verification refers to the script being edited: every VERIFIED state (an edit sets it back to
// NOT VERIFIED). DIFFERS refers to it too, but its live run did not follow the prediction. The one rule of the
// statistics, the trail and the label above a level changer (fix round 1 of Task 20 of plan 2).
inline bool VerifiesCurrentScript(EVerifyStatus v)
{
	return v == eVerifyVerified || v == eVerifyVerifiedAlone || v == eVerifyVerifiedStored
		|| v == eVerifyVerifiedLockstepOnly || v == eVerifyVerifiedStoredLockstepOnly;
}

}
