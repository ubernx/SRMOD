// LocatorAPI.h: interface for the CLocatorAPI class.
//
//////////////////////////////////////////////////////////////////////

#ifndef LocatorAPIH
#define LocatorAPIH
#pragma once

#include "LocatorAPI_defs.h"

#pragma warning(push)
#pragma warning(disable:4995)
#include <io.h>
#pragma warning(pop)

class XRCORE_API CStreamReader;

class XRCORE_API CLocatorAPI  
{
	friend class FS_Path;
public:
	struct	file
	{
		LPCSTR					name;			// low-case name
		u32						vfs;			// 0xffffffff - standart file
		u32						crc;			// contents CRC
		u32						ptr;			// pointer inside vfs
		u32						size_real;		// 
		u32						size_compressed;// if (size_real==size_compressed) - uncompressed
        u32						modif;			// for editor
	};
private:
	struct	file_pred: public 	std::binary_function<file&, file&, bool> 
	{	
		IC bool operator()	(const file& x, const file& y) const
		{	return xr_strcmp(x.name,y.name)<0;	}
	};
	struct	archive
	{
		shared_str				path;
		void					*hSrcFile, *hSrcMap;
		u32						size;
		BOOL					writer_at_mount;	// somebody had it open for writing
	};
	DEFINE_MAP_PRED				(LPCSTR,FS_Path*,PathMap,PathPairIt,pred_str);
	PathMap						pathes;

	DEFINE_SET_PRED				(file,files_set,files_it,file_pred);
    DEFINE_VECTOR				(archive,archives_vec,archives_it);

	DEFINE_VECTOR				(_finddata_t,FFVec,FFIt);
	FFVec						rec_files;

    int							m_iLockRescan	; 
    void						rescan_path		(LPCSTR full_path, BOOL bRecurse);
    void						check_pathes	();

	files_set					files			;
    archives_vec				archives		;
	BOOL						bNoRecurse		;

	xrCriticalSection			m_auth_lock		;
	u64							m_auth_code		;

	void*						m_config_text	;	// a copy of fsgame.ltx as _initialize read it
	u32							m_config_size	;
	u32							m_table_serial	;
	files_set					m_hidden		;	// loose files whose row an archive has taken over, as they were registered; names of their own

	void						Register		(LPCSTR name, u32 vfs, u32 crc, u32 ptr, u32 size_real, u32 size_compressed, u32 modif);
	void						ProcessArchive	(LPCSTR path);
	void						ProcessOne		(LPCSTR path, void* F);
	bool						Recurse			(LPCSTR path);	
//	bool						CheckExistance	(LPCSTR path);

	files_it					file_find_it	(LPCSTR n);
public:
	enum{
		flNeedRescan			= (1<<0),
		flBuildCopy				= (1<<1),
		flReady					= (1<<2),
		flEBuildCopy			= (1<<3),
		flEventNotificator      = (1<<4),
		flTargetFolderOnly		= (1<<5),
		flCacheFiles			= (1<<6),
		flScanAppRoot			= (1<<7),
		flNeedCheck				= (1<<8),
		flDumpFileActivity		= (1<<9),
	};    
	Flags32						m_Flags			;
	u32							dwAllocGranularity;
	u32							dwOpenCounter;

private:
			void				check_cached_files	(LPSTR fname, const file &desc, LPCSTR &source_name);

			void				file_from_cache_impl(IReader *&R, LPSTR fname, const file &desc);
			void				file_from_cache_impl(CStreamReader *&R, LPSTR fname, const file &desc);
	template <typename T>
			void				file_from_cache		(T *&R, LPSTR fname, const file &desc, LPCSTR &source_name);
			
			void				file_from_archive	(IReader *&R, LPCSTR fname, const file &desc);
			void				file_from_archive	(CStreamReader *&R, LPCSTR fname, const file &desc);

			void				copy_file_to_build	(IWriter *W, IReader *r);
			void				copy_file_to_build	(IWriter *W, CStreamReader *r);
	template <typename T>
			void				copy_file_to_build	(T *&R, LPCSTR source_name);

			bool				check_for_file		(LPCSTR path, LPCSTR _fname, LPSTR fname, const file *&desc);
	
	template <typename T>
	IC		T					*r_open_impl		(LPCSTR path, LPCSTR _fname);

public:
								CLocatorAPI		();
								~CLocatorAPI	();
	void						_initialize		(u32 flags, LPCSTR target_folder=0, LPCSTR fs_name=0);
	void						_destroy		();

	CStreamReader*				rs_open			(LPCSTR initial, LPCSTR N);
	IReader*					r_open			(LPCSTR initial, LPCSTR N);
	IC IReader*					r_open			(LPCSTR N){return r_open(0,N);}
	void						r_close			(IReader* &S);
	void						r_close			(CStreamReader* &fs);

	IWriter*					w_open			(LPCSTR initial, LPCSTR N);
	IC IWriter*					w_open			(LPCSTR N){return w_open(0,N);}
	IWriter*					w_open_ex		(LPCSTR initial, LPCSTR N);
	IC IWriter*					w_open_ex		(LPCSTR N){return w_open_ex(0,N);}
	void						w_close			(IWriter* &S);

