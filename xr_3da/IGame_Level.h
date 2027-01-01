#pragma once

#include "iinputreceiver.h"
//#include "CameraManager.h"
#include "xr_object_list.h"
#include "xr_area.h"

// refs
class ENGINE_API CCameraManager;
class ENGINE_API CCursor;
class ENGINE_API CCustomHUD;
class ENGINE_API ISpatial;
struct STASStartObject;
struct STASStartActor;
namespace Feel { class ENGINE_API Sound; }

//-----------------------------------------------------------------------------------------------------------
class ENGINE_API	IGame_Level		: 
	public DLL_Pure,
	public IInputReceiver,
	public pureRender,
	public pureFrame,
	public IEventReceiver
{
protected:
	// Network interface
	CObject*					pCurrentEntity;
	CObject*					pCurrentViewEntity;
   
	// Static sounds
	xr_vector<ref_sound>		Sounds_Random;
	u32							Sounds_Random_dwNextTime;
	BOOL						Sounds_Random_Enabled;
	CCameraManager*				m_pCameras;

	// temporary
	xr_vector<ISpatial*>		snd_ER;
public:
	CObjectList					Objects; 
	CObjectSpace				ObjectSpace;
	CCameraManager&				Cameras			()				{return *m_pCameras;};

	BOOL						bReady;

	CInifile*					pLevel;
	CCustomHUD*					pHUD;
public:	// deferred sound events
	struct	_esound_delegate	{
		Feel::Sound*			dest	;
		ref_sound_data_ptr		source	;
		float					power	;
	};
	xr_vector<_esound_delegate>	snd_Events;
public:
	// Main, global functions
	IGame_Level					();
	virtual ~IGame_Level		();

	virtual shared_str			name					() const = 0;

	virtual BOOL				net_Start				( LPCSTR op_server, LPCSTR op_client)	= 0;
	virtual void				net_Load				( LPCSTR name )							= 0;
	virtual void				net_Save				( LPCSTR name )							= 0;
	virtual void				net_Stop				( );
	virtual void				net_Update				( )										= 0;

	virtual BOOL				Load					( u32 dwNum );
	virtual BOOL				Load_GameSpecific_Before( )										{ return TRUE; };		// before object loading
	virtual BOOL				Load_GameSpecific_After	( )										{ return TRUE; };		// after object loading
	virtual void				Load_GameSpecific_CFORM	( CDB::TRI* T, u32 count )				= 0;

	virtual void				OnFrame					( void );
	virtual void				OnRender				( void );

	// TAS hooks: engine code cannot link xrGame symbols; CLevel overrides these.
	virtual float				tas_physics_fixed_step	() const { return 0.f; }
	virtual int					tas_physics_iterations	() const { return 0; }
	virtual u64					tas_physics_steps		() const { return 0; }
	virtual bool				tas_physics_frozen		() const { return false; }
	virtual void				tas_reset_physics_phase	()       {}
	virtual int					tas_action_dik			(int action) const { return 0; }
	virtual u32					tas_key_bindings_hash	() const { return 0; }
	// Strafebot: physics-world constants of the model (gravity in m/s^2, the square air resistance default_k_l).
	virtual float				tas_physics_gravity		() const { return 0.f; }
	virtual float				tas_physics_air_resistance	() const { return 0.f; }
	// The logical clock jumped without game ticks (at lockstep entry, after a load or when lockstep
	// is switched on): CLevel moves its game-time anchors by the same amount, so that the jump
	// (the length of a load) costs no game time.
	virtual void				tas_on_clock_jump		(u32 old_time_ms, u32 new_time_ms) {}
	// Level change answers (design 2026-11-24-tas-levelchange-gate): the replayer answers the change-level box of a changer
	// (0 No, 1 Yes), and asks the changers the actor already stands in to ask again.
	virtual void				tas_change_level_answer	(u16 changer_id, int answer) {}
	virtual void				tas_level_changers_due_now	(bool log) {}
	// Start check of the true run (plan 2026-12-03-tas-loot-live-vs-true, W2; added last): the objects named in
	// names[0 .. count-1] looked up by name (out in the same order), the actor and the start_env text of the console values
	// (TASStartWorld.h). Read-only. FALSE without a level or a game module that answers.
	virtual bool				tas_start_world_read	(const char* const* names, unsigned count, STASStartObject* out, STASStartActor& actor, char* env, unsigned env_size) { return false; }
	// tas_replayer_ui_isolation (plan 2026-12-03-tas-loot-live-vs-true, D2; added last): the game cursor to UI 512,384 and the
	// level dialogs' hover, press time, button state and capturers reset, as in a fresh process. The replayer calls it at a
	// program's start and when it crosses a load; it acts only while the switch is 1 and a program runs under lockstep
	// outside a frozen world (else it only drops a reset still armed from an earlier program). The reset
	// is done before the program's first window or cursor input: at once when a level dialog is open, else armed and done
	// when a level dialog opens or the program writes the cursor (tas_ui_isolation_due). A program that never opens a window
	// nor writes the cursor leaves the hand-play cursor as it was.
	virtual void				tas_ui_isolation_reset	() {}
	// set_cursor_axis, before the program writes the cursor: the armed reset of tas_ui_isolation_reset is done first.
	virtual void				tas_ui_isolation_due	() {}
	// Run check of the true run (plan 2026-12-03-tas-loot-live-vs-true, R; added last): the actor's E1 fields as the editor's
	// samples hold them (inventory TotalWeight, m_all and m_belt counts, TasEventInventoryHash, TasEventBagHash). Read-only.
	// FALSE without an actor or a game module that answers.
	virtual bool				tas_run_extra_read		(float& weight, unsigned& items, unsigned& belt, unsigned& inv_hash, unsigned& bag) { return false; }

	// Main interface
	CObject*					CurrentEntity			( void ) const							{ return pCurrentEntity;				}
	CObject*					CurrentViewEntity		( void ) const							{ return pCurrentViewEntity;			}
	void						SetEntity				( CObject* O  )							{ pCurrentEntity=pCurrentViewEntity=O;	}
	void						SetViewEntity			( CObject* O  )							{ pCurrentViewEntity=O;					}
	
	void						SoundEvent_Register		( ref_sound_data_ptr S, float range );
	void						SoundEvent_Dispatch		( );

	// Loader interface
	ref_shader					LL_CreateShader			(int S, int T, int M, int C);
	void						LL_CheckTextures		();
};

//-----------------------------------------------------------------------------------------------------------
extern ENGINE_API	IGame_Level*	g_pGameLevel;
u64 GamePhysicsStep();

template <typename _class_type>
	void relcase_register	(_class_type *self, void (xr_stdcall _class_type::* function_to_bind)(CObject*))
	{
		g_pGameLevel->Objects.relcase_register	(
			CObjectList::RELCASE_CALLBACK (
				self,
				function_to_bind)
		);
	}

template <typename _class_type>
	void relcase_unregister	(_class_type *self, void (xr_stdcall _class_type::* function_to_bind)(CObject*))
	{
		g_pGameLevel->Objects.relcase_unregister	(
			CObjectList::RELCASE_CALLBACK (
				self,
				function_to_bind)
		);
	}