	const file*					exist			(LPCSTR N);
	const file*					exist			(LPCSTR path, LPCSTR name);
	const file*					exist			(LPSTR fn, LPCSTR path, LPCSTR name);
	const file*					exist			(LPSTR fn, LPCSTR path, LPCSTR name, LPCSTR ext);

    BOOL 						can_write_to_folder	(LPCSTR path); 
    BOOL 						can_write_to_alias	(LPCSTR path); 
    BOOL						can_modify_file	(LPCSTR fname);
    BOOL						can_modify_file	(LPCSTR path, LPCSTR name);

    BOOL 						dir_delete			(LPCSTR path,LPCSTR nm,BOOL remove_files);
    BOOL 						dir_delete			(LPCSTR full_path,BOOL remove_files){return dir_delete(0,full_path,remove_files);}
    void 						file_delete			(LPCSTR path,LPCSTR nm);
    void 						file_delete			(LPCSTR full_path){file_delete(0,full_path);}
	void 						file_copy			(LPCSTR src, LPCSTR dest);
	void 						file_rename			(LPCSTR src, LPCSTR dest,bool bOwerwrite=true);
    int							file_length			(LPCSTR src);

    u32  						get_file_age		(LPCSTR nm);
    void 						set_file_age		(LPCSTR nm, u32 age);

	xr_vector<LPSTR>*			file_list_open		(LPCSTR initial, LPCSTR folder,	u32 flags=FS_ListFiles);
	xr_vector<LPSTR>*			file_list_open		(LPCSTR path,					u32 flags=FS_ListFiles);
	void						file_list_close		(xr_vector<LPSTR>* &lst);
                                                     
    bool						path_exist			(LPCSTR path);
    FS_Path*					get_path			(LPCSTR path);
    FS_Path*					append_path			(LPCSTR path_alias, LPCSTR root, LPCSTR add, BOOL recursive);
    LPCSTR						update_path			(LPSTR dest, LPCSTR initial, LPCSTR src);

	int							file_list			(FS_FileSet& dest, LPCSTR path, u32 flags=FS_ListFiles, LPCSTR mask=0);
    void						update_path			(xr_string& dest, LPCSTR initial, LPCSTR src);

	// 
	void						register_archieve	(LPCSTR path);
	void						auth_generate		(xr_vector<xr_string>&	ignore, xr_vector<xr_string>&	important);
	u64							auth_get			();
	void						auth_runtime		(void*);

	// The tables as they are, for readers outside of this DLL. Main thread; changes nothing. The pointers live as long as
	// the tables, the handle of an archive until _destroy.
	struct	archive_info_t		{ LPCSTR path; void* file; u32 size; BOOL writer_at_mount; };
	struct	loose_info			{ LPCSTR name; u32 size, modif; };		// a name that ends with a backslash is a folder
	bool						archive_info		(u32 index, archive_info_t& out) const;		// in mount order; false: no more
	const FS_Path*				alias_info			(u32 index, LPCSTR& name) const;			// NULL: no more
	// Looks at 'count' rows behind 'cursor' (at first empty; the call moves it on) and gives those that lie in no archive.
	u32							loose_entries		(string_path& cursor, loose_info* out, u32 count, bool& end) const;
	// Loose files that were registered before an archive with an entry of the same name: the row leads to the archive. The next one behind
	// 'cursor' as in loose_entries; false: no more. out.name is NULL when the row leads to a loose file again.
	bool						hidden_loose		(string_path& cursor, loose_info& out) const;
	u32							archive_count		() const { return (u32)archives.size(); }
	u32							table_serial		() const { return m_table_serial; }	// another value: a file or an archive was registered
	const void*					config_text			(u32& size) const { size = m_config_size; return m_config_text; }

	// editor functions
	void						rescan_pathes		();
	void						lock_rescan			();
	void						unlock_rescan		();
};

extern XRCORE_API	CLocatorAPI*					xr_FS;
extern XRCORE_API	void							(*g_pLoadPumpHook)();	// called from long loops in tools-shared code (cform build); 0 = none
extern XRCORE_API	const char*						g_load_pump_phase;	// site name set by CDB_PUMP before g_pLoadPumpHook (read by the exe-side hook for the [load_pump] log)
extern XRCORE_API	void							(*g_pFSOpenHook)();	// called at the top of every r_open/rs_open; 0 = none
// The file ledger of the srm demo recorder (design 2026-12-14-srm-demos, D.2 row 20, F.3): every file r_open/rs_open
// returns, with the bytes of a memory reader (NULL and 0 for a stream reader); 0 = none.
extern XRCORE_API	void							(*g_srm_fs_open_hook)(LPCSTR name, u32 vfs, u32 ptr, u32 size_real, u32 size_compressed, u32 modif, const void* data, u32 data_size);
#define FS (*xr_FS)

#endif // LocatorAPIH

